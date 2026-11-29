#pragma once

#include "bpm_theme.h"
#include "bpm_game_library.h"

#include <QRectF>

#include <vector>

namespace bpm
{
	class window;
	class game_grid
	{
	public:
		explicit game_grid(window& win);

		void set_games(std::vector<game_ptr> games, bool keep_position = false);
		const std::vector<game_ptr>& games() const { return m_games; }

		game_ptr selected_game() const;
		usz selected() const { return m_selected; }

		void layout(qreal width, qreal min_tile_width = 0.0);

		usz columns() const { return m_columns; }
		qreal pitch() const { return m_pitch; }
		qreal tile_width() const { return m_tile_w; }
		qreal tile_height() const { return m_tile_h; }
		qreal content_height() const;
		qreal selected_row_y() const;

		bool on_button(button btn);
		void update(double dt);
		void paint(QPainter& p, const QPointF& origin, qreal clip_top, qreal clip_bottom, bool has_focus);

		QRectF selected_rect() const { return m_selected_rect; }

	private:
		void select(s64 index);

		window& m_window;
		std::vector<game_ptr> m_games;
		std::vector<qreal> m_focus;
		usz m_selected = 0;
		usz m_columns = 1;
		qreal m_tile_w = 100.0;
		qreal m_tile_h = 100.0;
		qreal m_pitch = 100.0;
		qreal m_width = 100.0;
		QRectF m_selected_rect;
	};
}
