#include "stdafx.h"
#include "bpm_game_grid.h"
#include "bpm_window.h"

#include <QPainter>

#include <algorithm>

namespace bpm
{
	static constexpr qreal grid_gap = 28.0;

	game_grid::game_grid(window& win)
		: m_window(win)
	{
	}

	void game_grid::set_games(std::vector<game_ptr> games, bool keep_position)
	{
		const game_ptr previous = selected_game();
		const usz previous_index = m_selected;

		m_games = std::move(games);
		m_selected = 0;

		if (keep_position)
		{
			m_selected = m_games.empty() ? 0 : std::min(previous_index, m_games.size() - 1);
			m_focus.assign(m_games.size(), 0.0);
			return;
		}

		for (usz i = 0; previous && i < m_games.size(); i++)
		{
			if (m_games[i] == previous || m_games[i]->info->path == previous->info->path)
			{
				m_selected = i;
				break;
			}
		}

		m_focus.assign(m_games.size(), 0.0);
	}

	game_ptr game_grid::selected_game() const
	{
		return m_selected < m_games.size() ? m_games[m_selected] : nullptr;
	}

	void game_grid::layout(qreal width, qreal min_tile_width)
	{
		const game_library& lib = m_window.library();

		if (min_tile_width <= 0.0)
		{
			min_tile_width = lib.get_art_mode() == art_mode::icons ? 300.0 : 210.0;
		}

		m_width = width;
		m_columns = std::max<usz>(1, static_cast<usz>((width + grid_gap) / (min_tile_width + grid_gap)));
		m_tile_w = (width - (m_columns - 1) * grid_gap) / m_columns;

		// Icons don't grow beyond their native size (the focused tile grows a little more)
		while (lib.get_art_mode() == art_mode::icons && m_tile_w > icon_max_width - 12.0)
		{
			m_columns++;
			m_tile_w = (width - (m_columns - 1) * grid_gap) / m_columns;
		}
		m_tile_h = m_tile_w / lib.art_aspect();
		m_pitch = m_tile_h + grid_gap;
	}

	qreal game_grid::content_height() const
	{
		const usz rows = (m_games.size() + m_columns - 1) / m_columns;
		return rows ? rows * m_pitch - grid_gap : 0.0;
	}

	qreal game_grid::selected_row_y() const
	{
		return static_cast<qreal>(m_selected / m_columns) * m_pitch;
	}

	void game_grid::select(s64 index)
	{
		if (m_games.empty())
		{
			return;
		}

		const usz new_index = static_cast<usz>(std::clamp<s64>(index, 0, static_cast<s64>(m_games.size()) - 1));

		if (new_index != m_selected)
		{
			m_selected = new_index;
			play_ui_sound(ui_sound::cursor);
		}
	}

	bool game_grid::on_button(button btn)
	{
		if (m_games.empty())
		{
			return false;
		}

		const s64 sel = static_cast<s64>(m_selected);
		const s64 cols = static_cast<s64>(m_columns);
		const s64 count = static_cast<s64>(m_games.size());

		switch (btn)
		{
		case button::left:
			if (sel % cols == 0) return false;
			select(sel - 1);
			return true;
		case button::right:
			if ((sel + 1) % cols == 0 || sel + 1 >= count) return false;
			select(sel + 1);
			return true;
		case button::up:
			if (sel < cols) return false;
			select(sel - cols);
			return true;
		case button::down:
			// Jump to the last game if the row below is shorter
			if (sel / cols >= (count - 1) / cols) return false;
			select(std::min(sel + cols, count - 1));
			return true;
		case button::l2:
			select(sel - cols * 3);
			return true;
		case button::r2:
			select(sel + cols * 3);
			return true;
		default:
			return false;
		}
	}

	void game_grid::update(double dt)
	{
		if (m_focus.size() != m_games.size())
		{
			m_focus.assign(m_games.size(), 0.0);
		}

		for (usz i = 0; i < m_focus.size(); i++)
		{
			m_focus[i] = approach(m_focus[i], i == m_selected ? 1.0 : 0.0, dt, 18.0);
		}
	}

	void game_grid::paint(QPainter& p, const QPointF& origin, qreal clip_top, qreal clip_bottom, bool has_focus)
	{
		for (usz i = 0; i < m_games.size(); i++)
		{
			const usz row = i / m_columns;
			const usz col = i % m_columns;
			const qreal y = origin.y() + row * m_pitch;

			if (y + m_pitch < clip_top - 40 || y > clip_bottom + 40)
			{
				continue;
			}

			const qreal focus = has_focus && i < m_focus.size() ? m_focus[i] : 0.0;
			const qreal grow = 12.0 * focus;
			const qreal x = origin.x() + col * (m_tile_w + grid_gap);
			const QRectF rect(x - grow / 2, y - grow / 2, m_tile_w + grow, m_tile_h + grow);

			// No title below the tiles
			m_window.draw_game_art(p, rect, m_games[i], focus, has_focus && i == m_selected);

			if (i == m_selected)
			{
				m_selected_rect = rect;
			}
		}
	}
}
