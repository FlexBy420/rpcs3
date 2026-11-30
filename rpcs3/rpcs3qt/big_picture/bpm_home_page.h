#pragma once

#include "bpm_page.h"
#include "bpm_game_grid.h"

#include <QRectF>

#include <array>
#include <string>
#include <unordered_map>
#include <vector>

namespace bpm
{
	// Recent tab: a shelf of recently played games and a shelf of savestates below it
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
		bool at_top() const override;

	private:
		enum shelf_id : usz
		{
			shelf_recent,
			shelf_saves,
			shelf_count
		};

		struct shelf
		{
			std::vector<game_ptr> games;
			std::vector<qreal> focus;
			usz selected = 0;
			qreal scroll = 0.0;
			qreal scroll_target = 0.0;
			QRectF selected_rect; // In screen coordinates
		};

		QSizeF tile_size(usz id) const;
		void select_row(usz row);
		void paint_shelf(QPainter& p, usz id, qreal top, qreal width);
		void paint_save_card(QPainter& p, const QRectF& rect, const game_ptr& game, qreal focus);
		void load_previews(const std::vector<game_ptr>& games);
		void paint_header(QPainter& p, qreal y, const QString& text);
		void paint_empty(QPainter& p, const QSizeF& size);

		std::array<shelf, shelf_count> m_shelves;
		std::unordered_map<std::string, QPixmap> m_previews;
		usz m_row = shelf_recent;
		bool m_recent_is_fallback = false; // Nothing was played yet, the shelf shows the library

		qreal m_scroll = 0.0;
		qreal m_scroll_target = 0.0;
		qreal m_enter_anim = 0.0;
		double m_selection_time = 0.0;
	};

	class search_page : public page
	{
	public:
		search_page(window& win, QString query);

		static std::vector<game_ptr> find_games(const std::vector<game_ptr>& games, const QString& query);

		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button btn, bool is_repeat) override;
		std::vector<hint> hints() const override;
		QPixmap backdrop() const override;
		qreal backdrop_dim() const override { return 0.6; }
		game_ptr focused_game() const override { return m_grid.selected_game(); }
		void on_library_changed() override;

	private:
		void search(const QString& query);
		void edit_search();

		QString m_query;
		game_grid m_grid;
		qreal m_scroll = 0.0;
		qreal m_scroll_target = 0.0;
		double m_selection_time = 0.0;
	};
}
