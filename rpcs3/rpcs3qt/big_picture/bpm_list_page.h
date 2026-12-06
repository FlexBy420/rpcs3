#pragma once

#include "bpm_page.h"
#include "bpm_game_library.h"

#include <QImage>

#include <functional>
#include <unordered_map>
#include <vector>

namespace bpm
{
	struct list_item
	{
		QString label;
		QString description;
		QString tag;
		std::function<QString()> value;
		std::function<void(int)> change;
		std::function<void(int)> change_coarse; // L2/R2: bigger steps than left/right (numbers)
		std::function<void()> activate;
		std::function<bool()> checked;
		std::function<bool()> enabled;
		QImage icon;
		bool is_header = false;
		bool is_danger = false;
		bool opens_page = false;
		int indent = 0;

		std::function<std::vector<QString>()> choices;
		std::function<int()> chosen;
		std::function<void(int)> choose;
		std::function<qreal()> slider;
	};

	inline void make_dropdown(list_item& item, std::function<std::vector<QString>()> names, std::function<int()> current)
	{
		item.choices = std::move(names);
		item.chosen = current;
		item.choose = [change = item.change, current](int index)
		{
			const int now = current();

			if (change && index >= 0 && now >= 0 && index != now)
			{
				change(index - now);
			}
		};
	}

	struct sidebar_section
	{
		tr_text name;
		QString icon;
		std::function<std::vector<list_item>()> builder;
		std::function<void()> activate;
		bool separator_before = false;
	};

	class list_page : public page
	{
	public:
		list_page(window& win, tr_text title, tr_text subtitle = {}, game_ptr game = nullptr);

		void set_items(std::vector<list_item> items);
		void set_on_close(std::function<void()> on_close) { m_on_close = std::move(on_close); }
		void set_on_back(std::function<bool()> on_back) { m_on_back = std::move(on_back); }
		void set_empty_text(tr_text text) { m_empty_text = std::move(text); }
		void set_subtitle(tr_text text) { m_subtitle = std::move(text); }
		void set_right_reserve(qreal width) { m_right_reserve = width; }
		void set_builder(std::function<std::vector<list_item>()> builder);
		void set_sidebar(std::vector<sidebar_section> sections);
		void rebuild();

		void add_button(button btn, tr_text text, std::function<void()> action);
		void on_enter() override;
		void on_refresh() override { rebuild(); }
		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button btn, bool is_repeat) override;
		std::vector<hint> hints() const override;
		QPixmap backdrop() const override;
		qreal backdrop_dim() const override { return 0.0; }
		void on_leave() override;
		game_ptr focused_game() const override { return m_game; }

		usz selected() const { return m_selected; }

	private:
		void move(int delta);
		void select_section(usz index);
		void open_choices(list_item& item);
		bool is_enabled(const list_item& item) const { return !item.enabled || item.enabled(); }

		void paint_sidebar(QPainter& p, const QSizeF& size, qreal width);
		void paint_items(QPainter& p, const QRectF& area);

		struct extra_button
		{
			button btn;
			tr_text text;
			std::function<void()> action;
		};

		tr_text m_title;
		tr_text m_subtitle;
		tr_text m_empty_text;
		qreal m_right_reserve = 0.0;
		game_ptr m_game;
		std::vector<list_item> m_items;
		std::vector<extra_button> m_buttons;
		std::function<std::vector<list_item>()> m_builder;
		usz m_selected = 0;
		qreal m_scroll = 0.0;
		qreal m_scroll_target = 0.0;
		qreal m_highlight_y = -1.0;

		usz m_desc_item = umax;
		qreal m_desc_scroll = 0.0;
		qreal m_desc_scroll_target = 0.0;
		qreal m_desc_max_scroll = 0.0;
		double m_desc_auto_time = 0.0; // Automatic scrolling of a long description, negative while paused
		std::unordered_map<QString, qreal> m_desc_cache; // Height of the wrapped descriptions
		qreal m_desc_cache_width = -1.0;
		std::function<void()> m_on_close;
		std::function<bool()> m_on_back;
		void go_back();
		bool m_closed = false;

		std::vector<sidebar_section> m_sections;
		usz m_section = 0;
		bool m_sidebar_focus = true;
		qreal m_section_highlight_y = -1.0;
		qreal m_sidebar_scroll = 0.0;
	};
}
