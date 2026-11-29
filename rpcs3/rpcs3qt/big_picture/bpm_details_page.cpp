#include "stdafx.h"
#include "bpm_details_page.h"
#include "bpm_option_pages.h"
#include "bpm_window.h"

#include "Emu/system_utils.hpp"
#include "Utilities/File.h"

#include <QCoreApplication>
#include <QFontMetricsF>
#include <QDir>
#include <QFutureWatcher>
#include <QPainter>
#include <QPainterPath>
#include <QtConcurrent>

#include <algorithm>

namespace bpm
{
	static QString tr_bpm(const char* text)
	{
		return QCoreApplication::translate("bpm", text);
	}

	details_page::details_page(window& win, game_ptr game)
		: page(win)
		, m_game(std::move(game))
	{
		build_actions();
		load_screenshots();
	}

	void details_page::load_screenshots()
	{
		auto* watcher = new QFutureWatcher<std::vector<QImage>>(&m_window);
		QObject::connect(watcher, &QFutureWatcher<std::vector<QImage>>::finished, &m_window, [watcher, alive = m_alive, shots = m_screenshots]()
		{
			watcher->deleteLater();

			if (*alive)
			{
				*shots = watcher->result();
			}
		});

		watcher->setFuture(QtConcurrent::run([dir = QString::fromStdString(rpcs3::utils::get_screenshots_dir(m_game->info->serial))]()
		{
			std::vector<QImage> result;

			const QFileInfoList files = QDir(dir).entryInfoList({ QStringLiteral("*.png"), QStringLiteral("*.jpg") }, QDir::Files, QDir::Time);

			for (const QFileInfo& file : files)
			{
				if (result.size() >= 6) break;

				if (QImage image(file.absoluteFilePath()); !image.isNull())
				{
					result.push_back(image.scaledToHeight(240, Qt::SmoothTransformation));
				}
			}

			return result;
		}));
	}

	void details_page::build_actions()
	{
		m_actions.clear();
		m_actions.push_back({ tr_bpm("Play"), [this]() { m_window.launch_game(m_game, m_art_rect); }, button_style::primary });

		if (!m_game->savestate.empty())
		{
			m_actions.push_back({ tr_bpm("Resume"), [this]() { m_window.launch_game(m_game, m_art_rect, cfg_mode::custom, m_game->savestate); } });
		}

		// Works like the context menu of the regular game list
		m_actions.push_back({ tr_bpm("Settings"), [this]() { m_window.push_page(make_game_options_page(m_window, m_game)); } });
		m_actions.push_back({ tr_bpm("Patches"), [this]() { m_window.push_page(make_patches_page(m_window, m_game)); } });
		m_actions.push_back({ tr_bpm("Collections"), [this]() { m_window.push_page(make_collections_page(m_window, m_game)); } });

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
			m_focus[i] = approach(m_focus[i], i == m_selected ? 1.0 : 0.0, dt, 20.0);
		}
	}

	void details_page::on_button(button btn, bool is_repeat)
	{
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
		case button::square:
			m_actions[0].run();
			break;
		case button::select:
			if (!is_repeat && !m_window.library().back_cover(m_game).isNull())
			{
				m_show_back = !m_show_back;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::cancel:
			m_window.pop_page();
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
			result.push_back({ button::select, m_show_back ? tr_bpm("Front cover") : tr_bpm("Back cover") });
		}

		result.push_back({ button::square, tr_bpm("Play") });
		result.push_back({ button::confirm, tr_bpm("Select") });
		result.push_back({ button::cancel, tr_bpm("Back") });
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

		// Title and information on the right
		const qreal x = m_art_rect.right() + 60;
		const qreal w = size.width() - x - metrics::margin;
		qreal y = 130 + slide;

		p.setOpacity(p.opacity() * t);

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
			QStringList chips;
			chips << m_game->serial;
			if (const std::string version = m_game->info->GetGameVersion(); !version.empty() && version != "N/A") chips << tr_bpm("Version %0").arg(QString::fromStdString(version));
			if (!m_game->info->localized_category.isEmpty()) chips << m_game->info->localized_category;
			if (m_game->info->is_iso_file) chips << QStringLiteral("ISO");
			if (fs::is_file(rpcs3::utils::get_custom_config_path(m_game->info->serial))) chips << tr_bpm("Custom configuration");
			if (m_game->info->has_custom_pad_config) chips << tr_bpm("Custom gamepad configuration");

			for (const QString& collection : lib.collections())
			{
				if (lib.in_collection(collection, m_game)) chips << collection;
			}

			const QFont chip_font = make_font(19, QFont::DemiBold);
			p.setFont(chip_font);

			qreal cx = x;
			const auto chip = [&](const QString& text, const QColor& back_color)
			{
				const qreal cw = text_width(p, chip_font, text) + 32;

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
				p.drawText(QRectF(cx, y, cw, 38), Qt::AlignCenter | Qt::TextDontClip, text);
				cx += cw + 12;
			};

			if (!m_game->info->compat.text.isEmpty())
			{
				const QColor c(m_game->info->compat.color);
				chip(m_game->info->compat.text, c.isValid() ? c : colors::midnight);
			}

			// Same as the version column of the regular game list
			if (const QString latest = game_library::update_version(m_game); !latest.isEmpty())
			{
				chip(tr_bpm("Update available: %0").arg(latest), colors::peach);
			}

			for (const QString& text : chips)
			{
				chip(text, colors::midnight);
			}

			y += 80;
		}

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

		if (!m_game->savestate.empty())
		{
			draw_text_shadowed(p, QRectF(x, y - 40, w, 30), Qt::AlignLeft | Qt::AlignVCenter,
				tr_bpm("Last savestate: %0").arg(QLocale().toString(m_game->savestate_time, QLocale::ShortFormat)), QColor(205, 212, 222));
		}

		// Screenshots
		if (!m_screenshots->empty())
		{
			p.setFont(make_font(20, QFont::Bold, 2.0));
			draw_text_shadowed(p, QRectF(x, y, w, 30), Qt::AlignLeft | Qt::AlignVCenter, tr_bpm("Screenshots").toUpper(), colors::text);
			y += 44;

			const qreal shot_h = 150.0;
			qreal sx = x;

			for (const QImage& shot : *m_screenshots)
			{
				const qreal shot_w = shot_h * shot.width() / std::max(1, shot.height());

				if (sx + shot_w > x + w)
				{
					break;
				}

				const QRectF rect(sx, y, shot_w, shot_h);
				p.setPen(Qt::NoPen);
				p.setBrush(QColor(0, 0, 0, 120));
				p.drawRoundedRect(rect.translated(0, 4), 8, 8);

				QPainterPath clip;
				clip.addRoundedRect(rect, 8, 8);
				p.save();
				p.setClipPath(clip);
				p.drawImage(rect, shot);
				p.restore();

				p.setPen(QPen(colors::plate_border, 1.5));
				p.setBrush(Qt::NoBrush);
				p.drawRoundedRect(rect, 8, 8);

				sx += shot_w + 16;
			}
		}

		p.restore();
	}
}
