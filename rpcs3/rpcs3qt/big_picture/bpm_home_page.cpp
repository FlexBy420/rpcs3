#include "stdafx.h"
#include "bpm_home_page.h"
#include "bpm_details_page.h"
#include "bpm_main_page.h"
#include "bpm_option_pages.h"
#include "bpm_window.h"

#include <QCoreApplication>
#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace bpm
{
	static QString tr_bpm(const char* text)
	{
		return QCoreApplication::translate("bpm", text);
	}

	static constexpr qreal hero_art_h = 330.0;
	static constexpr qreal hero_button_h = 70.0;
	static constexpr qreal card_w = 440.0;

	// The XMB waits a moment before it shows the background picture of the focused game
	static constexpr double backdrop_delay = 0.5;

	static QString format_saved(const QDateTime& time)
	{
		const qint64 secs = time.secsTo(QDateTime::currentDateTime());

		if (secs < 60) return tr_bpm("Saved just now");
		if (secs < 3600) return tr_bpm("Saved %0 min ago").arg(secs / 60);
		if (secs < 86400) return tr_bpm("Saved %0 h ago").arg(secs / 3600);
		if (secs < 86400 * 14) return tr_bpm("Saved %0 days ago").arg(secs / 86400);
		return tr_bpm("Saved %0").arg(QLocale().toString(time.date(), QLocale::ShortFormat));
	}

	home_page::home_page(window& win)
		: page(win)
		, m_grid(win)
	{
		on_library_changed();
	}

	void home_page::on_enter()
	{
		m_enter_anim = 0.0;
	}

	void home_page::on_library_changed()
	{
		const game_library& lib = m_window.library();
		const std::vector<game_ptr>& recent = lib.recent();

		m_hero = recent.empty() ? nullptr : recent.front();
		m_resume = lib.latest_savestate();

		// The whole library below, most recently played first
		m_grid.set_games(recent);

		rebuild_actions();
	}

	void home_page::rebuild_actions()
	{
		const hero_action previous = m_action < m_actions.size() ? m_actions[m_action] : hero_action::play;

		m_actions.clear();

		if (m_hero)
		{
			m_actions.push_back(hero_action::play);

			if (!m_hero->savestate.empty())
			{
				m_actions.push_back(hero_action::resume);
			}

			m_actions.push_back(hero_action::details);
		}

		if (m_resume)
		{
			m_actions.push_back(hero_action::quick_resume);
		}

		m_action = 0;
		for (usz i = 0; i < m_actions.size(); i++)
		{
			if (m_actions[i] == previous) m_action = i;
		}

		m_action_focus.assign(m_actions.size(), 0.0);

		if (m_actions.empty())
		{
			m_in_grid = !m_grid.games().empty();
		}
	}

	game_ptr home_page::focused_game() const
	{
		if (m_in_grid)
		{
			return m_grid.selected_game();
		}

		if (m_action < m_actions.size() && m_actions[m_action] == hero_action::quick_resume)
		{
			return m_resume;
		}

		return m_hero;
	}

	QPixmap home_page::backdrop() const
	{
		if (m_selection_time < backdrop_delay)
		{
			return {};
		}

		if (const game_ptr game = focused_game())
		{
			return m_window.library().background(game);
		}

		return {};
	}

	qreal home_page::backdrop_dim() const
	{
		return m_in_grid ? 0.6 : 0.35;
	}

	void home_page::run_action(hero_action action)
	{
		switch (action)
		{
		case hero_action::play:
			m_window.launch_game(m_hero, m_hero_art_rect);
			break;
		case hero_action::resume:
			m_window.launch_game(m_hero, m_hero_art_rect, cfg_mode::custom, m_hero->savestate);
			break;
		case hero_action::details:
			play_ui_sound(ui_sound::accept);
			m_window.push_page(std::make_unique<details_page>(m_window, m_hero));
			break;
		case hero_action::quick_resume:
			if (m_resume)
			{
				m_window.launch_game(m_resume, m_resume_rect, cfg_mode::custom, m_resume->savestate);
			}
			break;
		}
	}

	void home_page::on_button(button btn, bool is_repeat)
	{
		const game_ptr before = focused_game();

		if (m_in_grid)
		{
			if (m_grid.on_button(btn))
			{
				if (focused_game() != before) m_selection_time = 0.0;
				return;
			}

			switch (btn)
			{
			case button::up:
				if (!m_actions.empty())
				{
					m_in_grid = false;
					play_ui_sound(ui_sound::cursor);
					if (focused_game() != before) m_selection_time = 0.0;
				}
				return;
			case button::confirm:
				if (const game_ptr game = m_grid.selected_game())
				{
					play_ui_sound(ui_sound::accept);
					m_window.push_page(std::make_unique<details_page>(m_window, game));
				}
				return;
			case button::square:
				if (const game_ptr game = m_grid.selected_game())
				{
					m_window.launch_game(game, m_grid.selected_rect());
				}
				return;
			case button::triangle:
				if (const game_ptr game = m_grid.selected_game(); game && !is_repeat)
				{
					play_ui_sound(ui_sound::accept);
					m_window.push_page(make_game_options_page(m_window, game));
				}
				return;
			default:
				return;
			}
		}

		switch (btn)
		{
		case button::left:
			if (m_action > 0)
			{
				m_action--;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::right:
			if (m_action + 1 < m_actions.size())
			{
				m_action++;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::down:
			if (!m_grid.games().empty())
			{
				m_in_grid = true;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::confirm:
			if (m_action < m_actions.size())
			{
				run_action(m_actions[m_action]);
			}
			break;
		case button::square:
			if (m_hero)
			{
				m_window.launch_game(m_hero, m_hero_art_rect);
			}
			break;
		case button::triangle:
			if (const game_ptr game = focused_game(); game && !is_repeat)
			{
				play_ui_sound(ui_sound::accept);
				m_window.push_page(make_game_options_page(m_window, game));
			}
			break;
		default:
			break;
		}

		// Only load another background if another game got the focus
		if (focused_game() != before)
		{
			m_selection_time = 0.0;
		}
	}

	std::vector<hint> home_page::hints() const
	{
		std::vector<hint> result;

		if (focused_game())
		{
			result.push_back({ button::triangle, tr_bpm("Options") });
			result.push_back({ button::square, tr_bpm("Play") });
			result.push_back({ button::confirm, m_in_grid ? tr_bpm("Details") : tr_bpm("Select") });
		}

		return result;
	}

	void home_page::update(double dt)
	{
		m_enter_anim = approach(m_enter_anim, 1.0, dt, 8.0);
		m_selection_time += dt;
		m_grid.update(dt);
		m_scroll = approach(m_scroll, m_scroll_target, dt, 12.0);

		for (usz i = 0; i < m_action_focus.size(); i++)
		{
			m_action_focus[i] = approach(m_action_focus[i], !m_in_grid && i == m_action ? 1.0 : 0.0, dt, 18.0);
		}
	}

	void home_page::paint(QPainter& p, const QSizeF& size)
	{
		if (!m_hero && m_grid.games().empty())
		{
			paint_empty(p, size);
			return;
		}

		const qreal hero_top = main_page::content_top + 20.0;
		const qreal grid_header_y = hero_top + hero_height() + 28 + hero_button_h + 46;
		const qreal grid_top = grid_header_y + 50;
		const qreal view_bottom = size.height() - metrics::bottom_bar_height - 16;

		m_grid.layout(size.width() - 2 * metrics::margin, m_window.library().get_art_mode() == art_mode::icons ? 270.0 : 190.0);

		// Scroll the hero away while browsing the library
		if (m_in_grid)
		{
			const qreal row_y = grid_top + m_grid.selected_row_y();
			qreal target = m_scroll_target;
			const qreal min_visible = main_page::content_top + 70.0;
			if (row_y - target < min_visible) target = row_y - min_visible;
			if (row_y + m_grid.pitch() - target > view_bottom) target = row_y + m_grid.pitch() - view_bottom;
			m_scroll_target = std::max(0.0, target);
		}
		else
		{
			m_scroll_target = 0.0;
		}

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setClipRect(QRectF(0, main_page::content_top - 10, size.width(), view_bottom - main_page::content_top + 26));
		p.translate(0, -m_scroll);

		paint_hero(p, size, hero_top);

		// Library
		p.setFont(make_font(20, QFont::Bold, 2.0));
		draw_text_shadowed(p, QRectF(metrics::margin, grid_header_y, 800, 36), Qt::AlignLeft | Qt::AlignVCenter,
			(tr_bpm("Library") + QStringLiteral("  |  ") + tr_bpm("%0 games").arg(m_grid.games().size())).toUpper(), QColor(220, 226, 234));

		m_grid.paint(p, QPointF(metrics::margin, grid_top), main_page::content_top + m_scroll, view_bottom + m_scroll, m_in_grid);

		p.restore();
	}

	qreal home_page::hero_height() const
	{
		return m_window.library().get_art_mode() == art_mode::icons ? icon_max_height : hero_art_h;
	}

	void home_page::paint_hero(QPainter& p, const QSizeF& size, qreal top)
	{
		if (!m_hero)
		{
			return;
		}

		game_library& lib = m_window.library();
		const qreal t = ease_out_cubic(m_enter_anim);
		const qreal slide = (1.0 - t) * 30.0;

		const qreal art_h = hero_height();
		const qreal art_w = art_h * lib.art_aspect();
		m_hero_art_rect = QRectF(metrics::margin, top + slide, art_w, art_h);
		m_window.draw_game_art(p, m_hero_art_rect, m_hero, 0.0, !m_in_grid && focused_game() == m_hero);

		const bool has_card = !!m_resume;
		const qreal card_left = size.width() - metrics::margin - card_w;
		const qreal info_x = m_hero_art_rect.right() + 44;
		const qreal info_w = (has_card ? card_left - 40 : size.width() - metrics::margin) - info_x;
		qreal y = top + slide;

		p.save();
		p.setOpacity(p.opacity() * t);

		p.setFont(make_font(18, QFont::Bold, 2.0));
		draw_text_shadowed(p, QRectF(info_x, y, info_w, 30), Qt::AlignLeft | Qt::AlignVCenter, m_hero->last_played.isValid() ? tr_bpm("Continue playing").toUpper() : tr_bpm("Featured").toUpper(), colors::accent.lighter(140));
		y += 40;

		// Only show the name if there is no artwork that already shows it
		const bool has_art = !lib.icon(m_hero).isNull();
		if (!has_art)
		{
			const QFont title_font = make_font(48, QFont::Bold);
			const qreal title_h = std::min(130.0, text_height(p, title_font, m_hero->title, info_w));
			p.setFont(title_font);
			p.save();
			p.setClipRect(QRectF(info_x - 10, y - 10, info_w + 20, title_h + 20), Qt::IntersectClip);
			draw_text_shadowed(p, QRectF(info_x, y, info_w, title_h + 10), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, m_hero->title, colors::text);
			p.restore();
			y += title_h + 16;
		}

		QStringList stats;
		if (const QString playtime = game_library::format_playtime(m_hero->playtime_ms); !playtime.isEmpty()) stats << playtime;
		stats << game_library::format_last_played(m_hero->last_played);

		const QFont stats_font = make_font(24, QFont::DemiBold);
		p.setFont(stats_font);
		draw_text_shadowed(p, QRectF(info_x, y, info_w, 34), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, stats_font, stats.join(QStringLiteral("  |  ")), info_w), colors::text);
		y += 44;

		p.setFont(make_font(20));
		draw_text_shadowed(p, QRectF(info_x, y, info_w, 30), Qt::AlignLeft | Qt::AlignVCenter, m_hero->serial + QStringLiteral("  |  ") + m_hero->info->localized_category, QColor(205, 212, 222));
		y += 36;

		if (!m_hero->savestate.empty())
		{
			draw_text_shadowed(p, QRectF(info_x, y, info_w, 30), Qt::AlignLeft | Qt::AlignVCenter, format_saved(m_hero->savestate_time), QColor(205, 212, 222));
		}

		p.restore();

		// Buttons below the artwork
		const QFont button_font = make_font(24, QFont::Bold, 1.2);
		p.setFont(button_font);
		qreal bx = metrics::margin;
		const qreal by = m_hero_art_rect.bottom() + 28;

		for (usz i = 0; i < m_actions.size(); i++)
		{
			QString text;
			button_style style = button_style::normal;

			switch (m_actions[i])
			{
			case hero_action::play: text = tr_bpm("Play"); style = button_style::primary; break;
			case hero_action::resume: text = tr_bpm("Resume"); break;
			case hero_action::details: text = tr_bpm("Details"); break;
			case hero_action::quick_resume: continue; // Painted as a card
			}

			text = text.toUpper();
			const bool is_play = m_actions[i] == hero_action::play;
			const qreal bw = text_width(p, button_font, text) + (is_play ? 110 : 64);
			const QRectF rect(bx, by, bw, hero_button_h);
			const QColor fg = draw_button_plate(p, rect, m_action_focus.size() > i ? m_action_focus[i] : 0.0, style);

			qreal text_x = rect.left() + 32;

			if (is_play)
			{
				p.setPen(Qt::NoPen);
				p.setBrush(fg);
				const qreal cy = rect.center().y();
				p.drawPolygon(QPolygonF({ QPointF(text_x, cy - 13), QPointF(text_x + 22, cy), QPointF(text_x, cy + 13) }));
				text_x += 46;
			}

			p.setPen(fg);
			p.setFont(button_font);
			p.drawText(QRectF(text_x, rect.top(), rect.right() - text_x - 20, rect.height()), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, text);
			bx += bw + 18;
		}

		// Quick resume card
		if (has_card)
		{
			qreal focus = 0.0;
			for (usz i = 0; i < m_actions.size(); i++)
			{
				if (m_actions[i] == hero_action::quick_resume && i < m_action_focus.size()) focus = m_action_focus[i];
			}

			m_resume_rect = QRectF(card_left, top + slide, card_w, hero_height() + 28 + hero_button_h);
			paint_quick_resume(p, m_resume_rect, focus);
		}
	}

	void home_page::paint_quick_resume(QPainter& p, const QRectF& rect, qreal focus)
	{
		game_library& lib = m_window.library();

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);

		// Lift and frame like the buttons
		draw_button_plate(p, rect, 0.0, button_style::normal, 14.0);

		QPainterPath clip;
		clip.addRoundedRect(rect, 14, 14);
		p.setClipPath(clip);

		if (const QPixmap bg = lib.background(m_resume); !bg.isNull())
		{
			p.setOpacity(p.opacity() * 0.85);
			draw_pixmap_cover(p, rect, bg);
			p.setOpacity(1.0);
		}

		QLinearGradient shade(rect.topLeft(), rect.bottomLeft());
		shade.setColorAt(0.0, QColor(0, 0, 0, 120));
		shade.setColorAt(0.45, QColor(0, 0, 0, 40));
		shade.setColorAt(1.0, QColor(0, 0, 0, 220));
		p.fillRect(rect, shade);

		p.setClipping(false);

		p.setFont(make_font(18, QFont::Bold, 2.0));
		draw_text_shadowed(p, QRectF(rect.left() + 24, rect.top() + 18, rect.width() - 48, 28), Qt::AlignLeft | Qt::AlignVCenter, tr_bpm("Quick Resume").toUpper(), colors::text);

		// Small "rewind" mark
		{
			const QPointF c(rect.right() - 40, rect.top() + 32);
			p.setPen(Qt::NoPen);
			p.setBrush(colors::text);
			p.drawPolygon(QPolygonF({ QPointF(c.x() + 2, c.y() - 10), QPointF(c.x() - 10, c.y()), QPointF(c.x() + 2, c.y() + 10) }));
			p.drawPolygon(QPolygonF({ QPointF(c.x() + 14, c.y() - 10), QPointF(c.x() + 2, c.y()), QPointF(c.x() + 14, c.y() + 10) }));
		}

		const QPixmap icon = lib.icon(m_resume);
		qreal text_y = rect.bottom() - 60;

		if (!icon.isNull())
		{
			const QRectF icon_rect(rect.left() + 24, rect.bottom() - 70 - 120, 218, 120);
			draw_pixmap_cover(p, icon_rect, icon);
		}
		else
		{
			p.setFont(make_font(28, QFont::Bold));
			draw_text_shadowed(p, QRectF(rect.left() + 24, rect.bottom() - 110, rect.width() - 48, 40), Qt::AlignLeft | Qt::AlignVCenter,
				elide_text(p, p.font(), m_resume->title, rect.width() - 48), colors::text);
		}

		p.setFont(make_font(21, QFont::DemiBold));
		draw_text_shadowed(p, QRectF(rect.left() + 24, text_y, rect.width() - 48, 40), Qt::AlignLeft | Qt::AlignVCenter, format_saved(m_resume->savestate_time), colors::text);

		p.restore();

		// Focus frame on top
		if (focus > 0.0)
		{
			p.save();
			p.setRenderHint(QPainter::Antialiasing, true);
			QColor ring = colors::focus;
			ring.setAlphaF(static_cast<float>(focus));
			p.setPen(QPen(ring, 4.0));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(rect.adjusted(-3, -3, 3, 3), 16, 16);
			QColor glow = colors::accent.lighter(130);
			glow.setAlphaF(static_cast<float>(focus * 0.8));
			p.setPen(QPen(glow, 3.0));
			p.drawRoundedRect(rect.adjusted(-9, -9, 9, 9), 20, 20);
			p.restore();
		}
	}

	void home_page::paint_empty(QPainter& p, const QSizeF& size)
	{
		const bool loading = m_window.library().is_loading();

		p.save();
		p.setFont(make_font(34, QFont::DemiBold));

		const QRectF rect(0, size.height() / 2 - 80, size.width(), 60);
		draw_text_shadowed(p, rect, Qt::AlignCenter, loading ? tr_bpm("Loading games...") : tr_bpm("No games found"), colors::text);

		if (!loading)
		{
			p.setFont(make_font(22));
			draw_text_shadowed(p, rect.translated(0, 60), Qt::AlignCenter, tr_bpm("Add games to the game list in the regular RPCS3 window to see them here."), colors::text_dim);
		}

		p.restore();
	}
}
