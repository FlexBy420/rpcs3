#pragma once

#include "bpm_page.h"

#include <QImage>
#include <QRectF>

#include <functional>
#include <memory>
#include <vector>

namespace bpm
{
	class details_page : public page
	{
	public:
		details_page(window& win, game_ptr game);
		~details_page() override { *m_alive = false; }

		void on_enter() override;
		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button btn, bool is_repeat) override;
		std::vector<hint> hints() const override;
		QPixmap backdrop() const override;
		game_ptr focused_game() const override { return m_game; }
		void on_library_changed() override;

	private:
		struct action
		{
			QString text;
			std::function<void()> run;
			button_style style = button_style::normal;
		};

		void build_actions();
		void load_screenshots();

		game_ptr m_game;
		std::vector<action> m_actions;
		std::vector<qreal> m_focus;
		usz m_selected = 0;
		qreal m_enter_anim = 0.0;
		qreal m_flip = 0.0;       // Front (0) / back (1) cover
		bool m_show_back = false;
		QRectF m_art_rect;

		// Newest screenshots of the game, loaded in the background
		std::shared_ptr<std::vector<QImage>> m_screenshots = std::make_shared<std::vector<QImage>>();
		std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
	};
}
