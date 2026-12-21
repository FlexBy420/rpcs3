#pragma once

#include "bpm_page.h"

#include <QImage>

#include <array>
#include <functional>
#include <vector>

namespace bpm
{
	class game_menu_page : public page
	{
	public:
		game_menu_page(window& win, game_ptr game, bool quick_menu);

		void on_enter() override;
		void on_language_changed() override;
		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button btn, bool is_repeat) override;
		std::vector<hint> hints() const override;
		QPixmap backdrop() const override;
		qreal backdrop_dim() const override { return 0.2; }

	private:
		struct entry
		{
			QString text;
			QString icon;                     // Icons/ui/home/256/...
			std::function<void()> activate;   // Confirm
			std::function<void(int)> change;  // Left/right (settings)
			std::function<QString()> value;   // Shown on the right
			std::function<bool()> checked;    // Shows a toggle switch
			std::function<bool()> enabled;    // Disabled entries are greyed out
			bool danger = false;
			bool header = false;
			bool dropdown = false;
			QImage image{};
			qreal focus = 0.0;
		};

		enum column
		{
			left_column,
			right_column,
		};

		void build_entries();
		void build_left();
		void build_right();
		void move(int delta);
		void show_column(column col);
		void setting_changed();
		void apply_setting_change();
		void save_state();
		void load_state(u32 save_index, const QString& text);
		void open_savestates();
		void open_power_menu();
		void open_voice_chat();
		void open_disc_menu();
		void change_disc(const game_ptr& disc);
		void eject_disc();

		std::vector<entry>& entries(column col) { return col == left_column ? m_left : m_right; }
		bool is_enabled(const entry& e) const { return !e.enabled || e.enabled(); }

		void paint_entries(QPainter& p, const QRectF& area, column col, qreal opacity);

		game_ptr m_game;
		std::vector<entry> m_left;
		std::vector<entry> m_right;
		column m_column = left_column;
		std::array<usz, 2> m_selected{};
		qreal m_right_scroll = 0.0;
		qreal m_right_scroll_target = 0.0;
		std::array<qreal, 2> m_anim{}; // Slide-in of the panels
		bool m_entered = false;
		bool m_config_changed = false;
	};
}
