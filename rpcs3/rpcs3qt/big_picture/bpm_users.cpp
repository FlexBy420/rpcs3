#include "stdafx.h"
#include "bpm_users.h"
#include "bpm_list_page.h"
#include "bpm_window.h"

#include "main_application.h"
#include "rpcs3qt/avatar_selection_dialog.h"
#include "rpcs3qt/persistent_settings.h"
#include "rpcs3qt/user_account.h"
#include "Emu/System.h"
#include "Emu/system_utils.hpp"
#include "Emu/NP/np_avatar.h"
#include "Emu/Cell/Modules/sceNp.h"
#include "Utilities/File.h"

#include <QCoreApplication>
#include <QFutureWatcher>
#include <QPainter>
#include <QRegularExpression>
#include <QtConcurrent>

LOG_CHANNEL(gui_log, "GUI");

namespace bpm
{
	static QString validate_username(const QString& name)
	{
		static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_-]{3,16}$"));

		if (!re.match(name).hasMatch())
		{
			return QCoreApplication::translate("user_manager_dialog", "Name must be between 3 and 16 characters and only consist of letters, numbers, underscores, and hyphens.");
		}

		return {};
	}

	static void generate_user(const std::string& user_id, const std::string& username)
	{
		ensure(rpcs3::utils::check_user(user_id) > 0);

		const std::string home_dir = rpcs3::utils::get_hdd0_dir() + "home/";
		const std::string user_dir = home_dir + user_id;
		fs::create_dir(home_dir);
		fs::create_dir(user_dir + "/");
		fs::create_dir(user_dir + "/exdata/");
		fs::create_dir(user_dir + "/savedata/");
		fs::create_dir(user_dir + "/trophy/");
		fs::write_file(user_dir + "/localusername", fs::create + fs::excl + fs::write, username);
	}

	static void login(window& win, const std::string& user_id)
	{
		const auto do_login = [&win, user_id]()
		{
			main_application::InitializeEmulator(user_id, Emu.HasGui(), Emu.IsHeadless());
			win.get_persistent_settings()->SetValue(gui::persistent::active_user, QString::fromStdString(user_id));
			gui_log.notice("Big Picture Mode: logged in as user %s", user_id);
			Q_EMIT win.user_changed();
			play_ui_sound(ui_sound::ok);
		};

		if (!Emu.IsStopped())
		{
			win.ask(QCoreApplication::translate("bpm", "Stop Emulation?"), QCoreApplication::translate("user_manager_dialog", "In order to change the user you have to stop the emulator first.\n\nStop the emulator now?"), QCoreApplication::translate("bpm", "Stop"), [do_login]()
			{
				gui_log.notice("Stopping current emulation in order to change the current user.");
				Emu.GracefulShutdown(false);
				do_login();
			});
			return;
		}

		do_login();
	}

	std::unique_ptr<page> make_users_page(window& win)
	{
		auto page = std::make_unique<list_page>(win, QT_TRANSLATE_NOOP("bpm", "User Accounts"), QT_TRANSLATE_NOOP("bpm", "Users"));

		page->set_builder([&win]()
		{
			std::vector<list_item> items;
			const std::map<u32, user_account> users = user_account::GetUserAccounts(rpcs3::utils::get_hdd0_dir() + "home");

			items.push_back({ .label = QCoreApplication::translate("bpm", "Users"), .is_header = true });

			for (const auto& [key, account] : users)
			{
				const std::string user_id = account.GetUserId();
				const QString name = window::display_user_name(account.GetUsername());
				const bool active = user_id == Emu.GetUsr();

				list_item item;
				item.label = name;
				item.icon = avatar_selection_dialog::get_user_avatar(user_id, 80).toImage();
				item.description = QCoreApplication::translate("bpm", "User ID: %0\nFolder: %1").arg(QString::fromStdString(user_id)).arg(QString::fromStdString(account.GetUserDir()));
				item.value = [active, user_id]() { return active ? QCoreApplication::translate("bpm", "Logged in") : QString::fromStdString(user_id); };
				item.activate = [&win, user_id, name, active]()
				{
					std::vector<dialog_button> buttons;
					buttons.push_back({ QCoreApplication::translate("bpm", "Cancel"), nullptr });

					if (!active)
					{
						buttons.push_back({ QCoreApplication::translate("bpm", "Log In"), [&win, user_id]() { login(win, user_id); } });
					}

					buttons.push_back({ QCoreApplication::translate("bpm", "Avatar"), [&win, user_id]() { win.push_page(make_avatar_page(win, user_id)); } });

					if (!active)
					{
						buttons.push_back({ QCoreApplication::translate("bpm", "Rename"), [&win, user_id, name]()
						{
							win.ask_text({
								.title = QCoreApplication::translate("user_manager_dialog", "Rename User"),
								.description = QCoreApplication::translate("bpm", "User ID: %0\nOld username: %1").arg(QString::fromStdString(user_id)).arg(name),
								.text = name,
								.max_length = 16,
								.validate = validate_username,
								.accepted = [user_id](const QString& text)
								{
									const std::string username_file = rpcs3::utils::get_hdd0_dir() + "home/" + user_id + "/localusername";

									if (fs::write_file(username_file, fs::rewrite, text.toStdString()))
									{
										gui_log.success("Renamed user %s to %s", user_id, text);
									}
									else
									{
										gui_log.fatal("Could not rename user %s to %s", user_id, text);
									}
								},
							});
						} });

						buttons.push_back({ QCoreApplication::translate("bpm", "Delete"), [&win, user_id, name]()
						{
							const std::string user_dir = rpcs3::utils::get_hdd0_dir() + "home/" + user_id + "/";

							win.ask(QCoreApplication::translate("bpm", "Delete User"), QCoreApplication::translate("bpm", "Are you sure you want to delete the following user?\n\nUser ID: %0\nUsername: %1\n\nThis will remove all files in:\n%2")
								.arg(QString::fromStdString(user_id)).arg(name).arg(QString::fromStdString(user_dir)), QCoreApplication::translate("bpm", "Delete"), [user_dir]()
							{
								gui_log.warning("Deleting user: %s", user_dir);
								fs::remove_all(user_dir);
							}, true);
						}, button_style::danger });
					}

					win.push_page(std::make_unique<message_dialog>(win, name, active ? QCoreApplication::translate("bpm", "This user is logged in.") : QCoreApplication::translate("bpm", "What do you want to do with this user?"), std::move(buttons), 0));
				};

				items.push_back(std::move(item));
			}

			items.push_back({ .label = QCoreApplication::translate("bpm", "Manage"), .is_header = true });

			list_item create;
			create.label = QCoreApplication::translate("bpm", "Create new user");
			create.activate = [&win]()
			{
				const std::map<u32, user_account> users = user_account::GetUserAccounts(rpcs3::utils::get_hdd0_dir() + "home");

				u32 smallest = 1;
				for (const auto& [key, account] : users)
				{
					if (key > smallest) break;
					smallest++;
				}

				if (smallest >= 100000000)
				{
					win.show_message(QCoreApplication::translate("bpm", "Error"), QCoreApplication::translate("user_manager_dialog", "Cannot add more users."), true);
					return;
				}

				const std::string user_id = fmt::format("%08d", smallest);

				win.ask_text({
					.title = QCoreApplication::translate("user_manager_dialog", "New User"),
					.description = QCoreApplication::translate("bpm", "New user ID: %0").arg(QString::fromStdString(user_id)),
					.max_length = 16,
					.validate = validate_username,
					.accepted = [user_id](const QString& text) { generate_user(user_id, text.toStdString()); },
				});
			};
			items.push_back(std::move(create));

			return items;
		});

		return page;
	}

	// Avatar selection
	namespace
	{
		class avatar_page : public page
		{
		public:
			avatar_page(window& win, std::string user_id)
				: page(win)
				, m_user_id(std::move(user_id))
			{
				m_paths.push_back({}); // The default avatar
				for (const std::string& path : np::avatar::get_installed_avatars(m_user_id))
				{
					m_paths.push_back(path);
				}

				m_images.resize(m_paths.size());
				m_usable.assign(m_paths.size(), false);
				m_usable[0] = true;

				const std::string selected = np::avatar::get_selected_avatar(m_user_id);
				for (usz i = 0; i < m_paths.size(); i++)
				{
					m_visible.push_back(i);
					if (m_paths[i] == selected) m_selected = i;
				}

				// The default avatar
				if (const std::vector<u8> png = np::avatar::get_default_image(m_user_id, SCE_NP_AVATAR_SIZE_LARGE); !png.empty())
				{
					m_images[0].loadFromData(png.data(), static_cast<int>(png.size()), "PNG");
				}

				m_watcher = std::make_shared<QFutureWatcher<QImage>>();
				QObject::connect(m_watcher.get(), &QFutureWatcher<QImage>::resultReadyAt, &m_window, [this, watcher = std::weak_ptr(m_watcher)](int index)
				{
					if (const auto w = watcher.lock())
					{
						const usz i = static_cast<usz>(index) + 1;
						if (i < m_images.size())
						{
							m_images[i] = w->resultAt(index);
							m_usable[i] = !m_images[i].isNull();

							if (!m_usable[i])
							{
								hide_avatar(i);
							}
						}
					}
				});

				std::vector<std::string> paths(m_paths.begin() + 1, m_paths.end());
				m_watcher->setFuture(QtConcurrent::mapped(std::move(paths), [](const std::string& path) -> QImage
				{
					if (!np::avatar::is_file_usable(path))
					{
						return {};
					}

					const std::vector<u8> png = np::avatar::load_file(path);
					QImage image;

					if (png.empty() || !image.loadFromData(png.data(), static_cast<int>(png.size()), "PNG"))
					{
						return {};
					}

					return image.scaled(160, 160, Qt::KeepAspectRatio, Qt::SmoothTransformation);
				}));
			}

			~avatar_page() override
			{
				if (m_watcher)
				{
					m_watcher->disconnect();
					m_watcher->cancel();
					m_watcher->waitForFinished();
				}
			}

			void hide_avatar(usz index)
			{
				const auto it = std::find(m_visible.begin(), m_visible.end(), index);
				if (it == m_visible.end())
				{
					return;
				}

				const usz pos = static_cast<usz>(it - m_visible.begin());
				m_visible.erase(it);

				if (m_selected > pos || m_selected >= m_visible.size())
				{
					m_selected--;
				}
			}

			void update(double dt) override
			{
				m_scroll = approach(m_scroll, m_scroll_target, dt, 12.0);
			}

			void on_button(button btn, bool /*is_repeat*/) override
			{
				const s64 count = static_cast<s64>(m_visible.size());
				const s64 sel = static_cast<s64>(m_selected);
				const s64 cols = static_cast<s64>(m_columns);
				s64 next = sel;

				switch (btn)
				{
				case button::left: if (sel % cols) next = sel - 1; break;
				case button::right: if ((sel + 1) % cols && sel + 1 < count) next = sel + 1; break;
				case button::up: if (sel >= cols) next = sel - cols; break;
				case button::down: if (sel + cols < count) next = sel + cols; break;
				case button::confirm:
				{
					const usz index = m_visible[m_selected];
					if (!m_usable[index])
					{
						play_ui_sound(ui_sound::error);
						break;
					}

					if (!np::avatar::set_selected_avatar(m_user_id, m_paths[index]))
					{
						m_window.show_message(QCoreApplication::translate("bpm", "Error"), QCoreApplication::translate("avatar_selection_dialog", "Failed to save the avatar of user %0.").arg(QString::fromStdString(m_user_id)), true);
						break;
					}

					play_ui_sound(ui_sound::ok);

					// Refresh the avatar in the top bar
					if (m_user_id == Emu.GetUsr())
					{
						Q_EMIT m_window.user_changed();
					}

					m_window.pop_page();
					break;
				}
				case button::cancel:
					m_window.pop_page();
					break;
				default:
					break;
				}

				if (next != sel)
				{
					m_selected = static_cast<usz>(next);
					play_ui_sound(ui_sound::cursor);
				}
			}

			std::vector<hint> hints() const override
			{
				return { { button::confirm, QCoreApplication::translate("bpm", "Select") }, { button::cancel, QCoreApplication::translate("bpm", "Back") } };
			}

			void paint(QPainter& p, const QSizeF& size) override
			{
				p.save();
				p.setRenderHint(QPainter::Antialiasing, true);
				p.setRenderHint(QPainter::SmoothPixmapTransform, true);

				p.setFont(make_font(46, QFont::Bold));
				draw_text_shadowed(p, QRectF(metrics::margin, 100, size.width() - 2 * metrics::margin, 60), Qt::AlignLeft | Qt::AlignVCenter, QCoreApplication::translate("bpm", "Avatar"), colors::text);

				p.setFont(make_font(22, QFont::DemiBold, 1.0));
				const QString status = m_visible.size() <= 1
					? QCoreApplication::translate("bpm", "No PSN avatars are installed for this user. You can install avatar packages (PKG) in the regular RPCS3 window.")
					: QCoreApplication::translate("bpm", "%0 avatars").arg(m_visible.size() - 1);
				draw_text_shadowed(p, QRectF(metrics::margin, 160, size.width() - 2 * metrics::margin, 36), Qt::AlignLeft | Qt::AlignVCenter, status, QColor(210, 216, 226));

				constexpr qreal tile = 150.0;
				constexpr qreal gap = 24.0;
				const qreal top = 236.0;
				const qreal avail = size.width() - 2 * metrics::margin;
				m_columns = std::max<usz>(1, static_cast<usz>((avail + gap) / (tile + gap)));

				const qreal view_bottom = size.height() - metrics::bottom_bar_height - 20;
				const qreal view_h = view_bottom - top;
				const qreal row_y = (m_selected / m_columns) * (tile + gap);
				qreal target = m_scroll_target;
				if (row_y - target < 0) target = row_y;
				if (row_y + tile - target > view_h) target = row_y + tile - view_h;
				m_scroll_target = std::max(0.0, target);

				p.setClipRect(QRectF(0, top - 20, size.width(), view_h + 30));

				for (usz i = 0; i < m_visible.size(); i++)
				{
					const usz index = m_visible[i];
					const qreal x = metrics::margin + (i % m_columns) * (tile + gap);
					const qreal y = top + (i / m_columns) * (tile + gap) - m_scroll;

					if (y + tile < top - 20 || y > view_bottom) continue;

					const QRectF rect(x, y, tile, tile);
					draw_button_plate(p, rect, i == m_selected ? 1.0 : 0.0, button_style::normal, 12.0);

					if (!m_images[index].isNull())
					{
						p.drawImage(rect.adjusted(8, 8, -8, -8), m_images[index]);
					}
					else
					{
						p.setPen(i == m_selected ? colors::focus_text : colors::text_dim);
						p.setFont(make_font(18));
						p.drawText(rect, Qt::AlignCenter | Qt::TextWordWrap, index == 0 ? QCoreApplication::translate("bpm", "Default") : QCoreApplication::translate("bpm", "Loading..."));
					}
				}

				p.restore();
			}

		private:
			std::string m_user_id;
			std::vector<std::string> m_paths;
			std::vector<QImage> m_images;
			std::vector<bool> m_usable;
			std::vector<usz> m_visible;
			std::shared_ptr<QFutureWatcher<QImage>> m_watcher;
			usz m_selected = 0;
			usz m_columns = 1;
			qreal m_scroll = 0.0;
			qreal m_scroll_target = 0.0;
		};
	}

	std::unique_ptr<page> make_avatar_page(window& win, const std::string& user_id)
	{
		return std::make_unique<avatar_page>(win, user_id);
	}
}
