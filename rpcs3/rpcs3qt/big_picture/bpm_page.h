#pragma once

#include "bpm_theme.h"
#include "bpm_game_library.h"

#include <QCoreApplication>
#include <QPixmap>
#include <QSizeF>
#include <QString>

#include <vector>

class QPainter;
class QKeyEvent;

namespace bpm
{
	class window;
	class tr_text
	{
	public:
		tr_text() = default;
		tr_text(const char* source) : m_source(source) {}
		tr_text(QString text) : m_text(std::move(text)) {}

		static tr_text in_context(const char* context, const char* source)
		{
			tr_text result(source);
			result.m_context = context;
			return result;
		}

		QString str() const { return m_source ? QCoreApplication::translate(m_context, m_source) : m_text; }
		bool empty() const { return !m_source && m_text.isEmpty(); }

	private:
		const char* m_context = "bpm";
		const char* m_source = nullptr;
		QString m_text;
	};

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
		virtual void on_language_changed() { on_refresh(); }

	protected:
		window& m_window;
	};
}
