#include "stdafx.h"
#include "bpm_details_page.h"
#include "bpm_option_pages.h"
#include "bpm_screenshots_page.h"
#include "bpm_settings.h"
#include "bpm_trophies_page.h"
#include "bpm_window.h"

#include "rpcs3qt/gui_settings.h"
#include "Emu/System.h"
#include "Emu/system_utils.hpp"
#include "Emu/savestate_utils.hpp"
#include "Utilities/File.h"

#include <QCoreApplication>
#include <QFontMetricsF>
#include <QDir>
#include <QFutureWatcher>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QtConcurrent>

#include <algorithm>

LOG_CHANNEL(gui_log, "GUI");

namespace bpm
{
	details_page::details_page(window& win, game_ptr game)
		: page(win)
		, m_game(std::move(game))
	{
		build_actions();
		load_screenshots();
		load_savestates();
		load_trophies();
	}

	void details_page::load_trophies()
	{
		if (!init_trophy_vfs())
		{
			return;
		}

		auto* watcher = new QFutureWatcher<trophy_info>(&m_window);
		QObject::connect(watcher, &QFutureWatcher<trophy_info>::finished, &m_window, [watcher, alive = m_alive, target = m_trophies]()
		{
			watcher->deleteLater();

			if (*alive)
			{
				*target = watcher->result();
			}
		});

		watcher->setFuture(QtConcurrent::run([info = m_game->info, user = Emu.GetUsr()]()
		{
			trophy_info result;
			result.game = load_trophy_game_of(*info, user);

			if (!result.game)
			{
				return result;
			}

			std::vector<const trophy_entry*> unlocked;

			for (const trophy_entry& trophy : result.game->trophies)
			{
				if (trophy.unlocked)
				{
					unlocked.push_back(&trophy);
				}
			}

			std::stable_sort(unlocked.begin(), unlocked.end(), [](const trophy_entry* a, const trophy_entry* b)
			{
				if (a->time.isValid() != b->time.isValid()) return a->time.isValid();
				return a->time > b->time;
			});

			for (const trophy_entry* trophy : unlocked)
			{
				if (result.recent.size() >= 8) break;

				QImage icon(trophy->icon_path);
				result.recent.push_back({ trophy->name, icon.isNull() ? icon : icon.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation) });
			}

			return result;
		}));
	}

	bool details_page::has_row(usz row) const
	{
		switch (row)
		{
		case row_actions: return true;
		case row_savestates: return !m_savestates->empty();
		case row_trophies: return !!m_trophies->game;
		case row_screenshots: return std::any_of(m_screenshots->cbegin(), m_screenshots->cend(), [](const screenshot& s) { return !s.thumbnail.isNull(); });
		default: return false;
		}
	}

	void details_page::move_row(int delta)
	{
		for (s64 row = static_cast<s64>(m_row) + delta; row >= 0 && row < static_cast<s64>(row_count); row += delta)
		{
			if (has_row(static_cast<usz>(row)))
			{
				m_row = static_cast<usz>(row);
				play_ui_sound(ui_sound::cursor);
				return;
			}
		}
	}

	void details_page::load_savestates()
	{
		using result_t = std::vector<savestate_entry>;

		auto* watcher = new QFutureWatcher<result_t>(&m_window);
		QObject::connect(watcher, &QFutureWatcher<result_t>::finished, &m_window, [this, watcher, alive = m_alive]()
		{
			watcher->deleteLater();

			if (*alive)
			{
				*m_savestates = watcher->result();
				m_save_selected = std::min(m_save_selected, m_savestates->empty() ? 0 : m_savestates->size() - 1);
				m_save_focus.assign(m_savestates->size(), 0.0);

				if (m_savestates->empty() && m_row == row_savestates)
				{
					m_row = row_actions;
				}
			}
		});

		watcher->setFuture(QtConcurrent::run([serial = m_game->info->serial, path = m_game->info->path]()
		{
			result_t result;

			for (s64 rel_id = 1; rel_id <= 50; rel_id++)
			{
				const std::string file = get_savestate_file(serial, path, rel_id);

				if (file.empty())
				{
					break;
				}

				savestate_entry entry;
				entry.path = file;
				entry.compatible = is_savestate_compatible(file);

				if (fs::stat_t stat{}; fs::get_stat(file, stat))
				{
					entry.time = QDateTime::fromSecsSinceEpoch(stat.mtime);
				}

				if (QImage preview(QString::fromStdString(game_library::savestate_preview_path(file))); !preview.isNull())
				{
					entry.preview = preview.scaledToHeight(180, Qt::SmoothTransformation);
				}

				result.push_back(std::move(entry));
			}

			return result;
		}));
	}

	void details_page::delete_savestate(usz index)
	{
		if (index >= m_savestates->size())
		{
			return;
		}

		const savestate_entry& entry = (*m_savestates)[index];
		const QString when = format_date_time(entry.time);

		m_window.ask(QCoreApplication::translate("bpm", "Delete Savestate"), QCoreApplication::translate("bpm", "Delete the savestate from %0? This can't be undone.").arg(when), QCoreApplication::translate("bpm", "Delete"), [this, alive = m_alive, path = entry.path]()
		{
			if (!fs::remove_file(path))
			{
				gui_log.error("Big Picture Mode: failed to delete the savestate '%s' (%s)", path, fs::g_tls_error);
				m_window.show_message(QCoreApplication::translate("bpm", "Delete Savestate"), QCoreApplication::translate("bpm", "The savestate could not be deleted."), true);
				return;
			}

			gui_log.success("Big Picture Mode: deleted the savestate '%s'", path);

			if (const std::string preview = game_library::savestate_preview_path(path); fs::is_file(preview))
			{
				fs::remove_file(preview);
			}

			// The newest savestate of the game may be another one now
			m_window.library().scan_savestates();

			if (!*alive)
			{
				return;
			}

			std::erase_if(*m_savestates, [&path](const savestate_entry& e) { return e.path == path; });
			m_save_selected = std::min(m_save_selected, m_savestates->empty() ? 0 : m_savestates->size() - 1);
			m_save_focus.assign(m_savestates->size(), 0.0);

			if (m_savestates->empty() && m_row == row_savestates)
			{
				m_row = row_actions;
			}
		}, true);
	}

	void details_page::load_screenshots()
	{
		using result_t = std::vector<screenshot>;

		auto* watcher = new QFutureWatcher<result_t>(&m_window);
		QObject::connect(watcher, &QFutureWatcher<result_t>::finished, &m_window, [this, watcher, alive = m_alive, shots = m_screenshots]()
		{
			watcher->deleteLater();

			if (*alive)
			{
				*shots = watcher->result();
				m_shot_selected = 0;
				m_shot_focus.assign(shots->size(), 0.0);
			}
		});

		watcher->setFuture(QtConcurrent::run([serial = m_game->info->serial]()
		{
			result_t result;

			for (const screenshot_file& file : find_screenshots(serial))
			{
				screenshot shot{ file.path, {} };

				if (result.size() < 8)
				{
					QImageReader reader(file.path);

					if (const QSize size = reader.size(); size.isValid() && size.height() > 300)
					{
						reader.setScaledSize(QSize(std::max(1, size.width() * 300 / size.height()), 300));
					}

					shot.thumbnail = reader.read();
				}

				result.push_back(std::move(shot));
			}

			return result;
		}));
	}

	void details_page::build_actions()
	{
		m_actions.clear();
		m_actions.push_back({ QCoreApplication::translate("bpm", "Play"), [this]() { m_window.launch_game(m_game, m_art_rect); }, button_style::primary });

		if (!m_game->savestate.empty())
		{
			m_actions.push_back({ QCoreApplication::translate("bpm", "Resume"), [this]() { m_window.launch_game(m_game, m_art_rect, cfg_mode::custom, m_game->savestate); } });
		}

		// Works like the context menu of the regular game list
		m_actions.push_back({ QCoreApplication::translate("bpm", "Settings"), [this]() { m_window.push_page(make_game_options_page(m_window, m_game)); } });
		m_actions.push_back({ QCoreApplication::translate("bpm", "Patches"), [this]() { m_window.push_page(make_patches_page(m_window, m_game)); } });
		m_actions.push_back({ QCoreApplication::translate("bpm", "Collections"), [this]() { m_window.push_page(make_collections_page(m_window, m_game)); } });

		m_selected = std::min(m_selected, m_actions.size() - 1);
		m_focus.assign(m_actions.size(), 0.0);
	}

	void details_page::on_enter()
	{
		m_enter_anim = 0.0;
	}

	void details_page::on_library_changed()
	{
		// The game may have a new savestate now
		if (const game_ptr game = m_window.library().find(m_game->info->path))
		{
			m_game = game;
		}

		build_actions();
	}

	QPixmap details_page::backdrop() const
	{
		return m_window.library().background(m_game);
	}

	void details_page::update(double dt)
	{
		m_enter_anim = approach(m_enter_anim, 1.0, dt, 7.0);
		m_flip = approach(m_flip, m_show_back ? 1.0 : 0.0, dt, 10.0);

		for (usz i = 0; i < m_focus.size(); i++)
		{
			m_focus[i] = approach(m_focus[i], m_row == row_actions && i == m_selected ? 1.0 : 0.0, dt, 20.0);
		}

		m_save_scroll = approach(m_save_scroll, m_save_scroll_target, dt, 12.0);
		m_scroll = approach(m_scroll, m_scroll_target, dt, 12.0);

		if (has_row(row_screenshots)) m_shot_fade = approach(m_shot_fade, 1.0, dt, 6.0);
		if (m_trophies->game) m_trophy_fade = approach(m_trophy_fade, 1.0, dt, 6.0);

		for (usz i = 0; i < m_save_focus.size(); i++)
		{
			m_save_focus[i] = approach(m_save_focus[i], m_row == row_savestates && i == m_save_selected ? 1.0 : 0.0, dt, 20.0);
		}

		for (usz i = 0; i < m_shot_focus.size(); i++)
		{
			m_shot_focus[i] = approach(m_shot_focus[i], m_row == row_screenshots && i == m_shot_selected ? 1.0 : 0.0, dt, 20.0);
		}

		for (usz i = 0; i < row_count; i++)
		{
			m_row_focus[i] = approach(m_row_focus[i], m_row == i ? 1.0 : 0.0, dt, 20.0);
		}
	}

	void details_page::on_button(button btn, bool is_repeat)
	{
		if (!has_row(m_row))
		{
			m_row = row_actions;
		}

		switch (btn)
		{
		case button::up:
			move_row(-1);
			return;
		case button::down:
			move_row(1);
			return;
		case button::square:
			if (!is_repeat) m_actions[0].run();
			return;
		case button::select:
			if (!is_repeat && !m_window.library().back_cover(m_game).isNull())
			{
				m_show_back = !m_show_back;
				play_ui_sound(ui_sound::cursor);
			}
			return;
		case button::cancel:
			m_window.pop_page();
			return;
		default:
			break;
		}

		switch (m_row)
		{
		case row_savestates:
			switch (btn)
			{
			case button::left:
				if (m_save_selected > 0)
				{
					m_save_selected--;
					play_ui_sound(ui_sound::cursor);
				}
				break;
			case button::right:
				if (m_save_selected + 1 < m_savestates->size())
				{
					m_save_selected++;
					play_ui_sound(ui_sound::cursor);
				}
				break;
			case button::confirm:
				if (!is_repeat && m_save_selected < m_savestates->size())
				{
					const savestate_entry& entry = (*m_savestates)[m_save_selected];

					if (!entry.compatible)
					{
						m_window.show_message(QCoreApplication::translate("bpm", "Savestate"), QCoreApplication::translate("bpm", "This savestate was created by an incompatible version of RPCS3 and can't be loaded."), true);
						break;
					}

					m_window.launch_game(m_game, m_save_rect, cfg_mode::custom, entry.path);
				}
				break;
			case button::triangle:
				if (!is_repeat)
				{
					play_ui_sound(ui_sound::accept);
					delete_savestate(m_save_selected);
				}
				break;
			default:
				break;
			}
			return;
		case row_trophies:
			if (btn == button::confirm && !is_repeat && m_trophies->game)
			{
				play_ui_sound(ui_sound::accept);
				m_window.push_page(std::make_unique<trophy_list_page>(m_window, m_trophies->game));
			}
			return;
		case row_screenshots:
			switch (btn)
			{
			case button::left:
				if (m_shot_selected > 0)
				{
					m_shot_selected--;
					play_ui_sound(ui_sound::cursor);
				}
				break;
			case button::right:
				if (m_shot_selected + 1 < m_screenshots->size() && !(*m_screenshots)[m_shot_selected + 1].thumbnail.isNull())
				{
					m_shot_selected++;
					play_ui_sound(ui_sound::cursor);
				}
				break;
			case button::confirm:
				if (!is_repeat && m_shot_selected < m_screenshots->size())
				{
					std::vector<QString> paths;

					for (const screenshot& shot : *m_screenshots)
					{
						paths.push_back(shot.path);
					}

					play_ui_sound(ui_sound::accept);
					m_window.push_page(make_screenshot_viewer(m_window, std::move(paths), m_shot_selected, m_game->title));
				}
				break;
			default:
				break;
			}
			return;
		default:
			break;
		}

		switch (btn)
		{
		case button::left:
			if (m_selected > 0)
			{
				m_selected--;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::right:
			if (m_selected + 1 < m_actions.size())
			{
				m_selected++;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::confirm:
			if (m_selected != 0) play_ui_sound(ui_sound::accept);
			m_actions[m_selected].run();
			break;
		default:
			break;
		}
	}

	std::vector<hint> details_page::hints() const
	{
		std::vector<hint> result;

		if (!m_window.library().back_cover(m_game).isNull())
		{
			result.push_back({ button::select, m_show_back ? QCoreApplication::translate("bpm", "Front cover") : QCoreApplication::translate("bpm", "Back cover") });
		}

		switch (has_row(m_row) ? m_row : static_cast<usz>(row_actions))
		{
		case row_savestates:
			result.push_back({ button::triangle, QCoreApplication::translate("bpm", "Delete") });
			result.push_back({ button::square, QCoreApplication::translate("bpm", "Play") });
			result.push_back({ button::confirm, QCoreApplication::translate("bpm", "Load") });
			break;
		case row_trophies:
			result.push_back({ button::square, QCoreApplication::translate("bpm", "Play") });
			result.push_back({ button::confirm, QCoreApplication::translate("bpm", "Trophies") });
			break;
		case row_screenshots:
			result.push_back({ button::square, QCoreApplication::translate("bpm", "Play") });
			result.push_back({ button::confirm, QCoreApplication::translate("bpm", "View") });
			break;
		default:
			result.push_back({ button::square, QCoreApplication::translate("bpm", "Play") });
			result.push_back({ button::confirm, QCoreApplication::translate("bpm", "Select") });
			break;
		}

		result.push_back({ button::cancel, QCoreApplication::translate("bpm", "Back") });
		return result;
	}

	void details_page::paint(QPainter& p, const QSizeF& size)
	{
		const qreal t = ease_out_cubic(m_enter_anim);
		const qreal slide = (1.0 - t) * 40.0;
		game_library& lib = m_window.library();
		const art_mode mode = lib.get_art_mode();

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);

		const qreal art_h = mode == art_mode::icons ? icon_max_height : 640.0;
		const qreal art_w = art_h * lib.art_aspect();
		m_art_rect = QRectF(metrics::margin, 130 + slide, art_w, art_h);

		const QPixmap& back = lib.back_cover(m_game);
		const qreal flip = ease_in_out_cubic(m_flip);

		if (!back.isNull() && flip > 0.0)
		{
			// Squeeze horizontally like a card being turned around
			const qreal squeeze = std::abs(1.0 - 2.0 * flip);
			const QRectF rect(m_art_rect.center().x() - art_w * squeeze / 2, m_art_rect.top(), art_w * squeeze, art_h);

			if (flip >= 0.5)
			{
				const QSizeF bs = back.deviceIndependentSize();
				const qreal bw = art_h * bs.width() / std::max(1.0, bs.height());
				const QRectF back_rect(m_art_rect.left() + (art_w - bw * squeeze) / 2, m_art_rect.top(), bw * squeeze, art_h);
				draw_game_tile(p, back_rect, back, m_game->title, 0.0, tile_style::flat);
			}
			else
			{
				m_window.draw_game_art(p, rect, m_game, 0.0, false);
			}
		}
		else
		{
			m_window.draw_game_art(p, m_art_rect, m_game, 0.0, true);
		}

		const qreal x = m_art_rect.right() + 60;
		const qreal w = size.width() - x - metrics::margin;
		const qreal view_top = 100.0;
		const qreal view_bottom = size.height() - metrics::bottom_bar_height - 16.0;
		qreal y = 130 + slide;

		p.setOpacity(p.opacity() * t);
		p.setClipRect(QRectF(x - 40, view_top - 20, w + 80, view_bottom - view_top + 36), Qt::IntersectClip);
		p.translate(0, -m_scroll);

		// Long titles wrap. Measure them the way they are rendered, so nothing below runs into them.
		const QFont title_font = make_font(54, QFont::Bold);
		const qreal title_h = std::min(200.0, text_height(p, title_font, m_game->title, w));
		p.setFont(title_font);
		p.save();
		p.setClipRect(QRectF(x - 10, y - 10, w + 20, title_h + 20), Qt::IntersectClip);
		draw_text_shadowed(p, QRectF(x, y, w, title_h + 10), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, m_game->title, colors::text);
		p.restore();
		y += title_h + 24;

		// Stats
		QStringList stats;
		if (const QString playtime = game_library::format_playtime(m_game->playtime_ms); !playtime.isEmpty()) stats << playtime;
		stats << game_library::format_last_played(m_game->last_played);

		const QFont stats_font = make_font(21, QFont::DemiBold, 1.2);
		p.setFont(stats_font);
		draw_text_shadowed(p, QRectF(x, y, w, 30), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, stats_font, stats.join(QStringLiteral("  |  ")).toUpper(), w), QColor(215, 222, 232));
		y += 54;

		// Info chips
		{
			const QStringList hidden_tags = m_window.get_gui_settings()->GetValue(settings::details_hidden_tags).toStringList();
			const auto shown = [&hidden_tags](detail_tag tag) { return !hidden_tags.contains(detail_tag_key(tag)); };

			std::vector<std::pair<QString, QImage>> chips;
			if (shown(detail_tag::serial)) chips.emplace_back(m_game->serial, QImage());
			if (const std::string version = m_game->info->GetGameVersion(); shown(detail_tag::version) && !version.empty() && version != "N/A") chips.emplace_back(QCoreApplication::translate("bpm", "Version %0").arg(QString::fromStdString(version)), QImage());

			// Disc or digital
			if (shown(detail_tag::category) && !m_game->info->localized_category.isEmpty())
			{
				QImage icon;
				if (m_game->category == game_category::disc) icon = game_library::badge_icon(QStringLiteral("rom"), colors::text);
				else if (m_game->category == game_category::hdd) icon = game_library::badge_icon(QStringLiteral("psn"), colors::text);
				chips.emplace_back(m_game->info->localized_category, icon);
			}

			if (shown(detail_tag::iso) && m_game->info->is_iso_file) chips.emplace_back(QStringLiteral("ISO"), QImage());
			if (shown(detail_tag::custom_config) && fs::is_file(rpcs3::utils::get_custom_config_path(m_game->info->serial))) chips.emplace_back(QCoreApplication::translate("bpm", "Custom configuration"), QImage());
			if (shown(detail_tag::custom_pad_config) && m_game->info->has_custom_pad_config) chips.emplace_back(QCoreApplication::translate("bpm", "Custom gamepad configuration"), QImage());

			if (shown(detail_tag::collections))
			{
				for (const QString& collection : lib.collections())
				{
					if (lib.in_collection(collection, m_game)) chips.emplace_back(collection, QImage());
				}
			}

			const QFont chip_font = make_font(19, QFont::DemiBold);
			p.setFont(chip_font);

			qreal cx = x;
			const auto chip = [&](const QString& text, const QColor& back_color, const QImage& icon = QImage())
			{
				constexpr qreal icon_h = 22.0;
				const qreal icon_w = icon.isNull() ? 0.0 : icon_h * icon.width() / std::max(1, icon.height());
				const qreal cw = text_width(p, chip_font, text) + 32 + (icon.isNull() ? 0.0 : icon_w + 10);

				if (cx + cw > x + w)
				{
					cx = x;
					y += 48;
				}

				p.setPen(QPen(colors::plate_border, 1.0));
				p.setBrush(back_color);
				p.drawRoundedRect(QRectF(cx, y, cw, 38), 19, 19);
				// Dark text on bright chips (e.g. the yellow "Ingame" status)
				const bool bright = back_color.lightnessF() > 0.6;
				p.setPen(bright ? colors::deepest_midnight : colors::text);

				if (icon.isNull())
				{
					p.drawText(QRectF(cx, y, cw, 38), Qt::AlignCenter | Qt::TextDontClip, text);
				}
				else
				{
					p.drawImage(QRectF(cx + 16, y + (38 - icon_h) / 2, icon_w, icon_h), icon);
					p.drawText(QRectF(cx + 16 + icon_w + 10, y, cw - 32 - icon_w - 10, 38), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, text);
				}

				cx += cw + 12;
			};

			if (shown(detail_tag::compatibility) && !m_game->info->compat.text.isEmpty())
			{
				const QColor c(m_game->info->compat.color);
				chip(m_game->info->compat.text, c.isValid() ? c : colors::midnight);
			}

			// Same as the version column of the regular game list
			if (const QString latest = game_library::update_version(m_game); shown(detail_tag::update) && !latest.isEmpty())
			{
				chip(QCoreApplication::translate("bpm", "Update available: %0").arg(latest), colors::peach);
			}

			// Region of the game
			if (const QString region = game_library::region_code(m_game->serial); shown(detail_tag::region) && !region.isEmpty())
			{
				chip(game_library::region_name(region), colors::midnight, game_library::badge_icon(region));
			}

			if (shown(detail_tag::move) && game_library::supports_move(m_game))
			{
				chip(QCoreApplication::translate("game_list_frame", "PlayStation Move"), colors::midnight, game_library::badge_icon(QStringLiteral("psmove"), colors::text));
			}

			for (const auto& [text, icon] : chips)
			{
				chip(text, colors::midnight, icon);
			}

			y += 80;
		}

		m_row_top[row_actions] = y;

		{
			const QFont action_font = make_font(26, QFont::Bold, 1.5);
			p.setFont(action_font);

			qreal ax = x;
			for (usz i = 0; i < m_actions.size(); i++)
			{
				const bool is_play = i == 0;
				const QString text = m_actions[i].text.toUpper();
				const qreal bw = text_width(p, action_font, text) + (is_play ? 110 : 60);

				if (ax + bw > x + w)
				{
					ax = x;
					y += 96;
				}

				const QRectF rect(ax, y, bw, 76);
				const QColor fg = draw_button_plate(p, rect, i < m_focus.size() ? m_focus[i] : 0.0, m_actions[i].style);
				qreal text_x = rect.left() + 30;

				if (is_play)
				{
					p.setPen(Qt::NoPen);
					p.setBrush(fg);
					const qreal cy = rect.center().y();
					p.drawPolygon(QPolygonF({ QPointF(text_x, cy - 14), QPointF(text_x + 24, cy), QPointF(text_x, cy + 14) }));
					text_x += 50;
				}

				p.setPen(fg);
				p.setFont(action_font);
				p.drawText(QRectF(text_x, rect.top(), rect.right() - text_x - 20, rect.height()), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, text);

				ax += bw + 20;
			}

			y += 120;
		}

		// Savestate
		p.setFont(make_font(19));

		if (!m_game->savestate.empty() && m_savestates->empty())
		{
			draw_text_shadowed(p, QRectF(x, y - 40, w, 30), Qt::AlignLeft | Qt::AlignVCenter,
				QCoreApplication::translate("bpm", "Last savestate: %0").arg(format_date_time(m_game->savestate_time)), QColor(205, 212, 222));
		}

		m_row_bottom[row_actions] = y - 40;

		paint_savestates(p, x, y, w);
		p.save();
		p.setOpacity(p.opacity() * ease_out_cubic(m_trophy_fade));
		paint_trophies(p, x, y, w);
		p.restore();

		p.save();
		p.setOpacity(p.opacity() * ease_out_cubic(m_shot_fade));
		p.translate(0, 16.0 * (1.0 - ease_out_cubic(m_shot_fade)));
		paint_screenshots(p, x, y, w);
		p.restore();

		{
			qreal target = m_scroll_target;

			if (m_row == row_actions || !has_row(m_row))
			{
				target = 0.0;
			}
			else
			{
				if (m_row_bottom[m_row] - target > view_bottom) target = m_row_bottom[m_row] - view_bottom;
				if (m_row_top[m_row] - target < view_top + 20) target = m_row_top[m_row] - view_top - 20;
			}

			m_scroll_target = std::clamp(target, 0.0, std::max(0.0, y - view_bottom));
		}

		p.restore();
	}

	void details_page::paint_trophies(QPainter& p, qreal x, qreal& y, qreal w)
	{
		const trophy_info& info = *m_trophies;

		if (!info.game)
		{
			return;
		}

		const trophy_game& game = *info.game;
		const qreal focus = m_row_focus[row_trophies];
		const int percent = game.total ? static_cast<int>(100 * game.unlocked / game.total) : 0;
		const qreal icon_size = 72.0;
		const QRectF panel(x, y, w, 44 + 22 + icon_size + 28);

		m_row_top[row_trophies] = panel.top();
		m_row_bottom[row_trophies] = panel.bottom();

		draw_button_plate(p, panel, 0.0, button_style::normal, 12.0);

		p.setFont(make_font(20, QFont::Bold, 2.0));
		draw_text_shadowed(p, QRectF(panel.left() + 20, panel.top() + 12, w - 40, 30), Qt::AlignLeft | Qt::AlignVCenter, QCoreApplication::translate("bpm", "Trophies").toUpper(), colors::text);

		const QFont count_font = make_font(20, QFont::DemiBold);
		p.setFont(count_font);
		draw_text_shadowed(p, QRectF(panel.left() + 20, panel.top() + 12, w - 40, 30), Qt::AlignRight | Qt::AlignVCenter,
			QCoreApplication::translate("bpm", "%0 of %1  |  %2%").arg(game.unlocked).arg(game.total).arg(percent), QColor(215, 222, 232));

		const QRectF bar(panel.left() + 20, panel.top() + 50, w - 40, 8);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255, 40));
		p.drawRoundedRect(bar, 4, 4);
		p.setBrush(percent == 100 ? QColor(190, 215, 240) : colors::blueberry);
		p.drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width() * percent / 100.0, bar.height()), 4, 4);

		const qreal icons_y = bar.bottom() + 16;

		if (info.recent.empty())
		{
			p.setFont(make_font(20));
			draw_text_shadowed(p, QRectF(panel.left() + 20, icons_y, w - 40, icon_size), Qt::AlignLeft | Qt::AlignVCenter, QCoreApplication::translate("bpm", "No trophies earned yet."), colors::text_dim);
		}
		else
		{
			qreal ix = panel.left() + 20;

			for (const recent_trophy& trophy : info.recent)
			{
				if (ix + icon_size > panel.right() - 20)
				{
					break;
				}

				const QRectF rect(ix, icons_y, icon_size, icon_size);
				QPainterPath clip;
				clip.addRoundedRect(rect, 8, 8);
				p.save();
				p.setClipPath(clip, Qt::IntersectClip);
				p.fillRect(rect, QColor(0, 0, 0, 80));
				if (!trophy.icon.isNull()) p.drawImage(rect, trophy.icon);
				p.restore();
				ix += icon_size + 12;
			}

			if (const QString& newest = info.recent.front().name; !newest.isEmpty() && ix < panel.right() - 200)
			{
				const QFont name_font = make_font(19, QFont::DemiBold);
				const qreal name_w = panel.right() - 20 - ix - 8;
				p.setFont(make_font(16, QFont::Bold, 1.0));
				draw_text_shadowed(p, QRectF(ix + 8, icons_y + 6, name_w, 26), Qt::AlignLeft | Qt::AlignVCenter, QCoreApplication::translate("bpm", "Latest").toUpper(), colors::text_dim);
				p.setFont(name_font);
				draw_text_shadowed(p, QRectF(ix + 8, icons_y + 32, name_w, 32), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, name_font, newest, name_w), colors::text);
			}
		}

		if (focus > 0.0)
		{
			QColor ring = colors::focus;
			ring.setAlphaF(static_cast<float>(focus));
			p.setPen(QPen(ring, 4.0));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(panel.adjusted(-3, -3, 3, 3), 14, 14);
		}

		y = panel.bottom() + 36;
	}

	void details_page::paint_screenshots(QPainter& p, qreal x, qreal& y, qreal w)
	{
		if (!has_row(row_screenshots))
		{
			return;
		}

		m_row_top[row_screenshots] = y;

		p.setFont(make_font(20, QFont::Bold, 2.0));
		draw_text_shadowed(p, QRectF(x, y, w, 30), Qt::AlignLeft | Qt::AlignVCenter, (QCoreApplication::translate("bpm", "Screenshots") + QStringLiteral("  |  ") + QString::number(m_screenshots->size())).toUpper(), colors::text);
		y += 44;

		const qreal shot_h = 150.0;
		qreal sx = x;

		for (usz i = 0; i < m_screenshots->size(); i++)
		{
			const QImage& shot = (*m_screenshots)[i].thumbnail;

			if (shot.isNull())
			{
				break;
			}

			const qreal shot_w = shot_h * shot.width() / std::max(1, shot.height());

			if (sx + shot_w > x + w)
			{
				break;
			}

			const qreal focus = i < m_shot_focus.size() ? m_shot_focus[i] : 0.0;
			const QRectF rect(sx, y, shot_w, shot_h);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(0, 0, 0, 120));
			p.drawRoundedRect(rect.translated(0, 4), 8, 8);

			QPainterPath clip;
			clip.addRoundedRect(rect, 8, 8);
			p.save();
			p.setClipPath(clip, Qt::IntersectClip);
			p.drawImage(rect, shot);
			p.restore();

			p.setPen(QPen(colors::plate_border, 1.5));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(rect, 8, 8);

			if (focus > 0.0)
			{
				QColor ring = colors::focus;
				ring.setAlphaF(static_cast<float>(focus));
				p.setPen(QPen(ring, 4.0));
				p.drawRoundedRect(rect.adjusted(-3, -3, 3, 3), 10, 10);
			}

			sx += shot_w + 16;
		}

		y += shot_h + 30;
		m_row_bottom[row_screenshots] = y - 20;
	}

	void details_page::paint_savestates(QPainter& p, qreal x, qreal& y, qreal w)
	{
		if (m_savestates->empty())
		{
			return;
		}

		m_row_top[row_savestates] = y;

		p.setFont(make_font(20, QFont::Bold, 2.0));
		draw_text_shadowed(p, QRectF(x, y, w, 30), Qt::AlignLeft | Qt::AlignVCenter, (QCoreApplication::translate("bpm", "Savestates") + QStringLiteral("  |  ") + QString::number(m_savestates->size())).toUpper(), colors::text);
		y += 44;

		constexpr qreal card_h = 150.0;
		constexpr qreal card_w = card_h * 16.0 / 9.0;
		constexpr qreal gap = 16.0;
		const qreal pitch = card_w + gap;

		// Keep the selected savestate visible
		const qreal sel_x = m_save_selected * pitch;
		qreal target = m_save_scroll_target;
		if (sel_x - target < 0) target = sel_x;
		if (sel_x + card_w - target > w) target = sel_x + card_w - w;
		m_save_scroll_target = std::clamp(target, 0.0, std::max(0.0, m_savestates->size() * pitch - gap - w));

		game_library& lib = m_window.library();
		const QPixmap fallback = lib.background(m_game);
		const QFont date_font = make_font(17, QFont::DemiBold);
		const QFont chip_font = make_font(14, QFont::Bold, 1.0);

		p.save();
		p.setClipRect(QRectF(x - 14, y - 14, w + 28, card_h + 28), Qt::IntersectClip);

		for (usz i = 0; i < m_savestates->size(); i++)
		{
			const qreal cx = x + i * pitch - m_save_scroll;

			if (cx + card_w < x - 20 || cx > x + w + 20)
			{
				continue;
			}

			const savestate_entry& entry = (*m_savestates)[i];
			const qreal focus = i < m_save_focus.size() ? m_save_focus[i] : 0.0;
			const qreal grow = 8.0 * focus;
			const QRectF rect(cx - grow / 2, y - grow / 2, card_w + grow, card_h + grow);

			if (i == m_save_selected)
			{
				m_save_rect = rect.translated(0, -m_scroll);
			}

			p.save();
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(0, 0, 0, 120));
			p.drawRoundedRect(rect.translated(0, 4), 8, 8);

			QPainterPath clip;
			clip.addRoundedRect(rect, 8, 8);
			p.setClipPath(clip, Qt::IntersectClip);
			p.fillRect(rect, colors::deep_midnight);

			if (!entry.preview.isNull())
			{
				draw_pixmap_cover(p, rect, QPixmap::fromImage(entry.preview));
			}
			else if (!fallback.isNull())
			{
				p.setOpacity(p.opacity() * 0.45);
				draw_pixmap_cover(p, rect, fallback);
				p.setOpacity(1.0);
			}

			if (!entry.compatible)
			{
				p.fillRect(rect, QColor(0, 0, 0, 140));
			}

			QLinearGradient shade(rect.topLeft(), rect.bottomLeft());
			shade.setColorAt(0.5, QColor(0, 0, 0, 0));
			shade.setColorAt(1.0, QColor(0, 0, 0, 210));
			p.fillRect(rect, shade);

			p.setFont(date_font);
			draw_text_shadowed(p, QRectF(rect.left() + 12, rect.bottom() - 38, rect.width() - 24, 30), Qt::AlignLeft | Qt::AlignVCenter,
				elide_text(p, date_font, entry.time.isValid() ? format_date_time(entry.time) : QString(), rect.width() - 24), colors::text);

			if (!entry.compatible || i == 0)
			{
				const QString text = (entry.compatible ? QCoreApplication::translate("bpm", "Newest") : QCoreApplication::translate("bpm", "Incompatible")).toUpper();
				const qreal tw = text_width(p, chip_font, text) + 18;
				const QRectF chip(rect.left() + 10, rect.top() + 10, tw, 24);
				p.setPen(Qt::NoPen);
				p.setBrush(entry.compatible ? colors::deep_purple : colors::peach);
				p.drawRoundedRect(chip, 12, 12);
				p.setFont(chip_font);
				p.setPen(entry.compatible ? colors::text : colors::deepest_midnight);
				p.drawText(chip, Qt::AlignCenter | Qt::TextDontClip, text);
			}

			p.restore();

			p.setPen(QPen(colors::plate_border, 1.5));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(rect, 8, 8);

			if (focus > 0.0)
			{
				QColor ring = colors::focus;
				ring.setAlphaF(static_cast<float>(focus));
				p.setPen(QPen(ring, 4.0));
				p.drawRoundedRect(rect.adjusted(-3, -3, 3, 3), 10, 10);
			}
		}

		p.restore();
		y += card_h + 40;
		m_row_bottom[row_savestates] = y - 26;
	}
}
