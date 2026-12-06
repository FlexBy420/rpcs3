#pragma once

#include "bpm_background.h"
#include "bpm_dialog.h"
#include "bpm_game_library.h"
#include "bpm_intro.h"
#include "bpm_movie.h"
#include "bpm_page.h"

#include "Emu/config_mode.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QWindow>
#include <QFutureWatcher>
#include <QTimer>
#include <QWidget>
#include <QtConcurrent>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

class emu_settings;
class game_list_frame;
class gui_settings;
class persistent_settings;

namespace bpm
{
	class input;
	class window : public QWidget
	{
		Q_OBJECT

	public:
		window(std::shared_ptr<gui_settings> gui_settings, std::shared_ptr<emu_settings> emu_settings, std::shared_ptr<persistent_settings> persistent_settings, game_list_frame* game_list, QWidget* parent = nullptr);
		~window() override;

		void open(bool play_intro);

		void on_emulation_started();
		void on_emulation_stopped();

		QScreen* target_screen() const;

		game_library& library() { return *m_library; }
		game_list_frame* game_list() const { return m_game_list; }
		std::shared_ptr<gui_settings> get_gui_settings() const { return m_gui_settings; }
		QPointF stick(bool right) const;
		bool is_button_held(button btn) const;
		std::shared_ptr<emu_settings> get_emu_settings() const { return m_emu_settings; }
		std::shared_ptr<persistent_settings> get_persistent_settings() const { return m_persistent_settings; }

		void apply_settings();
		void notify_emu_settings_changed() { Q_EMIT emu_settings_changed(); }

		void push_page(std::unique_ptr<page> new_page);
		void pop_page();
		void pop_to_root();

		void refresh_current_page() { if (page* p = current_page()) p->on_refresh(); }

		static QString display_user_name(const std::string& name);

		void show_tab(int tab);
		void launch_game(const game_ptr& game, const QRectF& from, cfg_mode mode = cfg_mode::custom, const std::string& savestate = {});
		void build_cache(const game_ptr& game);

		QWindow* game_host();

		void attach_game_window(QWindow* game_window);

		static bool handles_home_menu();
		void open_home_menu(bool quick_menu, std::function<void()> on_close);

		void set_game_frame(const QImage& frame);
		const QPixmap& game_frame() const { return m_game_frame; }
		bool is_game_menu_open() const { return m_state == state::game_menu; }
		void close_game_menu(std::function<void()> after = nullptr);

		void relaunch_game(std::function<void()> action, const QString& loading_text);
		void exit_game(bool savestate);

		void save_savestate_preview();
		void quit_from_game();

		enum class power_action
		{
			shutdown,
			sleep,
			restart,
		};

		void open_power_menu();
		void system_power(power_action action);
		void power_from_game(power_action action, bool savestate);

		void open_pad_settings(const game_ptr& game);
		void restart_input();

		QPixmap movie_frame(const game_ptr& game, const QPixmap& base) const;
		void draw_game_icon(QPainter& p, const QRectF& rect, const game_ptr& game, bool allow_movie);
		void draw_game_art(QPainter& p, const QRectF& rect, const game_ptr& game, qreal focus, bool allow_movie);

		const QImage& logo() const { return m_logo; }

		void show_message(const QString& title, const QString& text, bool is_error = false, std::function<void()> on_close = nullptr);
		void ask(const QString& title, const QString& text, const QString& yes_text, std::function<void()> on_yes, bool danger = false, std::function<void()> on_no = nullptr);
		void ask_text(text_input_options options);

		template <typename T>
		void run_async(const QString& busy_text, std::function<T()> work, std::function<void(T)> done)
		{
			page* busy = push_busy(busy_text);

			auto* watcher = new QFutureWatcher<T>(this);
			connect(watcher, &QFutureWatcher<T>::finished, this, [this, watcher, busy, done = std::move(done)]()
			{
				watcher->deleteLater();
				pop_busy(busy);

				if (done)
				{
					done(watcher->result());
				}
			});

			watcher->setFuture(QtConcurrent::run(std::move(work)));
		}

		void set_update_available(bool available) { m_update_available = available; }
		bool is_update_available() const { return m_update_available; }
		void check_for_updates() { Q_EMIT request_update_check(); }

		void remove_page(page* p) { pop_busy(p); }

		void set_disc_eject_available(bool available) { m_disc_eject_available = available; Q_EMIT disc_eject_changed(available); }
		void set_disc_insert_available(bool available) { m_disc_insert_available = available; Q_EMIT disc_insert_changed(available); }
		bool can_eject_disc() const { return m_disc_eject_available; }
		bool can_insert_disc() const { return m_disc_insert_available; }

	Q_SIGNALS:
		void request_boot(const game_info& game, cfg_mode mode, const std::string& savestate);
		void request_exit();
		void request_quit();
		void emu_settings_changed();
		void user_changed();
		void request_update_check();
		void request_language_change(const QString& code);
		void disc_eject_changed(bool available);
		void disc_insert_changed(bool available);

	protected:
		bool eventFilter(QObject* watched, QEvent* event) override;

		void paintEvent(QPaintEvent* event) override;
		void keyPressEvent(QKeyEvent* event) override;
		void keyReleaseEvent(QKeyEvent* event) override;
		void closeEvent(QCloseEvent* event) override;
		void changeEvent(QEvent* event) override;
		void resizeEvent(QResizeEvent* event) override;

	private:
		enum class state
		{
			intro,
			main,
			launching,
			compiling,
			booting,
			game_running,
			game_menu_opening,
			game_menu,
			exiting,
		};

		struct menu_item
		{
			QString text;
			QString icon;
			std::function<void()> action;
			bool separator_after = false;
		};

		void tick();
		void build_menu();
		void on_button(button btn, bool is_repeat);
		void dispatch_button(button btn, bool is_repeat);
		void set_state(state new_state);
		void hide_for_game();

		void check_game_progress();

		bool start_cache_build(const game_info& info, cfg_mode mode);

		void bridge_dialog(QWidget* dialog);
		void update_bridged_dialogs();
		void paint_system_dialogs(QPainter& p);
		void finish_open_home_menu();
		void show_game_window();
		void hide_game_window();
		void show_on_target_screen();
		void update_cursor();

		void remove_game_menu_pages();
		void leave_game_menu();

		void return_to_game_menu(const QString& error);

		void resume_hidden_game();

		page* current_page() const { return m_pages.empty() ? nullptr : m_pages.back().get(); }

		page* base_page() const;

		page* push_busy(const QString& text);
		void pop_busy(page* busy);

		void open_menu();
		void close_menu();
		void menu_button(button btn);
		void exit_big_picture(bool quit);

		QSizeF virtual_size() const;
		QSizeF ui_size() const;
		void update_backdrop();
		void update_movie(double dt);
		void update_shader_skip(double dt);
		void update_user();

		void paint_backdrop(QPainter& p, const QSizeF& size);
		void paint_top_bar(QPainter& p, const QSizeF& size);
		void paint_bottom_bar(QPainter& p, const QSizeF& size);
		void paint_menu(QPainter& p, const QSizeF& size);
		qreal loading_art_height() const;
		void paint_launch(QPainter& p, const QSizeF& size);
		void paint_loading(QPainter& p, const QSizeF& size);

		std::shared_ptr<gui_settings> m_gui_settings;
		std::shared_ptr<emu_settings> m_emu_settings;
		std::shared_ptr<persistent_settings> m_persistent_settings;
		game_list_frame* m_game_list = nullptr;

		game_library* m_library = nullptr;
		input* m_input = nullptr;

		background m_background;
		intro m_intro;
		movie_player m_movie;
		QImage m_logo;

		std::vector<std::unique_ptr<page>> m_pages;
		std::vector<std::unique_ptr<page>> m_closed_pages;
		u32 m_button_depth = 0; // on_button is running, m_closed_pages must not be destroyed
		qreal m_page_anim = 1.0;

		state m_state = state::main;
		QTimer m_timer;
		QTimer m_progress_monitor;

		void check_game_crash();
		void handle_game_crash(const char* reason);
		bool in_game_state() const;
		QTimer m_crash_monitor;
		u32 m_fatal_errors_before_game = 0;
		bool m_game_crashed = false;
		QString m_crashed_title;

		// The system doesn't see controller input, so it would turn the display off while Big Picture Mode is used with a controller
		void keep_display_awake();
		QTimer m_display_awake_timer;
		QElapsedTimer m_display_awake_last;
		double m_progress_busy_time = 0.0;
		QElapsedTimer m_frame_timer;
		double m_time = 0.0;
		double m_state_time = 0.0;
		qreal m_fade_in = 1.0;

		QPixmap m_backdrop;
		QPixmap m_backdrop_old;
		qreal m_backdrop_fade = 1.0;
		qreal m_backdrop_dim = 0.55;

		std::vector<menu_item> m_menu_items;
		bool m_menu_open = false;
		usz m_menu_selected = 0;
		qreal m_menu_anim = 0.0;

		QString m_user_name;
		QPixmap m_user_avatar;
		u32 m_user_id = 0;

		game_ptr m_launch_game;
		QRectF m_launch_from;
		cfg_mode m_launch_mode = cfg_mode::custom;
		std::string m_launch_savestate;
		bool m_boot_requested = false;
		bool m_boot_blocking = false;
		bool m_compile_only = false;
		bool m_compile_canceled = false;
		bool m_compile_cancel_sent = false;
		bool m_exit_quits = false;
		bool m_game_started = false;
		QPointer<QWindow> m_game_window;
		bool m_game_window_shown = false;
		double m_progress_idle_time = 0.0;

		std::function<void()> m_home_menu_close;
		bool m_home_menu_quick = false;
		usz m_game_menu_depth = 0;
		bool m_game_menu_paused = false;
		bool m_relaunching = false;
		bool m_relaunch_stopped = false;
		bool m_closing_game = false;
		double m_stopped_time = 0.0;
		double m_pending_time = 0.0;
		u32 m_savestate_failures = 0;
		u64 m_idle_frame_mark = 0;
		QString m_loading_text;
		QPixmap m_game_frame;
		bool m_quit_after_game = false;
		std::optional<power_action> m_power_after_game;

		bool m_shader_skip_available = false;
		bool m_skip_key_held = false;
		bool m_disc_eject_available = false;
		bool m_disc_insert_available = false;
		double m_shader_skip = 0.0;

		game_ptr m_movie_candidate;
		double m_movie_delay = 0.0;
		bool m_multimedia_ready = false;

		qreal m_ui_scale = 1.0;
		bool m_update_available = false;
		struct bridged_dialog
		{
			QPointer<QWidget> dialog;
			page* view = nullptr;
		};

		std::vector<bridged_dialog> m_bridged;
		bool m_dialog_over_game = false;
		bool m_input_for_dialogs = false;

		bool m_controller_connected = false;
		bool m_language_change_pending = false;
		bool m_cursor_hidden = false;
		bool m_play_movies = true;
		bool m_play_music = true;
		bool m_media_fade_in = true;
	};
}
