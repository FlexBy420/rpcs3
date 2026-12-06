#include "stdafx.h"
#include "bpm_window.h"
#include "bpm_game_menu.h"
#include "bpm_dialog.h"
#include "bpm_main_page.h"
#include "bpm_input.h"
#include "bpm_option_pages.h"
#include "bpm_pads.h"
#include "bpm_rpcn.h"
#include "bpm_settings.h"
#include "bpm_users.h"

#include "display_sleep_control.h"
#include "rpcs3qt/avatar_selection_dialog.h"
#include "rpcs3qt/gui_settings.h"
#include "rpcs3qt/game_list_actions.h"
#include "rpcs3qt/game_list_frame.h"
#include "rpcs3qt/config_database.h"
#include "Utilities/File.h"
#include "rpcs3qt/user_account.h"
#include "Emu/System.h"
#include "Emu/system_progress.hpp"
#include "Emu/savestate_utils.hpp"
#include "Emu/RSX/RSXThread.h"
#include "Emu/RSX/Overlays/Shaders/shader_loading_dialog_native.h"

#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDateTime>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QResizeEvent>
#include <QLinearGradient>
#include <QAudioOutput>
#include <QMediaPlayer>
#include <QPainterPath>
#include <QPainter>
#include <QProcess>
#include <QScreen>
#include <QTimer>
#include <QWindow>

#ifdef _WIN32
#include <Windows.h>
#endif

#include <algorithm>
#include <cmath>

LOG_CHANNEL(gui_log, "GUI");

extern atomic_t<bool> g_frontend_big_picture_game;
extern atomic_t<bool> g_frontend_reads_input;

namespace bpm
{
	static constexpr double launch_duration = 0.55;
	static constexpr double exit_duration = 0.3;
	static constexpr qreal menu_width = 460.0;

	// Read by the pad thread
	static atomic_t<bool> s_handles_home_menu{false};

	static void set_handles_game(bool value)
	{
		s_handles_home_menu = value;
		g_frontend_big_picture_game = value;
	}

	static bool run_system_power_command(window::power_action action);

	bool window::handles_home_menu()
	{
		return s_handles_home_menu;
	}

	window::window(std::shared_ptr<gui_settings> gui_settings, std::shared_ptr<emu_settings> emu_settings, std::shared_ptr<persistent_settings> persistent_settings, game_list_frame* game_list, QWidget* parent)
		: QWidget(parent, Qt::Window | Qt::FramelessWindowHint)
		, m_gui_settings(std::move(gui_settings))
		, m_emu_settings(std::move(emu_settings))
		, m_persistent_settings(std::move(persistent_settings))
		, m_game_list(ensure(game_list))
	{
		setWindowTitle(tr("RPCS3 Big Picture Mode"));
		setAttribute(Qt::WA_OpaquePaintEvent);
		setAttribute(Qt::WA_NoSystemBackground);
		setFocusPolicy(Qt::StrongFocus);
		setCursor(Qt::BlankCursor);

		m_logo.load(QStringLiteral(":/Icons/bpm_logo.png"));

		m_library = new game_library(game_list, m_gui_settings, m_persistent_settings, this);
		apply_settings();
		update_user();

		m_pages.push_back(std::make_unique<main_page>(*this));

		connect(m_library, &game_library::games_changed, this, [this]()
		{
			for (const auto& p : m_pages)
			{
				p->on_library_changed();
			}
		});

		connect(m_library, &game_library::covers_download_finished, this, [this](bool success, const QString& message)
		{
			show_message(QCoreApplication::translate("bpm", "Download All Covers"), message, !success);
		});

		m_input = new input(this);
		connect(m_input, &input::button_pressed, this, [this](button btn, bool is_repeat)
		{
			set_glyph_set(glyph_set::pad);
			keep_display_awake();
			on_button(btn, is_repeat);
		});

		// The display may turn off again some time after the last button press
		m_display_awake_timer.setSingleShot(true);
		m_display_awake_timer.setInterval(10 * 60 * 1000);
		connect(&m_display_awake_timer, &QTimer::timeout, this, []() { display_sleep_user_activity(false); });
		connect(m_input, &input::controller_changed, this, [this](bool connected)
		{
			m_controller_connected = connected;

			if (connected)
			{
				set_glyph_set(glyph_set::pad);
			}
		});

		build_menu();

		connect(this, &window::user_changed, this, [this]()
		{
			update_user();

			m_game_list->Refresh(true);
		});

		qApp->installEventFilter(this);

		connect(qApp, &QGuiApplication::applicationStateChanged, this, [this]() { update_cursor(); });

		m_progress_monitor.setInterval(250);
		connect(&m_progress_monitor, &QTimer::timeout, this, &window::check_game_progress);

		m_fatal_errors_before_game = thread_ctrl::get_fatal_error_count();
		m_crash_monitor.setInterval(1000);
		connect(&m_crash_monitor, &QTimer::timeout, this, &window::check_game_crash);
		m_crash_monitor.start();

		m_timer.setTimerType(Qt::PreciseTimer);
		m_timer.setInterval(1000 / 60);
		connect(&m_timer, &QTimer::timeout, this, &window::tick);
	}

	void window::build_menu()
	{
		m_menu_items =
		{
			{ tr("Home"), QStringLiteral("home.png"), [this]() { close_menu(); show_tab(main_page::tab_recent); } },
			{ tr("Library"), QStringLiteral("gamepad-solid.png"), [this]() { close_menu(); show_tab(main_page::tab_library); } },
			{ tr("Trophies"), QStringLiteral("trophy-solid.png"), [this]() { close_menu(); show_tab(main_page::tab_trophies); } },
			{ tr("Screenshots"), QStringLiteral("screenshot.png"), [this]() { close_menu(); show_tab(main_page::tab_screenshots); } },
			{ tr("RPCN"), QStringLiteral(":/Icons/rpcn.png"), [this]() { close_menu(); pop_to_root(); push_page(make_rpcn_page(*this)); } },
			{ tr("Gamepads"), QStringLiteral("gamepad-solid.png"), [this]() { close_menu(); pop_to_root(); open_pad_settings(nullptr); } },
			{ tr("Settings"), QStringLiteral("settings.png"), [this]() { close_menu(); pop_to_root(); push_page(make_settings_hub_page(*this, nullptr)); } },
			{ tr("User Accounts"), QStringLiteral("user-group-solid.png"), [this]() { close_menu(); pop_to_root(); push_page(make_users_page(*this)); }, true },
			{ tr("Power"), QStringLiteral("power-off-solid.png"), [this]() { close_menu(); open_power_menu(); } },
		};
	}

	void window::changeEvent(QEvent* event)
	{
		// Qt sends this for every translator that is removed or installed, so only rebuild once
		if (event->type() == QEvent::LanguageChange && !std::exchange(m_language_change_pending, true))
		{
			QTimer::singleShot(0, this, [this]()
			{
				m_language_change_pending = false;

				build_menu();

				for (const auto& p : m_pages)
				{
					p->on_language_changed();
				}

				update();
			});
		}

		if (event->type() == QEvent::ActivationChange)
		{
			update_cursor();
		}

		QWidget::changeEvent(event);
	}

	void window::update_cursor()
	{
		const bool game_shown = m_game_window && m_game_window_shown;
		const bool hide = isVisible() && QGuiApplication::applicationState() == Qt::ApplicationActive && (!game_shown || !m_gui_settings->GetValue(gui::gs_showMouseFs).toBool());

		if (hide == m_cursor_hidden)
		{
			return;
		}

		m_cursor_hidden = hide;

		if (hide)
		{
			QGuiApplication::setOverrideCursor(Qt::BlankCursor);
		}
		else
		{
			QGuiApplication::restoreOverrideCursor();
		}
	}

	window::~window()
	{
		if (std::exchange(m_cursor_hidden, false))
		{
			QGuiApplication::restoreOverrideCursor();
		}

		m_display_awake_timer.stop();
		display_sleep_user_activity(false);

		set_handles_game(false);

		if (auto close = std::exchange(m_home_menu_close, nullptr))
		{
			close();
		}

		m_input->stop();
		m_movie.stop();

		for (const auto& p : m_pages)
		{
			p->on_leave();
		}
	}

	void window::apply_settings()
	{
		const art_mode mode = static_cast<art_mode>(std::clamp(m_gui_settings->GetValue(settings::art).toInt(), 0, 2));
		m_library->set_art_mode(mode);

		m_play_movies = m_gui_settings->GetValue(settings::play_movies).toBool();
		m_play_music = m_gui_settings->GetValue(settings::play_music).toBool();
		m_media_fade_in = m_gui_settings->GetValue(settings::media_fade_in).toBool();
		set_ui_sounds_enabled(m_gui_settings->GetValue(settings::ui_sounds).toBool());
		m_ui_scale = std::clamp(m_gui_settings->GetValue(settings::ui_scale).toInt(), settings::ui_scale_min, settings::ui_scale_max) / 100.0;
		set_date_time_format(
			static_cast<date_format>(std::clamp(m_gui_settings->GetValue(settings::date_format).toInt(), 0, static_cast<int>(date_format::count) - 1)),
			static_cast<time_format>(std::clamp(m_gui_settings->GetValue(settings::time_format).toInt(), 0, static_cast<int>(time_format::count) - 1)));

		for (const auto& p : m_pages)
		{
			p->on_library_changed();
		}

		// Move to another screen if necessary
		if (isVisible() && windowHandle() && windowHandle()->screen() != target_screen())
		{
			show_on_target_screen();
		}
	}

	QString window::display_user_name(const std::string& name)
	{
		QString result = QString::fromStdString(name).trimmed();

		while (result.startsWith('*'))
		{
			result.remove(0, 1);
		}

		return result.isEmpty() ? QString::fromStdString(name) : result;
	}

	void window::update_user()
	{
		m_user_id = Emu.GetUsrId();
		const std::string user = Emu.GetUsr();

		if (user.empty())
		{
			m_user_name.clear();
			m_user_avatar = {};
			return;
		}

		m_user_name = display_user_name(user_account(user).GetUsername());
		m_user_avatar = avatar_selection_dialog::get_user_avatar(user, 96);
	}

	QScreen* window::target_screen() const
	{
		const QString name = m_gui_settings->GetValue(settings::screen).toString();

		if (!name.isEmpty())
		{
			for (QScreen* screen : QGuiApplication::screens())
			{
				if (screen->name() == name)
				{
					return screen;
				}
			}
		}

		return QGuiApplication::primaryScreen();
	}

	void window::show_on_target_screen()
	{
		QScreen* screen = target_screen();

		if (isVisible() && windowHandle() && windowHandle()->screen() != screen)
		{
			hide();
		}

		if (!windowHandle())
		{
			create();
		}

#ifdef __APPLE__
		if (!isVisible() || !isFullScreen())
		{
			if (screen)
			{
				windowHandle()->setScreen(screen);
				setGeometry(screen->availableGeometry());
			}

			showNormal();
			raise();
			activateWindow();

			QTimer::singleShot(0, this, [this]()
			{
				if (isVisible() && !isFullScreen())
				{
					showFullScreen();
				}
			});
			return;
		}
#endif

		if (screen)
		{
			windowHandle()->setScreen(screen);
			setGeometry(screen->geometry());
		}

		showFullScreen();
		raise();
		activateWindow();
	}

	void window::open(bool play_intro)
	{
		gui_log.notice("Big Picture Mode: opening (intro=%d)", play_intro);

		m_background.update_color();

		if (Emu.GetUsrId() != m_user_id)
		{
			update_user();
		}

		if (play_intro && m_gui_settings->GetValue(settings::play_intro).toBool())
		{
			m_fade_in = 0.0;
			m_intro.start();
			set_state(state::intro);
		}
		else
		{
			m_fade_in = 1.0;
			set_state(state::main);
		}

		show_on_target_screen();

		m_input->start();
		m_frame_timer.start();
		m_timer.start();

	}

	void window::on_emulation_started()
	{
		if (m_state != state::booting)
		{
			return;
		}

		gui_log.notice("Big Picture Mode: game started");

		m_game_started = true;
		m_relaunching = false;
		m_relaunch_stopped = false;
		m_progress_idle_time = 0.0;

		if (rsx::thread* renderer = rsx::get_current_renderer())
		{
			m_idle_frame_mark = renderer->display_ctrl().get_presented_guest_frames();
		}
	}

	void window::hide_for_game()
	{
		gui_log.notice("Big Picture Mode: game is ready, handing over to the game window");

		m_game_started = false;
		set_state(state::game_running);
		m_timer.stop();
		m_movie.stop();

		show_game_window();

		m_progress_busy_time = 0.0;
		m_progress_monitor.start();
	}

	void window::check_game_progress()
	{
		if (m_state != state::game_running)
		{
			m_progress_monitor.stop();
			return;
		}

		if (m_dialog_over_game)
		{
			return;
		}

		const std::string progress_text = g_progr_text;
		const bool busy = !progress_text.empty() || g_progr_ptotal != g_progr_pdone || g_progr_ftotal != g_progr_fdone;

		m_progress_busy_time = busy ? m_progress_busy_time + m_progress_monitor.interval() / 1000.0 : 0.0;

		if (m_progress_busy_time < 0.5)
		{
			return;
		}

		gui_log.notice("Big Picture Mode: the game is busy again (%s), showing the loading screen", progress_text);

		m_progress_monitor.stop();
		hide_game_window();

		m_game_started = true;
		m_boot_requested = true;
		m_relaunching = false;
		m_progress_idle_time = 0.0;

		if (rsx::thread* renderer = rsx::get_current_renderer())
		{
			m_idle_frame_mark = renderer->display_ctrl().get_presented_guest_frames();
		}

		set_state(state::booting);
		m_state_time = 0.45; // The loading screen is up right away
		m_frame_timer.restart();
		m_timer.start();
		update();
	}

	void window::show_game_window()
	{
		if (m_game_window)
		{
			m_game_window->setGeometry(QRect(QPoint(0, 0), size()));
			m_game_window->requestActivate();
			m_game_window_shown = true;
			update_cursor();
			return;
		}

		hide();
		update_cursor();
	}

	void window::hide_game_window()
	{
		if (m_game_window)
		{
			m_game_window_shown = false;
			m_game_window->setGeometry(QRect(QPoint(width(), 0), size()));
		}
		else
		{
			show_on_target_screen();
		}

		update_cursor();

		if (QWindow* handle = windowHandle())
		{
			handle->requestActivate();
		}

		setFocus();
	}

	void window::set_game_frame(const QImage& frame)
	{
		if (m_state == state::game_running || m_state == state::game_menu_opening || m_state == state::game_menu)
		{
			m_game_frame = QPixmap::fromImage(frame);
		}
	}

	void window::open_home_menu(bool quick_menu, std::function<void()> on_close)
	{
		if (m_state != state::game_running || Emu.IsStopped())
		{
			gui_log.notice("Big Picture Mode: ignoring the home menu request (state=%d)", static_cast<int>(m_state));

			if (on_close)
			{
				on_close();
			}
			return;
		}

		gui_log.notice("Big Picture Mode: opening the home menu of the game");

		m_home_menu_close = std::move(on_close);
		m_home_menu_quick = quick_menu;

		m_game_frame = {};
		set_state(state::game_menu_opening);

		m_frame_timer.restart();
		m_timer.start();
	}

	void window::finish_open_home_menu()
	{
		if (m_game_frame.isNull())
		{
			gui_log.warning("Big Picture Mode: no picture of the game arrived, opening the home menu anyway");
		}

		// The game is hidden while the menu is shown, so it has to wait
		m_game_menu_paused = false;
		if (Emu.IsRunning())
		{
			m_game_menu_paused = Emu.Pause(false, false);
		}

		m_menu_open = false;
		m_fade_in = 0.0;
		m_game_menu_depth = m_pages.size();
		m_pages.push_back(std::make_unique<game_menu_page>(*this, m_launch_game, m_home_menu_quick));
		m_pages.back()->on_enter();
		m_page_anim = 1.0; // The panels slide in on their own

		m_backdrop = m_game_frame;
		m_backdrop_old = {};
		m_backdrop_fade = 1.0;
		m_backdrop_dim = m_pages.back()->backdrop_dim();

		set_state(state::game_menu);

		// Paint the menu before the game window goes away
		repaint();
		hide_game_window();

		// The pad thread of the game owns the controllers
		m_input->start(true);
	}

	void window::remove_game_menu_pages()
	{
		while (m_pages.size() > std::max<usz>(m_game_menu_depth, 1))
		{
			m_pages.back()->on_leave();
			m_closed_pages.push_back(std::move(m_pages.back()));
			m_pages.pop_back();
		}
	}

	void window::leave_game_menu()
	{
		remove_game_menu_pages();
		m_input->stop();

		// Let the game know that the menu is gone
		if (auto close = std::exchange(m_home_menu_close, nullptr))
		{
			close();
		}
	}

	void window::close_game_menu(std::function<void()> after)
	{
		if (m_state != state::game_menu)
		{
			return;
		}

		gui_log.notice("Big Picture Mode: closing the home menu, resuming the game");

		leave_game_menu();

		if (std::exchange(m_game_menu_paused, false) && Emu.IsPaused())
		{
			Emu.Resume();
		}

		set_state(state::game_running);
		m_timer.stop();
		m_movie.stop();

		show_game_window();

		m_progress_busy_time = 0.0;
		m_progress_monitor.start();

		if (after)
		{
			after();
		}
	}

	void window::relaunch_game(std::function<void()> action, const QString& loading_text)
	{
		if (m_state != state::game_menu)
		{
			return;
		}

		remove_game_menu_pages();
		m_input->stop();

		// Show the loading screen until the game runs again
		m_relaunching = true;
		m_relaunch_stopped = false;
		m_closing_game = false;
		m_game_started = false;
		m_boot_requested = true;
		m_stopped_time = 0.0;
		m_pending_time = 0.0;
		m_progress_idle_time = 0.0;
		m_loading_text = loading_text;
		m_savestate_failures = Emu.savestate_failure_count;
		set_state(state::booting);
		update();

		resume_hidden_game();

		if (action)
		{
			action();
		}
	}

	void window::resume_hidden_game()
	{
		if (std::exchange(m_game_menu_paused, false) && Emu.IsPaused())
		{
			Emu.Resume();
		}
	}

	void window::return_to_game_menu(const QString& error)
	{
		gui_log.warning("Big Picture Mode: the game is still running, returning to its home menu");

		m_quit_after_game = false;
		m_power_after_game.reset();
		m_relaunching = false;
		m_closing_game = false;
		m_loading_text.clear();

		// Pause the game again while the menu is shown
		if (Emu.IsRunning())
		{
			m_game_menu_paused = Emu.Pause(false, false);
		}

		m_game_menu_depth = m_pages.size();
		m_pages.push_back(std::make_unique<game_menu_page>(*this, m_launch_game, false));
		m_pages.back()->on_enter();
		m_page_anim = 1.0;

		set_state(state::game_menu);
		m_input->start(true);

		if (!error.isEmpty())
		{
			show_message(tr("Something Went Wrong"), error, true);
		}
	}

	void window::quit_from_game()
	{
		if (m_state != state::game_menu)
		{
			return;
		}

		exit_game(false);
		m_quit_after_game = true;

		if (m_launch_game)
		{
			m_loading_text = tr("Closing %0").arg(m_launch_game->title);
		}
	}

	void window::save_savestate_preview()
	{
		if (m_game_frame.isNull() || Emu.IsStopped())
		{
			return;
		}

		// The emulator picks the same file name when it creates the savestate
		const std::string savestate = get_savestate_file(Emu.GetTitleID(), Emu.GetBoot(), 0, umax);

		if (savestate.empty())
		{
			return;
		}

		const std::string path = game_library::savestate_preview_path(savestate);

		if (!fs::create_path(fs::get_parent_dir(path)))
		{
			gui_log.error("Big Picture Mode: could not create the savestate directory for '%s' (%s)", path, fs::g_tls_error);
			return;
		}

		const QImage preview = m_game_frame.toImage().scaledToHeight(360, Qt::SmoothTransformation);

		if (!preview.save(QString::fromStdString(path), "JPG", 85))
		{
			gui_log.error("Big Picture Mode: could not save the savestate picture '%s'", path);
			return;
		}

		gui_log.notice("Big Picture Mode: saved the savestate picture '%s'", path);
	}

	void window::exit_game(bool savestate)
	{
		if (m_state != state::game_menu)
		{
			return;
		}

		gui_log.notice("Big Picture Mode: closing the game from the home menu (savestate=%d)", savestate);

		remove_game_menu_pages();
		m_input->stop();

		// Show the loading screen until the game is gone
		m_relaunching = false;
		m_relaunch_stopped = false;
		m_closing_game = true;
		m_game_started = false;
		m_boot_requested = true;
		m_pending_time = 0.0;
		m_loading_text = savestate ? tr("Saving %0").arg(m_launch_game ? m_launch_game->title : QString()) : tr("Closing %0").arg(m_launch_game ? m_launch_game->title : QString());
		m_savestate_failures = Emu.savestate_failure_count;
		set_state(state::booting);
		update();
		resume_hidden_game();

		if (savestate)
		{
			save_savestate_preview();
			Emu.Kill(false, true);
		}
		else
		{
			Emu.GracefulShutdown(false, true);
		}
	}

	QWindow* window::game_host()
	{
		if (!m_gui_settings->GetValue(settings::embed_game).toBool() || !isVisible())
		{
			return nullptr;
		}

		if (!windowHandle())
		{
			create();
		}

		return windowHandle();
	}

	void window::attach_game_window(QWindow* game_window)
	{
		gui_log.notice("Big Picture Mode: the game is shown inside Big Picture Mode");
		m_game_window = game_window;
		m_game_window_shown = false;
		update_cursor();

		if (m_state == state::game_running)
		{
			gui_log.notice("Big Picture Mode: the game window was replaced while the game is running");
			show_game_window();
		}
	}

	void window::resizeEvent(QResizeEvent* event)
	{
		QWidget::resizeEvent(event);

		if (m_game_window)
		{
			// Keep the game outside of the visible area until it is ready
			m_game_window->setGeometry(QRect(QPoint(m_game_window_shown ? 0 : width(), 0), size()));
		}
	}

	bool window::in_game_state() const
	{
		switch (m_state)
		{
		case state::booting:
		case state::game_running:
		case state::game_menu_opening:
		case state::game_menu:
			return true;
		default:
			return false;
		}
	}

	void window::check_game_crash()
	{
		const u32 fatal_errors = thread_ctrl::get_fatal_error_count();

		// Errors outside of a game don't count
		if (!in_game_state() || !m_launch_game)
		{
			m_fatal_errors_before_game = fatal_errors;
			return;
		}

		if (m_game_crashed || m_closing_game || Emu.IsStopped(true))
		{
			return;
		}

		if (Emu.GetStatus(false) == system_state::frozen)
		{
			handle_game_crash("emulation frozen");
		}
		else if (fatal_errors != m_fatal_errors_before_game)
		{
			handle_game_crash("fatal error");
		}
	}

	void window::handle_game_crash(const char* reason)
	{
		if (std::exchange(m_game_crashed, true))
		{
			return;
		}

		m_crashed_title = m_launch_game ? m_launch_game->title : QString();
		gui_log.error("Big Picture Mode: the game seems to have crashed (%s), returning to Big Picture Mode", reason);

		const bool was_running = m_state == state::game_running;

		if (m_state == state::game_menu || m_state == state::game_menu_opening)
		{
			remove_game_menu_pages();
			m_input->stop();
		}

		// Show the loading screen until the game is gone
		m_relaunching = false;
		m_relaunch_stopped = false;
		m_closing_game = true;
		m_game_started = false;
		m_boot_requested = true;
		m_pending_time = 0.0;
		m_loading_text = tr("Closing %0").arg(m_crashed_title);
		set_state(state::booting);

		if (was_running)
		{
			hide_game_window();
			m_frame_timer.restart();
			m_timer.start();
		}

		update();
		resume_hidden_game();

		// The game doesn't react anymore, so it can't shut down gracefully
		Emu.Kill(false);
	}

	void window::on_emulation_stopped()
	{
		// The emulation may also stop on its own after a thread died from a fatal error
		if (in_game_state() && !m_game_crashed && !m_closing_game && thread_ctrl::get_fatal_error_count() != m_fatal_errors_before_game)
		{
			m_game_crashed = true;
			m_crashed_title = m_launch_game ? m_launch_game->title : QString();
			gui_log.error("Big Picture Mode: the game stopped after a fatal error");
		}

		if (m_state == state::compiling)
		{
			if (m_compile_only || m_compile_canceled)
			{
				gui_log.notice("Big Picture Mode: cache compilation %s", m_compile_canceled ? "canceled" : "finished");
				m_launch_game.reset();
				m_fade_in = 0.6;
				set_state(state::main);
			}
			else
			{
				// The PPU cache is ready, now start the game for real
				gui_log.notice("Big Picture Mode: cache compilation finished, booting");
				m_boot_requested = false;
				set_state(state::booting);
			}
			return;
		}

		if (!m_relaunching && !m_closing_game && Emu.after_kill_callback && (m_state == state::booting || m_state == state::game_running))
		{
			gui_log.notice("Big Picture Mode: the game restarts itself (exitspawn), keeping the loading screen up");

			if (m_state == state::game_running)
			{
				hide_game_window();
				m_frame_timer.restart();
				m_timer.start();
			}

			m_relaunching = true;
			m_boot_requested = true;
			m_pending_time = 0.0;
			m_progress_idle_time = 0.0;
			m_loading_text.clear();
			m_savestate_failures = Emu.savestate_failure_count;
			set_state(state::booting);
		}

		if (m_state == state::booting && m_relaunching)
		{
			gui_log.notice("Big Picture Mode: game stopped, waiting for it to start again");
			m_game_started = false;
			m_game_menu_paused = false;
			m_relaunch_stopped = true;
			m_stopped_time = 0.0;

			if (auto close = std::exchange(m_home_menu_close, nullptr))
			{
				close();
			}
			return;
		}

		if (m_state != state::game_running && m_state != state::booting && m_state != state::game_menu && m_state != state::game_menu_opening)
		{
			return;
		}

		leave_game_menu();

		set_handles_game(false);
		m_loading_text.clear();
		m_game_frame = {};
		m_game_started = false;
		m_relaunching = false;
		m_closing_game = false;
		m_game_menu_paused = false;
		m_game_window_shown = false;
		update_cursor();
		m_game_window.clear();

		if (std::exchange(m_quit_after_game, false))
		{
			gui_log.notice("Big Picture Mode: game stopped, quitting RPCS3");
			m_exit_quits = true;
			Q_EMIT request_quit();
			return;
		}

		bool power_failed = false;

		if (const std::optional<power_action> action = std::exchange(m_power_after_game, std::nullopt))
		{
			if (run_system_power_command(*action))
			{
				if (*action != power_action::sleep)
				{
					gui_log.notice("Big Picture Mode: game stopped, quitting RPCS3 for the system power request");
					m_exit_quits = true;
					Q_EMIT request_quit();
					return;
				}
			}
			else
			{
				power_failed = true;
			}
		}

		gui_log.notice("Big Picture Mode: game stopped, returning to Big Picture Mode");

		m_library->refresh_stats();
		open(false);

		if (power_failed)
		{
			show_message(tr("Power"), tr("The system didn't accept the request."), true);
		}

		m_fatal_errors_before_game = thread_ctrl::get_fatal_error_count();

		if (std::exchange(m_game_crashed, false))
		{
			show_message(tr("Game Crashed"),
				(m_crashed_title.isEmpty() ? tr("The game seems to have crashed.") : tr("%0 seems to have crashed.").arg(m_crashed_title)) + QStringLiteral("\n\n") +
				tr("Make sure to use the database settings of the game (Settings > Create custom configuration from database settings) and the latest version of RPCS3."), true);
		}
	}

	void window::power_from_game(power_action action, bool savestate)
	{
		if (m_state != state::game_menu)
		{
			return;
		}

		gui_log.notice("Big Picture Mode: system power request from the home menu (action=%d, savestate=%d)", static_cast<int>(action), savestate);

		if (action == power_action::sleep && !savestate)
		{
			if (!run_system_power_command(action))
			{
				show_message(tr("Power"), tr("The system didn't accept the request."), true);
			}
			return;
		}

		exit_game(savestate);
		m_power_after_game = action;
	}

	void window::launch_game(const game_ptr& game, const QRectF& from, cfg_mode mode, const std::string& savestate)
	{
		if (!game || m_state != state::main)
		{
			return;
		}

		play_ui_sound(ui_sound::accept);

		m_menu_open = false;
		m_launch_game = game;
		m_launch_from = from;
		m_launch_mode = mode;
		m_launch_savestate = savestate;
		m_boot_requested = false;
		m_compile_only = false;
		m_compile_canceled = false;
		m_compile_cancel_sent = false;
		m_relaunching = false;
		m_closing_game = false;
		m_loading_text.clear();
		m_movie.stop();
		set_state(state::launching);
	}

	void window::build_cache(const game_ptr& game)
	{
		if (!game || m_state != state::main || game->info->is_iso_file)
		{
			return;
		}

		m_menu_open = false;
		m_launch_game = game;
		m_launch_from = {};
		m_launch_mode = cfg_mode::custom;
		m_boot_requested = false;
		m_compile_only = true;
		m_compile_canceled = false;
		m_compile_cancel_sent = false;
		m_movie.stop();
		set_state(state::compiling);
	}

	bool window::start_cache_build(const game_info& info, cfg_mode mode)
	{
		Emu.GracefulShutdown(false);
		Emu.SetForceBoot(true);
		Emu.SetPrecompileCacheOption(emu_precompilation_option_t{ .is_fast = false });

		std::optional<std::string> db_config;

		if (config_database* db = m_game_list->GetConfigDatabase(); db && db->has_config(info->serial))
		{
			const std::optional<std::string> config = db->get_config(info->serial);

			if (!config)
			{
				gui_log.error("Big Picture Mode: no database config found for '%s'", info->serial);
				return false;
			}

			db_config = *config;
		}
		else if (!info->serial.empty())
		{
			db_config = std::string();
		}

		const std::string path = fs::is_file(info->path) ? fs::get_parent_dir(info->path) : info->path;

		if (const auto error = Emu.BootGame(path, info->serial, true, mode, "", db_config); error != game_boot_result::no_errors)
		{
			gui_log.error("Big Picture Mode: could not create the caches of %s: %s", path, error);
			return false;
		}

		return true;
	}

	void window::open_pad_settings(const game_ptr& game)
	{
		gui_log.notice("Big Picture Mode: opening the gamepad settings (game=%s)", game ? game->info->serial : "global");
		push_page(make_pad_settings_page(*this, game));
	}

	void window::restart_input()
	{
		if (m_state == state::main && isVisible())
		{
			m_input->stop();
			m_input->start();
		}
	}

	void window::set_state(state new_state)
	{
		// Leaving the loading screen: the shaders can't be skipped from here anymore
		if (new_state != state::booting && m_shader_skip_available)
		{
			m_shader_skip_available = false;
			m_shader_skip = 0.0;
			g_frontend_reads_input = false;

			if (new_state == state::game_running)
			{
				m_input->stop();
			}
		}

		m_state = new_state;
		m_state_time = 0.0;

		if (new_state == state::main)
		{
			if (page* p = current_page())
			{
				p->on_enter();
			}
		}
	}

	void window::keep_display_awake()
	{
		m_display_awake_timer.start();

		// Telling the system once every few seconds is enough
		if (m_display_awake_last.isValid() && m_display_awake_last.elapsed() < 10'000)
		{
			return;
		}

		m_display_awake_last.restart();
		display_sleep_user_activity(true);
	}

	void window::push_page(std::unique_ptr<page> new_page)
	{
		if (!new_page)
		{
			return;
		}

		const bool overlay = new_page->is_overlay();
		m_pages.push_back(std::move(new_page));
		m_pages.back()->on_enter();

		if (!overlay)
		{
			m_page_anim = 0.0;
		}
	}

	void window::pop_page()
	{
		if (m_pages.size() <= 1)
		{
			return;
		}

		const bool overlay = m_pages.back()->is_overlay();

		m_pages.back()->on_leave();
		m_closed_pages.push_back(std::move(m_pages.back()));
		m_pages.pop_back();

		m_pages.back()->on_enter();

		if (!overlay)
		{
			m_page_anim = 0.0;
		}
	}

	void window::pop_to_root()
	{
		while (m_pages.size() > 1)
		{
			pop_page();
		}
	}

	void window::show_tab(int tab)
	{
		pop_to_root();

		if (auto* root = dynamic_cast<main_page*>(m_pages.front().get()))
		{
			root->set_tab(tab);
		}
	}

	page* window::base_page() const
	{
		for (auto it = m_pages.rbegin(); it != m_pages.rend(); ++it)
		{
			if (!(*it)->is_overlay())
			{
				return it->get();
			}
		}

		return nullptr;
	}

	page* window::push_busy(const QString& text)
	{
		auto busy = std::make_unique<busy_dialog>(*this, text);
		page* ptr = busy.get();
		push_page(std::move(busy));
		return ptr;
	}

	void window::pop_busy(page* busy)
	{
		if (current_page() == busy)
		{
			pop_page();
			return;
		}

		// Something was opened on top of it. Remove it quietly.
		for (auto it = m_pages.begin(); it != m_pages.end(); ++it)
		{
			if (it->get() == busy)
			{
				(*it)->on_leave();
				m_closed_pages.push_back(std::move(*it));
				m_pages.erase(it);
				return;
			}
		}
	}

	void window::show_message(const QString& title, const QString& text, bool is_error, std::function<void()> on_close)
	{
		push_page(std::make_unique<message_dialog>(*this, title, text, std::vector<dialog_button>{ { tr("OK"), std::move(on_close) } }, 0, is_error ? ui_sound::error : ui_sound::ok));
	}

	void window::ask(const QString& title, const QString& text, const QString& yes_text, std::function<void()> on_yes, bool danger, std::function<void()> on_no)
	{
		std::vector<dialog_button> buttons =
		{
			{ tr("Cancel"), std::move(on_no) },
			{ yes_text, std::move(on_yes), danger ? button_style::danger : button_style::normal },
		};

		auto dlg = std::make_unique<message_dialog>(*this, title, text, std::move(buttons), 0, danger ? ui_sound::error : ui_sound::ok);
		push_page(std::move(dlg));
	}

	void window::ask_text(text_input_options options)
	{
		push_page(std::make_unique<osk_page>(*this, std::move(options)));
	}

	QSizeF window::virtual_size() const
	{
		const qreal scale = height() / virtual_height;
		return QSizeF(scale > 0.0 ? width() / scale : virtual_height * 16.0 / 9.0, virtual_height);
	}

	QSizeF window::ui_size() const
	{
		const QSizeF size = virtual_size();
		return QSizeF(size.width() / m_ui_scale, size.height() / m_ui_scale);
	}

	void window::tick()
	{
		// Clamp the time step so that a hitch doesn't make animations jump
		const double dt = std::min(0.1, m_frame_timer.restart() / 1000.0);
		m_time += dt;
		m_state_time += dt;

		if (m_button_depth == 0)
		{
			m_closed_pages.clear();
		}

		update_bridged_dialogs();

		switch (m_state)
		{
		case state::intro:
		{
			if (!m_multimedia_ready && (m_play_movies || m_play_music))
			{
				m_multimedia_ready = true;
				QAudioOutput output;
				QMediaPlayer player;
				player.setAudioOutput(&output);
			}

			m_intro.update(dt);

			if (!m_intro.is_running())
			{
				set_state(state::main);
			}
			break;
		}
		case state::launching:
		{
			if (m_state_time >= launch_duration)
			{
				const bool precompile = m_gui_settings->GetValue(settings::precompile).toBool() && !m_launch_game->info->is_iso_file && m_launch_savestate.empty();
				set_state(precompile ? state::compiling : state::booting);
			}
			break;
		}
		case state::compiling:
		{
			if (m_compile_canceled && !m_compile_cancel_sent && m_boot_requested && (Emu.IsRunning() || Emu.IsPaused()))
			{
				gui_log.notice("Big Picture Mode: canceling the cache compilation");
				m_compile_cancel_sent = true;
				Emu.GracefulShutdown(false, true);
			}

			if (!m_boot_requested && m_state_time > 0.45 && m_launch_game)
			{
				m_boot_requested = true;

				gui_log.notice("Big Picture Mode: compiling the PPU cache of '%s' (%s)", m_launch_game->info->path, m_launch_game->info->serial);

				if (!start_cache_build(m_launch_game->info, m_launch_mode))
				{
					gui_log.warning("Big Picture Mode: cache compilation could not be started");

					if (m_compile_only)
					{
						m_launch_game.reset();
						set_state(state::main);
					}
					else
					{
						m_boot_requested = false;
						set_state(state::booting);
					}
				}
			}
			break;
		}
		case state::booting:
		{
			update_shader_skip(dt);

			if (!m_boot_requested && m_state_time > 0.45 && m_launch_game)
			{
				m_boot_requested = true;

				// Release the controller before the game grabs it
				m_input->stop();

				gui_log.notice("Big Picture Mode: booting '%s' (%s) savestate='%s'", m_launch_game->info->path, m_launch_game->info->serial, m_launch_savestate);

				set_handles_game(true);

				if (!m_launch_savestate.empty())
				{
					m_loading_text = tr("Loading savestate of %0").arg(m_launch_game->title);
					m_boot_blocking = true;
					repaint();
				}

				Q_EMIT request_boot(m_launch_game->info, m_launch_mode, m_launch_savestate);
				m_boot_blocking = false;

				if (m_state == state::booting && Emu.IsStopped(true))
				{
					// Booting failed. Any error dialogs have been closed already, so just come back.
					gui_log.warning("Big Picture Mode: boot failed, returning to Big Picture Mode");
					on_emulation_stopped();
				}
				else if (m_state == state::booting)
				{
					// Stay on top of the new game window while the game loads
					raise();
					activateWindow();
				}
			}
			else if (m_game_started)
			{
				const std::string progress_text = g_progr_text;
				rsx::thread* renderer = rsx::get_current_renderer();
				const bool renderer_busy = (renderer && !renderer->is_initialized) || rsx::g_shader_loading_progress.active;
				const bool busy = renderer_busy || !progress_text.empty() || g_progr_ptotal != g_progr_pdone || g_progr_ftotal != g_progr_fdone;
				const u64 frames = renderer ? renderer->display_ctrl().get_presented_guest_frames() : 0;

				if (busy)
				{
					m_progress_idle_time = 0.0;
					m_idle_frame_mark = frames;
				}
				else
				{
					m_progress_idle_time += dt;
				}

				const bool fresh_frames = frames >= m_idle_frame_mark + 3;

				if ((m_progress_idle_time > 0.6 && (fresh_frames || m_progress_idle_time > 5.0)) || (!renderer_busy && m_state_time > 120.0))
				{
					hide_for_game();
					return;
				}
			}
			else if (m_relaunching || m_closing_game)
			{
				// The savestate failed and the game keeps running
				if (Emu.savestate_failure_count != m_savestate_failures)
				{
					return_to_game_menu(tr("The savestate could not be created. The game keeps running.\n\nEnabling \"SPU Savestates-Compatible Mode\" in the advanced settings of the game may fix this."));
					return;
				}

				m_pending_time = (Emu.IsStopped() || m_relaunch_stopped) ? 0.0 : m_pending_time + dt;

				if (m_pending_time > 15.0)
				{
					return_to_game_menu(tr("The game didn't react. It keeps running."));
					return;
				}

				// Give up if the game doesn't come back
				m_stopped_time = (m_relaunching && Emu.IsStopped(true)) ? m_stopped_time + dt : 0.0;

				if (m_stopped_time > 5.0)
				{
					gui_log.warning("Big Picture Mode: the game didn't start again, returning to Big Picture Mode");
					m_relaunching = false;
					on_emulation_stopped();
					return;
				}
			}
			break;
		}
		case state::exiting:
		{
			if (m_state_time >= exit_duration)
			{
				m_timer.stop();
				m_input->stop();
				m_movie.stop();

				if (m_exit_quits)
				{
					Q_EMIT request_quit();
				}
				else
				{
					Q_EMIT request_exit();
				}
				return;
			}
			break;
		}
		case state::game_menu_opening:
		{
			if (Emu.IsStopped())
			{
				return;
			}

			if (!m_game_frame.isNull() || m_state_time > 0.3)
			{
				finish_open_home_menu();
			}
			return;
		}
		case state::main:
		case state::game_running:
		case state::game_menu:
			break;
		}

		if (m_state == state::game_running && !m_dialog_over_game)
		{
			return;
		}

		if (m_state == state::main || m_state == state::game_menu)
		{
			m_fade_in = approach(m_fade_in, 0.0, dt, 7.0);
		}

		page* base = base_page();

		m_page_anim = approach(m_page_anim, 1.0, dt, 9.0);
		m_backdrop_dim = approach(m_backdrop_dim, base ? base->backdrop_dim() : 0.55, dt, 6.0);
		m_menu_anim = approach(m_menu_anim, m_menu_open ? 1.0 : 0.0, dt, 16.0);
		m_backdrop_fade = std::min(1.0, m_backdrop_fade + dt / 0.45);

		// Keep the pages below overlays animated as well
		for (auto it = m_pages.rbegin(); it != m_pages.rend(); ++it)
		{
			(*it)->update(dt);

			if (!(*it)->is_overlay())
			{
				break;
			}
		}

		update_backdrop();
		update_movie(dt);
		update();
	}

	void window::update_shader_skip(double dt)
	{
		auto& shaders = rsx::g_shader_loading_progress;
		const bool available = m_state == state::booting && shaders.active && shaders.can_skip();

		if (available != m_shader_skip_available)
		{
			m_shader_skip_available = available;
			m_shader_skip = 0.0;

			g_frontend_reads_input = available;

			if (available)
			{
				m_input->start(true);
			}
			else
			{
				m_input->stop();
			}
		}

		if (!available)
		{
			return;
		}

		const bool held = m_skip_key_held || m_input->is_held(button::confirm);
		m_shader_skip = std::clamp(m_shader_skip + (held ? dt / 1.0 : -dt / 0.5), 0.0, 1.0);

		if (m_shader_skip >= 1.0)
		{
			gui_log.notice("Big Picture Mode: skipping the shader compilation");
			play_ui_sound(ui_sound::accept);
			shaders.request_skip();
		}
	}

	void window::update_movie(double dt)
	{
		page* p = base_page();

		// The window itself may not get the focus back after a game window closed, so check the whole application
		const bool in_foreground = QGuiApplication::applicationState() == Qt::ApplicationActive && isVisible() && !isMinimized();

		if (m_state != state::main || m_menu_open || !p || !in_foreground || current_page() != p)
		{
			m_movie.stop();
			m_movie_candidate.reset();
			return;
		}

		const game_ptr game = p->focused_game();

		if (game != m_movie_candidate)
		{
			m_movie_candidate = game;
			m_movie_delay = m_media_fade_in ? 0.3 : 0.4;
			m_movie.stop();
		}

		m_movie_delay -= dt;

		if (m_movie_delay > 0.0 || m_state_time < (m_media_fade_in ? 0.6 : 0.2))
		{
			return;
		}

		m_movie.play(game, m_play_movies, m_play_music, m_media_fade_in);
	}

	void window::update_backdrop()
	{
		const page* base = base_page();
		const QPixmap backdrop = base ? base->backdrop() : QPixmap();

		if (backdrop.cacheKey() == m_backdrop.cacheKey())
		{
			return;
		}

		if (m_backdrop_fade >= 0.5 || m_backdrop_old.isNull())
		{
			m_backdrop_old = m_backdrop;
		}

		m_backdrop = backdrop;
		m_backdrop_fade = 0.0;
	}

	void window::on_button(button btn, bool is_repeat)
	{
		struct depth_guard
		{
			u32& depth;
			explicit depth_guard(u32& d) : depth(d) { depth++; }
			~depth_guard() { depth--; }
		} guard(m_button_depth);

		// Dialogs of the rest of RPCS3 can be answered in any state
		if (page* p = current_page(); p && p->is_system_dialog() && m_state != state::main && m_state != state::game_menu)
		{
			dispatch_button(btn, is_repeat);
			return;
		}

		switch (m_state)
		{
		case state::intro:
			if (!is_repeat)
			{
				m_intro.skip();
			}
			return;
		case state::main:
			break;
		case state::game_menu:
			dispatch_button(btn, is_repeat);
			return;
		case state::compiling:
			if (btn == button::cancel && m_boot_requested && !m_compile_canceled)
			{
				play_ui_sound(ui_sound::cancel);
				m_compile_canceled = true;
				m_compile_cancel_sent = false;
			}
			return;
		default:
			return;
		}

		if (m_menu_open)
		{
			menu_button(btn);
			return;
		}

		page* p = current_page();

		if (p && p->grabs_all_buttons())
		{
			dispatch_button(btn, is_repeat);
			return;
		}

		if ((btn == button::start || btn == button::ps) && (!p || !p->is_overlay()))
		{
			if (!is_repeat)
			{
				open_menu();
			}
			return;
		}

		dispatch_button(btn, is_repeat);
	}

	void window::dispatch_button(button btn, bool is_repeat)
	{
		page* p = current_page();

		if (!p)
		{
			return;
		}

		const usz depth = m_pages.size();
		const bool overlay = p->is_overlay();

		p->on_button(btn, is_repeat);

		if (btn == button::cancel && m_pages.size() < depth && !overlay)
		{
			play_ui_sound(ui_sound::cancel);
		}
	}

	static bool is_confirm_key(int key)
	{
		return key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space;
	}

	void window::keyReleaseEvent(QKeyEvent* event)
	{
		if (!event->isAutoRepeat() && is_confirm_key(event->key()))
		{
			m_skip_key_held = false;
		}

		if (m_game_window && m_game_window_shown)
		{
			QCoreApplication::sendEvent(m_game_window.data(), event);
			return;
		}

		QWidget::keyReleaseEvent(event);
	}

	QPointF window::stick(bool right) const
	{
		return m_input ? m_input->stick(right) : QPointF();
	}

	bool window::is_button_held(button btn) const
	{
		return m_input && m_input->is_held(btn);
	}

	void window::keyPressEvent(QKeyEvent* event)
	{
		if (m_game_window && m_game_window_shown)
		{
			QCoreApplication::sendEvent(m_game_window.data(), event);
			return;
		}

		set_glyph_set(glyph_set::keyboard);

		// Hold to skip the shader compilation on the loading screen
		if (m_state == state::booting || m_state == state::compiling)
		{
			if (!event->isAutoRepeat() && is_confirm_key(event->key()))
			{
				m_skip_key_held = true;
				event->accept();
				return;
			}
		}

		if ((m_state == state::main || m_state == state::game_menu) && !m_menu_open)
		{
			if (page* p = current_page(); p && p->on_key(event))
			{
				event->accept();
				return;
			}
		}

		static const std::map<int, button> key_map =
		{
			{ Qt::Key_Up, button::up },
			{ Qt::Key_Down, button::down },
			{ Qt::Key_Left, button::left },
			{ Qt::Key_Right, button::right },
			{ Qt::Key_Return, button::confirm },
			{ Qt::Key_Enter, button::confirm },
			{ Qt::Key_Space, button::confirm },
			{ Qt::Key_Escape, button::cancel },
			{ Qt::Key_Backspace, button::cancel },
			{ Qt::Key_Tab, button::triangle },
			{ Qt::Key_X, button::square },
			{ Qt::Key_Q, button::l1 },
			{ Qt::Key_E, button::r1 },
			{ Qt::Key_PageUp, button::l2 },
			{ Qt::Key_PageDown, button::r2 },
			{ Qt::Key_Z, button::l3 },
			{ Qt::Key_C, button::r3 },
			{ Qt::Key_F1, button::start },
			{ Qt::Key_Menu, button::start },
			{ Qt::Key_F2, button::select },
			{ Qt::Key_Home, button::ps },
			{ Qt::Key_F3, button::quick_menu },
		};

		if (const auto it = key_map.find(event->key()); it != key_map.cend())
		{
			on_button(it->second, event->isAutoRepeat());
			event->accept();
			return;
		}

		QWidget::keyPressEvent(event);
	}

	void window::closeEvent(QCloseEvent* event)
	{
		// Closing the window while a game runs inside of it stops the game first
		if (m_game_window && (m_state == state::game_running || m_state == state::game_menu_opening || m_state == state::game_menu))
		{
			event->ignore();

			if (m_state == state::game_menu)
			{
				exit_game(false);
			}
			else
			{
				Emu.GracefulShutdown(false);
			}
			return;
		}

		if (m_state != state::exiting)
		{
			event->ignore();
			exit_big_picture(false);
			return;
		}

		QWidget::closeEvent(event);
	}

	void window::open_menu()
	{
		play_ui_sound(ui_sound::accept);
		m_menu_open = true;
		m_menu_selected = 0;
	}

	void window::close_menu()
	{
		m_menu_open = false;
	}

	void window::menu_button(button btn)
	{
		switch (btn)
		{
		case button::up:
			m_menu_selected = m_menu_selected > 0 ? m_menu_selected - 1 : m_menu_items.size() - 1;
			play_ui_sound(ui_sound::cursor);
			break;
		case button::down:
			m_menu_selected = (m_menu_selected + 1) % m_menu_items.size();
			play_ui_sound(ui_sound::cursor);
			break;
		case button::confirm:
			if (m_menu_selected < m_menu_items.size())
			{
				play_ui_sound(ui_sound::accept);
				m_menu_items[m_menu_selected].action();
			}
			break;
		case button::cancel:
		case button::start:
		case button::ps:
		case button::right:
			play_ui_sound(ui_sound::cancel);
			close_menu();
			break;
		default:
			break;
		}
	}

	// Asks the OS to shut down, restart or suspend the computer
	static bool run_system_power_command(window::power_action action)
	{
		const auto start = [](const QString& program, const QStringList& args)
		{
			const bool ok = QProcess::startDetached(program, args);
			gui_log.notice("Big Picture Mode: running '%s %s' (ok=%d)", program, args.join(' '), ok);
			return ok;
		};

#if defined(_WIN32)
		switch (action)
		{
		case window::power_action::shutdown: return start("shutdown", { "/s", "/t", "0" });
		case window::power_action::restart: return start("shutdown", { "/r", "/t", "0" });
		case window::power_action::sleep:
		{
			using suspend_fn = BOOLEAN(WINAPI*)(BOOLEAN, BOOLEAN, BOOLEAN);
			HMODULE lib = LoadLibraryW(L"powrprof.dll");
			const auto suspend = lib ? reinterpret_cast<suspend_fn>(GetProcAddress(lib, "SetSuspendState")) : nullptr;
			const bool ok = suspend && suspend(FALSE, FALSE, FALSE);
			gui_log.notice("Big Picture Mode: SetSuspendState (ok=%d)", ok);
			if (lib) FreeLibrary(lib);
			return ok;
		}
		}
#elif defined(__APPLE__)
		switch (action)
		{
		case window::power_action::shutdown: return start("osascript", { "-e", "tell application \"System Events\" to shut down" });
		case window::power_action::restart: return start("osascript", { "-e", "tell application \"System Events\" to restart" });
		case window::power_action::sleep: return start("pmset", { "sleepnow" });
		}
#else
		switch (action)
		{
		case window::power_action::shutdown: return start("systemctl", { "poweroff" }) || start("loginctl", { "poweroff" });
		case window::power_action::restart: return start("systemctl", { "reboot" }) || start("loginctl", { "reboot" });
		case window::power_action::sleep: return start("systemctl", { "suspend" }) || start("loginctl", { "suspend" });
		}
#endif
		return false;
	}

	void window::system_power(power_action action)
	{
		const auto run = [this, action]()
		{
			if (!run_system_power_command(action))
			{
				show_message(tr("Power"), tr("The system didn't accept the request."), true);
				return;
			}

			// Close RPCS3 properly before the system goes down
			if (action != power_action::sleep)
			{
				exit_big_picture(true);
			}
		};

		if (action == power_action::sleep)
		{
			run();
			return;
		}

		const bool shutdown = action == power_action::shutdown;
		ask(shutdown ? tr("Shut Down") : tr("Restart"),
			shutdown ? tr("Quit RPCS3 and shut down the computer?") : tr("Quit RPCS3 and restart the computer?"),
			shutdown ? tr("Shut Down") : tr("Restart"), run, true);
	}

	void window::open_power_menu()
	{
		struct action
		{
			QString text;
			std::function<void()> run;
		};

		const std::vector<action> actions =
		{
			{ tr("Shut Down"), [this]() { system_power(power_action::shutdown); } },
			{ tr("Sleep"), [this]() { system_power(power_action::sleep); } },
			{ tr("Restart"), [this]() { system_power(power_action::restart); } },
			{ tr("Quit RPCS3"), [this]() { exit_big_picture(true); } },
			{ tr("Exit Big Picture Mode"), [this]() { exit_big_picture(false); } },
			{ tr("Minimize RPCS3"), [this]() { showMinimized(); } },
			{ tr("Cancel"), nullptr },
		};

		std::vector<QString> texts;
		for (const action& a : actions)
		{
			texts.push_back(a.text);
		}

		auto dialog = std::make_unique<choice_dialog>(*this, tr("Power"), std::move(texts), -1, [actions](int index)
		{
			if (index >= 0 && static_cast<usz>(index) < actions.size() && actions[index].run)
			{
				actions[index].run();
			}
		});

		dialog->set_separators({ 2 });
		push_page(std::move(dialog));
	}

	void window::exit_big_picture(bool quit)
	{
		m_menu_open = false;
		m_exit_quits = quit;
		set_state(state::exiting);
	}

	QPixmap window::movie_frame(const game_ptr& game, const QPixmap& base) const
	{
		QPixmap frame = m_movie.frame(game);

		if (frame.isNull())
		{
			return {};
		}

		const qreal opacity = m_movie.frame_opacity();

		if (opacity >= 1.0 || base.isNull())
		{
			return frame;
		}

		QPixmap blended(frame.size());
		blended.fill(Qt::transparent);

		QPainter bp(&blended);
		bp.setRenderHint(QPainter::SmoothPixmapTransform, true);
		bp.drawPixmap(blended.rect(), base);
		bp.setOpacity(opacity);
		bp.drawPixmap(0, 0, frame);
		bp.end();

		return blended;
	}

	void window::draw_game_icon(QPainter& p, const QRectF& rect, const game_ptr& game, bool allow_movie)
	{
		QPixmap icon = m_library->icon(game);

		if (allow_movie)
		{
			if (QPixmap frame = movie_frame(game, icon); !frame.isNull())
			{
				icon = std::move(frame);
			}
		}

		if (icon.isNull())
		{
			draw_game_tile(p, rect, icon, game->title, 0.0, tile_style::flat);
			return;
		}

		p.save();
		p.setRenderHint(QPainter::SmoothPixmapTransform, true);
		draw_pixmap_cover(p, rect, icon);
		p.restore();
	}

	void window::draw_game_art(QPainter& p, const QRectF& rect, const game_ptr& game, qreal focus, bool allow_movie)
	{
		bool fallback = false;
		QPixmap art = m_library->art(game, &fallback);
		const art_mode mode = m_library->get_art_mode();

		if (allow_movie && mode == art_mode::icons)
		{
			if (QPixmap frame = movie_frame(game, art); !frame.isNull())
			{
				art = std::move(frame);
			}
		}

		tile_style style = tile_style::flat;

		if (mode != art_mode::icons)
		{
			if (fallback)
			{
				style = tile_style::fallback;
			}
			else if (mode == art_mode::covers_3d)
			{
				style = tile_style::box_3d;
			}
		}

		draw_game_tile(p, rect, art, game->title, focus, style);
	}

	void window::paintEvent(QPaintEvent* /*event*/)
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setRenderHint(QPainter::TextAntialiasing, true);
		p.setRenderHint(QPainter::SmoothPixmapTransform, true);

		const qreal scale = height() / virtual_height;
		p.scale(scale, scale);
		const QSizeF size = virtual_size();

		if (m_state == state::booting || m_state == state::compiling)
		{
			paint_loading(p, size);
			paint_system_dialogs(p);
			return;
		}

		const qreal fade = ease_in_out_cubic(m_backdrop_fade);
		const qreal backdrop_presence = std::clamp((m_backdrop.isNull() ? 0.0 : fade) + (m_backdrop_old.isNull() ? 0.0 : 1.0 - fade), 0.0, 1.0);
		m_background.paint(p, size, m_time, m_intro.is_running() ? m_intro.wave_reveal() : 1.0, 1.0 - backdrop_presence * m_intro.ui_opacity());

		const qreal ui_opacity = m_intro.ui_opacity();

		if (ui_opacity > 0.0)
		{
			p.setOpacity(ui_opacity);
			paint_backdrop(p, size);

			// The interface is scaled on top of the background
			p.save();
			p.scale(m_ui_scale, m_ui_scale);
			const QSizeF ui = ui_size();

			// Paint the top-most regular page and the overlays above it
			usz first = m_pages.empty() ? 0 : m_pages.size() - 1;
			while (first > 0 && m_pages[first]->is_overlay())
			{
				first--;
			}

			for (usz i = first; i < m_pages.size(); i++)
			{
				page* current = m_pages[i].get();

				// Pages slide in a little when they are opened
				const qreal t = current->is_overlay() ? 1.0 : ease_out_cubic(m_page_anim);
				p.save();
				p.setOpacity(ui_opacity * t);
				p.translate(36.0 * (1.0 - t), 0.0);
				current->paint(p, ui);
				p.restore();

				// The bars belong to the regular page, below the dialogs
				if (i == first)
				{
					paint_top_bar(p, ui);
				}
			}

			paint_bottom_bar(p, ui);
			p.setOpacity(1.0);

			paint_menu(p, ui);
			p.restore();
			p.setOpacity(1.0);
		}

		m_intro.paint(p, size);

		qreal black = std::max(m_intro.black_opacity(), m_fade_in);

		if (m_state == state::exiting)
		{
			black = std::max(black, ease_in_out_cubic(m_state_time / exit_duration));
		}

		if (black > 0.0)
		{
			p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, static_cast<int>(255 * std::clamp(black, 0.0, 1.0))));
		}

		paint_launch(p, size);
	}

	void window::paint_backdrop(QPainter& p, const QSizeF& size)
	{
		const qreal base_opacity = p.opacity();
		const qreal fade = ease_in_out_cubic(m_backdrop_fade);
		const QRectF pic_rect((size.width() - 1920.0) / 2.0, 0.0, 1920.0, 1080.0);

		if (!m_backdrop_old.isNull() && fade < 1.0)
		{
			p.setOpacity(base_opacity * (1.0 - fade));
			draw_pixmap_cover(p, pic_rect, m_backdrop_old);
		}

		if (!m_backdrop.isNull())
		{
			p.setOpacity(base_opacity * fade);
			draw_pixmap_cover(p, pic_rect, m_backdrop);
		}

		p.setOpacity(base_opacity);

		// Keep the bars readable and darken the picture as much as the page needs it
		const QRectF rect(QPointF(0, 0), size);
		const qreal dim = m_backdrop_dim;

		QLinearGradient shade(0, 0, 0, size.height());
		shade.setColorAt(0.0, QColor(0, 0, 0, 130));
		shade.setColorAt(0.09, QColor(0, 0, 0, static_cast<int>(255 * dim * 0.6)));
		shade.setColorAt(0.5, QColor(0, 0, 0, static_cast<int>(255 * dim * 0.75)));
		shade.setColorAt(0.9, QColor(4, 6, 10, static_cast<int>(std::max(110.0, 255 * dim))));
		shade.setColorAt(1.0, QColor(4, 6, 10, 170));
		p.fillRect(rect, shade);
	}

	void window::paint_top_bar(QPainter& p, const QSizeF& size)
	{
		const QDateTime now = QDateTime::currentDateTime();
		const qreal right = size.width() - metrics::margin;
		const qreal center_y = metrics::top_bar_height / 2.0;

		p.save();

		if (!m_logo.isNull())
		{
			const qreal h = metrics::logo_height;
			const qreal w = h * m_logo.width() / m_logo.height();
			p.drawImage(QRectF(metrics::margin, center_y - h / 2, w, h), m_logo);
		}

		// Clock
		const QFont clock_font = make_font(32, QFont::DemiBold);
		const QString clock = format_time(now.time());
		const qreal clock_w = text_width(p, clock_font, clock);
		p.setFont(clock_font);
		draw_text_shadowed(p, QRectF(right - clock_w, center_y - 22, clock_w, 44), Qt::AlignRight | Qt::AlignVCenter, clock, colors::text);

		qreal x = right - clock_w - 32;

		// Active user
		if (!m_user_name.isEmpty())
		{
			const QFont user_font = clock_font;
			const qreal name_w = text_width(p, user_font, m_user_name);
			p.setFont(user_font);
			draw_text_shadowed(p, QRectF(x - name_w, center_y - 22, name_w, 44), Qt::AlignRight | Qt::AlignVCenter, m_user_name, colors::text);
			x -= name_w + 12;

			if (!m_user_avatar.isNull())
			{
				const QRectF avatar(x - 40, center_y - 20, 40, 40);
				p.setRenderHint(QPainter::Antialiasing, true);
				QPainterPath clip;
				clip.addRoundedRect(avatar, 8, 8);
				p.save();
				p.setClipPath(clip);
				draw_pixmap_cover(p, avatar, m_user_avatar);
				p.restore();
				x -= 40;
			}

			x -= 32;
		}

		// Controller state
		if (!m_controller_connected)
		{
			// A crossed out controller
			const QImage pad = load_ui_image(QStringLiteral("home/256/gamepad-solid.png"));
			const qreal aspect = pad.isNull() ? 1.6 : static_cast<qreal>(pad.width()) / pad.height();
			const qreal h = 38.0;
			const qreal w = h * aspect;
			const QRectF rect(x - w, center_y - h / 2, w, h);

			const qreal slash_h = 32.0;
			const qreal slash_w = slash_h * aspect - 4.0;

			p.setRenderHint(QPainter::Antialiasing, true);
			p.setRenderHint(QPainter::SmoothPixmapTransform, true);
			p.setOpacity(p.opacity() * 0.85);

			if (!pad.isNull())
			{
				p.drawImage(rect, pad);
			}

			const QPointF c = rect.center();
			const QLineF slash(c.x() - slash_w / 2, c.y() + slash_h / 2, c.x() + slash_w / 2, c.y() - slash_h / 2);
			p.setPen(QPen(QColor(10, 12, 18), 7.0, Qt::SolidLine, Qt::RoundCap));
			p.drawLine(slash);
			p.setPen(QPen(QColor(230, 70, 70), 3.5, Qt::SolidLine, Qt::RoundCap));
			p.drawLine(slash);
		}

		p.restore();
	}

	void window::paint_bottom_bar(QPainter& p, const QSizeF& size)
	{
		const QRectF bar(0, size.height() - metrics::bottom_bar_height, size.width(), metrics::bottom_bar_height);
		const qreal center_y = bar.center().y();
		constexpr qreal glyph_size = 34.0;

		p.save();
		p.fillRect(bar, colors::bar);

		const QFont hint_font = make_font(20, QFont::Bold, 1.2);
		p.setFont(hint_font);

		const auto hint_width = [&](const QString& text) { return text_width(p, hint_font, text); };
		const auto glyph_width = [](button btn) { return button_glyph_width(btn, glyph_size); };

		const auto draw_hint = [&](qreal x, const hint& h) -> qreal
		{
			const qreal glyph_w = glyph_width(h.btn);
			draw_button_glyph(p, h.btn, QPointF(x + glyph_w / 2, center_y), glyph_size);
			const QString text = h.text.toUpper();
			p.setFont(hint_font);
			p.setPen(colors::text);
			p.drawText(QRectF(x + glyph_w + 12, bar.top(), hint_width(text), bar.height()), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, text);
			return glyph_w + 12 + hint_width(text);
		};

		page* current = current_page();

		qreal left_x = metrics::margin;

		if (m_state != state::game_menu && (!current || !current->is_overlay()))
		{
			left_x += draw_hint(left_x, { button::start, tr("Menu") }) + 36;
		}

		// A new version of RPCS3 is available
		if (m_update_available && m_state == state::main)
		{
			const QFont font = make_font(16, QFont::Bold, 1.0);
			const QString text = tr("New RPCS3 version available").toUpper();
			const qreal w = text_width(p, font, text) + 32;
			const QRectF pill(left_x, center_y - 16, w, 32);
			p.setPen(Qt::NoPen);
			p.setBrush(colors::peach);
			p.drawRoundedRect(pill, 16, 16);
			p.setFont(font);
			p.setPen(colors::deepest_midnight);
			p.drawText(pill, Qt::AlignCenter | Qt::TextDontClip, text);
			p.setFont(hint_font);
		}

		const std::vector<hint> hints = m_menu_open
			? std::vector<hint>{ { button::confirm, tr("Select") }, { button::cancel, tr("Back") } }
			: (current ? current->hints() : std::vector<hint>{});

		qreal total_w = 0.0;
		for (const hint& h : hints)
		{
			total_w += glyph_width(h.btn) + 12 + hint_width(h.text.toUpper()) + 36;
		}

		qreal x = size.width() - metrics::margin - total_w + 36;
		for (const hint& h : hints)
		{
			x += draw_hint(x, h) + 36;
		}

		p.restore();
	}

	void window::paint_menu(QPainter& p, const QSizeF& size)
	{
		if (m_menu_anim <= 0.0)
		{
			return;
		}

		const qreal t = ease_out_cubic(m_menu_anim);

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);

		// Dim everything behind the menu
		p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, static_cast<int>(130 * t)));

		const QRectF panel(-menu_width * (1.0 - t), 0, menu_width, size.height() - metrics::bottom_bar_height);
		QLinearGradient panel_gradient(panel.topLeft(), panel.topRight());
		panel_gradient.setColorAt(0.0, QColor(0x11, 0x15, 0x25, 250));
		panel_gradient.setColorAt(1.0, QColor(0x19, 0x1F, 0x36, 250));
		p.fillRect(panel, panel_gradient);

		// Accent line in the current XMB color
		p.fillRect(QRectF(panel.right() - 3, 0, 3, panel.height()), colors::purple);

		// Logo
		if (!m_logo.isNull())
		{
			const qreal h = 44.0;
			const qreal w = h * m_logo.width() / m_logo.height();
			p.drawImage(QRectF(panel.left() + 40, 48, w, h), m_logo);
		}

		// Active user
		qreal y = 130.0;
		if (!m_user_name.isEmpty())
		{
			const QRectF avatar(panel.left() + 40, y, 56, 56);
			if (!m_user_avatar.isNull())
			{
				QPainterPath clip;
				clip.addRoundedRect(avatar, 10, 10);
				p.save();
				p.setClipPath(clip);
				draw_pixmap_cover(p, avatar, m_user_avatar);
				p.restore();
			}

			const QFont name_font = make_font(24, QFont::DemiBold);
			p.setPen(colors::text);
			p.setFont(name_font);
			p.drawText(QRectF(avatar.right() + 18, y, menu_width - 160, avatar.height()), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, name_font, m_user_name, menu_width - 160));
			y += 90.0;
		}

		qreal items_h = 0.0;
		qreal selected_top = 0.0;
		qreal selected_bottom = 0.0;

		for (usz i = 0; i < m_menu_items.size(); i++)
		{
			if (i == m_menu_selected) selected_top = items_h;
			items_h += 72.0;
			if (i == m_menu_selected) selected_bottom = items_h;
			if (m_menu_items[i].separator_after) items_h += 30.0;
		}

		const qreal items_top = y;
		const qreal available = std::max(1.0, panel.bottom() - 20.0 - items_top);
		const qreal squeeze = std::clamp(available / std::max(1.0, items_h), 0.8, 1.0);
		const qreal scroll = std::clamp(selected_bottom * squeeze - available, 0.0, std::max(0.0, items_h * squeeze - available));
		y = items_top - std::min(scroll, selected_top * squeeze);

		p.save();
		p.setClipRect(QRectF(panel.left(), items_top - 6, panel.width(), available + 6));
		p.setFont(make_font(26, QFont::DemiBold));

		for (usz i = 0; i < m_menu_items.size(); i++)
		{
			const bool selected = i == m_menu_selected;
			const QRectF item(panel.left() + 24, y, menu_width - 48, 62 * squeeze);

			if (selected)
			{
				draw_button_plate(p, item, 1.0, button_style::normal, 8.0);
			}

			const QColor fg = selected ? colors::focus_text : colors::text;
			qreal text_left = 22;

			const QString& icon_name = m_menu_items[i].icon;
			if (const QImage icon = icon_name.startsWith(':') ? QImage(icon_name) : load_ui_image(QStringLiteral("home/256/") + icon_name); !icon.isNull())
			{
				const QRectF icon_rect(item.left() + 20, item.center().y() - 15, 30, 30);
				QImage tinted = icon.scaled(QSize(60, 60), Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
				{
					QPainter tp(&tinted);
					tp.setCompositionMode(QPainter::CompositionMode_SourceIn);
					tp.fillRect(tinted.rect(), colors::focus_text);
				}
				p.drawImage(QRectF(icon_rect.center().x() - icon_rect.height() * tinted.width() / tinted.height() / 2, icon_rect.top(), icon_rect.height() * tinted.width() / tinted.height(), icon_rect.height()), tinted);
				text_left = 66;
			}

			p.setPen(fg);
			p.setFont(make_font(26, QFont::DemiBold));
			p.drawText(item.adjusted(text_left, 0, -22, 0), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, m_menu_items[i].text);
			y += 72.0 * squeeze;

			// Separate the exit items
			if (m_menu_items[i].separator_after)
			{
				p.fillRect(QRectF(panel.left() + 40, y + 8 * squeeze, menu_width - 80, 1), QColor(255, 255, 255, 40));
				y += 30.0 * squeeze;
			}
		}

		p.restore();
		p.restore();
	}

	qreal window::loading_art_height() const
	{
		return m_library->get_art_mode() == art_mode::icons ? icon_max_height : 400.0;
	}

	void window::paint_launch(QPainter& p, const QSizeF& size)
	{
		if (m_state != state::launching || !m_launch_game)
		{
			return;
		}

		const qreal t = std::clamp(m_state_time / launch_duration, 0.0, 1.0);
		const qreal move = ease_in_out_cubic(t);

		// Fade to black while the artwork moves to where the loading screen shows it
		p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, static_cast<int>(255 * ease_out_cubic(std::min(1.0, t * 1.6)))));

		const qreal art_h = loading_art_height();
		const QSizeF target_size(art_h * m_library->art_aspect(), art_h);
		const QRectF target(QPointF((size.width() - target_size.width()) / 2, size.height() / 2 - target_size.height() / 2 - 60), target_size);
		// The artwork starts where the (scaled) page showed it
		const QRectF from = m_launch_from.isValid() ? QRectF(m_launch_from.topLeft() * m_ui_scale, m_launch_from.size() * m_ui_scale) : target;

		const QRectF rect(
			from.left() + (target.left() - from.left()) * move,
			from.top() + (target.top() - from.top()) * move,
			from.width() + (target.width() - from.width()) * move,
			from.height() + (target.height() - from.height()) * move);

		draw_game_art(p, rect, m_launch_game, 1.0 - move, false);
	}

	void window::paint_loading(QPainter& p, const QSizeF& size)
	{
		const QRectF full(QPointF(0, 0), size);
		p.fillRect(full, Qt::black);

		if (!m_launch_game)
		{
			return;
		}

		const qreal fade = ease_out_cubic(std::min(1.0, m_state_time / 0.4));

		// The game's background picture, dimmed
		if (const QPixmap pic = m_library->background(m_launch_game); !pic.isNull())
		{
			p.setOpacity(0.45 * fade);
			draw_pixmap_cover(p, QRectF((size.width() - 1920.0) / 2.0, 0.0, 1920.0, 1080.0), pic);
			p.setOpacity(1.0);
		}

		const qreal art_h = loading_art_height();
		const QSizeF art_size(art_h * m_library->art_aspect(), art_h);
		const QRectF art(QPointF((size.width() - art_size.width()) / 2, size.height() / 2 - art_size.height() / 2 - 60), art_size);
		draw_game_art(p, art, m_launch_game, 0.0, false);

		p.setOpacity(fade);

		const QPointF center(size.width() / 2, art.bottom() + 90);
		p.setRenderHint(QPainter::Antialiasing, true);

		if (!m_boot_blocking)
		{
			QPen pen(QColor(255, 255, 255, 220), 5.0);
			pen.setCapStyle(Qt::RoundCap);
			p.setPen(pen);
			p.drawArc(QRectF(center.x() - 22, center.y() - 22, 44, 44), static_cast<int>(-m_time * 360.0 * 16.0), 100 * 16);
		}

		p.setFont(make_font(26, QFont::DemiBold, 1.5));
		const QString title = m_state == state::compiling
			? tr("Compiling PPU cache of %0").arg(m_launch_game->title)
			: !m_loading_text.isEmpty()
			? m_loading_text
			: tr("Starting %0").arg(m_launch_game->title);
		draw_text_shadowed(p, QRectF(0, center.y() + 40, size.width(), 40), Qt::AlignCenter, title.toUpper(), colors::text);

		// Progress of the emulator (module compilation and so on)
		const std::string progress_text = g_progr_text;
		const u32 ptotal = g_progr_ptotal;
		const u32 pdone = g_progr_pdone;
		const u32 ftotal = g_progr_ftotal;
		const u32 fdone = g_progr_fdone;

		bool show_bar = false;
		qreal value = 0.0;
		QString line;

		if (!progress_text.empty() || ptotal || ftotal)
		{
			show_bar = true;

			QString detail;

			if (ptotal)
			{
				value = std::min(1.0, static_cast<qreal>(pdone) / ptotal);
				detail = tr("Module %0 of %1").arg(pdone).arg(ptotal);
			}
			else if (ftotal)
			{
				value = std::min(1.0, static_cast<qreal>(fdone) / ftotal);
				detail = tr("File %0 of %1").arg(fdone).arg(ftotal);
			}

			const QString text = QString::fromStdString(progress_text).trimmed();
			line = detail.isEmpty() ? text : text.isEmpty() ? detail : text + QStringLiteral("  |  ") + detail;
		}
		else if (m_state == state::booting && rsx::g_shader_loading_progress.active)
		{
			// The renderer loads (and compiles) the shader cache
			auto& shaders = rsx::g_shader_loading_progress;
			show_bar = true;

			// Show the stage that is still running: 0 loads the shaders from disk, 1 compiles them
			u32 stage = 0;
			if (const u32 limit0 = shaders.limit[0]; limit0 && shaders.value[0] >= limit0 && shaders.limit[1])
			{
				stage = 1;
			}

			const u32 limit = shaders.limit[stage];
			const u32 done = std::min<u32>(shaders.value[stage], limit);
			value = limit ? static_cast<qreal>(done) / limit : 0.0;

			QString message = QString::fromStdString(shaders.get_message(stage)).simplified();
			if (message.isEmpty())
			{
				message = QString::fromStdString(shaders.get_text()).simplified();
			}

			line = tr("Loading shaders");

			if (!message.isEmpty())
			{
				line += QStringLiteral("  |  ") + message;
			}
		}

		if (show_bar)
		{
			const qreal bar_w = 760.0;
			const QRectF bar((size.width() - bar_w) / 2.0, center.y() + 100, bar_w, 8);

			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255, 50));
			p.drawRoundedRect(bar, 4, 4);
			p.setBrush(QColor(255, 255, 255, 230));
			p.drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width() * value, bar.height()), 4, 4);

			p.setFont(make_font(20));
			draw_text_shadowed(p, QRectF(0, bar.bottom() + 16, size.width(), 30), Qt::AlignCenter, line, colors::text_dim);
		}

		// The rest of the shaders can be skipped
		if (m_shader_skip_available)
		{
			const qreal glyph = 40.0;
			const QString text = tr("Hold to skip").toUpper();
			const QFont font = make_font(20, QFont::Bold, 1.2);
			const qreal glyph_w = button_glyph_width(button::confirm, glyph);
			const qreal w = glyph_w + 16 + text_width(p, font, text);
			const qreal x = (size.width() - w) / 2.0;
			const qreal y = center.y() + 200;

			draw_button_glyph(p, button::confirm, QPointF(x + glyph_w / 2, y), glyph);

			// Gauge around the glyph
			if (m_shader_skip > 0.0)
			{
				QPen ring(colors::blueberry, 4.0);
				ring.setCapStyle(Qt::RoundCap);
				p.setPen(ring);
				p.setBrush(Qt::NoBrush);
				const qreal r = glyph / 2 + 7;
				p.drawArc(QRectF(x + glyph_w / 2 - r, y - r, 2 * r, 2 * r), 90 * 16, -static_cast<int>(360 * 16 * m_shader_skip));
			}

			p.setFont(font);
			draw_text_shadowed(p, QRectF(x + glyph_w + 16, y - 20, w, 40), Qt::AlignLeft | Qt::AlignVCenter, text, colors::text);
		}

		// Compilation can be canceled
		if (m_state == state::compiling && !m_compile_canceled)
		{
			const qreal glyph = 34.0;
			const QString text = tr("Cancel").toUpper();
			const QFont font = make_font(20, QFont::Bold, 1.2);
			p.setFont(font);
			const qreal w = button_glyph_width(button::cancel, glyph) + 12 + text_width(p, font, text);
			const qreal x = size.width() - metrics::margin - w;
			const qreal y = size.height() - metrics::bottom_bar_height / 2.0;
			draw_button_glyph(p, button::cancel, QPointF(x + button_glyph_width(button::cancel, glyph) / 2, y), glyph);
			p.setPen(colors::text);
			p.drawText(QRectF(x + button_glyph_width(button::cancel, glyph) + 12, y - 20, w, 40), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, text);
		}
	}
}
