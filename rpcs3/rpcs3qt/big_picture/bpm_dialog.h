#pragma once

#include "bpm_page.h"
#include "Emu/Cell/Modules/cellSysutil.h"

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

		void set_separators(std::vector<int> after) { m_separators = std::move(after); }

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
		std::vector<int> m_separators;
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
		~osk_page() override;

		bool is_overlay() const override { return true; }
		void update(double dt) override;
		void paint(QPainter& p, const QSizeF& size) override;
		void on_button(button btn, bool is_repeat) override;
		bool on_key(QKeyEvent* event) override;
		std::vector<hint> hints() const override;
		qreal backdrop_dim() const override { return 0.75; }

	private:
		struct osk_panel_data;

		void build_panels();
		CellSysutilLang interface_language() const;
		void select_panel(usz index);
		int cell_count() const { return m_rows * m_columns; }
		int cell_start(int index) const;
		QString cell_text(int index) const;
		void move_horizontal(int dir);
		void move_vertical(int dir);
		void on_shift();
		void on_layer();
		void press_key();
		void insert(const QString& text);
		void backspace();
		void finish();
		void cancel();

		std::vector<osk_panel_data> m_panels;
		usz m_panel = 0;
		int m_rows = 0;
		int m_columns = 0;
		std::vector<int> m_cell_entry;
		std::vector<u32> m_shift_layers;

		text_input_options m_options;
		QString m_text;
		int m_caret = 0;
		QString m_error;
		int m_row = 0;
		int m_col = 0;
		u32 m_shift = 0;   // Shift layer
		u32 m_charset = 0; // Character set (layer) of the panel
		double m_time = 0.0;
		qreal m_anim = 0.0;
		bool m_done = false;
	};
}
