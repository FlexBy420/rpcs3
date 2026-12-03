#pragma once

#include "bpm_page.h"
#include "bpm_game_grid.h"
#include "bpm_settings.h"

#include <QRectF>

#include <array>
#include <vector>

namespace bpm
{
	class library_page : public page
	{
	public:
		explicit library_page(window& win);

		void on_enter() override;
		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button btn, bool is_repeat) override;
		std::vector<hint> hints() const override;
		QPixmap backdrop() const override;
		qreal backdrop_dim() const override;
		game_ptr focused_game() const override;
		void on_library_changed() override;
		bool at_top() const override;

		struct filter
		{
			QString id;
			QString name;
			usz count = 0;
			bool is_collection = false;
		};

		std::vector<filter> filters() const;
		QString current_filter() const { return m_filter; }
		void set_filter(const QString& id);
		bool category_shown(game_category category) const { return m_categories[static_cast<usz>(category)]; }
		void set_category_shown(game_category category, bool shown);

	private:
		enum class sort_mode
		{
			name, // A-Z
			last_played,
			playtime,
			name_desc, // Z-A
			count
		};

		void rebuild(bool keep_position = false);
		void select(s64 index);
		std::vector<game_ptr> filtered(const QString& id, bool apply_categories = true) const;
		QString filter_name(const QString& id) const;
		QString sort_name() const;
		QString layout_name() const;
		void open_filters();

		void paint_header(QPainter& p, const QSizeF& size);
		void paint_grid(QPainter& p, const QSizeF& size);
		void paint_xmb(QPainter& p, const QSizeF& size);
		void paint_list(QPainter& p, const QSizeF& size);
		QRectF xmb_item_rect(qreal offset, qreal origin_x) const;

		QString m_filter = QStringLiteral("all");
		std::array<bool, static_cast<usz>(game_category::count)> m_categories{};
		sort_mode m_sort = sort_mode::name;
		library_layout m_layout = library_layout::grid;

		std::vector<game_ptr> m_games;
		game_grid m_grid;
		usz m_selected = 0;

		qreal m_scroll = 0.0;
		qreal m_scroll_target = 0.0;
		qreal m_xmb_scroll = 0.0;
		double m_selection_time = 0.0;
		qreal m_info_anim = 1.0;
		QRectF m_focused_rect;
	};
}
