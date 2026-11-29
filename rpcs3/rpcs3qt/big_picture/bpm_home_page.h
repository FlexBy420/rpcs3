#pragma once

#include "bpm_page.h"
#include "bpm_game_grid.h"

#include <QRectF>

#include <functional>
#include <vector>

namespace bpm
{
	class home_page : public page
	{
	public:
		explicit home_page(window& win);

		void on_enter() override;
		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button btn, bool is_repeat) override;
		std::vector<hint> hints() const override;
		QPixmap backdrop() const override;
		qreal backdrop_dim() const override;
		game_ptr focused_game() const override;
		void on_library_changed() override;

	private:
		qreal hero_height() const;

		enum class hero_action
		{
			play,
			resume,
			details,
			quick_resume, // The card with the newest savestate
		};

		void rebuild_actions();
		void paint_hero(QPainter& p, const QSizeF& size, qreal top);
		void paint_quick_resume(QPainter& p, const QRectF& rect, qreal focus);
		void paint_empty(QPainter& p, const QSizeF& size);
		void run_action(hero_action action);

		game_ptr m_hero;
		game_ptr m_resume; // Game with the newest savestate
		std::vector<hero_action> m_actions;
		usz m_action = 0;

		game_grid m_grid;
		bool m_in_grid = false;

		qreal m_scroll = 0.0;
		qreal m_scroll_target = 0.0;
		qreal m_enter_anim = 0.0;
		double m_selection_time = 0.0;
		std::vector<qreal> m_action_focus;
		QRectF m_hero_art_rect;
		QRectF m_resume_rect;
	};
}
