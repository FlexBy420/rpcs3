#include "stdafx.h"
#include "bpm_game_menu.h"
#include "bpm_trophies_page.h"
#include "bpm_window.h"
#include "bpm_dialog.h"
#include "bpm_game_library.h"
#include "bpm_list_page.h"
#include "bpm_option_pages.h"
#include "bpm_theme.h"

#include "rpcs3qt/emu_settings.h"
#include "rpcs3qt/gui_settings.h"
#include "Emu/System.h"
#include "Emu/IdManager.h"
#include "Emu/VFS.h"
#include "Utilities/File.h"
#include "Emu/emu_callbacks.h"
#include "Emu/system_config.h"
#include "Emu/savestate_utils.hpp"
#include "Emu/Cell/Modules/sceNpTrophy.h"
#include "Emu/Cell/Modules/cellSysutilAvc2.h"
#include "Emu/Audio/audio_utils.h"
#include "Emu/NP/rpcn_config.h"
#include "Loader/PSF.h"
#include "Emu/RSX/Overlays/overlay_message.h"

#include <QCoreApplication>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>

#include <algorithm>
#include <array>

LOG_CHANNEL(gui_log, "GUI");

extern atomic_t<bool> g_user_asked_for_screenshot;
extern atomic_t<bool> g_user_asked_for_recording;

namespace bpm
{
	static constexpr qreal left_width = 540.0;
	static constexpr qreal right_width = 660.0;
	static constexpr qreal entry_height = 60.0;
	static constexpr qreal entry_gap = 8.0;
	static constexpr qreal header_height = 52.0;
	static constexpr qreal panel_padding = 32.0;

	static QString inserted_disc_serial()
	{
		const std::string sfo = vfs::get("/dev_bdvd/PS3_GAME/PARAM.SFO");

		if (sfo.empty())
		{
			return {};
		}

		return QString::fromStdString(std::string(psf::get_string(psf::load_object(sfo), "TITLE_ID")));
	}

	static void await_disc_signal(window& win, bool insert_signal, std::function<void(bool)> done)
	{
		struct waiter
		{
			QMetaObject::Connection connection;
			std::function<void(bool)> done;
			bool finished = false;
		};

		auto w = std::make_shared<waiter>();
		w->done = std::move(done);

		const auto finish = [w](bool ok)
		{
			if (std::exchange(w->finished, true))
			{
				return;
			}

			QObject::disconnect(w->connection);
			w->done(ok);
		};

		w->connection = insert_signal
			? QObject::connect(&win, &window::disc_insert_changed, &win, [finish](bool) { finish(true); })
			: QObject::connect(&win, &window::disc_eject_changed, &win, [finish](bool) { finish(true); });

		QTimer::singleShot(15000, &win, [finish]() { finish(false); });
	}

	static void disc_message(const QString& text)
	{
		rsx::overlays::queue_message(text.toStdString());
	}

	game_menu_page::game_menu_page(window& win, game_ptr game, bool quick_menu)
		: page(win)
		, m_game(std::move(game))
		, m_column(quick_menu ? right_column : left_column)
	{
		m_config_changed = g_backup_cfg.to_string() != g_cfg.to_string();

		build_entries();
	}

	void game_menu_page::build_entries()
	{
		m_left.clear();
		m_right.clear();

		build_left();
		build_right();

		for (std::vector<entry>* list : { &m_left, &m_right })
		{
			for (entry& e : *list)
			{
				if (!e.icon.isEmpty())
				{
					e.image = load_ui_image(QStringLiteral("home/256/") + e.icon);
				}
			}
		}

		// Stay on an entry that exists and isn't a header
		for (column col : { left_column, right_column })
		{
			const auto& list = entries(col);
			usz& sel = m_selected[col];

			if (sel >= list.size())
			{
				sel = 0;
			}

			while (sel < list.size() && list[sel].header)
			{
				sel++;
			}
		}
	}

	void game_menu_page::on_language_changed()
	{
		build_entries();
	}

	void game_menu_page::build_left()
	{
		m_left.push_back({ .text = QCoreApplication::translate("bpm", "Resume Game"), .icon = QStringLiteral("play-button-arrowhead.png"), .activate = [this]()
		{
			m_window.close_game_menu();
		}});

		// The trophies of the running game
		std::string trophy_name;
		if (auto* current = g_fxo->try_get<current_trophy_name>())
		{
			std::lock_guard lock(current->mtx);
			trophy_name = current->name;
		}

		// E.g. after a savestate was loaded the game may not have created its trophy context again.
		// Look for the trophy set of the game that the user has installed.
		if (trophy_name.empty())
		{
			const std::string user_dir = "/dev_hdd0/home/" + Emu.GetUsr() + "/trophy/";

			for (const std::string& tropdir : { Emu.GetDir() + "TROPDIR/", std::string("/dev_bdvd/PS3_GAME/TROPDIR/") })
			{
				const std::string path = vfs::get(tropdir);

				if (path.empty() || !trophy_name.empty())
				{
					continue;
				}

				for (const fs::dir_entry& entry : fs::dir(path))
				{
					if (entry.is_directory && entry.name != "." && entry.name != ".." && fs::is_file(vfs::get(user_dir + entry.name + "/TROPUSR.DAT")))
					{
						trophy_name = entry.name;
						break;
					}
				}
			}
		}

		if (!trophy_name.empty())
		{
			m_left.push_back({ .text = QCoreApplication::translate("bpm", "Trophies"), .icon = QStringLiteral("trophy-solid.png"), .activate = [this, trophy_name]()
			{
				const std::string trophy_dir = "/dev_hdd0/home/" + Emu.GetUsr() + "/trophy/";

				m_window.run_async<std::shared_ptr<trophy_game>>(QCoreApplication::translate("bpm", "Loading trophies..."), [trophy_dir, trophy_name]()
				{
					return load_trophy_game(trophy_dir, trophy_name);
				},
				[&win = m_window](std::shared_ptr<trophy_game> game)
				{
					// This page may be gone already (e.g. the game was closed in the meantime)
					if (!win.is_game_menu_open())
					{
						return;
					}

					if (!game)
					{
						win.show_message(QCoreApplication::translate("bpm", "Trophies"), QCoreApplication::translate("bpm", "The trophies of this game could not be loaded."), true);
						return;
					}

					win.push_page(std::make_unique<trophy_list_page>(win, std::move(game)));
				});
			}});
		}

		if (cfg_rpcn rpcn_cfg; rpcn_cfg.load(), !rpcn_cfg.get_npid().empty() && !rpcn_cfg.get_password().empty())
		{
			m_left.push_back({ .text = QCoreApplication::translate("bpm", "Voice Chat"), .icon = QStringLiteral("headphones-solid.png"), .activate = [this]()
			{
				open_voice_chat();
			}});
		}

		m_left.push_back({ .text = QCoreApplication::translate("bpm", "Savestates"), .icon = QStringLiteral("floppy-disk-solid.png"), .activate = [this]()
		{
			open_savestates();
		}});

		if (m_window.can_eject_disc() || m_window.can_insert_disc())
		{
			m_left.push_back({ .text = QCoreApplication::translate("bpm", "Change Disc"), .activate = [this]()
			{
				open_disc_menu();
			}, .image = load_ui_image(QStringLiteral("compat/rom.png")) });
		}

		m_left.push_back({ .text = QCoreApplication::translate("bpm", "Settings"), .icon = QStringLiteral("settings.png"), .activate = [this]()
		{
			if (!m_game || !m_game->info)
			{
				m_window.push_page(make_settings_hub_page(m_window, nullptr));
			}
			else if (!m_game->info->has_custom_config && m_game->info->has_database_config)
			{
				m_window.push_page(make_settings_hub_page(m_window, m_game, custom_config_source::database));
			}
			else
			{
				m_window.push_page(make_settings_hub_page(m_window, m_game, custom_config_source::existing_or_global));
			}
		}});

		m_left.push_back({ .text = QCoreApplication::translate("bpm", "Power"), .icon = QStringLiteral("power-off-solid.png"), .activate = [this]()
		{
			open_power_menu();
		}});
	}

	void game_menu_page::save_state()
	{
		const bool suspend_mode = g_cfg.savestate.suspend_emu.get();

		gui_log.notice("Big Picture Mode: creating a savestate from the home menu (suspend=%d)", suspend_mode);

		if (suspend_mode)
		{
			// The game is closed after the state was saved
			m_window.exit_game(true);
			return;
		}

		m_window.save_savestate_preview();

		m_window.relaunch_game([]()
		{
			// Save, then continue from the new savestate
			Emu.after_kill_callback = []() { Emu.Restart(true, false); };
			Emu.SetContinuousMode(true);
			Emu.Kill(false, true);
		}, QCoreApplication::translate("bpm", "Saving %0").arg(m_game ? m_game->title : QString()));
	}

	void game_menu_page::load_state(u32 save_index, const QString& text)
	{
		m_window.ask(text, QCoreApplication::translate("bpm", "Load this savestate? Progress since then will be lost."), QCoreApplication::translate("bpm", "Load"), [this, save_index]()
		{
			gui_log.notice("Big Picture Mode: loading savestate %d from the home menu", save_index);

			m_window.relaunch_game([save_index]()
			{
				boot_current_game_savestate(false, save_index);
			}, QCoreApplication::translate("bpm", "Loading savestate of %0").arg(m_game ? m_game->title : QString()));
		}, true);
	}

	void game_menu_page::open_savestates()
	{
		auto savestates = std::make_unique<list_page>(m_window, QT_TRANSLATE_NOOP("bpm", "Savestates"), m_game ? m_game->title : QString());

		savestates->set_builder([this]()
		{
			std::vector<list_item> items;
			const bool suspend_mode = g_cfg.savestate.suspend_emu.get();

			{
				list_item item;
				item.label = suspend_mode ? QCoreApplication::translate("bpm", "Save State and Exit") : QCoreApplication::translate("bpm", "Save State");
				item.description = suspend_mode
					? QCoreApplication::translate("bpm", "Saves the current state of the game and closes it. The game continues from here the next time it is started.")
					: QCoreApplication::translate("bpm", "Saves the current state of the game and continues playing.");
				item.icon = load_ui_image(QStringLiteral("home/256/floppy-disk-solid.png"));
				item.activate = [this]() { save_state(); };
				items.push_back(std::move(item));
			}

			if (suspend_mode)
			{
				// Only one savestate is kept, it is loaded when the game is started again
				return items;
			}

			items.push_back({ .label = QCoreApplication::translate("bpm", "Load Savestate"), .is_header = true });

			const u32 max_files = static_cast<u32>(std::min<u64>(g_cfg.savestate.max_files.get(), 50));

			for (u32 save_index = 1; save_index <= max_files; save_index++)
			{
				if (!boot_current_game_savestate(true, save_index))
				{
					break;
				}

				const std::string path = get_savestate_file(Emu.GetTitleID(), Emu.GetBoot(), save_index);
				const bool compatible = is_savestate_compatible(path);

				fs::stat_t info{};
				const QString saved = fs::get_stat(path, info) ? format_date_time(QDateTime::fromSecsSinceEpoch(info.mtime)) : QString();

				const QString text = save_index == 1 ? QCoreApplication::translate("bpm", "Load Last Savestate") : QCoreApplication::translate("bpm", "Load Savestate %0 (Older)").arg(save_index);

				list_item item;
				item.label = text;
				item.value = [saved]() { return saved; };
				item.description = compatible
					? (save_index == 1 ? QCoreApplication::translate("bpm", "The newest savestate of this game.") : QCoreApplication::translate("bpm", "Savestate %0, counted from the newest one.").arg(save_index))
					: QCoreApplication::translate("bpm", "This savestate was created by a different version of RPCS3 and can't be loaded.");
				item.enabled = [compatible]() { return compatible; };

				if (QImage preview(QString::fromStdString(game_library::savestate_preview_path(path))); !preview.isNull())
				{
					item.icon = preview.scaledToHeight(108, Qt::SmoothTransformation);
				}
				else
				{
					item.icon = load_ui_image(QStringLiteral("home/256/rotate-left-solid.png"));
				}

				item.activate = [this, save_index, text]() { load_state(save_index, text); };
				items.push_back(std::move(item));
			}

			if (items.size() == 2)
			{
				items.push_back({ .label = QCoreApplication::translate("bpm", "This game has no savestates yet."), .enabled = []() { return false; } });
			}

			return items;
		});

		m_window.push_page(std::move(savestates));
	}

	void game_menu_page::open_voice_chat()
	{
		auto voice_chat = std::make_unique<list_page>(m_window, QT_TRANSLATE_NOOP("bpm", "Voice Chat"), m_game ? m_game->title : QString());

		voice_chat->set_builder([this]()
		{
			std::vector<list_item> items;

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Enable Voice Chat");
				item.description = QCoreApplication::translate("bpm", "Sends and receives voice chat in games that support it over RPCN.");
				item.checked = []() { return g_cfg.net.voice_chat_enabled.get(); };
				item.change = [this](int)
				{
					g_cfg.net.voice_chat_enabled.set(!g_cfg.net.voice_chat_enabled.get());
					apply_setting_change();
				};
				items.push_back(std::move(item));
			}

			{
				auto& node = g_cfg.audio.voice_chat_mic_volume;
				using node_t = std::remove_reference_t<decltype(node)>;

				const auto set_volume = [this, &node](int dir, s64 step)
				{
					const s64 value = std::clamp<s64>(static_cast<s64>(node.get()) + dir * step, node_t::min, node_t::max);

					if (value != static_cast<s64>(node.get()))
					{
						node.set(static_cast<s32>(value));
						apply_setting_change();
					}
				};

				list_item item;
				item.label = QCoreApplication::translate("bpm", "Microphone Volume");
				item.value = [&node]() { return QString::number(node.get()) + QStringLiteral("%"); };
				item.slider = [&node]() { return static_cast<qreal>(node.get() - node_t::min) / (node_t::max - node_t::min); };
				item.change = [set_volume](int dir) { set_volume(dir, 1); };
				item.change_coarse = [set_volume](int dir) { set_volume(dir, 10); };
				item.enabled = []() { return g_cfg.net.voice_chat_enabled.get(); };
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Mute Microphone");
				item.checked = []() { return g_fxo->get<audio::audio_fxo>().voice_chat_mic_muted.load(); };
				item.change = [](int)
				{
					auto& muted = g_fxo->get<audio::audio_fxo>().voice_chat_mic_muted;
					muted = !muted;
					gui_log.notice("Big Picture Mode: %s the voice chat microphone", muted ? "muted" : "unmuted");
				};
				item.enabled = []() { return g_cfg.net.voice_chat_enabled.get(); };
				items.push_back(std::move(item));
			}

			items.push_back({ .label = QCoreApplication::translate("bpm", "Players"), .is_header = true });

			const std::vector<avc2_voice_chat_member> members = cellSysutilAvc2GetVoiceChatMembers();

			for (const avc2_voice_chat_member& member : members)
			{
				auto muted = std::make_shared<bool>(member.muted);

				list_item item;
				item.label = QCoreApplication::translate("bpm", "Mute %0").arg(QString::fromStdString(member.npid));
				item.checked = [muted]() { return *muted; };
				item.change = [muted, npid = member.npid](int)
				{
					*muted = !*muted;
					gui_log.notice("Big Picture Mode: %s voice chat member '%s'", *muted ? "muted" : "unmuted", npid);
					cellSysutilAvc2SetVoiceChatMemberMuting(npid, *muted);
				};
				items.push_back(std::move(item));
			}

			if (members.empty())
			{
				items.push_back({ .label = QCoreApplication::translate("bpm", "No other players in the voice chat."), .enabled = []() { return false; } });
			}

			return items;
		});

		m_window.push_page(std::move(voice_chat));
	}

	void game_menu_page::open_disc_menu()
	{
		auto discs = std::make_unique<list_page>(m_window, QT_TRANSLATE_NOOP("bpm", "Change Disc"), m_game ? m_game->title : QString());

		discs->set_builder([this]()
		{
			std::vector<list_item> items;

			const bool inserted = m_window.can_eject_disc();
			const bool can_insert = inserted || m_window.can_insert_disc();
			const QString current = inserted ? inserted_disc_serial() : QString();
			const QImage fallback = load_ui_image(QStringLiteral("compat/rom.png")).scaledToHeight(108, Qt::SmoothTransformation);

			if (inserted)
			{
				list_item item;
				item.label = QCoreApplication::translate("main_window", "Eject Disc");
				item.description = QCoreApplication::translate("bpm", "Takes the disc out without putting another one in.");
				item.icon = fallback;
				item.activate = [this]() { eject_disc(); };
				items.push_back(std::move(item));
			}
			else
			{
				items.push_back({ .label = QCoreApplication::translate("bpm", "No disc is inserted. Choose a game to insert its disc."), .enabled = []() { return false; } });
			}

			items.push_back({ .label = game_library::category_name(game_category::disc), .is_header = true });

			std::vector<game_ptr> games;
			for (const game_ptr& g : m_window.library().all())
			{
				if (g && g->info && g->category == game_category::disc && fs::is_dir(g->info->path))
				{
					games.push_back(g);
				}
			}

			std::sort(games.begin(), games.end(), [](const game_ptr& a, const game_ptr& b)
			{
				return QString::localeAwareCompare(a->title, b->title) < 0;
			});

			for (const game_ptr& g : games)
			{
				const bool is_current = !current.isEmpty() && g->serial == current;

				list_item item;
				item.label = g->title;
				item.tag = g->serial;
				item.description = is_current
					? QCoreApplication::translate("bpm", "This disc is in the console right now.")
					: QCoreApplication::translate("bpm", "Takes out the current disc and puts this one in.");

				if (is_current)
				{
					item.value = []() { return QCoreApplication::translate("bpm", "Inserted"); };
				}

				item.enabled = [can_insert, is_current]() { return can_insert && !is_current; };

				QImage icon = g->icon.isNull() ? QImage(QString::fromStdString(g->info->icon_path)) : g->icon.toImage();
				item.icon = icon.isNull() ? fallback : icon.scaledToHeight(108, Qt::SmoothTransformation);

				item.activate = [this, g]() { change_disc(g); };
				items.push_back(std::move(item));
			}

			if (games.empty())
			{
				items.push_back({ .label = QCoreApplication::translate("bpm", "There are no disc games in your library."), .enabled = []() { return false; } });
			}

			return items;
		});

		m_window.push_page(std::move(discs));
	}

	static void disc_change_failed(const QString& text)
	{
		gui_log.error("Big Picture Mode: changing the disc failed: %s", text.toStdString());
		disc_message(text);
	}

	static void insert_disc_now(window& win, const std::string& path, const QString& title)
	{
		if (Emu.IsStopped())
		{
			return;
		}

		if (!win.can_insert_disc())
		{
			disc_change_failed(QCoreApplication::translate("bpm", "The game no longer accepts a new disc."));
			return;
		}

		if (Emu.InsertDisc(path) != game_boot_result::no_errors)
		{
			disc_change_failed(QCoreApplication::translate("main_window", "Failed to insert disc"));
			return;
		}

		await_disc_signal(win, false, [title](bool ok)
		{
			if (Emu.IsStopped())
			{
				return;
			}

			if (!ok)
			{
				disc_change_failed(QCoreApplication::translate("bpm", "The game did not respond to the new disc."));
				return;
			}

			disc_message(QCoreApplication::translate("bpm", "Inserted %0").arg(title));
		});
	}

	void game_menu_page::eject_disc()
	{
		gui_log.notice("Big Picture Mode: ejecting the disc from the home menu");

		m_window.close_game_menu([&win = m_window]()
		{
			QTimer::singleShot(500, &win, [&win]()
			{
				await_disc_signal(win, true, [](bool ok)
				{
					if (!ok && !Emu.IsStopped())
					{
						disc_change_failed(QCoreApplication::translate("bpm", "The game did not respond to the disc being ejected."));
					}
				});

				Emu.EjectDisc();
			});
		});
	}

	void game_menu_page::change_disc(const game_ptr& disc)
	{
		if (!disc || !disc->info)
		{
			return;
		}

		const std::string path = disc->info->path;
		const QString title = disc->title;
		const bool eject_first = m_window.can_eject_disc();

		gui_log.notice("Big Picture Mode: changing the disc to '%s' (eject first=%d)", path, eject_first);

		m_window.close_game_menu([&win = m_window, path, title, eject_first]()
		{
			QTimer::singleShot(500, &win, [&win, path, title, eject_first]()
			{
				if (!eject_first)
				{
					insert_disc_now(win, path, title);
					return;
				}

				await_disc_signal(win, true, [&win, path, title](bool ok)
				{
					if (Emu.IsStopped())
					{
						return;
					}

					if (!ok)
					{
						disc_change_failed(QCoreApplication::translate("bpm", "The game did not respond to the disc being ejected."));
						return;
					}

					QTimer::singleShot(1000, &win, [&win, path, title]() { insert_disc_now(win, path, title); });
				});

				Emu.EjectDisc();
			});
		});
	}

	void game_menu_page::open_power_menu()
	{
		struct action
		{
			QString text;
			std::function<void()> run;
		};

		std::vector<action> actions;

		actions.push_back({ QCoreApplication::translate("bpm", "Exit Game"), [this]()
		{
			m_window.ask(QCoreApplication::translate("bpm", "Exit Game"), QCoreApplication::translate("bpm", "Exit the game? Unsaved progress will be lost."), QCoreApplication::translate("bpm", "Exit"), [this]()
			{
				m_window.exit_game(false);
			}, true);
		}});

		actions.push_back({ QCoreApplication::translate("bpm", "Save State and Exit"), [this]()
		{
			gui_log.notice("Big Picture Mode: saving and closing the game from the power menu");
			m_window.exit_game(true);
		}});

		actions.push_back({ QCoreApplication::translate("bpm", "Restart Game"), [this]()
		{
			m_window.ask(QCoreApplication::translate("bpm", "Restart Game"), QCoreApplication::translate("bpm", "Restart the game? Unsaved progress will be lost."), QCoreApplication::translate("bpm", "Restart"), [this]()
			{
				gui_log.notice("Big Picture Mode: restarting the game from the home menu");

				m_window.relaunch_game([]()
				{
					// Keep the game window
					Emu.SetContinuousMode(true);
					Emu.Restart(true);
				}, QCoreApplication::translate("bpm", "Restarting %0").arg(m_game ? m_game->title : QString()));
			}, true);
		}});

		const auto system_power = [this](window::power_action action, const QString& title, const QString& question)
		{
			return [this, action, title, question]()
			{
				std::vector<dialog_button> buttons;
				buttons.push_back({ QCoreApplication::translate("bpm", "Cancel"), nullptr });
				buttons.push_back({ QCoreApplication::translate("bpm", "Don't Create Savestate"), [this, action]() { m_window.power_from_game(action, false); }, button_style::danger });
				buttons.push_back({ QCoreApplication::translate("main_window", "Create Savestate"), [this, action]() { m_window.power_from_game(action, true); } });

				m_window.push_page(std::make_unique<message_dialog>(m_window, title, question + QStringLiteral("\n\n") + QCoreApplication::translate("bpm", "Do you want to create a savestate of the game first?"), std::move(buttons), 0, ui_sound::error));
			};
		};

		actions.push_back({ QCoreApplication::translate("bpm", "Shut Down Computer"), system_power(window::power_action::shutdown, QCoreApplication::translate("bpm", "Shut Down"), QCoreApplication::translate("bpm", "Close the game, quit RPCS3 and shut down the computer?")) });
		actions.push_back({ QCoreApplication::translate("bpm", "Restart Computer"), system_power(window::power_action::restart, QCoreApplication::translate("bpm", "Restart"), QCoreApplication::translate("bpm", "Close the game, quit RPCS3 and restart the computer?")) });
		actions.push_back({ QCoreApplication::translate("bpm", "Sleep"), system_power(window::power_action::sleep, QCoreApplication::translate("bpm", "Sleep"), QCoreApplication::translate("bpm", "Put the computer to sleep?")) });

		actions.push_back({ QCoreApplication::translate("bpm", "Quit RPCS3"), [this]()
		{
			m_window.ask(QCoreApplication::translate("bpm", "Quit RPCS3"), QCoreApplication::translate("bpm", "Close the game and quit RPCS3? Unsaved progress will be lost."), QCoreApplication::translate("bpm", "Quit"), [this]()
			{
				m_window.quit_from_game();
			}, true);
		}});

		actions.push_back({ QCoreApplication::translate("bpm", "Cancel"), nullptr });

		std::vector<QString> texts;
		for (const action& a : actions)
		{
			texts.push_back(a.text);
		}

		m_window.push_page(std::make_unique<choice_dialog>(m_window, QCoreApplication::translate("bpm", "Power"), std::move(texts), -1, [actions = std::move(actions)](int index)
		{
			if (index >= 0 && static_cast<usz>(index) < actions.size() && actions[index].run)
			{
				actions[index].run();
			}
		}));
	}

	void game_menu_page::setting_changed()
	{
		play_ui_sound(ui_sound::cursor);
		apply_setting_change();
	}

	void game_menu_page::apply_setting_change()
	{
		// Let the emulator apply the change (performance overlay, volume, ...)
		if (g_emu_callbacks.update_emu_settings)
		{
			g_emu_callbacks.update_emu_settings();
		}

		m_config_changed = g_backup_cfg.to_string() != g_cfg.to_string();
	}

	void game_menu_page::build_right()
	{
		const auto header = [this](const QString& text)
		{
			m_right.push_back({ .text = text, .header = true });
		};

		const auto toggle = [this](const QString& text, cfg::_bool& node)
		{
			m_right.push_back({ .text = text, .activate = [this, &node]() { node.set(!node.get()); setting_changed(); },
				.change = [this, &node](int) { node.set(!node.get()); setting_changed(); },
				.checked = [&node]() { return node.get(); } });
		};

		const auto choice = [this](const QString& text, cfg::_base& node)
		{
			const auto step = [this, &node](int delta)
			{
				const std::vector<std::string> list = node.to_list();

				if (list.empty())
				{
					return;
				}

				const auto it = std::find(list.cbegin(), list.cend(), node.to_string());
				const int index = it == list.cend() ? 0 : static_cast<int>(it - list.cbegin());
				const int count = static_cast<int>(list.size());

				if (node.from_string(list[(index + delta + count) % count], true))
				{
					setting_changed();
				}
			};

			const auto open = [this, text, &node]()
			{
				const std::vector<std::string> list = node.to_list();

				if (list.empty())
				{
					return;
				}

				const auto settings = m_window.get_emu_settings();
				std::vector<QString> names;

				for (u32 i = 0; i < list.size(); i++)
				{
					names.push_back(settings ? QString::fromStdString(settings->GetLocalizedSetting(&node, i)) : QString::fromStdString(list[i]));
				}

				const auto it = std::find(list.cbegin(), list.cend(), node.to_string());
				const int current = it == list.cend() ? -1 : static_cast<int>(it - list.cbegin());

				m_window.push_page(std::make_unique<choice_dialog>(m_window, text, std::move(names), current, [this, &node, list](int index)
				{
					if (index >= 0 && static_cast<usz>(index) < list.size() && node.from_string(list[index], true))
					{
						setting_changed();
					}
				}));
			};

			m_right.push_back({ .text = text, .activate = open, .change = step, .value = [this, &node]() -> QString
			{
				const std::vector<std::string> list = node.to_list();
				const std::string current = node.to_string();
				const auto it = std::find(list.cbegin(), list.cend(), current);

				if (it != list.cend())
				{
					if (const auto settings = m_window.get_emu_settings())
					{
						return QString::fromStdString(settings->GetLocalizedSetting(&node, static_cast<u32>(it - list.cbegin())));
					}
				}

				return QString::fromStdString(current);
			}, .dropdown = true });
		};

		const auto number = [this]<typename T>(const QString& text, T& node, s64 step, QString suffix, QString zero_text)
		{
			m_right.push_back({ .text = text, .change = [this, &node, step](int delta)
			{
				const s64 value = std::clamp<s64>(static_cast<s64>(node.get()) + delta * step, static_cast<s64>(T::min), static_cast<s64>(T::max));

				if (value != static_cast<s64>(node.get()))
				{
					node.set(static_cast<decltype(node.get())>(value));
					setting_changed();
				}
			}, .value = [&node, suffix, zero_text]() -> QString
			{
				const s64 value = static_cast<s64>(node.get());
				return value == 0 && !zero_text.isEmpty() ? zero_text : QString::number(value) + suffix;
			}});
		};

		// Quick actions
		header(QCoreApplication::translate("bpm", "Quick Actions"));

		const bool suspend_mode = g_cfg.savestate.suspend_emu.get();

		m_right.push_back({ .text = suspend_mode ? QCoreApplication::translate("bpm", "Save State and Exit") : QCoreApplication::translate("bpm", "Save State"), .icon = QStringLiteral("floppy-disk-solid.png"), .activate = [this]()
		{
			save_state();
		}});

		for (u32 save_index = 1; !suspend_mode && save_index <= 4; save_index++)
		{
			if (!boot_current_game_savestate(true, save_index))
			{
				break;
			}

			const QString text = save_index == 1 ? QCoreApplication::translate("bpm", "Load Last Savestate") : QCoreApplication::translate("bpm", "Load Savestate %0 (Older)").arg(save_index);

			m_right.push_back({ .text = text, .icon = QStringLiteral("rotate-left-solid.png"), .activate = [this, save_index, text]()
			{
				load_state(save_index, text);
			}});
		}

		m_right.push_back({ .text = QCoreApplication::translate("bpm", "Take Screenshot"), .icon = QStringLiteral("screenshot.png"), .activate = [this]()
		{
			// The screenshot is taken from the next frame of the game
			m_window.close_game_menu([]() { g_user_asked_for_screenshot = true; });
		}});

		m_right.push_back({ .text = QCoreApplication::translate("shortcut_settings", "Start/Stop Recording"), .icon = QStringLiteral("video-camera.png"), .activate = [this]()
		{
			m_window.close_game_menu([]() { g_user_asked_for_recording = true; });
		}});

		// Settings that can be changed while the game runs
		header(QCoreApplication::translate("settings_dialog", "Performance Overlay"));
		toggle(QCoreApplication::translate("bpm", "Show Performance Overlay"), g_cfg.video.perf_overlay.enabled);
		choice(QCoreApplication::translate("bpm", "Detail Level"), g_cfg.video.perf_overlay.level);
		toggle(QCoreApplication::translate("bpm", "Framerate Graph"), g_cfg.video.perf_overlay.framerate_graph_enabled);
		toggle(QCoreApplication::translate("bpm", "Frametime Graph"), g_cfg.video.perf_overlay.frametime_graph_enabled);
		choice(QCoreApplication::translate("bpm", "Position"), g_cfg.video.perf_overlay.position);

		header(QCoreApplication::translate("bpm", "Video"));
		choice(QCoreApplication::translate("bpm", "Framerate Limit"), g_cfg.video.frame_limit);
		choice(QCoreApplication::translate("bpm", "VSync"), g_cfg.video.vsync);
		number(QCoreApplication::translate("bpm", "Resolution Scale"), g_cfg.video.resolution_scale_percent, 25, QStringLiteral("%"), QString());
		{
			static constexpr std::array<u32, 5> levels = { 0, 2, 4, 8, 16 };

			const auto level_name = [](u32 level)
			{
				return level == 0 ? QCoreApplication::translate("settings_dialog", "Auto", "Anisotropic filter override")
					: QCoreApplication::translate("settings_dialog", "%1x", "Anisotropic filter override").arg(level);
			};

			const auto current = []()
			{
				const auto it = std::find(levels.cbegin(), levels.cend(), g_cfg.video.anisotropic_level_override.get());
				return it == levels.cend() ? 0 : static_cast<int>(it - levels.cbegin());
			};

			const auto set_level = [this](int index)
			{
				if (index >= 0 && static_cast<usz>(index) < levels.size() && g_cfg.video.anisotropic_level_override.get() != levels[index])
				{
					g_cfg.video.anisotropic_level_override.set(levels[index]);
					setting_changed();
				}
			};

			const QString text = QCoreApplication::translate("settings_dialog", "Anisotropic Filter");

			m_right.push_back({ .text = text, .activate = [this, text, level_name, current, set_level]()
			{
				std::vector<QString> names;
				for (const u32 level : levels) names.push_back(level_name(level));
				m_window.push_page(std::make_unique<choice_dialog>(m_window, text, std::move(names), current(), set_level));
			}, .change = [current, set_level](int delta)
			{
				const int count = static_cast<int>(levels.size());
				set_level(((current() + delta) % count + count) % count);
			}, .value = [level_name, current]() { return level_name(levels[current()]); }, .dropdown = true });
		}
		choice(QCoreApplication::translate("settings_dialog", "Output Scaling"), g_cfg.video.output_scaling);
		number(QCoreApplication::translate("settings_dialog", "RCAS Sharpening Strength"), g_cfg.video.rcas_sharpening_intensity, 5, QStringLiteral("%"), QString());
		m_right.back().enabled = []() { return g_cfg.video.output_scaling == output_scaling_mode::fsr; };
		toggle(QCoreApplication::translate("settings_dialog", "Stretch To Display Area"), g_cfg.video.stretch_to_display_area);

		header(QCoreApplication::translate("bpm", "Advanced"));
		number(QCoreApplication::translate("bpm", "Max CPU Preemptions"), g_cfg.core.max_cpu_preempt_count_per_frame, 1, QString(), QCoreApplication::translate("bpm", "Off"));
		number(QCoreApplication::translate("settings_dialog", "VBlank Frequency"), g_cfg.video.vblank_rate, 30, QStringLiteral(" Hz"), QString());
		toggle(QCoreApplication::translate("bpm", "VBlank NTSC Fixup"), g_cfg.video.vblank_ntsc);
		number(QCoreApplication::translate("settings_dialog", "Preferred SPU Threads"), g_cfg.core.preferred_spu_threads, 1, QString(), QCoreApplication::translate("bpm", "Auto"));
		choice(QCoreApplication::translate("settings_dialog", "Sleep Timers Accuracy"), g_cfg.core.sleep_timers_accuracy);

		header(QCoreApplication::translate("bpm", "Audio"));
		number(QCoreApplication::translate("bpm", "Master Volume"), g_cfg.audio.volume, 5, QStringLiteral("%"), QString());

		// The debug overlays, if the Debug tab of the settings is shown
		if (const auto gui = m_window.get_gui_settings(); gui && gui->GetValue(gui::m_showDebugTab).toBool())
		{
			header(QCoreApplication::translate("settings_dialog", "Debug"));
			toggle(QCoreApplication::translate("settings_dialog", "Debug Overlay"), g_cfg.video.debug_overlay);
			toggle(QCoreApplication::translate("settings_dialog", "Debug Overlay For Pad Input"), g_cfg.io.pad_debug_overlay);
			toggle(QCoreApplication::translate("settings_dialog", "Debug Overlay For Mouse Input"), g_cfg.io.mouse_debug_overlay);
		}

		// Changes only last for this session unless they are saved
		header(QCoreApplication::translate("bpm", "Changes"));

		m_right.push_back({ .text = QCoreApplication::translate("bpm", "Save Settings for This Game"), .icon = QStringLiteral("floppy-disk-solid.png"), .activate = [this]()
		{
			gui_log.notice("Big Picture Mode: saving the settings of the running game");
			Emulator::SaveSettings(g_cfg.to_string(), Emu.GetTitleID());
			g_backup_cfg.from_string(g_cfg.to_string());

			if (m_game)
			{
				m_game->info->has_custom_config = true;
			}

			m_config_changed = false;
			play_ui_sound(ui_sound::ok);
		}, .enabled = [this]() { return m_config_changed; } });

		m_right.push_back({ .text = QCoreApplication::translate("bpm", "Discard Changes"), .icon = QStringLiteral("circle-left-solid.png"), .activate = [this]()
		{
			gui_log.notice("Big Picture Mode: discarding the setting changes of the running game");
			g_cfg.from_string(g_backup_cfg.to_string());
			setting_changed();
		}, .enabled = [this]() { return m_config_changed; }, .danger = true });
	}

	void game_menu_page::on_enter()
	{
		if (!std::exchange(m_entered, true))
		{
			play_ui_sound(ui_sound::accept);
		}
	}

	void game_menu_page::update(double dt)
	{
		for (column col : { left_column, right_column })
		{
			m_anim[col] = approach(m_anim[col], col == m_column ? 1.0 : 0.0, dt, 12.0);
		}

		m_right_scroll = approach(m_right_scroll, m_right_scroll_target, dt, 14.0);

		for (column col : { left_column, right_column })
		{
			auto& list = entries(col);

			for (usz i = 0; i < list.size(); i++)
			{
				list[i].focus = approach(list[i].focus, (col == m_column && i == m_selected[col]) ? 1.0 : 0.0, dt, 18.0);
			}
		}
	}

	void game_menu_page::move(int delta)
	{
		auto& list = entries(m_column);
		usz& sel = m_selected[m_column];

		if (list.empty())
		{
			return;
		}

		const int count = static_cast<int>(list.size());
		int index = static_cast<int>(sel);

		for (int i = 0; i < count; i++)
		{
			index = (index + delta + count) % count;

			if (!list[index].header)
			{
				break;
			}
		}

		if (static_cast<usz>(index) != sel)
		{
			sel = static_cast<usz>(index);
			play_ui_sound(ui_sound::cursor);
		}
	}

	void game_menu_page::show_column(column col)
	{
		if (m_column == col || entries(col).empty())
		{
			return;
		}

		m_column = col;
		play_ui_sound(ui_sound::accept);
	}

	void game_menu_page::on_button(button btn, bool /*is_repeat*/)
	{
		auto& list = entries(m_column);
		entry* current = m_selected[m_column] < list.size() ? &list[m_selected[m_column]] : nullptr;
		const bool can_change = current && current->change && is_enabled(*current);

		switch (btn)
		{
		case button::up:
			move(-1);
			break;
		case button::down:
			move(1);
			break;
		case button::left:
			if (can_change)
			{
				current->change(-1);
			}
			break;
		case button::right:
			if (can_change)
			{
				current->change(1);
			}
			break;
		case button::ps:
			// The button of the open menu closes it, the other one switches over
			if (m_column == left_column)
			{
				play_ui_sound(ui_sound::cancel);
				m_window.close_game_menu();
			}
			else
			{
				show_column(left_column);
			}
			break;
		case button::l1:
			show_column(left_column);
			break;
		case button::r1:
			show_column(right_column);
			break;
		case button::quick_menu:
			if (m_column == right_column)
			{
				play_ui_sound(ui_sound::cancel);
				m_window.close_game_menu();
			}
			else
			{
				show_column(right_column);
			}
			break;
		case button::confirm:
			if (current && current->activate && is_enabled(*current))
			{
				if (!current->checked && !current->change)
				{
					play_ui_sound(ui_sound::accept);
				}

				// The action may close this page
				const auto action = current->activate;
				action();
			}
			else if (current && !is_enabled(*current))
			{
				play_ui_sound(ui_sound::error);
			}
			break;
		case button::cancel:
			play_ui_sound(ui_sound::cancel);
			m_window.close_game_menu();
			break;
		default:
			break;
		}
	}

	std::vector<hint> game_menu_page::hints() const
	{
		std::vector<hint> result;

		const auto& list = m_column == left_column ? m_left : m_right;
		const usz sel = m_selected[m_column];

		if (sel < list.size() && list[sel].change)
		{
			result.push_back({ button::left, QCoreApplication::translate("bpm", "Change") });
		}

		if (m_column == left_column && !m_right.empty())
		{
			result.push_back({ button::r1, QCoreApplication::translate("bpm", "Quick Menu") });
		}
		else if (m_column == right_column && !m_left.empty())
		{
			result.push_back({ button::l1, QCoreApplication::translate("bpm", "Home Menu") });
		}

		result.push_back({ button::confirm, QCoreApplication::translate("bpm", "Select") });
		result.push_back({ button::cancel, QCoreApplication::translate("bpm", "Resume") });
		return result;
	}

	QPixmap game_menu_page::backdrop() const
	{
		// The game itself, as it was when the menu was opened
		return m_window.game_frame();
	}

	void game_menu_page::paint_entries(QPainter& p, const QRectF& area, column col, qreal opacity)
	{
		const auto& list = entries(col);
		const bool active_column = col == m_column;

		p.save();

		// Leave room for the focus frame of the first entry, unless the list is scrolled
		const qreal top_room = col == right_column && m_right_scroll > 0.5 ? 0.0 : 14.0;
		p.setClipRect(area.adjusted(-8, -top_room, 8, 0));
		p.setOpacity(p.opacity() * opacity);

		const QFont entry_font = make_font(24, QFont::DemiBold);
		const QFont value_font = make_font(22);
		const QFont header_font = make_font(18, QFont::Bold, 1.5);

		qreal y = area.top() - (col == right_column ? m_right_scroll : 0.0);

		for (usz i = 0; i < list.size(); i++)
		{
			const entry& e = list[i];

			if (e.header)
			{
				p.setFont(header_font);
				p.setPen(colors::text_dim);
				p.drawText(QRectF(area.left() + 8, y + 14, area.width(), header_height - 14), Qt::AlignLeft | Qt::AlignVCenter, e.text.toUpper());
				y += header_height;
				continue;
			}

			const QRectF rect(area.left(), y, area.width(), entry_height);
			const bool enabled = is_enabled(e);

			// Only the active column shows its focus
			const qreal focus = active_column ? e.focus : 0.0;

			p.save();
			if (!enabled)
			{
				p.setOpacity(p.opacity() * 0.45);
			}

			const QColor fg = draw_button_plate(p, rect, focus, e.danger ? button_style::danger : button_style::normal, 10.0);

			qreal text_left = 22.0;

			if (!e.image.isNull())
			{
				const qreal h = 26.0;
				const qreal w = h * e.image.width() / e.image.height();
				QImage tinted = e.image.scaled(QSize(64, 64), Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
				{
					QPainter tp(&tinted);
					tp.setCompositionMode(QPainter::CompositionMode_SourceIn);
					tp.fillRect(tinted.rect(), fg);
				}
				p.drawImage(QRectF(rect.left() + 22 + (26 - w) / 2, rect.center().y() - h / 2, w, h), tinted);
				text_left = 66.0;
			}

			qreal right = rect.right() - 22.0;
			const qreal cy = rect.center().y();

			if (e.checked)
			{
				// Toggle switch
				const bool on = e.checked();
				const QRectF track(right - 60, cy - 15, 60, 30);
				p.setPen(Qt::NoPen);
				p.setBrush(on ? colors::blueberry : QColor(0x4A, 0x50, 0x70));
				p.drawRoundedRect(track, 15, 15);
				p.setBrush(Qt::white);
				p.drawEllipse(QPointF(on ? track.right() - 15 : track.left() + 15, cy), 11, 11);
				right -= 60 + 20;
			}
			else if (e.value && e.dropdown)
			{
				const QString value = e.value();
				p.setFont(value_font);
				const QString elided = elide_text(p, value_font, value, rect.width() * 0.45);
				const qreal value_w = text_width(p, value_font, elided);
				const QRectF box(right - value_w - 62, cy - 21, value_w + 62, 42);
				p.setPen(Qt::NoPen);
				p.setBrush(focus > 0.5 ? QColor(0x3A, 0x44, 0x80) : QColor(0x2E, 0x36, 0x66));
				p.drawRoundedRect(box, 5, 5);
				p.setPen(focus > 0.5 ? fg : colors::text);
				p.drawText(QRectF(box.left() + 16, box.top(), value_w + 4, box.height()), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, elided);
				p.setPen(Qt::NoPen);
				p.setBrush(focus > 0.5 ? fg : colors::text);
				const qreal ax = box.right() - 22;
				p.drawPolygon(QPolygonF({ QPointF(ax - 7, cy - 4), QPointF(ax + 7, cy - 4), QPointF(ax, cy + 5) }));
				right = box.left() - 16;
			}
			else if (e.value)
			{
				const QString value = e.value();
				p.setFont(value_font);
				const qreal value_w = text_width(p, value_font, value);
				const QColor arrow_color = focus > 0.5 ? fg : QColor(255, 255, 255, 120);

				const QPen chevron(arrow_color, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
				p.setPen(chevron);
				p.setBrush(Qt::NoBrush);
				p.drawPolyline(QPolygonF({ QPointF(right - 8, cy - 8), QPointF(right, cy), QPointF(right - 8, cy + 8) }));
				right -= 22;

				p.setPen(focus > 0.5 ? fg : colors::text);
				p.drawText(QRectF(right - value_w, rect.top(), value_w + 4, rect.height()), Qt::AlignRight | Qt::AlignVCenter | Qt::TextDontClip, value);
				right -= value_w + 14;

				p.setPen(chevron);
				p.drawPolyline(QPolygonF({ QPointF(right, cy - 8), QPointF(right - 8, cy), QPointF(right, cy + 8) }));
				right -= 24;
			}

			p.setPen(fg);
			p.setFont(entry_font);
			p.drawText(QRectF(rect.left() + text_left, rect.top(), std::max(0.0, right - rect.left() - text_left), rect.height()), Qt::AlignLeft | Qt::AlignVCenter, e.text);
			p.restore();

			y += entry_height + entry_gap;
		}

		p.restore();
	}

	void game_menu_page::paint(QPainter& p, const QSizeF& size)
	{
		const qreal t_left = ease_out_cubic(m_anim[left_column]);
		const qreal t_right = ease_out_cubic(m_anim[right_column]);
		const qreal bottom = size.height() - metrics::bottom_bar_height;

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setRenderHint(QPainter::SmoothPixmapTransform, true);

		const auto draw_panel_back = [&](const QRectF& panel, bool accent_right)
		{
			QLinearGradient gradient(panel.topLeft(), panel.topRight());
			gradient.setColorAt(0.0, QColor(0x11, 0x15, 0x25, accent_right ? 245 : 225));
			gradient.setColorAt(1.0, QColor(0x19, 0x1F, 0x36, accent_right ? 225 : 245));
			p.fillRect(panel, gradient);

			// Accent line in the XMB color on the inner edge
			p.fillRect(QRectF(accent_right ? panel.right() - 3 : panel.left(), panel.top(), 3, panel.height()), colors::purple);
		};

		// Left panel: the game
		if (t_left > 0.001)
		{
			const QRectF left_panel(-left_width * (1.0 - t_left), 0, left_width, bottom);
			draw_panel_back(left_panel, true);

			const qreal inner_left = left_panel.left() + panel_padding;
			const qreal inner_w = left_width - 2 * panel_padding;
			qreal y = metrics::top_bar_height + 16.0;

			if (m_game)
			{
				const qreal icon_w = std::min(inner_w, icon_max_width);
				const QRectF icon_rect(inner_left + (inner_w - icon_w) / 2.0, y, icon_w, icon_w * icon_max_height / icon_max_width);
				p.save();
				QPainterPath clip;
				clip.addRoundedRect(icon_rect, 10, 10);
				p.setClipPath(clip);
				m_window.draw_game_icon(p, icon_rect, m_game, false);
				p.restore();
				y = icon_rect.bottom() + 20.0;

				// Two lines at most, so the title doesn't run into the serial
				const QFont title_font = make_font(30, QFont::DemiBold);
				p.setFont(title_font);
				p.setPen(colors::text);
				p.save();
				p.setClipRect(QRectF(inner_left - 4, y, inner_w + 8, 80), Qt::IntersectClip);
				p.drawText(QRectF(inner_left, y, inner_w, 80), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, m_game->title);
				p.restore();
				y += 84.0;

				p.setFont(make_font(20, QFont::Normal, 0.5));
				p.setPen(colors::text_dim);
				p.drawText(QRectF(inner_left, y, inner_w, 28), Qt::AlignLeft | Qt::AlignVCenter, m_game->serial);
		}

		// "Paused" pill next to the serial
		{
			const QString text = (Emu.IsPaused() ? QCoreApplication::translate("bpm", "Paused") : QCoreApplication::translate("bpm", "Running")).toUpper();
			const QFont font = make_font(16, QFont::Bold, 1.5);
			const qreal w = text_width(p, font, text) + 32.0;
			const QRectF pill(left_panel.right() - panel_padding - w, y - 2, w, 32.0);
			p.setPen(Qt::NoPen);
			p.setBrush(colors::deep_purple);
			p.drawRoundedRect(pill, 16.0, 16.0);
			p.setFont(font);
			p.setPen(colors::text);
			p.drawText(pill, Qt::AlignCenter, text);
		}

		y += 56.0;
		paint_entries(p, QRectF(inner_left, y, inner_w, bottom - y - 16), left_column, 1.0);
		}

		// Right panel: quick menu
		if (t_right > 0.001)
		{
			const QRectF right_panel(size.width() - right_width * t_right, 0, right_width, bottom);
			draw_panel_back(right_panel, false);

			const qreal right_inner_left = right_panel.left() + panel_padding;
			const qreal right_inner_w = right_width - 2 * panel_padding;

			p.setFont(make_font(30, QFont::DemiBold));
			p.setPen(colors::text);
			p.drawText(QRectF(right_inner_left, metrics::top_bar_height, right_inner_w, 50), Qt::AlignLeft | Qt::AlignVCenter, QCoreApplication::translate("bpm", "Quick Menu"));

			const QRectF list_area(right_inner_left, metrics::top_bar_height + 56, right_inner_w, bottom - metrics::top_bar_height - 56 - 12);

			// Keep the selected entry of the right column visible
			{
				qreal top = 0.0;
				qreal selected_top = 0.0;

				for (usz i = 0; i < m_right.size(); i++)
				{
					if (i == m_selected[right_column])
					{
						selected_top = top;
					}

					top += m_right[i].header ? header_height : entry_height + entry_gap;
				}

				const qreal total = top;
				const qreal visible = list_area.height();
				qreal target = m_right_scroll_target;

				if (selected_top - target < header_height)
				{
					target = selected_top - header_height;
				}
				else if (selected_top + entry_height - target > visible - 20)
				{
					target = selected_top + entry_height - visible + 20;
				}

				m_right_scroll_target = std::clamp(target, 0.0, std::max(0.0, total - visible));
		}

		paint_entries(p, list_area, right_column, 1.0);
		}

		p.restore();
	}
}
