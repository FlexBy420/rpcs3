#include "stdafx.h"
#include "bpm_trophies_page.h"
#include "bpm_main_page.h"
#include "bpm_window.h"
#include "bpm_list_page.h"

#include "rpcs3qt/gui_settings.h"

#include "Loader/TROPUSR.h"
#include "Emu/VFS.h"
#include "Emu/System.h"
#include "Emu/Cell/Modules/cellRtc.h"
#include "Emu/Cell/Modules/sceNpTrophy.h"
#include "Emu/NP/rpcn_client.h"
#include "Emu/NP/rpcn_config.h"
#include "Utilities/File.h"
#include "Emu/system_utils.hpp"
#include "Loader/ISO.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFontMetricsF>
#include <QFutureWatcher>
#include <QPainter>
#include <QPainterPath>
#include <QTimeZone>
#include <QtConcurrent>

#include <algorithm>
#include <map>

LOG_CHANNEL(gui_log, "GUI");

namespace bpm
{
	static constexpr qreal row_h = 128.0;
	static constexpr qreal list_top = main_page::content_top + 20.0;

	static int grade_index(char grade)
	{
		switch (grade)
		{
		case 'P': return 0;
		case 'G': return 1;
		case 'S': return 2;
		default: return 3;
		}
	}

	static QColor grade_color(int index)
	{
		switch (index)
		{
		case 0: return QColor(190, 215, 240); // Platinum
		case 1: return QColor(232, 190, 60);  // Gold
		case 2: return QColor(196, 200, 208); // Silver
		default: return QColor(196, 126, 72); // Bronze
		}
	}

	static QString grade_name(char grade)
	{
		switch (grade)
		{
		case 'P': return QCoreApplication::translate("bpm", "Platinum");
		case 'G': return QCoreApplication::translate("bpm", "Gold");
		case 'S': return QCoreApplication::translate("bpm", "Silver");
		default: return QCoreApplication::translate("bpm", "Bronze");
		}
	}

	static QDateTime tick_to_datetime(u64 tick)
	{
		const CellRtcDateTime rtc = tick_to_date_time(tick);
		const QDateTime datetime(QDate(rtc.year, rtc.month, rtc.day), QTime(rtc.hour, rtc.minute, rtc.second), QTimeZone::UTC);
		return datetime.toLocalTime();
	}

	// A trophy cup in the color of the grade
	static void draw_cup(QPainter& p, const QPointF& center, qreal size, const QColor& color)
	{
		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		const qreal s = size;
		QPainterPath cup;
		cup.moveTo(center.x() - s * 0.4, center.y() - s * 0.45);
		cup.lineTo(center.x() + s * 0.4, center.y() - s * 0.45);
		cup.cubicTo(center.x() + s * 0.4, center.y() + s * 0.05, center.x() + s * 0.15, center.y() + s * 0.15, center.x() + s * 0.07, center.y() + s * 0.18);
		cup.lineTo(center.x() + s * 0.07, center.y() + s * 0.32);
		cup.lineTo(center.x() + s * 0.25, center.y() + s * 0.45);
		cup.lineTo(center.x() - s * 0.25, center.y() + s * 0.45);
		cup.lineTo(center.x() - s * 0.07, center.y() + s * 0.32);
		cup.lineTo(center.x() - s * 0.07, center.y() + s * 0.18);
		cup.cubicTo(center.x() - s * 0.15, center.y() + s * 0.15, center.x() - s * 0.4, center.y() + s * 0.05, center.x() - s * 0.4, center.y() - s * 0.45);
		p.drawPath(cup);
		p.restore();
	}

	std::shared_ptr<trophy_game> load_trophy_game(const std::string& trophy_dir, const std::string& name)
	{
		const std::string trophy_path = trophy_dir + name;
		const std::string vfs_path = vfs::get(trophy_path + "/");

		if (vfs_path.empty())
		{
			return nullptr;
		}

		TROPUSRLoader usr;
		const std::string tropusr_path = trophy_path + "/TROPUSR.DAT";
		const std::string tropconf_path = trophy_path + "/TROPCONF.SFM";

		if (!usr.Load(tropusr_path, tropconf_path).success)
		{
			return nullptr;
		}

		fs::file config(vfs::get(tropconf_path));
		if (!config)
		{
			return nullptr;
		}

		trophy_xml_document doc;
		if (!doc.Read(config.to_string()))
		{
			return nullptr;
		}

		std::shared_ptr<rXmlNode> root = doc.GetRoot();
		if (!root)
		{
			return nullptr;
		}

		auto game = std::make_shared<trophy_game>();
		game->communication_id = name;
		game->total = usr.GetTrophiesCount();
		game->unlocked = usr.GetUnlockedTrophiesCount();

		if (game->total == 0)
		{
			return nullptr;
		}

		if (QImage icon(QString::fromStdString(vfs_path + "ICON0.PNG")); !icon.isNull())
		{
			game->icon = icon.scaledToHeight(176, Qt::SmoothTransformation);
		}

		// The trophy sets (DLC), like the "Trophy Set" column of the trophy manager
		struct group_info
		{
			QString name;
			QString detail;
		};

		std::map<std::string, group_info> groups;

		for (std::shared_ptr<rXmlNode> n = root->GetChildren(); n; n = n->GetNext())
		{
			if (n->GetName() != "group")
			{
				continue;
			}

			group_info info;
			for (std::shared_ptr<rXmlNode> child = n->GetChildren(); child; child = child->GetNext())
			{
				if (child->GetName() == "name") info.name = QString::fromStdString(child->GetNodeContent()).simplified();
				else if (child->GetName() == "detail") info.detail = QString::fromStdString(child->GetNodeContent()).simplified();
			}

			if (const std::string id = n->GetAttribute("id"); !id.empty())
			{
				groups.emplace(id, std::move(info));
			}
		}

		for (std::shared_ptr<rXmlNode> n = root->GetChildren(); n; n = n->GetNext())
		{
			const std::string node_name = n->GetName();

			if (node_name == "title-name")
			{
				game->name = QString::fromStdString(n->GetNodeContent()).simplified();
				continue;
			}

			if (node_name != "trophy")
			{
				continue;
			}

			trophy_entry trophy;
			trophy.id = atoi(n->GetAttribute("id").c_str());
			trophy.grade = n->GetAttribute("ttype").empty() ? 'B' : n->GetAttribute("ttype")[0];
			trophy.hidden = !n->GetAttribute("hidden").empty() && n->GetAttribute("hidden")[0] == 'y';
			trophy.unlocked = usr.GetTrophyUnlockState(trophy.id);
			trophy.icon_path = QString::fromStdString(fmt::format("%sTROP%03d.PNG", vfs_path, trophy.id));

			if (const std::string group_id = n->GetAttribute("gid"); !group_id.empty())
			{
				if (const auto it = groups.find(group_id); it != groups.cend() && !it->second.name.isEmpty())
				{
					trophy.group = it->second.name;
					trophy.group_detail = it->second.detail;
				}
				else
				{
					trophy.group = QCoreApplication::translate("bpm", "Group %0").arg(QString::fromStdString(group_id));
				}

				game->has_groups = true;
			}

			if (trophy.unlocked)
			{
				if (const u64 tick = usr.GetTrophyTimestamp(trophy.id))
				{
					trophy.time = tick_to_datetime(tick);

					if (!game->last_unlock.isValid() || trophy.time > game->last_unlock)
					{
						game->last_unlock = trophy.time;
					}
				}
			}

			for (std::shared_ptr<rXmlNode> n2 = n->GetChildren(); n2; n2 = n2->GetNext())
			{
				if (n2->GetName() == "name") trophy.name = QString::fromStdString(n2->GetNodeContent()).simplified();
				else if (n2->GetName() == "detail") trophy.detail = QString::fromStdString(n2->GetNodeContent());
			}

			const int g = grade_index(trophy.grade);
			game->grade_total[g]++;
			if (trophy.unlocked) game->grade_unlocked[g]++;

			game->trophies.push_back(std::move(trophy));
		}

		if (game->name.isEmpty())
		{
			game->name = QString::fromStdString(name);
		}

		return game;
	}

	bool init_trophy_vfs()
	{
		if (!vfs::is_initialized() && Emu.IsStopped())
		{
			Emu.Init();
		}

		return vfs::is_initialized();
	}

	std::shared_ptr<trophy_game> load_trophy_game_of(const GameInfo& info, const std::string& user)
	{
		std::vector<std::string> names;

		if (info.is_iso_file)
		{
			iso_archive archive(info.path);

			if (archive.is_valid())
			{
				if (const iso_fs_node* node = archive.retrieve((info.game_dir.empty() ? std::string("PS3_GAME") : info.game_dir) + "/TROPDIR"))
				{
					for (const auto& child : node->children)
					{
						if (child && child->metadata.is_directory && child->metadata.name != "." && child->metadata.name != "..")
						{
							names.push_back(child->metadata.name);
						}
					}
				}
			}
		}
		std::vector<std::string> dirs;

		if (!info.is_iso_file)
		{
			dirs.push_back(rpcs3::utils::get_sfo_dir_from_game_path(info.path, info.serial) + "/TROPDIR/");
		}

		if (!info.serial.empty())
		{
			dirs.push_back(rpcs3::utils::get_hdd0_dir() + "/game/" + info.serial + "/TROPDIR/");
		}

		for (const std::string& dir : dirs)
		{
			for (const fs::dir_entry& entry : fs::dir(dir))
			{
				if (entry.is_directory && entry.name != "." && entry.name != ".." && std::find(names.cbegin(), names.cend(), entry.name) == names.cend())
				{
					names.push_back(entry.name);
				}
			}
		}

		const std::string trophy_dir = "/dev_hdd0/home/" + user + "/trophy/";

		for (const std::string& name : names)
		{
			if (!fs::is_file(vfs::get(trophy_dir + name + "/TROPUSR.DAT")))
			{
				continue;
			}

			if (auto result = load_trophy_game(trophy_dir, name))
			{
				return result;
			}
		}

		const auto normalize = [](const std::string& text)
		{
			QString result;

			for (const QChar c : QString::fromStdString(text).normalized(QString::NormalizationForm_KD))
			{
				if (c.isLetterOrNumber()) result += c.toLower();
			}

			return result;
		};

		const QString wanted = normalize(info.name);

		if (wanted.isEmpty())
		{
			return nullptr;
		}

		for (const fs::dir_entry& entry : fs::dir(vfs::get(trophy_dir)))
		{
			if (!entry.is_directory || entry.name == "." || entry.name == "..")
			{
				continue;
			}

			fs::file config(vfs::get(trophy_dir + entry.name + "/TROPCONF.SFM"));
			trophy_xml_document doc;

			if (!config || !doc.Read(config.to_string()))
			{
				continue;
			}

			const std::shared_ptr<rXmlNode> root = doc.GetRoot();

			for (std::shared_ptr<rXmlNode> n = root ? root->GetChildren() : nullptr; n; n = n->GetNext())
			{
				if (n->GetName() == "title-name")
				{
					if (normalize(n->GetNodeContent()) == wanted)
					{
						return load_trophy_game(trophy_dir, entry.name);
					}

					break;
				}
			}
		}

		return nullptr;
	}

	trophies_page::trophies_page(window& win)
		: page(win)
	{
	}

	namespace rpcn_sync
	{
		static constexpr qint64 sync_all_cooldown_ms = 300'000;
		static constexpr qint64 sync_single_cooldown_ms = 5'000;
		static QElapsedTimer s_sync_all_cooldown;
		static QElapsedTimer s_sync_single_cooldown;
		static bool s_in_progress = false;

		static qint64 cooldown_remaining_ms(bool all)
		{
			const QElapsedTimer& timer = all ? s_sync_all_cooldown : s_sync_single_cooldown;

			if (!timer.isValid())
			{
				return 0;
			}

			return std::max<qint64>(0, (all ? sync_all_cooldown_ms : sync_single_cooldown_ms) - timer.elapsed());
		}

		static QString blocked_reason(bool all)
		{
			if (s_in_progress)
			{
				return QCoreApplication::translate("bpm", "Syncing...");
			}

			if (const qint64 remaining = cooldown_remaining_ms(all))
			{
				return QCoreApplication::translate("bpm", "%0s").arg((remaining + 999) / 1000);
			}

			return {};
		}

		static bool account_configured(window& win, const QString& what)
		{
			g_cfg_rpcn.load();

			if (g_cfg_rpcn.get_npid().empty() || g_cfg_rpcn.get_password().empty())
			{
				win.show_message(QCoreApplication::translate("bpm", "Account Not Configured"), QCoreApplication::translate("bpm", "Please configure your RPCN account before %0.").arg(what), true);
				return false;
			}

			return true;
		}

		static QString connect_rpcn(const std::shared_ptr<rpcn::rpcn_client>& rpcn)
		{
			if (const auto result = rpcn->wait_for_connection(); result != rpcn::rpcn_state::failure_no_failure)
			{
				return QCoreApplication::translate("bpm", "Failed to connect to RPCN server:\n%0").arg(QString::fromStdString(rpcn::rpcn_state_to_string(result)));
			}

			if (const auto result = rpcn->wait_for_authentified(); result != rpcn::rpcn_state::failure_no_failure)
			{
				return QCoreApplication::translate("bpm", "Failed to authenticate with RPCN:\n%0").arg(QString::fromStdString(rpcn::rpcn_state_to_string(result)));
			}

			return {};
		}

		static QString sync_game(const std::shared_ptr<rpcn::rpcn_client>& rpcn, const std::string& user, const std::string& communication_id, const QString& name)
		{
			if (communication_id.size() != COMMUNICATION_ID_SIZE ||
				communication_id[COMMUNICATION_ID_COMID_COMPONENT_SIZE] != '_' ||
				communication_id[COMMUNICATION_ID_COMID_COMPONENT_SIZE + 1] < '0' || communication_id[COMMUNICATION_ID_COMID_COMPONENT_SIZE + 1] > '9' ||
				communication_id[COMMUNICATION_ID_COMID_COMPONENT_SIZE + 2] < '0' || communication_id[COMMUNICATION_ID_COMID_COMPONENT_SIZE + 2] > '9')
			{
				return QCoreApplication::translate("bpm", "Invalid communication ID: %0").arg(QString::fromStdString(communication_id));
			}

			SceNpCommunicationId comm_id{};
			std::memcpy(comm_id.data, communication_id.data(), COMMUNICATION_ID_COMID_COMPONENT_SIZE);
			comm_id.data[COMMUNICATION_ID_COMID_COMPONENT_SIZE] = '\0';
			comm_id.num = static_cast<u8>((communication_id[COMMUNICATION_ID_COMID_COMPONENT_SIZE + 1] - '0') * 10 +
				(communication_id[COMMUNICATION_ID_COMID_COMPONENT_SIZE + 2] - '0'));

			const std::string trophy_path = "/dev_hdd0/home/" + user + "/trophy/" + communication_id;
			const std::string tropusr_path = trophy_path + "/TROPUSR.DAT";
			const std::string tropconf_path = trophy_path + "/TROPCONF.SFM";

			TROPUSRLoader usr;

			if (!usr.Load(tropusr_path, tropconf_path).success)
			{
				return QCoreApplication::translate("bpm", "Failed to load the local trophy data for %0.").arg(name);
			}

			const u32 trophy_count = usr.GetTrophiesCount();
			std::vector<std::pair<s32, s64>> local_unlocked;

			for (u32 id = 0; id < trophy_count; id++)
			{
				if (usr.GetTrophyUnlockState(id))
				{
					local_unlocked.emplace_back(static_cast<s32>(id), static_cast<s64>(usr.GetTrophyTimestamp(id)));
				}
			}

			const std::vector<std::pair<s32, s64>> server_trophies = rpcn->sync_trophies(comm_id, local_unlocked);

			if (!rpcn->is_connected() || !rpcn->is_authentified())
			{
				return QCoreApplication::translate("bpm", "The RPCN connection was lost while synchronizing %0.").arg(name);
			}

			bool changed = false;

			for (const auto& [id, timestamp] : server_trophies)
			{
				if (id < 0 || id >= static_cast<s32>(trophy_count) || timestamp < 0 || usr.GetTrophyUnlockState(id))
				{
					continue;
				}

				if (!usr.UnlockTrophy(id, static_cast<u64>(timestamp), static_cast<u64>(timestamp)))
				{
					return QCoreApplication::translate("bpm", "Failed to apply trophy %0 received from RPCN for %1.").arg(id).arg(name);
				}

				changed = true;
			}

			if (changed && !usr.Save(tropusr_path))
			{
				return QCoreApplication::translate("bpm", "Failed to save the synchronized local trophy data for %0.").arg(name);
			}

			gui_log.notice("Big Picture Mode: synchronized trophies of %s with RPCN (changed=%d)", communication_id, changed);
			return {};
		}

		struct game_ref
		{
			std::string communication_id;
			QString name;
		};

		struct sync_result
		{
			QString error; // Fatal error (connection), nothing was synchronized
			QStringList failures;
			usz synced = 0;
		};

		static void sync(window& win, std::vector<game_ref> games, bool all, std::function<void()> done)
		{
			if (s_in_progress)
			{
				win.show_message(QCoreApplication::translate("bpm", "RPCN Trophy Synchronization"), QCoreApplication::translate("bpm", "A trophy synchronization is already in progress."));
				return;
			}

			if (const qint64 remaining = cooldown_remaining_ms(all))
			{
				win.show_message(QCoreApplication::translate("bpm", "RPCN Trophy Synchronization"), QCoreApplication::translate("bpm", "Please wait %0 second(s) before synchronizing trophies again.").arg((remaining + 999) / 1000));
				return;
			}

			if (games.empty())
			{
				win.show_message(QCoreApplication::translate("bpm", "RPCN Trophy Synchronization"), QCoreApplication::translate("bpm", "There are no local trophy sets to synchronize."));
				return;
			}

			if (!account_configured(win, QCoreApplication::translate("bpm", "synchronizing trophies")))
			{
				return;
			}

			s_in_progress = true;
			(all ? s_sync_all_cooldown : s_sync_single_cooldown).restart();

			const usz count = games.size();
			const QString single_name = count == 1 ? games[0].name : QString();

			win.run_async<sync_result>(QCoreApplication::translate("bpm", "Synchronizing trophies with RPCN..."), [games = std::move(games), user = Emu.GetUsr()]()
			{
				sync_result result;
				const auto rpcn = rpcn::rpcn_client::get_instance(0);

				if (result.error = connect_rpcn(rpcn); !result.error.isEmpty())
				{
					return result;
				}

				for (const game_ref& game : games)
				{
					if (QString error = sync_game(rpcn, user, game.communication_id, game.name); error.isEmpty())
					{
						result.synced++;
					}
					else
					{
						gui_log.error("Big Picture Mode: trophy sync failed: %s", error);
						result.failures.push_back(std::move(error));

						if (!rpcn->is_connected() || !rpcn->is_authentified())
						{
							break;
						}
					}
				}

				return result;
			},
			[&win, count, single_name, done = std::move(done)](sync_result result)
			{
				s_in_progress = false;

				if (!result.error.isEmpty())
				{
					win.show_message(QCoreApplication::translate("bpm", "Error Connecting to RPCN!"), result.error, true);
					return;
				}

				if (done)
				{
					done();
				}

				if (count == 1)
				{
					if (result.failures.isEmpty())
						win.show_message(QCoreApplication::translate("bpm", "RPCN Trophy Synchronization"), QCoreApplication::translate("bpm", "Trophies for %0 have been successfully synchronized with RPCN.").arg(single_name));
					else
						win.show_message(QCoreApplication::translate("bpm", "Trophy Synchronization Failed"), result.failures.front(), true);
					return;
				}

				QString summary = QCoreApplication::translate("bpm", "Successfully synchronized %0 of %1 games with RPCN.").arg(result.synced).arg(count);

				if (!result.failures.isEmpty())
				{
					constexpr qsizetype max_listed = 5;
					summary += "\n\n" + result.failures.mid(0, max_listed).join('\n');

					if (result.failures.size() > max_listed)
					{
						summary += "\n" + QCoreApplication::translate("bpm", "...and %0 more").arg(result.failures.size() - max_listed);
					}
				}

				win.show_message(QCoreApplication::translate("bpm", "RPCN Trophy Synchronization"), summary, !result.failures.isEmpty());
			});
		}

		static void delete_online(window& win, std::string communication_id, QString name)
		{
			if (!account_configured(win, QCoreApplication::translate("bpm", "deleting online trophies")))
			{
				return;
			}

			const bool delete_all = communication_id.empty();
			const QString note = QCoreApplication::translate("bpm", "This only removes trophies stored on RPCN. Your local RPCS3 trophy data will not be deleted.\n\n"
				"If trophy synchronization runs again, your local trophies may be uploaded to RPCN again.");
			const QString question = delete_all
				? QCoreApplication::translate("bpm", "Are you sure you want to delete all trophies synchronized to RPCN for account \"%0\"?").arg(QString::fromStdString(g_cfg_rpcn.get_npid()))
				: QCoreApplication::translate("bpm", "Are you sure you want to delete the trophies synchronized to RPCN for:\n%0\n\nCommunication ID: %1").arg(name, QString::fromStdString(communication_id));

			win.ask(QCoreApplication::translate("bpm", "Delete Online Trophies"), question + "\n\n" + note, QCoreApplication::translate("bpm", "Delete"), [&win, communication_id = std::move(communication_id), name = std::move(name), delete_all]()
			{
				win.run_async<QString>(QCoreApplication::translate("bpm", "Deleting trophies from RPCN..."), [communication_id]()
				{
					const auto rpcn = rpcn::rpcn_client::get_instance(0);

					if (QString error = connect_rpcn(rpcn); !error.isEmpty())
					{
						return error;
					}

					switch (rpcn->delete_trophies(communication_id))
					{
					case rpcn::ErrorType::NoError: return QString();
					case rpcn::ErrorType::InvalidInput: return QCoreApplication::translate("bpm", "Failed to delete RPCN trophies:\n%0").arg(QCoreApplication::translate("bpm", "The communication ID is invalid."));
					case rpcn::ErrorType::DbFail: return QCoreApplication::translate("bpm", "Failed to delete RPCN trophies:\n%0").arg(QCoreApplication::translate("bpm", "A database related error happened on the server."));
					default: return QCoreApplication::translate("bpm", "Failed to delete RPCN trophies:\n%0").arg(QCoreApplication::translate("bpm", "An unknown error occurred."));
					}
				},
				[&win, communication_id, name, delete_all](QString error)
				{
					if (!error.isEmpty())
					{
						win.show_message(QCoreApplication::translate("bpm", "Trophy Deletion Failed"), error, true);
						return;
					}

					win.show_message(QCoreApplication::translate("bpm", "RPCN Trophies Deleted"), delete_all
						? QCoreApplication::translate("bpm", "All trophies synchronized to RPCN have been successfully deleted.\n\nYour local RPCS3 trophy data was not changed and can be synchronized again later.")
						: QCoreApplication::translate("bpm", "The RPCN trophies for %0 (%1) have been successfully deleted.\n\nYour local RPCS3 trophy data was not changed and can be synchronized again later.")
							.arg(name, QString::fromStdString(communication_id)));
				});
			}, true);
		}

		static void add_items(window& win, std::vector<list_item>& items, const std::shared_ptr<trophy_game>& game, const std::vector<std::shared_ptr<trophy_game>>* all_games, std::function<void()> done)
		{
			items.push_back({ .label = QCoreApplication::translate("bpm", "RPCN"), .is_header = true });

			if (game)
			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Sync This Game to RPCN");
				item.description = QCoreApplication::translate("bpm", "Uploads the trophies earned here to RPCN and downloads the ones earned elsewhere.");
				item.value = []() { return blocked_reason(false); };
				item.enabled = []() { return blocked_reason(false).isEmpty(); };
				item.activate = [&win, game, done]()
				{
					sync(win, { { game->communication_id, game->name } }, false, done);
				};
				items.push_back(std::move(item));
			}

			if (all_games)
			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Sync All to RPCN");
				item.description = QCoreApplication::translate("bpm", "Synchronizes the trophies of every game with RPCN. Can be used once every 5 minutes.");
				item.value = []() { return blocked_reason(true); };
				item.enabled = []() { return blocked_reason(true).isEmpty(); };
				item.activate = [&win, all_games, done]()
				{
					std::vector<game_ref> refs;

					for (const auto& g : *all_games)
					{
						refs.push_back({ g->communication_id, g->name });
					}

					sync(win, std::move(refs), true, done);
				};
				items.push_back(std::move(item));
			}

			if (game)
			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Delete RPCN Trophies for This Game");
				item.description = QCoreApplication::translate("bpm", "Removes this game's trophies from RPCN. Your local trophies stay.");
				item.is_danger = true;
				item.activate = [&win, game]() { delete_online(win, game->communication_id, game->name); };
				items.push_back(std::move(item));
			}

			if (all_games)
			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Delete All Online Trophies");
				item.description = QCoreApplication::translate("bpm", "Removes all trophies of your account from RPCN. Your local trophies stay.");
				item.is_danger = true;
				item.activate = [&win]() { delete_online(win, {}, {}); };
				items.push_back(std::move(item));
			}
		}
	}

	void trophies_page::on_enter()
	{
		// Load lazily, and again if another user logged in
		if ((!m_loaded && !m_loading) || m_user != Emu.GetUsr())
		{
			reload();
		}
	}

	void trophies_page::on_library_changed()
	{
		// The game list is refreshed after the user changed
		if (m_loaded && m_user != Emu.GetUsr())
		{
			reload();
		}
	}

	void trophies_page::reload()
	{
		if (!init_trophy_vfs())
		{
			gui_log.error("Big Picture Mode: Cannot load trophies, the VFS is not available");
			m_loading = false;
			m_loaded = true;
			return;
		}

		m_loading = true;
		m_user = Emu.GetUsr();
		const u32 generation = ++m_generation;

		using result_t = std::vector<std::shared_ptr<trophy_game>>;

		auto* watcher = new QFutureWatcher<result_t>(&m_window);
		QObject::connect(watcher, &QFutureWatcher<result_t>::finished, &m_window, [this, watcher, generation]()
		{
			watcher->deleteLater();

			if (generation != m_generation)
			{
				return;
			}

			m_games = watcher->result();
			sort();
			m_loading = false;
			m_loaded = true;
			m_selected = std::min(m_selected, m_games.empty() ? 0 : m_games.size() - 1);
		});

		watcher->setFuture(QtConcurrent::run([user = m_user]()
		{
			result_t result;

			const std::string trophy_dir = "/dev_hdd0/home/" + user + "/trophy/";
			const QString path = QString::fromStdString(vfs::get(trophy_dir));

			if (path.isEmpty())
			{
				return result;
			}

			for (const QString& dir : QDir(path).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
			{
				if (auto game = load_trophy_game(trophy_dir, dir.toStdString()))
				{
					result.push_back(std::move(game));
				}
				else
				{
					gui_log.warning("Big Picture Mode: Failed to load trophies of %s", dir);
				}
			}

			return result;
		}));
	}

	QString trophies_page::sort_name() const
	{
		switch (m_sort)
		{
		case sort_mode::last_earned: return QCoreApplication::translate("bpm", "Last earned");
		case sort_mode::name: return QCoreApplication::translate("bpm", "Name");
		case sort_mode::progress: return QCoreApplication::translate("bpm", "Progress");
		case sort_mode::earned: return QCoreApplication::translate("bpm", "Trophies earned");
		case sort_mode::count: break;
		}
		return {};
	}

	void trophies_page::sort()
	{
		const auto by_name = [](const auto& a, const auto& b) { return a->name.compare(b->name, Qt::CaseInsensitive) < 0; };
		const auto progress = [](const auto& g) { return g->total ? static_cast<double>(g->unlocked) / g->total : 0.0; };

		std::stable_sort(m_games.begin(), m_games.end(), [&](const auto& a, const auto& b)
		{
			switch (m_sort)
			{
			case sort_mode::last_earned:
				if (a->last_unlock.isValid() != b->last_unlock.isValid()) return a->last_unlock.isValid();
				if (a->last_unlock != b->last_unlock) return a->last_unlock > b->last_unlock;
				break;
			case sort_mode::progress:
				if (progress(a) != progress(b)) return progress(a) > progress(b);
				break;
			case sort_mode::earned:
				if (a->unlocked != b->unlocked) return a->unlocked > b->unlocked;
				break;
			case sort_mode::name:
			case sort_mode::count:
				break;
			}
			return by_name(a, b);
		});
	}

	void trophies_page::on_button(button btn, bool /*is_repeat*/)
	{
		const usz before = m_selected;

		switch (btn)
		{
		case button::up:
			if (m_selected > 0) m_selected--;
			break;
		case button::down:
			if (m_selected + 1 < m_games.size()) m_selected++;
			break;
		case button::l2:
			m_selected = m_selected > 5 ? m_selected - 5 : 0;
			break;
		case button::r2:
			if (!m_games.empty()) m_selected = std::min(m_selected + 5, m_games.size() - 1);
			break;
		case button::confirm:
			if (m_selected < m_games.size())
			{
				play_ui_sound(ui_sound::accept);
				m_window.push_page(std::make_unique<trophy_list_page>(m_window, m_games[m_selected]));
			}
			break;
		case button::triangle:
		{
			m_sort = static_cast<sort_mode>((static_cast<int>(m_sort) + 1) % static_cast<int>(sort_mode::count));
			sort();
			play_ui_sound(ui_sound::cursor);
			return;
		}
		case button::square:
			play_ui_sound(ui_sound::accept);
			open_options();
			return;
		default:
			break;
		}

		if (before != m_selected)
		{
			play_ui_sound(ui_sound::cursor);
		}
	}

	void trophies_page::open_options()
	{
		const std::shared_ptr<trophy_game> game = m_selected < m_games.size() ? m_games[m_selected] : nullptr;
		auto options = std::make_unique<list_page>(m_window, QT_TRANSLATE_NOOP("bpm", "Trophy Options"), game ? game->name : QString());

		options->set_builder([this, game]()
		{
			std::vector<list_item> items;

			items.push_back({ .label = QCoreApplication::translate("bpm", "Trophies"), .is_header = true });

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Refresh");
				item.description = QCoreApplication::translate("bpm", "Reads the trophy data of all games again.");
				item.activate = [this]() { reload(); };
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Sort by");
				item.value = [this]() { return sort_name(); };
				item.change = [this](int dir)
				{
					const int count = static_cast<int>(sort_mode::count);
					m_sort = static_cast<sort_mode>(((static_cast<int>(m_sort) + dir) % count + count) % count);
					sort();
				};
				make_dropdown(item, []() { return std::vector<QString>{ QCoreApplication::translate("bpm", "Last earned"), QCoreApplication::translate("bpm", "Name"), QCoreApplication::translate("bpm", "Progress"), QCoreApplication::translate("bpm", "Trophies earned") }; },
					[this]() { return static_cast<int>(m_sort); });
				items.push_back(std::move(item));
			}

			rpcn_sync::add_items(m_window, items, game, &m_games, [this]() { reload(); });
			return items;
		});

		m_window.push_page(std::move(options));
	}

	std::vector<hint> trophies_page::hints() const
	{
		std::vector<hint> result{ { button::square, QCoreApplication::translate("bpm", "Options") }, { button::triangle, QCoreApplication::translate("bpm", "Sort: %0").arg(sort_name()) } };

		if (!m_games.empty())
		{
			result.push_back({ button::confirm, QCoreApplication::translate("bpm", "Trophies") });
		}

		return result;
	}

	void trophies_page::update(double dt)
	{
		m_scroll = approach(m_scroll, m_scroll_target, dt, 12.0);
	}

	void trophies_page::paint(QPainter& p, const QSizeF& size)
	{
		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);

		if (m_games.empty())
		{
			p.setFont(make_font(28));
			draw_text_shadowed(p, QRectF(0, size.height() / 2 - 60, size.width(), 60), Qt::AlignCenter,
				m_loading ? QCoreApplication::translate("bpm", "Loading trophies...") : QCoreApplication::translate("bpm", "No trophies yet. Trophies appear here once you started a game that supports them."), colors::text_dim);
			p.restore();
			return;
		}

		// Overall statistics
		u32 total = 0, unlocked = 0;
		std::array<u32, 4> grades{};
		for (const auto& game : m_games)
		{
			total += game->total;
			unlocked += game->unlocked;
			for (int i = 0; i < 4; i++) grades[i] += game->grade_unlocked[i];
		}

		const qreal list_x = metrics::margin;
		const qreal list_w = std::min(1240.0, size.width() - 2 * metrics::margin - 460);
		const qreal side_x = list_x + list_w + 40;
		const qreal side_w = size.width() - metrics::margin - side_x;

		{
			const QRectF panel(side_x, list_top, side_w, 330);
			draw_panel(p, panel);
			p.setPen(colors::text);
			p.setFont(make_font(20, QFont::Bold, 2.0));
			p.drawText(QRectF(panel.left() + 30, panel.top() + 24, side_w - 60, 30), Qt::AlignLeft | Qt::AlignVCenter, QCoreApplication::translate("bpm", "Your trophies").toUpper());
			p.setFont(make_font(56, QFont::Bold));
			p.drawText(QRectF(panel.left() + 30, panel.top() + 60, side_w - 60, 70), Qt::AlignLeft | Qt::AlignVCenter, QString::number(unlocked));
			p.setFont(make_font(20));
			p.setPen(QColor(205, 212, 222));
			p.drawText(QRectF(panel.left() + 30, panel.top() + 130, side_w - 60, 30), Qt::AlignLeft | Qt::AlignVCenter, QCoreApplication::translate("bpm", "of %0 trophies in %1 games").arg(total).arg(m_games.size()));

			for (int i = 0; i < 4; i++)
			{
				const qreal cy = panel.top() + 190 + i * 34;
				draw_cup(p, QPointF(panel.left() + 46, cy), 26, grade_color(i));
				p.setPen(colors::text);
				p.setFont(make_font(21, QFont::DemiBold));
				static const char grades_chars[4] = { 'P', 'G', 'S', 'B' };
				p.drawText(QRectF(panel.left() + 76, cy - 16, side_w - 120, 32), Qt::AlignLeft | Qt::AlignVCenter, grade_name(grades_chars[i]));
				p.drawText(QRectF(panel.left() + 76, cy - 16, side_w - 120, 32), Qt::AlignRight | Qt::AlignVCenter, QString::number(grades[i]));
			}
		}

		// Games
		const qreal view_bottom = size.height() - metrics::bottom_bar_height - 10;
		const qreal view_h = view_bottom - list_top;

		{
			const qreal sel_y = m_selected * row_h;
			qreal target = m_scroll_target;
			if (sel_y - target < row_h) target = sel_y - row_h;
			if (sel_y + row_h - target > view_h - row_h) target = sel_y + row_h - view_h + row_h;
			m_scroll_target = std::clamp(target, 0.0, std::max(0.0, m_games.size() * row_h - view_h));
		}

		p.save();
		p.setClipRect(QRectF(0, list_top - 12, size.width(), view_h + 12));

		const QFont name_font = make_font(26, QFont::DemiBold);
		const QFont info_font = make_font(20);

		for (usz i = 0; i < m_games.size(); i++)
		{
			const qreal y = list_top + i * row_h - m_scroll;

			if (y + row_h < list_top - 20) continue;
			if (y > view_bottom) break;

			const trophy_game& game = *m_games[i];
			const bool selected = i == m_selected;
			const QRectF row(list_x, y + 6, list_w, row_h - 12);
			const QColor fg = draw_button_plate(p, row, selected ? 1.0 : 0.0, button_style::normal, 12.0);
			const QColor dim = selected ? colors::focus_dim : QColor(190, 198, 210);

			const QRectF icon_rect(row.left() + 12, row.top() + 10, (row.height() - 20) * 320.0 / 176.0, row.height() - 20);
			if (!game.icon.isNull())
			{
				p.drawImage(icon_rect, game.icon);
			}

			const qreal tx = icon_rect.right() + 24;
			const qreal tw = row.right() - 24 - tx;
			const int percent = game.total ? static_cast<int>(100 * game.unlocked / game.total) : 0;

			qreal name_w = tw - 100;

			// Games with trophy sets (DLC)
			if (game.has_groups)
			{
				const QFont chip_font = make_font(16, QFont::Bold, 0.5);
				const QString text = QCoreApplication::translate("bpm", "DLC").toUpper();
				const qreal cw = text_width(p, chip_font, text) + 24;
				const QRectF chip(tx + tw - 100 - cw, row.top() + 14, cw, 28);
				p.setPen(Qt::NoPen);
				p.setBrush(colors::deep_purple);
				p.drawRoundedRect(chip, 14, 14);
				p.setFont(chip_font);
				p.setPen(colors::text);
				p.drawText(chip, Qt::AlignCenter | Qt::TextDontClip, text);
				name_w -= cw + 16;
			}

			p.setFont(name_font);
			p.setPen(fg);
			p.drawText(QRectF(tx, row.top() + 10, name_w, 36), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, name_font, game.name, name_w));
			p.drawText(QRectF(tx, row.top() + 10, tw, 36), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("%0%").arg(percent));

			// Progress bar
			const QRectF bar(tx, row.top() + 54, tw, 8);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255, 40));
			p.drawRoundedRect(bar, 4, 4);
			p.setBrush(percent == 100 ? grade_color(0) : colors::blueberry);
			p.drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width() * percent / 100.0, bar.height()), 4, 4);

			// Grades
			qreal gx = tx;
			p.setFont(info_font);
			for (int g = 0; g < 4; g++)
			{
				if (!game.grade_total[g]) continue;
				draw_cup(p, QPointF(gx + 10, row.top() + 88), 22, grade_color(g));
				const QString text = QStringLiteral("%0/%1").arg(game.grade_unlocked[g]).arg(game.grade_total[g]);
				p.setPen(dim);
				p.drawText(QRectF(gx + 26, row.top() + 72, 120, 32), Qt::AlignLeft | Qt::AlignVCenter, text);
				gx += 34 + text_width(p, info_font, text) + 24;
			}

			if (game.last_unlock.isValid())
			{
				p.setPen(dim);
				p.drawText(QRectF(tx, row.top() + 72, tw, 32), Qt::AlignRight | Qt::AlignVCenter, QCoreApplication::translate("bpm", "Last earned %0").arg(format_date(game.last_unlock.date())));
			}
		}

		p.restore();
		p.restore();
	}

	// Trophy list
	static constexpr qreal trophy_row_h = 104.0;
	static constexpr qreal trophy_list_top = 236.0;

	trophy_list_page::trophy_list_page(window& win, std::shared_ptr<trophy_game> game)
		: page(win)
		, m_game(std::move(game))
	{
		load_icons();

		if (const auto settings = m_window.get_gui_settings())
		{
			m_show_locked = settings->GetValue(gui::tr_show_locked).toBool();
			m_show_unlocked = settings->GetValue(gui::tr_show_unlocked).toBool();
			m_show_hidden = settings->GetValue(gui::tr_show_hidden).toBool();
			m_show_grade[0] = settings->GetValue(gui::tr_show_platinum).toBool();
			m_show_grade[1] = settings->GetValue(gui::tr_show_gold).toBool();
			m_show_grade[2] = settings->GetValue(gui::tr_show_silver).toBool();
			m_show_grade[3] = settings->GetValue(gui::tr_show_bronze).toBool();
		}

		apply();
	}

	void trophy_list_page::load_icons()
	{
		std::stable_sort(m_game->trophies.begin(), m_game->trophies.end(), [](const trophy_entry& a, const trophy_entry& b) { return a.id < b.id; });

		m_icons.clear();

		for (const trophy_entry& trophy : m_game->trophies)
		{
			QImage icon(trophy.icon_path);
			m_icons.push_back(icon.isNull() ? icon : icon.scaled(160, 160, Qt::KeepAspectRatio, Qt::SmoothTransformation));
		}
	}

	void trophy_list_page::reload_game()
	{
		// Update the shared entry, so the game list shows the new progress as well
		if (auto fresh = load_trophy_game("/dev_hdd0/home/" + Emu.GetUsr() + "/trophy/", m_game->communication_id))
		{
			*m_game = std::move(*fresh);
			load_icons();
			apply();
		}
	}

	void trophy_list_page::on_language_changed()
	{
		// Unnamed trophy sets get a translated name when loading
		if (auto fresh = load_trophy_game("/dev_hdd0/home/" + Emu.GetUsr() + "/trophy/", m_game->communication_id))
		{
			*m_game = std::move(*fresh);
			load_icons();
			apply(true);
		}
	}

	QString trophy_list_page::sort_name() const
	{
		switch (m_sort)
		{
		case sort_mode::standard: return QCoreApplication::translate("bpm", "Default");
		case sort_mode::id: return QCoreApplication::translate("bpm", "ID");
		case sort_mode::name: return QCoreApplication::translate("bpm", "Name");
		case sort_mode::grade: return QCoreApplication::translate("bpm", "Type");
		case sort_mode::earned: return QCoreApplication::translate("bpm", "Status");
		case sort_mode::time: return QCoreApplication::translate("bpm", "Time Unlocked");
		case sort_mode::group: return QCoreApplication::translate("bpm", "Trophy Set");
		case sort_mode::count: break;
		}
		return {};
	}

	void trophy_list_page::apply(bool keep_position)
	{
		const usz selected_index = m_selected < m_order.size() ? m_order[m_selected] : umax;
		const usz selected_row = m_selected;
		const auto& trophies = m_game->trophies;

		m_order.clear();

		for (usz i = 0; i < trophies.size(); i++)
		{
			const trophy_entry& t = trophies[i];

			bool hide = false;

			if (!m_show_unlocked && !m_show_locked && m_show_hidden)
			{
				hide = !t.hidden;
			}
			else
			{
				hide = (t.unlocked && !m_show_unlocked)
					|| (!t.unlocked && !m_show_locked)
					|| (t.hidden && !t.unlocked && !m_show_hidden)
					|| !m_show_grade[grade_index(t.grade)];
			}

			if (!hide)
			{
				m_order.push_back(i);
			}
		}

		const auto less = [&](usz ia, usz ib) -> bool
		{
			const trophy_entry& a = trophies[ia];
			const trophy_entry& b = trophies[ib];

			switch (m_sort)
			{
			case sort_mode::standard:
				if (a.unlocked != b.unlocked) return a.unlocked;
				if (a.unlocked && a.time != b.time) return a.time > b.time;
				break;
			case sort_mode::id:
				break;
			case sort_mode::name:
				if (const int c = a.name.compare(b.name, Qt::CaseInsensitive)) return c < 0;
				break;
			case sort_mode::grade:
				if (grade_index(a.grade) != grade_index(b.grade)) return grade_index(a.grade) < grade_index(b.grade);
				break;
			case sort_mode::earned:
				if (a.unlocked != b.unlocked) return a.unlocked;
				break;
			case sort_mode::time:
				if (a.time.isValid() != b.time.isValid()) return a.time.isValid();
				if (a.time != b.time) return a.time < b.time;
				break;
			case sort_mode::group:
				// The base game first
				if (a.group.isEmpty() != b.group.isEmpty()) return a.group.isEmpty();
				if (const int c = a.group.compare(b.group, Qt::CaseInsensitive)) return c < 0;
				break;
			case sort_mode::count:
				break;
			}

			return a.id < b.id;
		};

		std::stable_sort(m_order.begin(), m_order.end(), [&](usz a, usz b) { return m_descending ? less(b, a) : less(a, b); });

		if (keep_position)
		{
			m_selected = m_order.empty() ? 0 : std::min(selected_row, m_order.size() - 1);
			return;
		}

		m_selected = 0;
		for (usz i = 0; i < m_order.size(); i++)
		{
			if (m_order[i] == selected_index)
			{
				m_selected = i;
				break;
			}
		}
	}

	void trophy_list_page::open_options()
	{
		auto options = std::make_unique<list_page>(m_window, QT_TRANSLATE_NOOP("bpm", "Trophy Options"), m_game->name);
		const auto settings = m_window.get_gui_settings();

		options->set_builder([this, settings]()
		{
			std::vector<list_item> items;

			items.push_back({ .label = QCoreApplication::translate("bpm", "Sorting"), .is_header = true });

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Sort by");
				item.value = [this]() { return sort_name(); };
				item.change = [this](int dir)
				{
					const int count = static_cast<int>(sort_mode::count);
					m_sort = static_cast<sort_mode>(((static_cast<int>(m_sort) + dir) % count + count) % count);
				};
				make_dropdown(item, []() { return std::vector<QString>{ QCoreApplication::translate("bpm", "Default"), QCoreApplication::translate("bpm", "ID"), QCoreApplication::translate("bpm", "Name"), QCoreApplication::translate("bpm", "Type"), QCoreApplication::translate("bpm", "Status"), QCoreApplication::translate("bpm", "Time Unlocked"), QCoreApplication::translate("bpm", "Trophy Set") }; },
					[this]() { return static_cast<int>(m_sort); });
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Descending order");
				item.checked = [this]() { return m_descending; };
				item.change = [this](int) { m_descending = !m_descending; };
				items.push_back(std::move(item));
			}

			items.push_back({ .label = QCoreApplication::translate("bpm", "Filters"), .is_header = true });

			const auto filter = [&items, settings](const QString& label, bool& value, const gui_save& entry)
			{
				list_item item;
				item.label = label;
				item.checked = [&value]() { return value; };
				item.change = [&value, settings, entry](int)
				{
					value = !value;
					if (settings) settings->SetValue(entry, value);
				};
				items.push_back(std::move(item));
			};

			filter(QCoreApplication::translate("bpm", "Show Not Earned Trophies"), m_show_locked, gui::tr_show_locked);
			filter(QCoreApplication::translate("bpm", "Show Earned Trophies"), m_show_unlocked, gui::tr_show_unlocked);
			filter(QCoreApplication::translate("bpm", "Show Hidden Trophies"), m_show_hidden, gui::tr_show_hidden);
			filter(QCoreApplication::translate("bpm", "Show Bronze Trophies"), m_show_grade[3], gui::tr_show_bronze);
			filter(QCoreApplication::translate("bpm", "Show Silver Trophies"), m_show_grade[2], gui::tr_show_silver);
			filter(QCoreApplication::translate("bpm", "Show Gold Trophies"), m_show_grade[1], gui::tr_show_gold);
			filter(QCoreApplication::translate("bpm", "Show Platinum Trophies"), m_show_grade[0], gui::tr_show_platinum);

			items.push_back({ .label = QCoreApplication::translate("bpm", "Display"), .is_header = true });

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Reveal hidden trophies");
				item.description = QCoreApplication::translate("bpm", "Shows the names and descriptions of hidden trophies that weren't earned yet.");
				item.checked = [this]() { return m_reveal_hidden; };
				item.change = [this](int) { m_reveal_hidden = !m_reveal_hidden; };
				items.push_back(std::move(item));
			}

			rpcn_sync::add_items(m_window, items, m_game, nullptr, [this]() { reload_game(); });
			return items;
		});

		m_window.push_page(std::move(options));
	}

	void trophy_list_page::on_enter()
	{
		if (std::exchange(m_entered, true))
		{
			apply(true);
		}
	}

	void trophy_list_page::on_button(button btn, bool /*is_repeat*/)
	{
		const usz before = m_selected;
		const usz count = m_order.size();

		switch (btn)
		{
		case button::up: if (m_selected > 0) m_selected--; break;
		case button::down: if (m_selected + 1 < count) m_selected++; break;
		case button::l2: m_selected = m_selected > 6 ? m_selected - 6 : 0; break;
		case button::r2: if (count) m_selected = std::min(m_selected + 6, count - 1); break;
		case button::triangle:
		{
			// Quick way to change the order
			const int modes = static_cast<int>(sort_mode::count);
			m_sort = static_cast<sort_mode>((static_cast<int>(m_sort) + 1) % modes);
			apply(true);
			play_ui_sound(ui_sound::cursor);
			return;
		}
		case button::square:
			play_ui_sound(ui_sound::accept);
			open_options();
			return;
		case button::cancel:
			m_window.pop_page();
			break;
		default:
			break;
		}

		if (before != m_selected)
		{
			m_selection_time = 0.0;
			play_ui_sound(ui_sound::cursor);
		}
	}

	std::vector<hint> trophy_list_page::hints() const
	{
		return { { button::square, QCoreApplication::translate("bpm", "Options") }, { button::triangle, QCoreApplication::translate("bpm", "Sort: %0").arg(sort_name()) }, { button::cancel, QCoreApplication::translate("bpm", "Back") } };
	}

	void trophy_list_page::update(double dt)
	{
		m_scroll = approach(m_scroll, m_scroll_target, dt, 12.0);
		m_selection_time += dt;
	}

	void trophy_list_page::paint(QPainter& p, const QSizeF& size)
	{
		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);

		const QFont title_font = make_font(46, QFont::Bold);
		p.setFont(title_font);
		draw_text_shadowed(p, QRectF(metrics::margin, 100, size.width() - 2 * metrics::margin, 60), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, title_font, m_game->name, size.width() - 2 * metrics::margin), colors::text);

		const int percent = m_game->total ? static_cast<int>(100 * m_game->unlocked / m_game->total) : 0;
		QString summary = QCoreApplication::translate("bpm", "%0 of %1 trophies earned (%2%)").arg(m_game->unlocked).arg(m_game->total).arg(percent);

		if (m_order.size() != m_game->trophies.size())
		{
			summary += QStringLiteral("  |  ") + QCoreApplication::translate("bpm", "%0 shown").arg(m_order.size());
		}


		const QFont summary_font = make_font(22, QFont::DemiBold, 1.0);
		p.setFont(summary_font);
		draw_text_shadowed(p, QRectF(metrics::margin, 160, size.width() - 2 * metrics::margin, 36), Qt::AlignLeft | Qt::AlignVCenter,
			elide_text(p, summary_font, summary.toUpper(), size.width() - 2 * metrics::margin), QColor(210, 216, 226));

		const qreal list_w = std::min(1400.0, size.width() - 2 * metrics::margin);
		const qreal view_bottom = size.height() - metrics::bottom_bar_height - 10;
		const qreal view_h = view_bottom - trophy_list_top;
		const usz count = m_order.size();

		if (m_game->has_groups && m_selected < count)
		{
			const trophy_entry& sel = m_game->trophies[m_order[m_selected]];
			QString set = sel.group.isEmpty() ? QCoreApplication::translate("bpm", "Base Game") : sel.group;

			if (!sel.group_detail.isEmpty())
			{
				set += QStringLiteral("  |  ") + sel.group_detail;
			}

			const QFont set_font = make_font(19, QFont::DemiBold);
			p.setFont(set_font);
			draw_text_shadowed(p, QRectF(metrics::margin, 196, size.width() - 2 * metrics::margin, 30), Qt::AlignLeft | Qt::AlignVCenter,
				elide_text(p, set_font, QCoreApplication::translate("bpm", "Trophy set: %0").arg(set), size.width() - 2 * metrics::margin), colors::accent.lighter(150));
		}

		if (!count)
		{
			p.setFont(make_font(24));
			draw_text_shadowed(p, QRectF(metrics::margin, trophy_list_top + 20, list_w, 40), Qt::AlignLeft | Qt::AlignVCenter, QCoreApplication::translate("bpm", "No trophies match the filters. Change them in the options."), colors::text_dim);
			p.restore();
			return;
		}

		{
			const qreal sel_y = m_selected * trophy_row_h;
			qreal target = m_scroll_target;
			if (sel_y - target < trophy_row_h) target = sel_y - trophy_row_h;
			if (sel_y + trophy_row_h - target > view_h - trophy_row_h) target = sel_y + trophy_row_h - view_h + trophy_row_h;
			m_scroll_target = std::clamp(target, 0.0, std::max(0.0, count * trophy_row_h - view_h));
		}

		p.save();
		p.setClipRect(QRectF(0, trophy_list_top - 12, size.width(), view_h + 12));

		const QFont name_font = make_font(25, QFont::DemiBold);
		const QFont detail_font = make_font(20);
		const QFont chip_font = make_font(16, QFont::Bold, 0.5);

		for (usz i = 0; i < count; i++)
		{
			const qreal y = trophy_list_top + i * trophy_row_h - m_scroll;

			if (y + trophy_row_h < trophy_list_top - 20) continue;
			if (y > view_bottom) break;

			const usz index = m_order[i];
			const trophy_entry& trophy = m_game->trophies[index];
			const bool selected = i == m_selected;
			const QRectF row(metrics::margin, y + 5, list_w, trophy_row_h - 10);
			const QColor fg = draw_button_plate(p, row, selected ? 1.0 : 0.0, button_style::normal, 12.0);
			const QColor dim = selected ? colors::focus_dim : QColor(190, 198, 210);

			const bool secret = trophy.hidden && !trophy.unlocked && !m_reveal_hidden;
			const QRectF icon_rect(row.left() + 10, row.top() + 7, row.height() - 14, row.height() - 14);

			if (!secret && index < m_icons.size() && !m_icons[index].isNull())
			{
				p.save();
				if (!trophy.unlocked) p.setOpacity(p.opacity() * 0.35);
				p.drawImage(icon_rect, m_icons[index]);
				p.restore();
			}
			else
			{
				p.setPen(Qt::NoPen);
				p.setBrush(QColor(0, 0, 0, 80));
				p.drawRoundedRect(icon_rect, 8, 8);
				p.setPen(dim);
				p.setFont(make_font(40, QFont::Bold));
				p.drawText(icon_rect, Qt::AlignCenter, QStringLiteral("?"));
			}

			const qreal tx = icon_rect.right() + 22;
			const qreal right_w = 300;
			qreal tw = row.right() - right_w - tx;

			if (m_game->has_groups)
			{
				const QString set = (trophy.group.isEmpty() ? QCoreApplication::translate("bpm", "Base Game") : trophy.group).toUpper();
				const qreal max_text_w = std::max(260.0, tw * 0.5);
				const qreal text_w = std::min(max_text_w, text_width(p, chip_font, set));
				const qreal cw = text_w + 24;
				const QRectF chip(tx + tw - cw, row.top() + 13, cw, 28);
				p.setPen(Qt::NoPen);
				p.setBrush(trophy.group.isEmpty() ? QColor(255, 255, 255, 30) : colors::deep_purple);
				p.drawRoundedRect(chip, 14, 14);
				const QColor chip_color = trophy.group.isEmpty() ? dim : colors::text;
				const QRectF text_rect = chip.adjusted(12, 0, -12, 0);

				if (selected)
				{
					draw_marquee_text(p, text_rect, chip_font, set, chip_color, m_selection_time, Qt::AlignHCenter);
				}
				else
				{
					p.setFont(chip_font);
					p.setPen(chip_color);
					p.drawText(text_rect, Qt::AlignCenter | Qt::TextDontClip, elide_text(p, chip_font, set, text_rect.width()));
				}

				tw -= cw + 16;
			}

			p.setFont(name_font);
			p.setPen(fg);
			p.drawText(QRectF(tx, row.top() + 8, tw, 38), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, name_font, secret ? QCoreApplication::translate("bpm", "Hidden trophy") : trophy.name, tw));

			const qreal detail_w = row.right() - right_w - tx;
			p.setFont(detail_font);
			p.setPen(dim);
			p.drawText(QRectF(tx, row.top() + 46, detail_w, 36), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, detail_font, secret ? QCoreApplication::translate("bpm", "Keep playing to reveal this trophy.") : trophy.detail, detail_w));

			// Grade and unlock date
			draw_cup(p, QPointF(row.right() - 40, row.top() + 30), 30, grade_color(grade_index(trophy.grade)));
			p.setFont(detail_font);
			p.setPen(fg);
			p.drawText(QRectF(row.right() - right_w, row.top() + 12, right_w - 70, 36), Qt::AlignRight | Qt::AlignVCenter, grade_name(trophy.grade));
			p.setPen(dim);
			p.drawText(QRectF(row.right() - right_w, row.top() + 50, right_w - 24, 34), Qt::AlignRight | Qt::AlignVCenter,
				trophy.unlocked ? (trophy.time.isValid() ? format_date_time(trophy.time) : QCoreApplication::translate("bpm", "Earned")) : QCoreApplication::translate("bpm", "Not earned"));
		}

		p.restore();
		p.restore();
	}
}
