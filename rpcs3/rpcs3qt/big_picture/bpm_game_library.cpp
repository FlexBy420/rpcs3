#include "stdafx.h"
#include "bpm_game_library.h"
#include "bpm_theme.h"

#include "rpcs3qt/game_list_frame.h"
#include "rpcs3qt/gui_settings.h"
#include "rpcs3qt/persistent_settings.h"
#include "rpcs3qt/qt_utils.h"
#include "rpcs3qt/localized.h"
#include "rpcs3qt/category.h"
#include "Emu/system_utils.hpp"
#include "Emu/savestate_utils.hpp"
#include "Utilities/File.h"

#include <QCoreApplication>
#include <QFile>
#include <QFutureWatcher>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QtConcurrent>

#include <algorithm>
#include <mutex>

LOG_CHANNEL(gui_log, "GUI");

namespace bpm
{
	// Aspect ratio
	static constexpr qreal cover_aspect = 928.0 / 1080.0;
	static constexpr qreal cover_3d_aspect = 970.0 / 1345.0; // The case template
	static constexpr qreal icon_aspect = 320.0 / 176.0;

	static game_category get_game_category(const std::string& category)
	{
		const QString cat = QString::fromStdString(category);

		if (cat == cat::cat_hdd_game) return game_category::hdd;
		if (cat == cat::cat_disc_game) return game_category::disc;
		if (cat == cat::cat_ps1_game) return game_category::ps1;
		if (cat::ps2_games.contains(cat)) return game_category::ps2;
		if (cat::psp_games.contains(cat)) return game_category::psp;
		if (cat == cat::cat_home) return game_category::home;
		if (cat::media.contains(cat)) return game_category::media;
		if (cat::os.contains(cat)) return game_category::os;
		return game_category::other;
	}

	QString game_library::category_name(game_category category)
	{
		switch (category)
		{
		case game_category::hdd: return QCoreApplication::translate("main_window", "HDD Games");
		case game_category::disc: return QCoreApplication::translate("main_window", "Disc Games");
		case game_category::ps1: return QCoreApplication::translate("main_window", "PS1 Games");
		case game_category::ps2: return QCoreApplication::translate("main_window", "PS2 Games");
		case game_category::psp: return QCoreApplication::translate("main_window", "PSP Games");
		case game_category::home: return QCoreApplication::translate("bpm", "Home");
		case game_category::media: return QCoreApplication::translate("bpm", "Audio/Video");
		case game_category::os: return QCoreApplication::translate("main_window", "Operating System");
		case game_category::other:
		case game_category::count: break;
		}

		return QCoreApplication::translate("bpm", "Other");
	}

	QString game_library::category_id(game_category category)
	{
		switch (category)
		{
		case game_category::hdd: return QStringLiteral("hdd");
		case game_category::disc: return QStringLiteral("disc");
		case game_category::ps1: return QStringLiteral("ps1");
		case game_category::ps2: return QStringLiteral("ps2");
		case game_category::psp: return QStringLiteral("psp");
		case game_category::home: return QStringLiteral("home");
		case game_category::media: return QStringLiteral("media");
		case game_category::os: return QStringLiteral("os");
		case game_category::other:
		case game_category::count: break;
		}

		return QStringLiteral("other");
	}

	std::string game_library::user_cover_dir()
	{
		return rpcs3::utils::get_data_dir() + "covers/";
	}

	QString game_library::region_code(const QString& serial)
	{
		if (serial.size() < 3)
		{
			return {};
		}

		switch (serial[2].toUpper().unicode())
		{
		case 'E': return QStringLiteral("EU"); // Europe
		case 'U': return QStringLiteral("US"); // America
		case 'A': return QStringLiteral("AS"); // Asia
		case 'J': return QStringLiteral("JP"); // Japan
		case 'H': return QStringLiteral("HK"); // Hong Kong
		case 'K': return QStringLiteral("KR"); // South Korea
		case 'I':
		case 'T': return QStringLiteral("IN"); // International, MRTC
		default: return {};
		}
	}

	QString game_library::region_name(const QString& code)
	{
		if (code == QStringLiteral("EU")) return QCoreApplication::translate("bpm", "Europe");
		if (code == QStringLiteral("US")) return QCoreApplication::translate("bpm", "America");
		if (code == QStringLiteral("AS")) return QCoreApplication::translate("bpm", "Asia");
		if (code == QStringLiteral("JP")) return QCoreApplication::translate("bpm", "Japan");
		if (code == QStringLiteral("HK")) return QCoreApplication::translate("bpm", "Hong Kong");
		if (code == QStringLiteral("KR")) return QCoreApplication::translate("bpm", "South Korea");
		if (code == QStringLiteral("IN")) return QCoreApplication::translate("bpm", "International");
		return {};
	}

	bool game_library::supports_move(const game_ptr& game)
	{
		return game && game->info && (game->info->attr & 0x800000);
	}

	QImage game_library::badge_icon(const QString& name, const QColor& tint)
	{
		static std::map<std::pair<QString, QRgb>, QImage> s_cache;

		const auto key = std::make_pair(name, tint.isValid() ? tint.rgba() : 0u);

		if (const auto it = s_cache.find(key); it != s_cache.cend())
		{
			return it->second;
		}

		QImage image = load_ui_image(QStringLiteral("compat/") + name + QStringLiteral(".png"));

		if (!image.isNull() && tint.isValid())
		{
			image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
			QPainter p(&image);
			p.setCompositionMode(QPainter::CompositionMode_SourceIn);
			p.fillRect(image.rect(), tint);
		}

		s_cache.emplace(key, image);
		return image;
	}

	static const char* cover_file_name(cover_side side)
	{
		switch (side)
		{
		case cover_side::front: return "front";
		case cover_side::back: return "back";
		case cover_side::spine: return "spine";
		case cover_side::box_3d: return "3d";
		case cover_side::background: return "background";
		}

		return "front";
	}

	static QImage load_user_image(const QString& serial, cover_side side)
	{
		if (serial.isEmpty())
		{
			return {};
		}

		const QString base = QString::fromStdString(game_library::user_cover_dir()) + serial + "/" + QString::fromLatin1(cover_file_name(side));

		for (const char* ext : { ".png", ".jpg", ".jpeg", ".webp", ".PNG", ".JPG", ".JPEG", ".WEBP" })
		{
			const QString path = base + QString::fromLatin1(ext);

			if (QFile::exists(path))
			{
				if (QImage image(path); !image.isNull())
				{
					if (side != cover_side::background && image.height() > 1080)
					{
						image = image.scaledToHeight(1080, Qt::SmoothTransformation);
					}

					return image;
				}
			}
		}

		if (side == cover_side::spine)
		{
			for (const char* ext : { ".png", ".jpg", ".jpeg", ".webp" })
			{
				if (QImage image(QString::fromStdString(game_library::user_cover_dir()) + serial + "/side" + QString::fromLatin1(ext)); !image.isNull())
				{
					return image;
				}
			}
		}

		return {};
	}

	struct savestate_info
	{
		std::string path;
		QDateTime time;
	};

	struct game_ref
	{
		std::string serial;
		std::string path;
	};

	// Center crop to the given aspect ratio (width / height)
	static QImage crop_to_aspect(const QImage& image, qreal aspect)
	{
		if (image.isNull()) return image;

		const qreal current = static_cast<qreal>(image.width()) / image.height();

		if (std::abs(current / aspect - 1.0) < 0.02)
		{
			return image;
		}

		if (current > aspect)
		{
			const int w = static_cast<int>(image.height() * aspect);
			return image.copy((image.width() - w) / 2, 0, w, image.height());
		}

		const int h = static_cast<int>(image.width() / aspect);
		return image.copy(0, (image.height() - h) / 2, image.width(), h);
	}

	static constexpr qreal case_template_w = 970.0;
	static constexpr qreal case_template_h = 1345.0;
	static const QPolygonF case_template_front({ QPointF(75, 119.5), QPointF(936.5, 197), QPointF(936, 1218), QPointF(75, 1300) });
	static const QPolygonF case_template_spine({ QPointF(11, 134.5), QPointF(75, 119.5), QPointF(75, 1300), QPointF(11, 1294) });

	// The template is read once and again after a new one was downloaded. It's used by the worker threads.
	static std::mutex s_case_template_mutex;
	static QImage s_case_template;
	static bool s_case_template_loaded = false;

	static QImage case_template()
	{
		std::lock_guard lock(s_case_template_mutex);

		if (!std::exchange(s_case_template_loaded, true))
		{
			s_case_template = {};

			for (const char* ext : { ".png", ".webp", ".jpg" })
			{
				if (QImage tpl(QString::fromStdString(game_library::user_cover_dir()) + "_case_template" + QString::fromLatin1(ext)); !tpl.isNull())
				{
					s_case_template = tpl.convertToFormat(QImage::Format_ARGB32_Premultiplied);
					break;
				}
			}
		}

		return s_case_template;
	}

	static void reload_case_template()
	{
		std::lock_guard lock(s_case_template_mutex);
		s_case_template_loaded = false;
	}

	static QPolygonF grow_quad(const QPolygonF& quad, qreal amount)
	{
		QPointF center;
		for (const QPointF& pt : quad) center += pt;
		center /= quad.size();

		QPolygonF result;
		for (const QPointF& pt : quad)
		{
			const QPointF d = pt - center;
			const qreal len = std::hypot(d.x(), d.y());
			result << (len > 0 ? pt + d / len * amount : pt);
		}
		return result;
	}

	static void draw_into_quad(QPainter& p, const QImage& image, const QPolygonF& quad)
	{
		QTransform t;
		if (QTransform::quadToQuad(QPolygonF(QRectF(image.rect())), quad, t))
		{
			p.save();
			p.setTransform(t, true);
			p.drawImage(QPointF(0, 0), image);
			p.restore();
		}
	}

	// Puts the cover into the case template
	static QImage render_box_template(const QImage& tpl, const QImage& front, const QImage& spine)
	{
		QImage out(tpl.size(), QImage::Format_ARGB32_Premultiplied);
		out.fill(Qt::transparent);

		QPainter p(&out);
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setRenderHint(QPainter::SmoothPixmapTransform, true);
		p.scale(tpl.width() / case_template_w, tpl.height() / case_template_h);

		// Spine. Without a picture of it, the edge of the front is used and darkened
		const QImage strip = spine.isNull() ? front.copy(0, 0, std::max(1, front.width() / 40), front.height()) : spine;
		draw_into_quad(p, strip, grow_quad(case_template_spine, 2.5));

		if (spine.isNull())
		{
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(0, 0, 0, 140));
			p.drawPolygon(case_template_spine);
		}

		draw_into_quad(p, front, grow_quad(case_template_front, 2.5));

		// The case lies on top of the insert
		p.resetTransform();
		p.drawImage(QPointF(0, 0), tpl);
		p.end();

		// Keep the size of the cached pictures small
		return out.height() > 1000 ? out.scaledToHeight(1000, Qt::SmoothTransformation) : out;
	}

	game_library::game_library(game_list_frame* game_list, std::shared_ptr<gui_settings> gui_settings, std::shared_ptr<persistent_settings> persistent_settings, QObject* parent)
		: QObject(parent)
		, m_game_list(ensure(game_list))
		, m_gui_settings(std::move(gui_settings))
		, m_persistent_settings(std::move(persistent_settings))
	{
		load_collections();
		init_cover_database();

		connect(m_game_list, &game_list_frame::Refreshed, this, &game_library::reload);
		reload();
	}

	game_library::~game_library()
	{
		m_generation++;
		m_savestate_generation++;
	}

	void game_library::init_cover_database()
	{
		m_covers = std::make_unique<cover_database>(this);

		// Covers that were missing may be available now
		m_covers->on_index_changed = [this]()
		{
			for (const auto* list : { &m_all, &m_hidden })
			{
				for (const game_ptr& game : *list)
				{
					if (game->cover_missing || game->cover_3d.isNull())
					{
						reset_covers(game);
					}
				}
			}

			Q_EMIT artwork_loaded();

			if (std::exchange(m_download_all_pending, false))
			{
				queue_all_covers();
			}
		};

		m_covers->on_index_error = [this](const QString& error)
		{
			if (std::exchange(m_download_all_pending, false))
			{
				m_download_all_running = false;
				Q_EMIT covers_download_finished(false, QCoreApplication::translate("bpm", "The cover database could not be downloaded.\n\n%0").arg(error));
			}
		};

		m_covers->on_file_downloaded = [this](const QString& serial, cover_database::kind what)
		{
			if (what == cover_database::kind::case_template)
			{
				reload_case_template();
			}

			for (const auto* list : { &m_all, &m_hidden })
			{
				for (const game_ptr& game : *list)
				{
					if (serial.isEmpty() || game->serial == serial)
					{
						reset_covers(game);
					}
				}
			}

			Q_EMIT artwork_loaded();
		};

		m_covers->on_queue_finished = [this]()
		{
			if (std::exchange(m_download_all_running, false))
			{
				Q_EMIT covers_download_finished(true, QCoreApplication::translate("bpm", "Finished downloading the covers (%0 files).").arg(m_covers->finished_in_batch()));
			}
		};

		m_covers->load_index();
	}

	void game_library::reset_covers(const game_ptr& game)
	{
		game->cover = {};
		game->cover_3d = {};
		game->cover_requested = false;
		game->cover_3d_requested = false;
		game->cover_missing = false;
	}

	bool game_library::auto_download_covers() const
	{
		return m_art_mode != art_mode::icons && m_gui_settings && m_gui_settings->GetValue(settings::download_covers).toBool();
	}

	void game_library::request_covers(const game_ptr& game, bool for_3d)
	{
		if (!m_covers || !auto_download_covers() || game->category != game_category::disc || !cover_database::is_eligible_serial(game->serial))
		{
			return;
		}

		// The index is downloaded once in a while when it's needed
		if (!m_covers->has_index() || m_covers->index_is_old())
		{
			if (!std::exchange(m_index_requested, true))
			{
				m_covers->download_index();
			}

			if (!m_covers->has_index())
			{
				return;
			}
		}

		m_covers->request(game->serial, cover_database::kind::front);

		if (for_3d)
		{
			m_covers->request(game->serial, cover_database::kind::spine);
			m_covers->request({}, cover_database::kind::case_template);
		}
	}

	void game_library::download_all_covers()
	{
		if (!m_covers || m_download_all_running)
		{
			return;
		}

		m_download_all_running = true;
		m_download_all_pending = true;
		m_index_requested = true;
		m_covers->download_index();
	}

	void game_library::queue_all_covers()
	{
		m_covers->reset_batch();

		for (const auto* list : { &m_all, &m_hidden })
		{
			for (const game_ptr& game : *list)
			{
				if (game->category == game_category::disc && cover_database::is_eligible_serial(game->serial))
				{
					m_covers->request(game->serial, cover_database::kind::front, true);
					m_covers->request(game->serial, cover_database::kind::spine, true);
				}
			}
		}

		m_covers->request({}, cover_database::kind::case_template, true);

		if (!m_covers->queued() && std::exchange(m_download_all_running, false))
		{
			Q_EMIT covers_download_finished(true, QCoreApplication::translate("bpm", "All covers are up to date."));
		}
	}

	QString game_library::covers_download_status() const
	{
		if (!m_covers || !m_download_all_running)
		{
			return {};
		}

		if (m_download_all_pending)
		{
			return QCoreApplication::translate("bpm", "Downloading the cover database...");
		}

		return QCoreApplication::translate("bpm", "Downloading %0/%1").arg(m_covers->finished_in_batch()).arg(m_covers->total_in_batch());
	}

	void game_library::set_art_mode(art_mode mode)
	{
		m_art_mode = mode;
	}

	qreal game_library::art_aspect() const
	{
		switch (m_art_mode)
		{
		case art_mode::icons: return icon_aspect;
		case art_mode::covers: return cover_aspect;
		case art_mode::covers_3d: return cover_3d_aspect;
		}

		return icon_aspect;
	}

	QPixmap game_library::art(const game_ptr& game, bool* is_fallback)
	{
		if (is_fallback) *is_fallback = false;

		switch (m_art_mode)
		{
		case art_mode::icons:
			return icon(game);
		case art_mode::covers:
			if (const QPixmap& c = cover(game); !c.isNull())
				return c;
			break;
		case art_mode::covers_3d:
			if (const QPixmap& c = cover_3d(game); !c.isNull())
				return c;
			break;
		}

		if (is_fallback) *is_fallback = true;
		return icon(game);
	}

	void game_library::load_cover(const game_ptr& game, cover_side side)
	{
		auto* watcher = new QFutureWatcher<QImage>(this);
		connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, game, side, generation = m_generation]()
		{
			watcher->deleteLater();

			if (generation != m_generation)
			{
				return;
			}

			const QImage image = watcher->result();

			switch (side)
			{
			case cover_side::front:
				game->cover = QPixmap::fromImage(image);
				game->cover_missing = image.isNull();
				break;
			case cover_side::back:
				game->back = QPixmap::fromImage(image);
				break;
			default:
				break;
			}

			Q_EMIT artwork_loaded();
		});

		watcher->setFuture(QtConcurrent::run([serial = game->serial, side]()
		{
			return load_user_image(serial, side);
		}));
	}

	const QPixmap& game_library::cover(const game_ptr& game)
	{
		if (!std::exchange(game->cover_requested, true))
		{
			load_cover(game, cover_side::front);
			request_covers(game, false);
		}

		return game->cover;
	}

	const QPixmap& game_library::back_cover(const game_ptr& game)
	{
		if (!std::exchange(game->back_requested, true))
		{
			load_cover(game, cover_side::back);
		}

		return game->back;
	}

	const QPixmap& game_library::cover_3d(const game_ptr& game)
	{
		if (std::exchange(game->cover_3d_requested, true))
		{
			return game->cover_3d;
		}

		request_covers(game, true);

		auto* watcher = new QFutureWatcher<QImage>(this);
		connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, game, generation = m_generation]()
		{
			watcher->deleteLater();

			if (generation != m_generation)
			{
				return;
			}

			game->cover_3d = QPixmap::fromImage(watcher->result());
			Q_EMIT artwork_loaded();
		});

		watcher->setFuture(QtConcurrent::run([serial = game->serial]()
		{
			// A custom 3D cover takes priority
			if (QImage image = load_user_image(serial, cover_side::box_3d); !image.isNull())
			{
				return image;
			}

			// Otherwise put the front cover (and the spine if there is one) into the case template
			const QImage front = load_user_image(serial, cover_side::front);

			if (front.isNull())
			{
				return QImage();
			}

			// A picture of a case can be used as a template, otherwise the case is drawn
			const QImage tpl = case_template();

			if (tpl.isNull())
			{
				return QImage();
			}

			return render_box_template(tpl, crop_to_aspect(front, cover_aspect), load_user_image(serial, cover_side::spine));
		}));

		return game->cover_3d;
	}

	void game_library::reload()
	{
		m_generation++;
		m_all.clear();
		m_hidden.clear();
		m_recent.clear();
		m_backgrounds.clear();
		m_background_lru.clear();
		m_backgrounds_pending.clear();

		const QSet<QString>& hidden = m_game_list->hidden_list();
		const std::map<QString, QString>& titles = m_game_list->titles();

		for (const game_info& info : m_game_list->GetGameInfo())
		{
			if (!info || !info->bootable)
			{
				continue;
			}

			const QString serial = QString::fromStdString(info->serial);

			auto entry = std::make_shared<game_entry>();
			entry->info = info;
			entry->serial = serial;
			entry->category = get_game_category(info->category);
			entry->hidden = hidden.contains(serial);

			if (const auto it = titles.find(serial); it != titles.cend() && !it->second.isEmpty())
			{
				entry->title = it->second;
			}
			else
			{
				entry->title = QString::fromStdString(info->name.empty() ? info->serial : info->name).simplified();
			}

			(entry->hidden ? m_hidden : m_all).push_back(std::move(entry));
		}

		std::sort(m_hidden.begin(), m_hidden.end(), [](const game_ptr& a, const game_ptr& b) { return a->title.compare(b->title, Qt::CaseInsensitive) < 0; });

		m_loading = !m_game_list->IsInitialRefreshDone();

		refresh_stats();
	}

	void game_library::set_hidden(const game_ptr& game, bool hidden)
	{
		if (!game || game->serial.isEmpty())
		{
			return;
		}

		QSet<QString>& list = m_game_list->hidden_list();

		if (hidden)
		{
			list.insert(game->serial);
		}
		else
		{
			list.remove(game->serial);
		}

		m_gui_settings->SetValue(gui::gl_hidden_list, QStringList(list.values()));
		m_game_list->Refresh();
		reload();
	}

	void game_library::refresh_stats()
	{
		if (m_persistent_settings)
		{
			for (const game_ptr& game : m_all)
			{
				game->playtime_ms = m_persistent_settings->GetPlaytime(game->serial);

				const QString last_played = m_persistent_settings->GetLastPlayed(game->serial);
				game->last_played = last_played.isEmpty() ? QDateTime() : QDateTime::fromString(last_played, gui::persistent::last_played_date_format);
			}
		}

		sort();
		scan_savestates();

		Q_EMIT games_changed();
	}

	void game_library::scan_savestates()
	{
		std::vector<game_ref> refs;
		refs.reserve(m_all.size());

		for (const game_ptr& game : m_all)
		{
			refs.push_back({ game->info->serial, game->info->path });
		}

		auto* watcher = new QFutureWatcher<std::map<std::string, savestate_info>>(this);
		connect(watcher, &QFutureWatcher<std::map<std::string, savestate_info>>::finished, this, [this, watcher, generation = ++m_savestate_generation]()
		{
			watcher->deleteLater();

			if (generation != m_savestate_generation)
			{
				return;
			}

			const std::map<std::string, savestate_info> result = watcher->result();

			for (const game_ptr& game : m_all)
			{
				if (const auto it = result.find(game->info->path); it != result.cend())
				{
					game->savestate = it->second.path;
					game->savestate_time = it->second.time;
				}
				else
				{
					game->savestate.clear();
					game->savestate_time = {};
				}
			}

			Q_EMIT games_changed();
		});

		watcher->setFuture(QtConcurrent::run([refs = std::move(refs)]()
		{
			std::map<std::string, savestate_info> result;

			for (const game_ref& ref : refs)
			{
				if (!fs::is_dir(fs::get_config_dir() + "savestates/" + ref.serial + "/"))
				{
					continue;
				}

				const std::string path = get_savestate_file(ref.serial, ref.path, 1);

				if (path.empty() || !is_savestate_compatible(path))
				{
					continue;
				}

				fs::stat_t stat{};
				if (!fs::get_stat(path, stat))
				{
					continue;
				}

				result[ref.path] = { path, QDateTime::fromSecsSinceEpoch(stat.mtime) };
			}

			return result;
		}));
	}

	std::string game_library::savestate_preview_path(const std::string& savestate_path)
	{
		constexpr std::string_view ext = ".SAVESTAT";

		if (const usz pos = savestate_path.rfind(ext); pos != umax)
		{
			return savestate_path.substr(0, pos + ext.size()) + ".jpg";
		}

		return savestate_path + ".jpg";
	}

	game_ptr game_library::latest_savestate() const
	{
		game_ptr best;

		for (const game_ptr& game : m_all)
		{
			if (!game->savestate.empty() && (!best || game->savestate_time > best->savestate_time))
			{
				best = game;
			}
		}

		return best;
	}

	game_ptr game_library::find(const std::string& path) const
	{
		for (const game_ptr& game : m_all)
		{
			if (game->info->path == path)
			{
				return game;
			}
		}

		return nullptr;
	}

	void game_library::sort()
	{
		std::sort(m_all.begin(), m_all.end(), [](const game_ptr& a, const game_ptr& b)
		{
			return a->title.compare(b->title, Qt::CaseInsensitive) < 0;
		});

		m_recent = m_all;

		std::stable_sort(m_recent.begin(), m_recent.end(), [](const game_ptr& a, const game_ptr& b)
		{
			const bool a_valid = a->last_played.isValid();
			const bool b_valid = b->last_played.isValid();

			if (a_valid != b_valid)
			{
				return a_valid;
			}

			return a_valid && a->last_played > b->last_played;
		});
	}

	void game_library::load_collections()
	{
		m_collections.clear();

		const QJsonObject root = QJsonDocument::fromJson(m_gui_settings->GetValue(settings::collections).toString().toUtf8()).object();

		for (auto it = root.begin(); it != root.end(); ++it)
		{
			QStringList serials;

			for (const QJsonValue& value : it.value().toArray())
			{
				serials << value.toString();
			}

			m_collections[it.key()] = std::move(serials);
		}
	}

	void game_library::save_collections()
	{
		QJsonObject root;

		for (const auto& [name, serials] : m_collections)
		{
			root[name] = QJsonArray::fromStringList(serials);
		}

		m_gui_settings->SetValue(settings::collections, QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)));
	}

	QStringList game_library::collections() const
	{
		QStringList names;

		for (const auto& [name, serials] : m_collections)
		{
			names << name;
		}

		return names;
	}

	std::vector<game_ptr> game_library::collection_games(const QString& name) const
	{
		std::vector<game_ptr> result;

		if (const auto it = m_collections.find(name); it != m_collections.cend())
		{
			for (const game_ptr& game : m_all)
			{
				if (it->second.contains(game->serial))
				{
					result.push_back(game);
				}
			}
		}

		return result;
	}

	bool game_library::in_collection(const QString& name, const game_ptr& game) const
	{
		const auto it = m_collections.find(name);
		return game && it != m_collections.cend() && it->second.contains(game->serial);
	}

	void game_library::set_in_collection(const QString& name, const game_ptr& game, bool add)
	{
		const auto it = m_collections.find(name);

		if (!game || it == m_collections.cend())
		{
			return;
		}

		it->second.removeAll(game->serial);

		if (add)
		{
			it->second << game->serial;
		}

		save_collections();
		Q_EMIT games_changed();
	}

	bool game_library::create_collection(const QString& name)
	{
		const QString trimmed = name.trimmed();

		if (trimmed.isEmpty() || m_collections.contains(trimmed))
		{
			return false;
		}

		m_collections[trimmed] = {};
		save_collections();
		Q_EMIT games_changed();
		return true;
	}

	void game_library::remove_collection(const QString& name)
	{
		if (m_collections.erase(name))
		{
			save_collections();
			Q_EMIT games_changed();
		}
	}

	bool game_library::rename_collection(const QString& name, const QString& new_name)
	{
		const QString trimmed = new_name.trimmed();
		const auto it = m_collections.find(name);

		if (it == m_collections.cend() || trimmed.isEmpty() || (trimmed != name && m_collections.contains(trimmed)))
		{
			return false;
		}

		QStringList serials = std::move(it->second);
		m_collections.erase(it);
		m_collections[trimmed] = std::move(serials);
		save_collections();
		Q_EMIT games_changed();
		return true;
	}

	const QPixmap& game_library::icon(const game_ptr& game)
	{
		if (!game->icon_requested)
		{
			game->icon_requested = true;

			auto* watcher = new QFutureWatcher<QPixmap>(this);
			connect(watcher, &QFutureWatcher<QPixmap>::finished, this, [this, watcher, game, generation = m_generation]()
			{
				watcher->deleteLater();

				if (generation != m_generation)
				{
					return;
				}

				game->icon = watcher->result();
				game->icon_missing = game->icon.isNull();
				Q_EMIT artwork_loaded();
			});

			watcher->setFuture(QtConcurrent::run([info = game->info]()
			{
				QPixmap pixmap;
				gui::utils::load_icon(pixmap, info->icon_path, info->icon_in_archive ? info->path : "", info->game_dir);
				return pixmap;
			}));
		}

		return game->icon;
	}

	QPixmap game_library::background(const game_ptr& game)
	{
		const std::string& key = game->info->path;

		if (const auto it = m_backgrounds.find(key); it != m_backgrounds.cend())
		{
			// Mark as most recently used
			m_background_lru.remove(key);
			m_background_lru.push_front(key);
			return it->second;
		}

		if (m_backgrounds_pending.contains(key))
		{
			return {};
		}

		m_backgrounds_pending[key] = true;

		auto* watcher = new QFutureWatcher<QPixmap>(this);
		connect(watcher, &QFutureWatcher<QPixmap>::finished, this, [this, watcher, key, generation = m_generation]()
		{
			watcher->deleteLater();

			if (generation != m_generation)
			{
				return;
			}

			m_backgrounds_pending.erase(key);
			m_backgrounds[key] = watcher->result(); // May be null if the game has no PIC1
			m_background_lru.push_front(key);

			while (m_background_lru.size() > max_cached_backgrounds)
			{
				m_backgrounds.erase(m_background_lru.back());
				m_background_lru.pop_back();
			}

			Q_EMIT artwork_loaded();
		});

		watcher->setFuture(QtConcurrent::run([info = game->info, serial = game->serial]()
		{
			if (const QImage image = load_user_image(serial, cover_side::background); !image.isNull())
			{
				return QPixmap::fromImage(image.height() > 1080 ? image.scaledToHeight(1080, Qt::SmoothTransformation) : image);
			}

			QPixmap pixmap;

			if (const auto [path, in_archive] = rpcs3::utils::get_game_content_path(game_content_type::background_picture, *info); !path.empty())
			{
				gui::utils::load_icon(pixmap, path, in_archive ? info->path : "", info->game_dir);
			}

			if (!pixmap.isNull() && pixmap.height() > 1080)
			{
				pixmap = pixmap.scaledToHeight(1080, Qt::SmoothTransformation);
			}

			return pixmap;
		}));

		return {};
	}

	QString game_library::update_version(const game_ptr& game)
	{
		if (!game || !game->info->bootable || game->info->compat.latest_version.isEmpty())
		{
			return {};
		}

		const QString latest = game->info->compat.latest_version;
		const std::string version = game->info->GetGameVersion();

		bool ok_app = false, ok_latest = false;
		const double app_ver = QString::fromStdString(version).toDouble(&ok_app);
		const double latest_ver = latest.toDouble(&ok_latest);
		const bool unknown = QString::fromStdString(version) == Localized().category.unknown;

		if (unknown || (ok_app && ok_latest && latest_ver > app_ver))
		{
			return latest;
		}

		return {};
	}

	QString game_library::format_playtime(quint64 playtime_ms)
	{
		const quint64 minutes = playtime_ms / 60'000;

		if (minutes == 0)
		{
			return {};
		}

		if (minutes < 60)
		{
			return minutes == 1
				? QCoreApplication::translate("bpm", "1 minute played")
				: QCoreApplication::translate("bpm", "%1 minutes played").arg(minutes);
		}

		const double hours = minutes / 60.0;
		return QCoreApplication::translate("bpm", "%1 hours played").arg(QString::number(hours, 'f', hours < 10.0 ? 1 : 0));
	}

	QString game_library::format_last_played(const QDateTime& last_played)
	{
		if (!last_played.isValid())
		{
			return QCoreApplication::translate("game_list_table", "Never played");
		}

		const qint64 days = last_played.date().daysTo(QDate::currentDate());

		if (days <= 0) return QCoreApplication::translate("bpm", "Last played today");
		if (days == 1) return QCoreApplication::translate("bpm", "Last played yesterday");
		if (days < 14) return QCoreApplication::translate("bpm", "Last played %1 days ago").arg(days);

		return QCoreApplication::translate("bpm", "Last played %1").arg(format_date(last_played.date()));
	}
}
