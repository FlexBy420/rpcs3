#pragma once

#include "bpm_page.h"

#include <functional>
#include <vector>

namespace bpm
{
	struct dialog_button
	{
		QString text;
		std::function<void()> action; // May be empty
		button_style style = button_style::normal;
	};

	class message_dialog : public page
	{
	public:
		message_dialog(window& win, QString title, QString text, std::vector<dialog_button> buttons, usz cancel_index = umax, ui_sound sound = ui_sound::ok);

		bool is_overlay() const override { return true; }
		void on_enter() override;
		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button btn, bool is_repeat) override;
		std::vector<hint> hints() const override;
		qreal backdrop_dim() const override { return 0.7; }
		bool is_system_dialog() const override { return m_system; }
		void set_selected(usz index) { if (index < m_buttons.size()) m_selected = index; }
		void set_system_dialog(bool system) { m_system = system; }

	private:
		void choose(usz index);

		QString m_title;
		QString m_text;
		std::vector<dialog_button> m_buttons;
		usz m_cancel_index = umax;
		usz m_selected = 0;
		qreal m_anim = 0.0;
		ui_sound m_sound = ui_sound::ok;
		bool m_sound_played = false;
		bool m_done = false;
		bool m_system = false;

		// Long texts can be scrolled
		qreal m_text_scroll = 0.0;
		qreal m_text_scroll_target = 0.0;
		qreal m_text_max_scroll = 0.0;
	};

	// The list of a drop-down setting
	class choice_dialog : public page
	{
	public:
		choice_dialog(window& win, QString title, std::vector<QString> choices, int current, std::function<void(int)> chosen);

		bool is_overlay() const override { return true; }
		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button btn, bool is_repeat) override;
		std::vector<hint> hints() const override;

	private:
		QString m_title;
		std::vector<QString> m_choices;
		int m_current = 0;
		int m_selected = 0;
		std::function<void(int)> m_chosen;
		qreal m_anim = 0.0;
		qreal m_scroll = 0.0;
		bool m_done = false;
	};

	// Shown while something runs in the background. Can't be closed by the user.
	class busy_dialog : public page
	{
	public:
		busy_dialog(window& win, QString text);

		bool is_overlay() const override { return true; }
		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button, bool) override {}
		qreal backdrop_dim() const override { return 0.7; }

	private:
		QString m_text;
		double m_time = 0.0;
	};

	struct text_input_options
	{
		QString title;
		QString description;
		QString text;
		bool password = false;
		int max_length = 256;

		// Returns an error message if the text isn't valid
		std::function<QString(const QString&)> validate;
		std::function<void(const QString&)> accepted;
		std::function<void()> canceled;
	};

	// On-screen keyboard
	class osk_page : public page
	{
	public:
		osk_page(window& win, text_input_options options);

		bool is_overlay() const override { return true; }
		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button btn, bool is_repeat) override;
		bool on_key(QKeyEvent* event) override;
		std::vector<hint> hints() const override;
		qreal backdrop_dim() const override { return 0.75; }

	private:
		static constexpr int columns = 10;
		static constexpr int rows = 5; // 4 rows of characters and the control row

		// What a key of the control row does
		enum class control
		{
			none,
			shift,
			layer,
			space,
			backspace,
			enter,
		};

		control control_at(int col) const;
		QString key_text(int row, int col) const;
		void press_key();
		void insert(const QString& text);
		void backspace();
		void finish();
		void cancel();

		text_input_options m_options;
		QString m_text;
		int m_caret = 0;
		QString m_error;
		int m_row = 0;
		int m_col = 0;
		int m_shift = 0; // 0 or 1
		int m_layer = 0; // 0: letters, 1: accented letters, 2: symbols
		double m_time = 0.0;
		qreal m_anim = 0.0;
		bool m_done = false;
	};
}
