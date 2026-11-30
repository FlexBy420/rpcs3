#pragma once

#include "bpm_page.h"

#include <array>
#include <memory>

namespace bpm
{
	class main_page : public page
	{
	public:
		enum : int
		{
			tab_recent = 0,
			tab_library = 1,
			tab_trophies = 2,
			tab_screenshots = 3,
			tab_count
		};

		static constexpr qreal content_top = 158.0;

		explicit main_page(window& win);

		void set_tab(int tab);
		int tab() const { return m_tab; }

		void on_enter() override;
		void on_leave() override;
		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button btn, bool is_repeat) override;
		std::vector<hint> hints() const override;
		QPixmap backdrop() const override;
		qreal backdrop_dim() const override;
		game_ptr focused_game() const override;
		void on_library_changed() override;
		void on_language_changed() override;
		bool on_key(QKeyEvent* event) override;

		void open_search(const QString& initial_text = {});

	private:
		page& current() const { return *m_tabs[m_tab]; }
		void paint_tab_bar(QPainter& p, const QSizeF& size);
		void paint_search_bar(QPainter& p, qreal tabs_left);

		std::array<std::unique_ptr<page>, tab_count> m_tabs;
		int m_tab = tab_recent;
		qreal m_tab_anim = 1.0;
		qreal m_highlight_x = -1.0;
		qreal m_highlight_w = 0.0;

		bool m_search_focused = false;
		qreal m_search_focus = 0.0;
	};
}
