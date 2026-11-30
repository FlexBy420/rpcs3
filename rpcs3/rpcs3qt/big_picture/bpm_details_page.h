#pragma once

#include "bpm_page.h"

#include <QDateTime>
#include <QImage>
#include <QRectF>

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace bpm
{
	struct trophy_game;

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
		void on_language_changed() override { build_actions(); }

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

		enum row_id : usz
		{
			row_actions,
			row_savestates,
			row_trophies,
			row_screenshots,
			row_count
		};

		struct recent_trophy
		{
			QString name;
			QImage icon;
		};

		struct trophy_info
		{
			std::shared_ptr<trophy_game> game;
			std::vector<recent_trophy> recent;
		};

		void build_actions();
		void load_screenshots();
		void load_savestates();
		void load_trophies();
		void delete_savestate(usz index);
		bool has_row(usz row) const;
		void move_row(int delta);
		void paint_savestates(QPainter& p, qreal x, qreal& y, qreal w);
		void paint_trophies(QPainter& p, qreal x, qreal& y, qreal w);
		void paint_screenshots(QPainter& p, qreal x, qreal& y, qreal w);

		game_ptr m_game;
		std::vector<action> m_actions;
		std::vector<qreal> m_focus;
		usz m_selected = 0;
		qreal m_enter_anim = 0.0;
		qreal m_flip = 0.0;       // Front (0) / back (1) cover
		bool m_show_back = false;
		QRectF m_art_rect;

		usz m_row = row_actions;
		std::array<qreal, row_count> m_row_top{};
		std::array<qreal, row_count> m_row_bottom{};
		std::array<qreal, row_count> m_row_focus{};
		qreal m_scroll = 0.0;
		qreal m_scroll_target = 0.0;

		// Savestates of the game, newest first, loaded in the background
		std::shared_ptr<std::vector<savestate_entry>> m_savestates = std::make_shared<std::vector<savestate_entry>>();
		usz m_save_selected = 0;
		std::vector<qreal> m_save_focus;
		qreal m_save_scroll = 0.0;
		qreal m_save_scroll_target = 0.0;
		QRectF m_save_rect;

		struct screenshot
		{
			QString path;
			QImage thumbnail;
		};

		std::shared_ptr<std::vector<screenshot>> m_screenshots = std::make_shared<std::vector<screenshot>>();
		usz m_shot_selected = 0;
		qreal m_shot_fade = 0.0;
		qreal m_trophy_fade = 0.0;
		std::vector<qreal> m_shot_focus;
		std::shared_ptr<trophy_info> m_trophies = std::make_shared<trophy_info>();
		std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
	};
}
