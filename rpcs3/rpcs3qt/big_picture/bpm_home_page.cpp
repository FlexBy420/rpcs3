#include "stdafx.h"
#include "bpm_home_page.h"
#include "bpm_details_page.h"
#include "bpm_main_page.h"
#include "bpm_option_pages.h"
#include "bpm_window.h"

#include <QCoreApplication>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace bpm
{
	static QString tr_bpm(const char* text)
	{
		return QCoreApplication::translate("bpm", text);
	}

	static constexpr qreal cover_shelf_h = 300.0;
	static constexpr qreal save_card_w = 420.0;
	static constexpr qreal save_card_h = 236.0;
	static constexpr qreal shelf_gap = 28.0;
	static constexpr qreal header_h = 50.0;
	static constexpr qreal info_h = 86.0;
	static constexpr usz max_recent = 20;

	// The XMB waits a moment before it shows the background picture of the focused game
	static constexpr double backdrop_delay = 0.5;

	static QString format_saved(const QDateTime& time)
	{
		const qint64 secs = time.secsTo(QDateTime::currentDateTime());

		if (secs < 60) return tr_bpm("Saved just now");
		if (secs < 3600) return tr_bpm("Saved %0 min ago").arg(secs / 60);
		if (secs < 86400) return tr_bpm("Saved %0 h ago").arg(secs / 3600);
		if (secs < 86400 * 14) return tr_bpm("Saved %0 days ago").arg(secs / 86400);
		return tr_bpm("Saved %0").arg(format_date(time.date()));
	}

	home_page::home_page(window& win)
		: page(win)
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

		const auto assign = [](shelf& s, std::vector<game_ptr> games)
		{
			const game_ptr previous = s.selected < s.games.size() ? s.games[s.selected] : nullptr;

			s.games = std::move(games);
			s.selected = 0;

			for (usz i = 0; i < s.games.size(); i++)
			{
				if (s.games[i] == previous) s.selected = i;
			}

			s.focus.assign(s.games.size(), 0.0);
		};

		// Recently played games, newest first
		std::vector<game_ptr> played;

		for (const game_ptr& game : recent)
		{
			if (played.size() >= max_recent) break;
			if (game->last_played.isValid()) played.push_back(game);
		}

		m_recent_is_fallback = played.empty();

		if (m_recent_is_fallback)
		{
			played.assign(recent.begin(), recent.begin() + std::min(recent.size(), max_recent));
		}

		assign(m_shelves[shelf_recent], std::move(played));

		// Savestates, newest first
		std::vector<game_ptr> saves;

		for (const game_ptr& game : recent)
		{
			if (!game->savestate.empty()) saves.push_back(game);
		}

		std::stable_sort(saves.begin(), saves.end(), [](const game_ptr& a, const game_ptr& b) { return a->savestate_time > b->savestate_time; });
		assign(m_shelves[shelf_saves], std::move(saves));

		if (m_shelves[m_row].games.empty())
		{
			for (usz i = 0; i < shelf_count; i++)
			{
				if (!m_shelves[i].games.empty())
				{
					m_row = i;
					break;
				}
			}
		}
	}

	game_ptr home_page::focused_game() const
	{
		const shelf& s = m_shelves[m_row];
		return s.selected < s.games.size() ? s.games[s.selected] : nullptr;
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
		return 0.45;
	}

	QSizeF home_page::tile_size(usz id) const
	{
		if (id == shelf_saves)
		{
			return { save_card_w, save_card_h };
		}

		const game_library& lib = m_window.library();

		if (lib.get_art_mode() == art_mode::icons)
		{
			return { icon_max_width, icon_max_height };
		}

		return { cover_shelf_h * lib.art_aspect(), cover_shelf_h };
	}

	void home_page::select_row(usz row)
	{
		if (row == m_row || row >= shelf_count || m_shelves[row].games.empty())
		{
			return;
		}

		m_row = row;
		play_ui_sound(ui_sound::cursor);
	}

	void home_page::on_button(button btn, bool is_repeat)
	{
		const game_ptr before = focused_game();
		shelf& s = m_shelves[m_row];

		switch (btn)
		{
		case button::left:
			if (s.selected > 0)
			{
				s.selected--;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::right:
			if (s.selected + 1 < s.games.size())
			{
				s.selected++;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::l1:
			if (s.selected > 0)
			{
				s.selected = s.selected > 5 ? s.selected - 5 : 0;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::r1:
			if (s.selected + 1 < s.games.size())
			{
				s.selected = std::min(s.selected + 5, s.games.size() - 1);
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::up:
			if (m_row > 0) select_row(m_row - 1);
			break;
		case button::down:
			select_row(m_row + 1);
			break;
		case button::confirm:
			if (const game_ptr game = focused_game(); game && !is_repeat)
			{
				if (m_row == shelf_saves)
				{
					m_window.launch_game(game, s.selected_rect, cfg_mode::custom, game->savestate);
				}
				else
				{
					play_ui_sound(ui_sound::accept);
					m_window.push_page(std::make_unique<details_page>(m_window, game));
				}
			}
			return;
		case button::square:
			if (const game_ptr game = focused_game(); game && !is_repeat)
			{
				m_window.launch_game(game, s.selected_rect);
			}
			return;
		case button::triangle:
			if (const game_ptr game = focused_game(); game && !is_repeat)
			{
				play_ui_sound(ui_sound::accept);
				m_window.push_page(make_game_options_page(m_window, game));
			}
			return;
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
			result.push_back({ button::confirm, m_row == shelf_saves ? tr_bpm("Resume") : tr_bpm("Details") });
		}

		return result;
	}

	void home_page::update(double dt)
	{
		m_enter_anim = approach(m_enter_anim, 1.0, dt, 8.0);
		m_selection_time += dt;
		m_scroll = approach(m_scroll, m_scroll_target, dt, 12.0);

		for (usz id = 0; id < shelf_count; id++)
		{
			shelf& s = m_shelves[id];
			s.scroll = approach(s.scroll, s.scroll_target, dt, 12.0);

			for (usz i = 0; i < s.focus.size(); i++)
			{
				s.focus[i] = approach(s.focus[i], id == m_row && i == s.selected ? 1.0 : 0.0, dt, 18.0);
			}
		}
	}

	void home_page::paint_header(QPainter& p, qreal y, const QString& text)
	{
		p.setFont(make_font(20, QFont::Bold, 2.0));
		draw_text_shadowed(p, QRectF(metrics::margin, y, 1200, 36), Qt::AlignLeft | Qt::AlignVCenter, text.toUpper(), QColor(220, 226, 234));
	}

	void home_page::paint(QPainter& p, const QSizeF& size)
	{
		if (m_shelves[shelf_recent].games.empty() && m_shelves[shelf_saves].games.empty())
		{
			paint_empty(p, size);
			return;
		}

		const qreal width = size.width() - 2 * metrics::margin;
		const qreal view_top = main_page::content_top;
		const qreal view_bottom = size.height() - metrics::bottom_bar_height - 16;

		const qreal recent_header_y = view_top + 16;
		const qreal recent_top = recent_header_y + header_h;
		const qreal info_y = recent_top + tile_size(shelf_recent).height() + 18;
		const qreal saves_header_y = info_y + info_h + 20;
		const qreal saves_top = saves_header_y + header_h;
		const qreal content_bottom = saves_top + save_card_h + 24;

		// Keep the focused shelf on screen
		m_scroll_target = m_row == shelf_saves ? std::max(0.0, content_bottom - view_bottom) : 0.0;

		const qreal t = ease_out_cubic(m_enter_anim);

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setOpacity(p.opacity() * t);
		p.setClipRect(QRectF(0, view_top - 10, size.width(), view_bottom - view_top + 26));
		p.translate(0, (1.0 - t) * 30.0 - m_scroll);

		const shelf& recent = m_shelves[shelf_recent];
		const shelf& saves = m_shelves[shelf_saves];

		// Recently played
		paint_header(p, recent_header_y, m_recent_is_fallback ? tr_bpm("Games") : tr_bpm("Recently played"));
		paint_shelf(p, shelf_recent, recent_top, width);

		// Info of the selected game
		if (recent.selected < recent.games.size())
		{
			const game_ptr& game = recent.games[recent.selected];
			const QFont title_font = make_font(30, QFont::Bold);
			p.setFont(title_font);
			draw_text_shadowed(p, QRectF(metrics::margin, info_y, width, 42), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, title_font, game->title, width), m_row == shelf_recent ? colors::text : QColor(205, 212, 222));

			QStringList stats;
			if (const QString playtime = game_library::format_playtime(game->playtime_ms); !playtime.isEmpty()) stats << playtime;
			stats << game_library::format_last_played(game->last_played);
			stats << game->serial;

			const QFont stats_font = make_font(21, QFont::DemiBold);
			p.setFont(stats_font);
			draw_text_shadowed(p, QRectF(metrics::margin, info_y + 44, width, 32), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, stats_font, stats.join(QStringLiteral("  |  ")), width), QColor(205, 212, 222));
		}

		// Savestates
		paint_header(p, saves_header_y, saves.games.empty() ? tr_bpm("Savestates") : tr_bpm("Savestates") + QStringLiteral("  |  ") + QString::number(saves.games.size()));

		if (saves.games.empty())
		{
			p.setFont(make_font(22));
			draw_text_shadowed(p, QRectF(metrics::margin, saves_top, width, 40), Qt::AlignLeft | Qt::AlignVCenter,
				tr_bpm("No savestates yet. Use \"Save State\" in the home menu while playing to continue later from here."), colors::text_dim);
		}
		else
		{
			paint_shelf(p, shelf_saves, saves_top, width);
		}

		p.restore();
	}

	void home_page::paint_shelf(QPainter& p, usz id, qreal top, qreal width)
	{
		shelf& s = m_shelves[id];
		const QSizeF tile = tile_size(id);
		const qreal pitch = tile.width() + shelf_gap;

		// Scroll so the selected tile stays visible, with a peek at the next one
		const qreal sel_x = s.selected * pitch;
		qreal target = s.scroll_target;
		const qreal peek = std::min(pitch * 0.5, std::max(0.0, width - tile.width()) / 2);
		if (sel_x - target < (s.selected ? peek : 0.0)) target = sel_x - (s.selected ? peek : 0.0);
		if (sel_x + tile.width() - target > width - (s.selected + 1 < s.games.size() ? peek : 0.0)) target = sel_x + tile.width() - width + (s.selected + 1 < s.games.size() ? peek : 0.0);
		s.scroll_target = std::clamp(target, 0.0, std::max(0.0, s.games.size() * pitch - shelf_gap - width));

		for (usz i = 0; i < s.games.size(); i++)
		{
			const qreal x = metrics::margin + i * pitch - s.scroll;

			if (x + tile.width() < -40 || x > metrics::margin + width + 200)
			{
				continue;
			}

			const qreal focus = i < s.focus.size() ? s.focus[i] : 0.0;
			const qreal grow = 12.0 * focus;
			const QRectF rect(x - grow / 2, top - grow / 2, tile.width() + grow, tile.height() + grow);
			const bool is_selected = id == m_row && i == s.selected;

			if (id == shelf_saves)
			{
				paint_save_card(p, rect, s.games[i], focus);
			}
			else
			{
				m_window.draw_game_art(p, rect, s.games[i], focus, is_selected);
			}

			if (i == s.selected)
			{
				s.selected_rect = rect.translated(0, -m_scroll);
			}
		}
	}

	void home_page::paint_save_card(QPainter& p, const QRectF& rect, const game_ptr& game, qreal focus)
	{
		game_library& lib = m_window.library();

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);

		draw_button_plate(p, rect, 0.0, button_style::normal, 14.0);

		QPainterPath clip;
		clip.addRoundedRect(rect, 14, 14);
		p.setClipPath(clip, Qt::IntersectClip);

		if (const QPixmap bg = lib.background(game); !bg.isNull())
		{
			p.save();
			p.setOpacity(p.opacity() * 0.85);
			draw_pixmap_cover(p, rect, bg);
			p.restore();
		}

		QLinearGradient shade(rect.topLeft(), rect.bottomLeft());
		shade.setColorAt(0.0, QColor(0, 0, 0, 90));
		shade.setColorAt(0.4, QColor(0, 0, 0, 40));
		shade.setColorAt(1.0, QColor(0, 0, 0, 225));
		p.fillRect(rect, shade);

		if (const QPixmap icon = lib.icon(game); !icon.isNull())
		{
			draw_pixmap_cover(p, QRectF(rect.left() + 20, rect.top() + 20, 160, 88), icon);
		}

		// Small "rewind" mark
		{
			const QPointF c(rect.right() - 38, rect.top() + 34);
			p.setPen(Qt::NoPen);
			p.setBrush(colors::text);
			p.drawPolygon(QPolygonF({ QPointF(c.x() + 2, c.y() - 10), QPointF(c.x() - 10, c.y()), QPointF(c.x() + 2, c.y() + 10) }));
			p.drawPolygon(QPolygonF({ QPointF(c.x() + 14, c.y() - 10), QPointF(c.x() + 2, c.y()), QPointF(c.x() + 14, c.y() + 10) }));
		}

		const qreal text_w = rect.width() - 40;
		const QFont title_font = make_font(24, QFont::Bold);
		p.setFont(title_font);
		draw_text_shadowed(p, QRectF(rect.left() + 20, rect.bottom() - 84, text_w, 36), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, title_font, game->title, text_w), colors::text);

		p.setFont(make_font(20, QFont::DemiBold));
		draw_text_shadowed(p, QRectF(rect.left() + 20, rect.bottom() - 48, text_w, 32), Qt::AlignLeft | Qt::AlignVCenter, format_saved(game->savestate_time), QColor(215, 220, 230));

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
