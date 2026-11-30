#pragma once

#include "bpm_theme.h"
#include "bpm_game_library.h"

#include <QPixmap>
#include <QSizeF>
#include <QString>

#include <vector>

class QPainter;
class QKeyEvent;

namespace bpm
{
	class window;

	struct hint
	{
		button btn;
		QString text;
	};

	class page
	{
	public:
		explicit page(window& win) : m_window(win) {}
		virtual ~page() = default;

		page(const page&) = delete;
		page& operator=(const page&) = delete;

		virtual void on_enter() {}
		virtual void on_leave() {}

		virtual void update(double dt) = 0;
		virtual void paint(QPainter& p, const QSizeF& size) = 0;
		virtual void on_button(button btn, bool is_repeat) = 0;

		virtual bool on_key(QKeyEvent* /*event*/) { return false; }
		virtual bool grabs_all_buttons() const { return false; }
		virtual bool is_system_dialog() const { return false; }
		virtual bool is_overlay() const { return false; }
		virtual bool at_top() const { return false; }

		virtual std::vector<hint> hints() const { return {}; }
		virtual QPixmap backdrop() const { return {}; }
		virtual qreal backdrop_dim() const { return 0.55; }
		virtual game_ptr focused_game() const { return nullptr; }

		virtual void on_library_changed() {}
		virtual void on_refresh() {}

	protected:
		window& m_window;
	};
}
