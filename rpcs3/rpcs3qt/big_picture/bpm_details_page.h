#pragma once

#include "bpm_page.h"

#include <QDateTime>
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

		struct savestate_entry
		{
			std::string path;
			QDateTime time;
			QImage preview;
			bool compatible = false;
		};

		void build_actions();
		void load_screenshots();
		void load_savestates();
		void delete_savestate(usz index);
		void paint_savestates(QPainter& p, qreal x, qreal& y, qreal w);

		game_ptr m_game;
		std::vector<action> m_actions;
		std::vector<qreal> m_focus;
		usz m_selected = 0;
		qreal m_enter_anim = 0.0;
		qreal m_flip = 0.0;       // Front (0) / back (1) cover
		bool m_show_back = false;
		QRectF m_art_rect;

		// Row of the focus: the buttons (0) or the savestates (1)
		usz m_row = 0;

		// Savestates of the game, newest first, loaded in the background
		std::shared_ptr<std::vector<savestate_entry>> m_savestates = std::make_shared<std::vector<savestate_entry>>();
		usz m_save_selected = 0;
		std::vector<qreal> m_save_focus;
		qreal m_save_scroll = 0.0;
		qreal m_save_scroll_target = 0.0;
		QRectF m_save_rect;

		// Newest screenshots of the game, loaded in the background
		std::shared_ptr<std::vector<QImage>> m_screenshots = std::make_shared<std::vector<QImage>>();
		std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
	};
}
