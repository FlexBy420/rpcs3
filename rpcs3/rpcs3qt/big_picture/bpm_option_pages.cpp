#include "stdafx.h"
#include "bpm_option_pages.h"
#include "bpm_list_page.h"
#include "bpm_dialog.h"
#include "bpm_rpcn.h"
#include "bpm_settings.h"
#include "bpm_window.h"

#include "rpcs3qt/config_adapter.h"
#include "rpcs3qt/config_database.h"
#include "rpcs3qt/content_integrity.h"
#include "rpcs3qt/downloader.h"
#include "rpcs3qt/game_compatibility.h"
#include "rpcs3qt/emu_settings.h"
#include "rpcs3qt/game_list_actions.h"
#include "rpcs3qt/game_list_frame.h"
#include "rpcs3qt/gui_settings.h"
#include "rpcs3qt/gui_application.h"
#include "rpcs3qt/persistent_settings.h"
#include "rpcs3qt/tooltips.h"
#include "Emu/Audio/audio_device_enumerator.h"
#include "Emu/emu_callbacks.h"
#include "Emu/System.h"
#include "Emu/system_config.h"
#include "Emu/system_utils.hpp"
#include "Utilities/bin_patch.h"
#include "Utilities/File.h"
#include "Crypto/utils.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QGuiApplication>
#include <QScreen>

#include <array>
#include <cmath>
#include <sstream>

LOG_CHANNEL(gui_log, "GUI");

extern const std::map<std::string_view, int> g_prx_list;

namespace bpm
{
	static int wrap(int value, int count)
	{
		return count <= 0 ? 0 : ((value % count) + count) % count;
	}

	// Emulator settings
	namespace
	{
		enum class section
		{
			cpu,
			gpu,
			audio,
			io,
			system,
			network,
			advanced,
			emulator,
			gui,
			debug,
			count
		};

		struct setting_desc
		{
			section sec;
			emu_settings_type type;
			const char* group;
			const char* label;
			QString tooltip;
		};

		QString tr_dialog(const char* text)
		{
			return QCoreApplication::translate("settings_dialog", text);
		}

		QString tr_label(const char* text)
		{
			QString result = tr_dialog(text).trimmed();

			while (result.endsWith(u':') || result.endsWith(QChar(0xFF1A)))
			{
				result.chop(1);
			}

			return result.trimmed();
		}

		QString tr_group(const char* text)
		{
			const QString result = tr_dialog(text);
			return result == QLatin1String(text) ? QCoreApplication::translate("bpm", text) : result;
		}

		tr_text section_name(section sec)
		{
			switch (sec)
			{
			case section::cpu: return tr_text::in_context("settings_dialog", QT_TRANSLATE_NOOP("settings_dialog", "CPU"));
			case section::gpu: return tr_text::in_context("settings_dialog", QT_TRANSLATE_NOOP("settings_dialog", "GPU"));
			case section::audio: return tr_text::in_context("settings_dialog", QT_TRANSLATE_NOOP("settings_dialog", "Audio"));
			case section::io: return tr_text::in_context("settings_dialog", QT_TRANSLATE_NOOP("settings_dialog", "I/O"));
			case section::system: return tr_text::in_context("settings_dialog", QT_TRANSLATE_NOOP("settings_dialog", "System"));
			case section::network: return tr_text::in_context("settings_dialog", QT_TRANSLATE_NOOP("settings_dialog", "Network"));
			case section::advanced: return tr_text::in_context("settings_dialog", QT_TRANSLATE_NOOP("settings_dialog", "Advanced"));
			case section::emulator: return tr_text::in_context("settings_dialog", QT_TRANSLATE_NOOP("settings_dialog", "Emulator"));
			case section::gui: return tr_text::in_context("settings_dialog", QT_TRANSLATE_NOOP("settings_dialog", "GUI"));
			case section::debug: return tr_text::in_context("settings_dialog", QT_TRANSLATE_NOOP("settings_dialog", "Debug"));
			case section::count: break;
			}
			return {};
		}

		QString section_description(section sec)
		{
			switch (sec)
			{
			case section::cpu: return QCoreApplication::translate("bpm", "PPU and SPU decoders, SPU threads and accuracy options.");
			case section::gpu: return QCoreApplication::translate("bpm", "Renderer, resolution, scaling, frame limit and other graphics options.");
			case section::audio: return QCoreApplication::translate("bpm", "Audio backend, device, buffering and volume.");
			case section::io: return QCoreApplication::translate("bpm", "Keyboard, mouse, camera, music and emulated controllers.");
			case section::system: return QCoreApplication::translate("bpm", "Console language, region, date and time format and storage options.");
			case section::network: return QCoreApplication::translate("bpm", "Network and PSN status, DNS and UPNP.");
			case section::advanced: return QCoreApplication::translate("bpm", "Accuracy and timing options. Only change these if you know what you are doing.");
			case section::emulator: return QCoreApplication::translate("bpm", "Performance overlay, hints, popups and compilation threads.");
			case section::gui: return QCoreApplication::translate("bpm", "Options of the RPCS3 interface, like starting RPCS3 in Big Picture Mode.");
			case section::debug: return QCoreApplication::translate("bpm", "Debugging options for developers.");
			case section::count: break;
			}
			return {};
		}

		const std::vector<setting_desc>& setting_table()
		{
			static const Tooltips t;
			static const std::vector<setting_desc> table =
			{
				{ section::cpu, emu_settings_type::PPUDecoder, "", "PPU Decoder", t.settings.ppu__static + "\n\n" + t.settings.ppu_llvm },
				{ section::cpu, emu_settings_type::SPUDecoder, "", "SPU Decoder", t.settings.spu__static + "\n\n" + t.settings.spu_dynamic + "\n\n" + t.settings.spu_asmjit + "\n\n" + t.settings.spu_llvm },
				{ section::cpu, emu_settings_type::XFloatAccuracy, "", "SPU XFloat Accuracy", t.settings.xfloat },
				{ section::cpu, emu_settings_type::SPUBlockSize, "", "SPU Block Size", t.settings.spu_block_size },
				{ section::cpu, emu_settings_type::MaxPreemptCount, "", "Max Power Saving CPU-preemptions", t.settings.max_cpu_preempt },
				{ section::cpu, emu_settings_type::PreferredSPUThreads, "", "Preferred SPU Threads", t.settings.preferred_spu_threads },
				{ section::cpu, emu_settings_type::ThreadSchedulerMode, "", "Thread Scheduler", t.settings.enable_thread_scheduler },
				{ section::gpu, emu_settings_type::Renderer, "", "Renderer", t.settings.renderer },
				{ section::gpu, emu_settings_type::VulkanAdapter, "", "Graphics Device", t.settings.graphics_adapter },
				{ section::gpu, emu_settings_type::AspectRatio, "", "Aspect Ratio", t.settings.aspect_ratio },
				{ section::gpu, emu_settings_type::FrameLimit, "", "Framelimit", t.settings.frame_limit },
				{ section::gpu, emu_settings_type::AnisotropicFilterOverride, "", "Anisotropic Filter", t.settings.anisotropic_filter },
				{ section::gpu, emu_settings_type::MSAA, "", "Anti-Aliasing (MSAA)", t.settings.anti_aliasing },
				{ section::gpu, emu_settings_type::PreciseZCULL, "", "ZCULL Accuracy", t.settings.zcull_operation_mode },
				{ section::gpu, emu_settings_type::ShaderPrecisionQuality, "", "Shader Quality", t.settings.shader_precision },
				{ section::gpu, emu_settings_type::ShaderMode, "", "Shader Mode", t.settings.legacy_shader_recompiler + "\n\n" + t.settings.async_shader_recompiler + "\n\n" + t.settings.async_with_shader_interpreter + "\n\n" + t.settings.shader_interpreter_only },
				{ section::gpu, emu_settings_type::VSync, "", "Vsync", t.settings.vsync },
				{ section::gpu, emu_settings_type::OpenXRRenderMode, "", "VR Headset (OpenXR)", t.settings.openxr_render_mode },
				{ section::gpu, emu_settings_type::Resolution, QT_TRANSLATE_NOOP("bpm", "Resolution"), "Default Resolution", t.settings.resolution },
				{ section::gpu, emu_settings_type::ResolutionScale, QT_TRANSLATE_NOOP("bpm", "Resolution"), "Resolution Scale (Disable Strict Mode)", t.settings.resolution_scale },
				{ section::gpu, emu_settings_type::MinimumScalableDimension, QT_TRANSLATE_NOOP("bpm", "Resolution"), "Resolution Scale Threshold", t.settings.minimum_scalable_dimension },
				{ section::gpu, emu_settings_type::OutputScalingMode, "Output Scaling", "Output Scaling", t.settings.output_scaling_mode },
				{ section::gpu, emu_settings_type::FsrSharpeningStrength, "Output Scaling", "RCAS Sharpening Strength", t.settings.fsr_rcas_strength },
				{ section::gpu, emu_settings_type::StereoRenderEnabled, "3D", "Enable 3D Support", t.settings.stereo_render_mode },
				{ section::gpu, emu_settings_type::StereoRenderMode, "3D", "3D", t.settings.stereo_render_mode },
				{ section::gpu, emu_settings_type::ScreenSize, "3D", "Screen Size (Inch)", t.settings.stereo_render_mode },
				{ section::gpu, emu_settings_type::WriteColorBuffers, "Additional Settings", "Write Color Buffers", t.settings.dump_color },
				{ section::gpu, emu_settings_type::StrictRenderingMode, "Additional Settings", "Strict Rendering Mode", t.settings.strict_rendering_mode },
				{ section::gpu, emu_settings_type::StretchToDisplayArea, "Additional Settings", "Stretch To Display Area", t.settings.stretch_to_display_area },
				{ section::gpu, emu_settings_type::MultithreadedRSX, "Additional Settings", "Multithreaded RSX", t.settings.multithreaded_rsx },
				{ section::gpu, emu_settings_type::VulkanAsyncTextureUploads, "Additional Settings", "Asynchronous Texture Streaming", t.settings.async_texture_streaming },
				{ section::audio, emu_settings_type::AudioRenderer, "", "Audio Out", t.settings.audio_out },
				{ section::audio, emu_settings_type::AudioDevice, "", "Audio Device", t.settings.audio_device },
				{ section::audio, emu_settings_type::AudioFormat, "", "Audio Format", t.settings.audio_format },
				{ section::audio, emu_settings_type::ConvertTo16Bit, "Audio Settings", "Convert to 16-bit", t.settings.convert },
				{ section::audio, emu_settings_type::DumpToFile, "Audio Settings", "Dump to File", t.settings.audio_dump },
				{ section::audio, emu_settings_type::AudioChannelLayout, "", "Audio Output Format", t.settings.audio_channel_layout },
				{ section::audio, emu_settings_type::AudioProvider, "", "Audio Provider", t.settings.audio_provider },
				{ section::audio, emu_settings_type::AudioAvport, "", "RSXAudio Avport", t.settings.audio_avport },
				{ section::audio, emu_settings_type::MusicHandler, "", "Music Handler", t.settings.music_handler },
				{ section::audio, emu_settings_type::MasterVolume, "", "Volume", QString() },
				{ section::audio, emu_settings_type::EnableBuffering, "Buffering", "Enable Buffering", t.settings.enable_buffering },
				{ section::audio, emu_settings_type::AudioBufferDuration, "Buffering", "Audio Buffer Duration", QString() },
				{ section::audio, emu_settings_type::EnableTimeStretching, "Buffering", "Enable Time Stretching", t.settings.enable_time_stretching },
				{ section::audio, emu_settings_type::TimeStretchingThreshold, "Buffering", "Time Stretching Threshold", QString() },
				{ section::audio, emu_settings_type::MicrophoneType, "Microphone Settings", "Microphone Type:", t.settings.microphone },
				{ section::audio, emu_settings_type::VoiceChatMicVolume, "Microphone Settings", "Voice Chat Microphone Volume", t.settings.voice_chat_mic_volume },
				{ section::io, emu_settings_type::GHLtar, "", "Guitar Hero Live Emulated Guitar", t.settings.ghltar },
				{ section::io, emu_settings_type::USIO, "", "USIO Emulated Mode", t.settings.usio },
				{ section::io, emu_settings_type::Move, "", "Move Handler", t.settings.move },
				{ section::io, emu_settings_type::Turntable, "", "DJ Hero Emulated Turntable", t.settings.turntable },
				{ section::io, emu_settings_type::MouseHandler, "", "Mouse Handler", t.settings.mouse_handler },
				{ section::io, emu_settings_type::Buzz, "", "Buzz! Emulated Controller", t.settings.buzz },
				{ section::io, emu_settings_type::KeyboardHandler, "", "Keyboard Handler", t.settings.keyboard_handler },
				{ section::io, emu_settings_type::PadHandlerMode, "", "Pad Handler Mode", t.settings.pad_mode },
				{ section::io, emu_settings_type::CameraType, "", "Camera Input", t.settings.camera_type },
				{ section::io, emu_settings_type::CameraFlip, "", "Camera Flip", t.settings.camera_flip },
				{ section::io, emu_settings_type::Camera, "", "Camera Handler", t.settings.camera },
				{ section::io, emu_settings_type::BackgroundInput, "Additional Settings", "Enable Background Input", t.settings.background_input },
				{ section::io, emu_settings_type::MouseBasedGyro, "Additional Settings", "Enable Mouse-based Gyro", t.settings.mouse_based_gyro },
				{ section::io, emu_settings_type::PadConnection, "Additional Settings", "Keep Pads Connected", t.settings.pad_connection },
				{ section::io, emu_settings_type::LockOvlIptToP1, "Additional Settings", "Lock Overlay Input To Player One", t.settings.lock_overlay_input_to_player_one },
				{ section::io, emu_settings_type::ShowMoveCursor, "Additional Settings", "Show PS Move Cursor", t.settings.show_move_cursor },
				{ section::system, emu_settings_type::Language, "", "Console Language", t.settings.system_language },
				{ section::system, emu_settings_type::LicenseArea, "", "Console Region", t.settings.license_area },
				{ section::system, emu_settings_type::EnterButtonAssignment, "Enter Button Assignment", "Enter Button Assignment", t.settings.enter_button_assignment },
				{ section::system, emu_settings_type::LimitCacheSize, "Disk Cache", "Clear cache automatically", t.settings.limit_cache_size },
				{ section::system, emu_settings_type::MaximumCacheSize, "Disk Cache", "Maximum size", t.settings.limit_cache_size },
				{ section::system, emu_settings_type::KeyboardType, "", "Keyboard Type", t.settings.keyboard_type },
				{ section::system, emu_settings_type::DateFormat, "", "Date Format", t.settings.date_format },
				{ section::system, emu_settings_type::TimeFormat, "", "Time Format", t.settings.time_format },
				{ section::system, emu_settings_type::ConsoleTimeOffset, "", "Console Time", t.settings.console_time_offset },
				{ section::system, emu_settings_type::EnableHostRoot, "Homebrew", "Enable /host_root/", t.settings.enable_host_root },
				{ section::system, emu_settings_type::EmptyHdd0Tmp, "Homebrew", "Empty /dev_hdd0/tmp/", t.settings.empty_hdd0_tmp },
				{ section::network, emu_settings_type::InternetStatus, "Network Configuration", "Network Status", t.settings.net_status },
				{ section::network, emu_settings_type::DNSAddress, "Network Configuration", "DNS", t.settings.dns },
				{ section::network, emu_settings_type::IpSwapList, "Network Configuration", "IP/Hosts switches", t.settings.dns_swap },
				{ section::network, emu_settings_type::BindAddress, "Network Configuration", "Bind address", t.settings.bind },
				{ section::network, emu_settings_type::EnableUpnp, "Network Configuration", "Enable UPNP", t.settings.enable_upnp },
				{ section::network, emu_settings_type::DeriveMacFromPsid, "Network Configuration", "Derive ethernet address from PSID", t.settings.derive_mac_from_psid },
				{ section::network, emu_settings_type::PSNStatus, "PSN Configuration", "PSN Status", t.settings.psn_status },
				{ section::network, emu_settings_type::EnableClans, "PSN Configuration", "Enable Clans", t.settings.enable_clans },
				{ section::network, emu_settings_type::EnableVoiceChat, "PSN Configuration", "Enable Voice Chat", t.settings.enable_voice_chat },
				{ section::advanced, emu_settings_type::AccuratePPUVEST, "Core", "Accurate PPU Vector Estimates", t.settings.accurate_ppuvest },
				{ section::advanced, emu_settings_type::AccurateRSXAccess, "Core", "Accurate RSX Reservation Access", t.settings.accurate_rsx_access },
				{ section::advanced, emu_settings_type::AccurateSpuDMA, "Core", "Accurate SPU DMA", t.settings.accurate_spu_dma },
				{ section::advanced, emu_settings_type::AccurateSpuReservations, "Core", "Accurate SPU Reservations", t.settings.accurate_spu_reservations },
				{ section::advanced, emu_settings_type::SPUMmioDelay, "Core", "SPU MMIO Delay", t.settings.spu_mmio_delay },
				{ section::advanced, emu_settings_type::DebugConsoleMode, "Core", "Debug Console Mode", t.settings.debug_console_mode },
				{ section::advanced, emu_settings_type::MFCCommandsShuffling, "Core", "Delay Each Odd MFC Command", t.settings.mfc_delay_command },
				{ section::advanced, emu_settings_type::DisableSpinOptimization, "Core", "Disable SPU GETLLAR Spin Optimization", t.settings.disable_spin_optimization },
				{ section::advanced, emu_settings_type::EmulateHddSpeed, "Core", "Emulate HDD Read Speed", t.settings.emulate_hdd_speed },
				{ section::advanced, emu_settings_type::EmulateBdvdSpeed, "Core", "Emulate BD-ROM Read Speed", t.settings.emulate_bdvd_speed },
				{ section::advanced, emu_settings_type::SPULoopDetection, "Core", "Enable SPU Loop Detection", t.settings.spu_loop_detection },
				{ section::advanced, emu_settings_type::PPUReservationPriorityOverSPUs, "Core", "PPU Reservation Priority", t.settings.ppu_reservation_priority },
				{ section::advanced, emu_settings_type::LLVMPrecompilation, "Core", "PPU/SPU LLVM Precompilation", t.settings.llvm_precompilation },
				{ section::advanced, emu_settings_type::SilenceAllLogs, "Core", "Silence All Logs", t.settings.silence_all_logs },
				{ section::advanced, emu_settings_type::SuspendEmulationSavestateMode, "Savestates", "Anti-Cheat Savestates Mode", t.settings.anti_cheat_savestates },
				{ section::advanced, emu_settings_type::CompatibleEmulationSavestateMode, "Savestates", "SPU Compatible Savestates Mode", t.settings.compatible_savestates },
				{ section::advanced, emu_settings_type::SleepTimersAccuracy, "", "Sleep Timers Accuracy", t.settings.sleep_timers_accuracy },
				{ section::advanced, emu_settings_type::MaxSPURSThreads, "", "Maximum Number of SPURS Threads", t.settings.max_spurs_threads },
				{ section::advanced, emu_settings_type::PPUEventWakeUpDelay, "", "PPU Event Wake-Up Delay", t.settings.ppu_event_wake_up_delay },
				{ section::advanced, emu_settings_type::ClocksScale, "", "Clocks Scale", t.settings.clocks_scale },
				{ section::advanced, emu_settings_type::AllowHostGPULabels, "GPU", "Allow Host GPU Labels (Experimental)", t.settings.allow_host_labels },
				{ section::advanced, emu_settings_type::DisableBlitEngineScaling, "GPU", "Disable Blit Engine Upscaling", t.settings.blit_engine_scaling },
				{ section::advanced, emu_settings_type::DisableMSLFastMath, "GPU", "Disable MSL Fast Math", t.settings.disable_msl_fast_math },
				{ section::advanced, emu_settings_type::DisableVertexCache, "GPU", "Disable Vertex Cache", t.settings.disable_vertex_cache },
				{ section::advanced, emu_settings_type::EmulateDepthCompare, "GPU", "Emulate Special Depth Comparison", t.settings.emulate_depth_compare },
				{ section::advanced, emu_settings_type::ForceHwMSAAResolve, "GPU", "Force Hardware MSAA Resolve", t.settings.force_hw_MSAA },
				{ section::advanced, emu_settings_type::HandleRSXTiledMemory, "GPU", "Handle RSX Memory Tiling", t.settings.handle_tiled_memory },
				{ section::advanced, emu_settings_type::ReadDepthBuffer, "GPU", "Read Depth Buffer", t.settings.read_depth },
				{ section::advanced, emu_settings_type::ReadColorBuffers, "GPU", "Read Color Buffers", t.settings.read_color },
				{ section::advanced, emu_settings_type::UseReBAR, "GPU", "Use Re-BAR memory for GPU uploads", t.settings.use_ReBAR },
				{ section::advanced, emu_settings_type::WriteDepthBuffer, "GPU", "Write Depth Buffer", t.settings.dump_depth },
				{ section::advanced, emu_settings_type::FIFOAccuracy, "", "RSX FIFO Accuracy", t.settings.rsx_fifo_accuracy },
				{ section::advanced, emu_settings_type::ExclusiveFullscreenMode, "", "Exclusive Fullscreen Mode", t.settings.exclusive_fullscreen_mode },
				{ section::advanced, emu_settings_type::DriverWakeUpDelay, "", "Driver Wake-Up Delay", t.settings.wake_up_delay },
				{ section::advanced, emu_settings_type::VBlankRate, "", "VBlank Frequency", t.settings.vblank_rate },
				{ section::emulator, emu_settings_type::EnableGamemode, "Emulator Settings", "Enable GameMode", t.settings.enable_gamemode },
				{ section::emulator, emu_settings_type::ExitRPCS3OnFinish, "Emulator Settings", "Exit RPCS3 when process finishes", t.settings.exit_on_stop },
				{ section::emulator, emu_settings_type::StartSavestatePaused, "Emulator Settings", "Pause emulation after loading savestates", t.settings.paused_savestates },
				{ section::emulator, emu_settings_type::PauseDuringHomeMenu, "Emulator Settings", "Pause emulation during home menu", t.settings.pause_during_home_menu },
				{ section::emulator, emu_settings_type::PauseOnFocusLoss, "Emulator Settings", "Pause emulation on RPCS3 focus loss", t.settings.pause_on_focus_loss },
				{ section::emulator, emu_settings_type::PreventDisplaySleep, "Emulator Settings", "Prevent display sleep while running games", t.settings.prevent_display_sleep },
				{ section::emulator, emu_settings_type::StartGameFullscreen, "Emulator Settings", "Start games in fullscreen mode", t.settings.start_game_fullscreen },
				{ section::emulator, emu_settings_type::UseRecursiveScan, "Emulator Settings", "Use recursive scan", t.settings.use_recursive_scan },
				{ section::emulator, emu_settings_type::PlayMusicDuringBoot, "Overlay Settings", "Play music during boot sequence", t.settings.play_music_during_boot },
				{ section::emulator, emu_settings_type::RecordWithOverlays, "Overlay Settings", "Record and screenshot with overlays", t.settings.record_with_overlays },
				{ section::emulator, emu_settings_type::ShowAnalogLimiterToggleHint, "Overlay Settings", "Show analog limiter toggle hint", t.settings.show_analog_limiter_toggle_hint },
				{ section::emulator, emu_settings_type::ShowAutosaveAutoloadHint, "Overlay Settings", "Show autosave/autoload hint", t.settings.show_autosave_autoload_hint },
				{ section::emulator, emu_settings_type::ShowCaptureHints, "Overlay Settings", "Show capture hints", t.settings.show_capture_hints },
				{ section::emulator, emu_settings_type::ShowFatalErrorHints, "Overlay Settings", "Show fatal error hints", t.settings.show_fatal_error_hints },
				{ section::emulator, emu_settings_type::ShowMouseAndKeyboardToggleHint, "Overlay Settings", "Show mouse and keyboard toggle hint", t.settings.show_mouse_and_keyboard_toggle_hint },
				{ section::emulator, emu_settings_type::ShowRpcnPopups, "Overlay Settings", "Show netplay popups", t.settings.show_rpcn_popups },
				{ section::emulator, emu_settings_type::ShowPressureIntensityToggleHint, "Overlay Settings", "Show pressure intensity toggle hint", t.settings.show_pressure_intensity_toggle_hint },
				{ section::emulator, emu_settings_type::ShowPPUCompilationHint, "Overlay Settings", "Show PPU compilation hint", t.settings.show_ppu_compilation_hint },
				{ section::emulator, emu_settings_type::ShowShaderCompilationHint, "Overlay Settings", "Show shader compilation hint", t.settings.show_shader_compilation_hint },
				{ section::emulator, emu_settings_type::ShowTrophyPopups, "Overlay Settings", "Show trophy popups", t.settings.show_trophy_popups },
				{ section::emulator, emu_settings_type::UseQtOsk, "Overlay Settings", "Use Qt On-Screen-Keyboard", t.settings.use_qt_osk },
				{ section::emulator, emu_settings_type::MaxLLVMThreads, "", "Max LLVM Compile Threads", t.settings.max_llvm_threads },
				{ section::emulator, emu_settings_type::ShaderCompilerNumThreads, "", "Max Shader Compile Threads", t.settings.shader_compiler_threads },
				{ section::emulator, emu_settings_type::ShaderLoadBgEnabled, "Shader Loading Screen", "Allow custom background", t.settings.shader_load_bg_enabled },
				{ section::emulator, emu_settings_type::ShaderLoadBgDarkening, "Shader Loading Screen", "Background darkening", t.settings.shader_load_bg_darkening },
				{ section::emulator, emu_settings_type::ShaderLoadBgBlur, "Shader Loading Screen", "Background blur", t.settings.shader_load_bg_blur },
				{ section::emulator, emu_settings_type::PerfOverlayEnabled, "Performance Overlay", "Enable performance overlay", t.settings.perf_overlay_enabled },
				{ section::emulator, emu_settings_type::PerfOverlayFramerateGraphEnabled, "Performance Overlay", "Show framerate graph", t.settings.perf_overlay_framerate_graph_enabled },
				{ section::emulator, emu_settings_type::PerfOverlayFrametimeGraphEnabled, "Performance Overlay", "Show frametime graph", t.settings.perf_overlay_frametime_graph_enabled },
				{ section::emulator, emu_settings_type::PerfOverlayDetailLevel, "Performance Overlay", "Detail Level", t.settings.perf_overlay_detail_level },
				{ section::emulator, emu_settings_type::PerfOverlayPosition, "Performance Overlay", "Position", t.settings.perf_overlay_position },
				{ section::emulator, emu_settings_type::PerfOverlayCenterX, "Performance Overlay", "Centered (horizontal)", t.settings.perf_overlay_center_x },
				{ section::emulator, emu_settings_type::PerfOverlayMarginX, "Performance Overlay", "Horizontal Margin", t.settings.perf_overlay_margin_x },
				{ section::emulator, emu_settings_type::PerfOverlayCenterY, "Performance Overlay", "Centered (vertical)", t.settings.perf_overlay_center_y },
				{ section::emulator, emu_settings_type::PerfOverlayMarginY, "Performance Overlay", "Vertical Margin", t.settings.perf_overlay_margin_y },
				{ section::emulator, emu_settings_type::PerfOverlayUseWindowSpace, "Performance Overlay", "Use Window Space", t.settings.perf_overlay_use_window_space },
				{ section::emulator, emu_settings_type::PerfOverlayUpdateInterval, "Performance Overlay", "Update Interval", QString() },
				{ section::emulator, emu_settings_type::PerfOverlayFontSize, "Performance Overlay", "Font Size", QString() },
				{ section::emulator, emu_settings_type::PerfOverlayOpacity, "Performance Overlay", "Opacity", QString() },
				{ section::emulator, emu_settings_type::PerfOverlayFramerateDatapoints, "Performance Overlay", "Framerate datapoints", QString() },
				{ section::emulator, emu_settings_type::PerfOverlayFrametimeDatapoints, "Performance Overlay", "Frametime datapoints", QString() },
				// StartBigPictureModeOnBoot is "Start RPCS3 in Big Picture Mode" in the Big Picture Mode settings
				{ section::debug, emu_settings_type::DebugOutput, "GPU", "Debug Output", t.settings.debug_output },
				{ section::debug, emu_settings_type::DebugOverlay, "GPU", "Debug Overlay", t.settings.debug_overlay },
				{ section::debug, emu_settings_type::DisableAsyncHostMM, "GPU", "Disable Asynchronous Memory Manager", t.settings.disable_async_host_mm },
				{ section::debug, emu_settings_type::DisableFIFOReordering, "GPU", "Disable FIFO Reordering", t.settings.disable_fifo_reordering },
				{ section::debug, emu_settings_type::DisableHWBlending, "GPU", "Disable Hardware Blending", t.settings.disable_hw_blending },
				{ section::debug, emu_settings_type::DisableHWTexelRemapping, "GPU", "Disable Hardware ColorSpace Remapping", t.settings.disable_hw_texel_remapping },
				{ section::debug, emu_settings_type::DisableOnDiskShaderCache, "GPU", "Disable On-Disk Shader Cache", t.settings.disable_on_disk_shader_cache },
				{ section::debug, emu_settings_type::DisableVideoOutput, "GPU", "Disable Video Output", t.settings.disable_video_output },
				{ section::debug, emu_settings_type::DisableVulkanMemAllocator, "GPU", "Disable Vulkan Memory Allocator", t.settings.disable_vulkan_mem_allocator },
				{ section::debug, emu_settings_type::DisableOcclusionQueries, "GPU", "Disable ZCull Occlusion Queries", t.settings.disable_occlusion_queries },
				{ section::debug, emu_settings_type::ForceCPUBlitEmulation, "GPU", "Force CPU Blit Emulation", t.settings.force_cpu_blit_emulation },
				{ section::debug, emu_settings_type::GPUTextureScaling, "GPU", "Force GPU Texture Scaling", t.settings.gpu_texture_scaling },
				{ section::debug, emu_settings_type::LogShaderPrograms, "GPU", "Log Shader Programs", t.settings.log_shader_programs },
				{ section::debug, emu_settings_type::RenderdocCompatibility, "GPU", "Renderdoc Compatibility Mode", t.settings.renderdoc_compatibility },
				{ section::debug, emu_settings_type::RenderNativeInterface, "GPU", "Render Native User Interface", t.settings.render_native_interface },
				{ section::debug, emu_settings_type::StrictTextureFlushing, "GPU", "Strict Texture Flushing", t.settings.strict_texture_flushing },
				{ section::debug, emu_settings_type::ForceHighpZ, "GPU", "Use High Precision Z-Buffer", t.settings.force_high_pz },
				{ section::debug, emu_settings_type::StartOnBoot, "Core", "Automatically start games after boot", t.settings.start_on_boot },
				{ section::debug, emu_settings_type::PerformanceReport, "Core", "Enable performance report", t.settings.enable_performance_report },
				{ section::debug, emu_settings_type::EnabledSPUEventsBusyLoop, "Core", "Enable SPU Events Busy Loop", t.settings.enable_spu_events_busy_loop },
				{ section::debug, emu_settings_type::HookStaticFuncs, "Core", "Hook static functions", t.settings.hook_static_functions },
				{ section::debug, emu_settings_type::MFCDebug, "Core", "MFC Debug", t.settings.mfc_debug },
				{ section::debug, emu_settings_type::PPUDebug, "Core", "PPU Debug", t.settings.ppu_debug },
				{ section::debug, emu_settings_type::SetDAZandFTZ, "Core", "PPU Set DAZ and FTZ", t.settings.set_daz_and_ftz },
				{ section::debug, emu_settings_type::SPUDebug, "Core", "SPU Debug", t.settings.spu_debug },
				{ section::debug, emu_settings_type::SPUProfiler, "Core", "SPU Profiler", t.settings.spu_profiler },
				{ section::debug, emu_settings_type::AccurateClineStores, "CPU Accuracy", "Accurate PPU/SPU Cache Line Stores", t.settings.accurate_cache_line_stores },
				{ section::debug, emu_settings_type::AccuratePPUFPCC, "CPU Accuracy", "Accurate PPU Float Condition Control", t.settings.accurate_ppufpcc },
				{ section::debug, emu_settings_type::AccuratePPUSAT, "CPU Accuracy", "Accurate PPU Saturation Bit", t.settings.accurate_ppusat },
				{ section::debug, emu_settings_type::AccuratePPUNJ, "CPU Accuracy", "Accurate PPU Non-Java Mode", t.settings.accurate_ppunj },
				{ section::debug, emu_settings_type::AccuratePPUVNAN, "CPU Accuracy", "Accurate PPU Vector NaN Handling", t.settings.accurate_ppuvnan },
				{ section::debug, emu_settings_type::AccuratePPU128Loop, "", "Accurate PPU 128 Reservations", t.settings.accurate_ppu_128_loop },
				{ section::debug, emu_settings_type::NumPPUThreads, "", "PPU Thread Count", t.settings.num_ppu_threads },
				{ section::debug, emu_settings_type::TextureLodBias, "", "LOD Bias Offset", t.settings.texture_lod_bias },
				{ section::debug, emu_settings_type::VulkanAsyncSchedulerDriver, "", "Vulkan Queue Scheduler", t.settings.vulkan_async_scheduler },
				{ section::debug, emu_settings_type::FramebufferAliasingBias, "", "Framebuffer Aliasing Heuristic Bias", t.settings.fb_aliasing_bias },
				{ section::debug, emu_settings_type::IoDebugOverlay, "I/O", "Debug Overlay For Pad Input", t.settings.debug_overlay_io },
				{ section::debug, emu_settings_type::MouseDebugOverlay, "I/O", "Debug Overlay For Mouse Input", t.settings.debug_overlay_mouse },
			};
			return table;
		}

		// Unit shown behind numbers
		QString setting_suffix(emu_settings_type type)
		{
			switch (type)
			{
			case emu_settings_type::ResolutionScale:
			case emu_settings_type::MasterVolume:
			case emu_settings_type::VoiceChatMicVolume:
			case emu_settings_type::TimeStretchingThreshold:
			case emu_settings_type::ClocksScale:
			case emu_settings_type::PerfOverlayOpacity:
			case emu_settings_type::ShaderLoadBgDarkening:
			case emu_settings_type::ShaderLoadBgBlur:
			case emu_settings_type::PerfOverlayMarginX:
			case emu_settings_type::PerfOverlayMarginY:
			case emu_settings_type::FsrSharpeningStrength:
				return QStringLiteral(" %");
			case emu_settings_type::AudioBufferDuration:
			case emu_settings_type::PerfOverlayUpdateInterval:
				return QStringLiteral(" ms");
			case emu_settings_type::MaximumCacheSize:
				return QStringLiteral(" MB");
			case emu_settings_type::DriverWakeUpDelay:
			case emu_settings_type::PPUEventWakeUpDelay:
				return QStringLiteral(" µs");
			case emu_settings_type::VBlankRate:
				return QStringLiteral(" Hz");
			case emu_settings_type::PerfOverlayFontSize:
			case emu_settings_type::MinimumScalableDimension:
				return QStringLiteral(" px");
			default:
				return {};
			}
		}

		bool zero_is_auto(emu_settings_type type)
		{
			switch (type)
			{
			case emu_settings_type::PreferredSPUThreads:
			case emu_settings_type::MaxLLVMThreads:
			case emu_settings_type::ShaderCompilerNumThreads:
				return true;
			default:
				return false;
			}
		}

		// A round step size for a numeric range
		f64 setting_step(emu_settings_type type, f64 min, f64 max, bool is_float)
		{
			switch (type)
			{
			case emu_settings_type::ResolutionScale: return 25;
			case emu_settings_type::MasterVolume: return 5;
			case emu_settings_type::VoiceChatMicVolume: return 10;
			case emu_settings_type::TimeStretchingThreshold: return 5;
			case emu_settings_type::MaximumCacheSize: return 512;
			case emu_settings_type::ClocksScale: return 10;
			case emu_settings_type::VBlankRate: return 30;
			case emu_settings_type::DriverWakeUpDelay: return 20;
#ifdef _WIN32
			case emu_settings_type::MaxPreemptCount: return 5;
#else
			case emu_settings_type::MaxPreemptCount: return 10;
#endif
			case emu_settings_type::TextureLodBias: return 0.5;
			default: break;
			}

			const f64 range = max - min;

			if (range <= 64 && !is_float)
			{
				return 1;
			}

			const f64 raw = range / 40.0;
			const f64 magnitude = std::pow(10.0, std::floor(std::log10(raw)));
			const f64 norm = raw / magnitude;
			const f64 step = (norm < 1.5 ? 1 : norm < 3.5 ? 2 : norm < 7.5 ? 5 : 10) * magnitude;
			return is_float ? step : std::max(1.0, std::round(step));
		}

		list_item make_setting_item(const std::shared_ptr<emu_settings>& settings, const setting_desc& desc)
		{
			list_item item;
			item.label = desc.label ? tr_label(desc.label) : QString::fromStdString(cfg_adapter::get_setting_name(desc.type));
			item.description = desc.tooltip;

			const emu_settings_type type = desc.type;

			switch (cfg_adapter::get_type(type))
			{
			case cfg::type::_bool:
			{
				item.checked = [settings, type]() { return settings->GetSetting(type) == "true"; };
				item.change = [settings, type](int)
				{
					settings->SetSetting(type, settings->GetSetting(type) == "true" ? "false" : "true");
				};
				break;
			}
			case cfg::type::_enum:
			{
				const std::vector<std::string> options = emu_settings::GetSettingOptions(type);

				item.value = [settings, type, options]()
				{
					const std::string current = settings->GetSetting(type);
					const auto it = std::find(options.cbegin(), options.cend(), current);
					const int index = it == options.cend() ? -1 : static_cast<int>(std::distance(options.cbegin(), it));
					return QString::fromStdString(settings->GetLocalizedSetting(current, type, index, false));
				};
				item.change = [settings, type, options](int dir)
				{
					if (options.empty()) return;
					const std::string current = settings->GetSetting(type);
					const auto it = std::find(options.cbegin(), options.cend(), current);
					const int index = it == options.cend() ? 0 : static_cast<int>(std::distance(options.cbegin(), it));
					settings->SetSetting(type, options[wrap(index + dir, static_cast<int>(options.size()))]);
				};

				// A dropdown list with all choices
				item.choices = [settings, type, options]()
				{
					std::vector<QString> result;
					for (usz i = 0; i < options.size(); i++)
					{
						result.push_back(QString::fromStdString(settings->GetLocalizedSetting(options[i], type, static_cast<int>(i), false)));
					}
					return result;
				};
				item.chosen = [settings, type, options]()
				{
					const auto it = std::find(options.cbegin(), options.cend(), settings->GetSetting(type));
					return it == options.cend() ? -1 : static_cast<int>(std::distance(options.cbegin(), it));
				};
				item.choose = [settings, type, options](int index)
				{
					if (index >= 0 && static_cast<usz>(index) < options.size()) settings->SetSetting(type, options[index]);
				};
				break;
			}
			case cfg::type::_int:
			case cfg::type::uint:
			{
				const std::vector<std::string> range = emu_settings::GetSettingOptions(type);

				if (range.size() != 2)
				{
					item.value = [settings, type]() { return QString::fromStdString(settings->GetSetting(type)); };
					break;
				}

				const f64 min = std::strtod(range[0].c_str(), nullptr);
				f64 max = std::strtod(range[1].c_str(), nullptr);

				if (type == emu_settings_type::DriverWakeUpDelay)
				{
					max = std::min(max, 800.0);
				}
				const bool is_float = range[0].find('.') != umax || range[1].find('.') != umax || settings->GetSettingDefault(type).find('.') != umax;
				const f64 step = setting_step(type, min, max, is_float);
				const QString suffix = setting_suffix(type);
				const bool auto_zero = zero_is_auto(type);

				item.value = [settings, type, suffix, auto_zero, is_float]()
				{
					const std::string value = settings->GetSetting(type);
					const f64 number = std::strtod(value.c_str(), nullptr);

					if (auto_zero && number == 0)
					{
						return QCoreApplication::translate("bpm", "Auto");
					}

					return (is_float ? QString::number(number, 'f', 2) : QString::fromStdString(value)) + suffix;
				};
				// Reasonable ranges are shown as sliders
				if (max > min && max - min <= 100000)
				{
					item.slider = [settings, type, min, max]()
					{
						return (std::strtod(settings->GetSetting(type).c_str(), nullptr) - min) / (max - min);
					};
				}

				// Left/right change the value precisely, L2/R2 in the usual steps
				const f64 fine = is_float ? step / 5.0 : (max - min <= 4096 ? 1.0 : std::max(1.0, std::round(step / 10.0)));

				const auto apply_step = [settings, type, min, max, is_float](int dir, f64 size)
				{
					const f64 value = std::strtod(settings->GetSetting(type).c_str(), nullptr);

					// Snap to the step size
					f64 next = std::round((value + dir * size) / size) * size;
					next = std::clamp(next, min, max);

					if (is_float)
					{
						settings->SetSetting(type, fmt::format("%g", next));
					}
					else
					{
						settings->SetSetting(type, std::to_string(static_cast<s64>(next)));
					}
				};

				item.change = [apply_step, fine](int dir) { apply_step(dir, fine); };

				if (step > fine)
				{
					item.change_coarse = [apply_step, step](int dir) { apply_step(dir, step); };
				}
				break;
			}
			case cfg::type::string:
			{
				item.value = [settings, type]()
				{
					const QString value = QString::fromStdString(settings->GetSetting(type));
					return value.isEmpty() ? QCoreApplication::translate("bpm", "(empty)") : value;
				};
				break;
			}
			default:
				item.value = [settings, type]() { return QString::fromStdString(settings->GetSetting(type)); };
				break;
			}

			return item;
		}

		list_item make_gui_toggle(const std::shared_ptr<gui_settings>& settings, const gui_save& entry, QString label, QString description = {})
		{
			list_item item;
			item.label = std::move(label);
			item.description = std::move(description);
			item.checked = [settings, entry]() { return settings->GetValue(entry).toBool(); };
			item.change = [settings, entry](int) { settings->SetValue(entry, !settings->GetValue(entry).toBool()); };
			return item;
		}
	}

	// Firmware libraries
	namespace
	{
		bool lib_overridden(const std::shared_ptr<emu_settings>& settings, std::string_view lib, bool default_hle)
		{
			const std::vector<std::string> libs = settings->GetLibrariesControl();
			const std::string key = std::string(lib) + (default_hle ? ":lle" : ":hle");
			return std::find(libs.cbegin(), libs.cend(), key) != libs.cend();
		}

		void set_lib_overridden(const std::shared_ptr<emu_settings>& settings, std::string_view lib, bool overridden, bool default_hle)
		{
			std::vector<std::string> libs = settings->GetLibrariesControl();
			const std::string name(lib);

			std::erase_if(libs, [&name](const std::string& entry) { return entry == name + ":hle" || entry == name + ":lle"; });

			if (overridden)
			{
				libs.push_back(name + (default_hle ? ":lle" : ":hle"));
			}

			std::sort(libs.begin(), libs.end());
			settings->SaveSelectedLibraries(libs);
		}

		usz count_overridden(const std::shared_ptr<emu_settings>& settings, bool default_hle)
		{
			usz count = 0;

			for (const auto& [lib, hle] : g_prx_list)
			{
				if ((hle != 0) == default_hle && lib_overridden(settings, lib, default_hle))
				{
					count++;
				}
			}

			return count;
		}

		std::unique_ptr<page> make_firmware_libs_page(window& win, const std::shared_ptr<emu_settings>& settings, bool default_hle)
		{
			auto page = std::make_unique<list_page>(win, tr_text::in_context("settings_dialog", QT_TRANSLATE_NOOP("settings_dialog", "Firmware Libraries")),
				default_hle ? tr_text(QT_TRANSLATE_NOOP("bpm", "HLE libraries")) : tr_text(QT_TRANSLATE_NOOP("bpm", "LLE libraries")));

			auto filter = std::make_shared<QString>();

			page->set_builder([&win, settings, default_hle, filter]()
			{
				const Tooltips t;
				std::vector<list_item> items;

				list_item search;
				search.label = QCoreApplication::translate("settings_dialog", "Search libraries", "Library search box");
				search.value = [filter]() { return *filter; };
				search.activate = [&win, filter, label = search.label]()
				{
					win.ask_text({
						.title = label,
						.text = *filter,
						.max_length = 64,
						.accepted = [filter](const QString& text) { *filter = text.trimmed(); },
					});
				};
				items.push_back(std::move(search));

				list_item reset;
				reset.label = tr_dialog("Reset");
				reset.description = default_hle ? t.settings.hle_list : t.settings.lle_list;
				reset.enabled = [settings, default_hle]() { return count_overridden(settings, default_hle) != 0; };
				reset.activate = [settings, default_hle]()
				{
					for (const auto& [lib, hle] : g_prx_list)
					{
						if ((hle != 0) == default_hle) set_lib_overridden(settings, lib, false, default_hle);
					}
				};
				items.push_back(std::move(reset));

				items.push_back({ .label = default_hle ? QCoreApplication::translate("bpm", "Checked libraries are LLE'd") : QCoreApplication::translate("bpm", "Checked libraries are HLE'd"), .is_header = true });

				for (const auto& entry : g_prx_list)
				{
					const std::string_view lib = entry.first;

					if ((entry.second != 0) != default_hle)
					{
						continue;
					}

					const QString name = QString::fromUtf8(lib.data(), lib.size());

					if (!filter->isEmpty() && !name.contains(*filter, Qt::CaseInsensitive))
					{
						continue;
					}

					list_item item;
					item.label = name;
					item.description = !default_hle ? t.settings.lib_default_lle :
						(lib.starts_with("libsysutil") ? QCoreApplication::translate("settings_dialog", "Do not touch libsysutil libs, development purposes only, will cause game crashes.") : t.settings.lib_default_hle);
					item.checked = [settings, lib, default_hle]() { return lib_overridden(settings, lib, default_hle); };
					item.change = [settings, lib, default_hle](int)
					{
						set_lib_overridden(settings, lib, !lib_overridden(settings, lib, default_hle), default_hle);
					};
					items.push_back(std::move(item));
				}

				return items;
			});

			return page;
		}
	}

	static std::vector<list_item> build_section_items(window& win, const std::shared_ptr<emu_settings>& settings, section sec, bool is_game)
	{
		std::vector<list_item> items;

		QString current_group;
		const bool game_running = !Emu.IsStopped();

		struct restart_marker
		{
			std::vector<list_item>& items;
			usz first;
			bool needed;

			~restart_marker()
			{
				if (!needed)
				{
					return;
				}

				for (usz i = first; i < items.size(); i++)
				{
					if (!items[i].is_header)
					{
						items[i].tag = QCoreApplication::translate("bpm", "Restart");
						items[i].description += (items[i].description.isEmpty() ? QString() : QStringLiteral("\n\n")) +
							QCoreApplication::translate("bpm", "This setting takes effect after the game is restarted.");
					}
				}
			}
		};

		for (const setting_desc& desc : setting_table())
		{
			if (desc.sec != sec)
			{
				continue;
			}

			// Group boxes of the regular dialog become headers
			if (const QString group = desc.group[0] ? tr_group(desc.group) : QString(); group != current_group)
			{
				current_group = group;

				if (!group.isEmpty())
				{
					items.push_back({ .label = group, .is_header = true });
				}
			}

			const restart_marker marker{ items, items.size(), game_running && !cfg_adapter::get_is_dynamic(desc.type) };

			const QString label = desc.label ? tr_label(desc.label) : QString::fromStdString(cfg_adapter::get_setting_name(desc.type));

			// Entries that the regular dialog builds by hand
			switch (desc.type)
			{
			case emu_settings_type::VulkanAdapter:
			{
				const QStringList adapters = settings->m_render_creator ? settings->m_render_creator->vulkan_adapters : QStringList();

				list_item adapter;
				adapter.label = label;
				adapter.description = desc.tooltip;
				adapter.enabled = [settings]() { return settings->GetSetting(emu_settings_type::Renderer) == "Vulkan"; };
				adapter.value = [settings]()
				{
					const QString value = QString::fromStdString(settings->GetSetting(emu_settings_type::VulkanAdapter));
					return value.isEmpty() ? QCoreApplication::translate("bpm", "Default") : value;
				};
				adapter.choices = [adapters]() { return std::vector<QString>(adapters.cbegin(), adapters.cend()); };
				adapter.chosen = [settings, adapters]() { return static_cast<int>(adapters.indexOf(QString::fromStdString(settings->GetSetting(emu_settings_type::VulkanAdapter)))); };
				adapter.choose = [settings, adapters](int index) { if (index >= 0 && index < adapters.size()) settings->SetSetting(emu_settings_type::VulkanAdapter, adapters[index].toStdString()); };
				adapter.change = [settings, adapters](int dir)
				{
					if (adapters.isEmpty()) return;
					const int index = static_cast<int>(adapters.indexOf(QString::fromStdString(settings->GetSetting(emu_settings_type::VulkanAdapter))));
					settings->SetSetting(emu_settings_type::VulkanAdapter, adapters[wrap(index + dir, static_cast<int>(adapters.size()))].toStdString());
				};
				items.push_back(std::move(adapter));
				continue;
			}
			case emu_settings_type::PreciseZCULL:
			{
				list_item zcull;
				zcull.label = label;
				zcull.description = desc.tooltip;
				zcull.value = [settings]()
				{
					if (settings->GetSetting(emu_settings_type::PreciseZCULL) == "true") return tr_dialog("Precise (Slowest)");
					if (settings->GetSetting(emu_settings_type::RelaxedZCULL) == "true") return tr_dialog("Relaxed (Fastest)");
					return tr_dialog("Approximate (Fast)");
				};
				zcull.choices = []() { return std::vector<QString>{ tr_dialog("Precise (Slowest)"), tr_dialog("Approximate (Fast)"), tr_dialog("Relaxed (Fastest)") }; };
				zcull.chosen = [settings]() { return settings->GetSetting(emu_settings_type::PreciseZCULL) == "true" ? 0 : settings->GetSetting(emu_settings_type::RelaxedZCULL) == "true" ? 2 : 1; };
				zcull.choose = [settings](int mode)
				{
					settings->SetSetting(emu_settings_type::PreciseZCULL, mode == 0 ? "true" : "false");
					settings->SetSetting(emu_settings_type::RelaxedZCULL, mode == 2 ? "true" : "false");
				};
				zcull.change = [settings](int dir)
				{
					int mode = settings->GetSetting(emu_settings_type::PreciseZCULL) == "true" ? 0 : settings->GetSetting(emu_settings_type::RelaxedZCULL) == "true" ? 2 : 1;
					mode = wrap(mode + dir, 3);
					settings->SetSetting(emu_settings_type::PreciseZCULL, mode == 0 ? "true" : "false");
					settings->SetSetting(emu_settings_type::RelaxedZCULL, mode == 2 ? "true" : "false");
				};
				items.push_back(std::move(zcull));
				continue;
			}
			case emu_settings_type::AudioDevice:
			{
				list_item device;
				device.label = label;
				device.description = desc.tooltip;

				const auto list_devices = [settings]()
				{
					std::vector<std::pair<std::string, QString>> devices{ { std::string(audio_device_enumerator::DEFAULT_DEV_ID), tr_dialog("Default") } };

					const std::vector<std::string> renderers = emu_settings::GetSettingOptions(emu_settings_type::AudioRenderer);
					const auto it = std::find(renderers.cbegin(), renderers.cend(), settings->GetSetting(emu_settings_type::AudioRenderer));
					const u64 renderer = it == renderers.cend() ? 0 : std::distance(renderers.cbegin(), it);

					if (g_emu_callbacks.get_audio_enumerator)
					{
						if (const auto enumerator = g_emu_callbacks.get_audio_enumerator(renderer))
						{
							for (const auto& dev : enumerator->get_output_devices())
							{
								devices.emplace_back(dev.id, QString::fromStdString(dev.name));
							}
						}
					}

					return devices;
				};

				auto devices = std::make_shared<std::vector<std::pair<std::string, QString>>>(list_devices());

				device.value = [settings, devices]()
				{
					const std::string id = settings->GetSetting(emu_settings_type::AudioDevice);
					for (const auto& [dev_id, name] : *devices)
					{
						if (dev_id == id) return name;
					}
					return QString::fromStdString(id);
				};
				device.choices = [devices, list_devices]()
				{
					*devices = list_devices();
					std::vector<QString> result;
					for (const auto& [id, name] : *devices) result.push_back(name);
					return result;
				};
				device.chosen = [settings, devices]()
				{
					const std::string id = settings->GetSetting(emu_settings_type::AudioDevice);
					for (usz i = 0; i < devices->size(); i++) if ((*devices)[i].first == id) return static_cast<int>(i);
					return 0;
				};
				device.choose = [settings, devices](int index)
				{
					if (index >= 0 && static_cast<usz>(index) < devices->size()) settings->SetSetting(emu_settings_type::AudioDevice, (*devices)[index].first);
				};
				device.change = [settings, devices, list_devices](int dir)
				{
					*devices = list_devices();
					const std::string id = settings->GetSetting(emu_settings_type::AudioDevice);
					int index = 0;
					for (usz i = 0; i < devices->size(); i++)
					{
						if ((*devices)[i].first == id) index = static_cast<int>(i);
					}
					settings->SetSetting(emu_settings_type::AudioDevice, (*devices)[wrap(index + dir, static_cast<int>(devices->size()))].first);
				};
				items.push_back(std::move(device));
				continue;
			}
			case emu_settings_type::AnisotropicFilterOverride:
			{
				static constexpr std::array<int, 5> levels = { 0, 2, 4, 8, 16 };

				const auto level_name = [](int level)
				{
					return level == 0 ? QCoreApplication::translate("settings_dialog", "Auto", "Anisotropic filter override")
						: QCoreApplication::translate("settings_dialog", "%1x", "Anisotropic filter override").arg(level);
				};

				const auto current = [settings]()
				{
					const int value = std::atoi(settings->GetSetting(emu_settings_type::AnisotropicFilterOverride).c_str());
					const auto it = std::find(levels.cbegin(), levels.cend(), value);
					return it == levels.cend() ? 0 : static_cast<int>(it - levels.cbegin());
				};

				list_item item;
				item.label = label;
				item.description = desc.tooltip;
				item.enabled = [settings]() { return settings->GetSetting(emu_settings_type::StrictRenderingMode) != "true"; };
				item.value = [current, level_name]() { return level_name(levels[current()]); };
				item.change = [settings, current](int dir)
				{
					const int count = static_cast<int>(levels.size());
					settings->SetSetting(emu_settings_type::AnisotropicFilterOverride, std::to_string(levels[((current() + dir) % count + count) % count]));
				};
				make_dropdown(item, [level_name]()
				{
					std::vector<QString> names;
					for (const int level : levels) names.push_back(level_name(level));
					return names;
				}, current);
				items.push_back(std::move(item));
				continue;
			}
			case emu_settings_type::MicrophoneType:
			{
				list_item type = make_setting_item(settings, desc);
				type.label = label;
				items.push_back(std::move(type));

				settings->m_microphone_creator.refresh_list();
				const QStringList devices = settings->m_microphone_creator.get_microphone_list();
				const QString none = settings->m_microphone_creator.get_none();

				const auto max_mics = [settings]() -> u32
				{
					const std::string type = settings->GetSetting(emu_settings_type::MicrophoneType);

					if (type == fmt::format("%s", microphone_handler::standard)) return 4;
					if (type == fmt::format("%s", microphone_handler::singstar)) return 2;
					if (type == fmt::format("%s", microphone_handler::null)) return 0;
					return 1;
				};

				const auto selection = [settings]()
				{
					return microphone_creator::parse_device_selection(settings->GetSetting(emu_settings_type::MicrophoneDevices));
				};

				const auto choices_for = [devices, none, selection](u32 index)
				{
					const auto sel = selection();
					std::vector<QString> result;

					for (const QString& dev : devices)
					{
						bool used = false;

						for (u32 other = 0; other < sel.size(); other++)
						{
							used |= other != index && dev != none && QString::fromStdString(sel[other]) == dev;
						}

						if (!used) result.push_back(dev);
					}

					return result;
				};

				const auto set_device = [settings, none, selection](u32 index, const QString& text)
				{
					settings->m_microphone_creator.update_device_selection(settings->GetSetting(emu_settings_type::MicrophoneDevices));
					std::string value = settings->m_microphone_creator.set_device(index, text);

					for (u32 next = index + 1; text == none && next < selection().size(); next++)
					{
						value = settings->m_microphone_creator.set_device(next, none);
					}

					settings->SetSetting(emu_settings_type::MicrophoneDevices, value);
				};

				for (u32 i = 0; i < 4; i++)
				{
					list_item mic;
					mic.label = tr_label(fmt::format("Mic%d:", i + 1).c_str());
					mic.description = desc.tooltip;
					mic.enabled = [max_mics, selection, i]() { return i < max_mics() && (i == 0 || !selection()[i - 1].empty()); };
					mic.value = [selection, none, i]()
					{
						const std::string dev = selection()[i];
						return dev.empty() ? none : QString::fromStdString(dev);
					};
					mic.choices = [choices_for, i]() { return choices_for(i); };
					mic.chosen = [choices_for, selection, none, i]()
					{
						const std::string dev = selection()[i];
						const auto list = choices_for(i);
						const auto it = std::find(list.cbegin(), list.cend(), dev.empty() ? none : QString::fromStdString(dev));
						return it == list.cend() ? 0 : static_cast<int>(it - list.cbegin());
					};
					mic.choose = [choices_for, set_device, i](int index)
					{
						const auto list = choices_for(i);
						if (index >= 0 && static_cast<usz>(index) < list.size()) set_device(i, list[index]);
					};
					mic.change = [choices_for, set_device, selection, none, i](int dir)
					{
						const auto list = choices_for(i);
						if (list.empty()) return;
						const std::string dev = selection()[i];
						const auto it = std::find(list.cbegin(), list.cend(), dev.empty() ? none : QString::fromStdString(dev));
						const int index = it == list.cend() ? 0 : static_cast<int>(it - list.cbegin());
						set_device(i, list[wrap(index + dir, static_cast<int>(list.size()))]);
					};
					items.push_back(std::move(mic));
				}
				continue;
			}
			case emu_settings_type::MFCCommandsShuffling:
			{
				list_item item;
				item.label = label;
				item.description = desc.tooltip;
				item.checked = [settings]() { return settings->GetSetting(emu_settings_type::MFCCommandsShuffling) == "1"; };
				item.change = [settings](int)
				{
					settings->SetSetting(emu_settings_type::MFCCommandsShuffling, settings->GetSetting(emu_settings_type::MFCCommandsShuffling) == "1" ? "0" : "1");
				};
				items.push_back(std::move(item));
				continue;
			}
			case emu_settings_type::ConsoleTimeOffset:
			{
				list_item item;
				item.label = label;
				item.description = desc.tooltip;
				item.value = [settings]()
				{
					const s64 offset = std::strtoll(settings->GetSetting(emu_settings_type::ConsoleTimeOffset).c_str(), nullptr, 10);
					return format_date_time(QDateTime::currentDateTime().addSecs(offset));
				};
				item.change = [settings](int dir)
				{
					const s64 offset = std::strtoll(settings->GetSetting(emu_settings_type::ConsoleTimeOffset).c_str(), nullptr, 10);
					settings->SetSetting(emu_settings_type::ConsoleTimeOffset, std::to_string(offset + dir * 86400));
				};
				items.push_back(std::move(item));
				continue;
			}
			default:
				break;
			}

			list_item item = make_setting_item(settings, desc);
			item.label = label;

			if (desc.type == emu_settings_type::ResolutionScale || desc.type == emu_settings_type::MinimumScalableDimension)
			{
				item.enabled = [settings]() { return settings->GetSetting(emu_settings_type::StrictRenderingMode) != "true"; };
			}

			if (cfg_adapter::get_type(desc.type) == cfg::type::string)
			{
				item.activate = [&win, settings, type = desc.type, label]()
				{
					win.ask_text({
						.title = label,
						.text = QString::fromStdString(settings->GetSetting(type)),
						.max_length = 1024,
						.accepted = [settings, type](const QString& text) { settings->SetSetting(type, text.toStdString()); },
					});
				};
			}

			// These can only be changed in the custom config
			switch (desc.type)
			{
			case emu_settings_type::VBlankRate:
			case emu_settings_type::PPUEventWakeUpDelay:
			case emu_settings_type::ClocksScale:
			case emu_settings_type::DriverWakeUpDelay:
				if (!is_game)
				{
					item.enabled = []() { return false; };
					item.description = Tooltips().settings.disabled_from_global;
				}
				break;
			default:
				break;
			}

			items.push_back(std::move(item));
		}

		if (sec == section::advanced)
		{
			const Tooltips t;

			items.push_back({ .label = tr_dialog("Firmware Libraries"), .is_header = true });

			for (const bool default_hle : { true, false })
			{
				list_item libs;
				libs.label = default_hle ? QCoreApplication::translate("bpm", "HLE libraries") : QCoreApplication::translate("bpm", "LLE libraries");
				libs.description = default_hle ? t.settings.hle_list : t.settings.lle_list;
				libs.opens_page = true;
				libs.value = [settings, default_hle]()
				{
					const usz count = count_overridden(settings, default_hle);
					return count ? (default_hle ? QCoreApplication::translate("bpm", "%n switched to LLE", nullptr, static_cast<int>(count)) : QCoreApplication::translate("bpm", "%n switched to HLE", nullptr, static_cast<int>(count))) : QString();
				};
				libs.activate = [&win, settings, default_hle]() { win.push_page(make_firmware_libs_page(win, settings, default_hle)); };
				items.push_back(std::move(libs));
			}
		}

		// The GUI tab also has options that aren't emulator settings
		if (sec == section::gui && !is_game)
		{
			const std::shared_ptr<gui_settings> gs = win.get_gui_settings();
			const Tooltips t;

			items.push_back(make_gui_toggle(gs, gui::ib_show_welcome, tr_dialog("Show Welcome Screen"), t.settings.show_welcome));
			items.push_back(make_gui_toggle(gs, gui::ib_confirm_exit, tr_dialog("Show Exit Game Confirmation"), t.settings.show_exit_game));
			items.push_back(make_gui_toggle(gs, gui::ib_pkg_success, tr_dialog("Show PKG/PUP Installation Result"), t.settings.show_pkg_install));
			items.push_back(make_gui_toggle(gs, gui::ib_obsolete_cfg, tr_dialog("Show Obsolete Settings Dialog"), t.settings.show_obsolete_cfg));
			items.push_back(make_gui_toggle(gs, gui::ib_same_buttons, tr_dialog("Show Duplicate Buttons Dialog"), t.settings.show_same_buttons));
			items.push_back(make_gui_toggle(gs, gui::ib_restart_hint, tr_dialog("Show Restart Dialog"), t.settings.show_restart_hint));

			items.push_back({ .label = tr_dialog("Pad Input"), .is_header = true });
			items.push_back(make_gui_toggle(gs, gui::nav_enabled, tr_dialog("Enable Pad Navigation"), t.settings.pad_navigation));
			items.push_back(make_gui_toggle(gs, gui::nav_global, tr_dialog("Allow Global Pad Navigation"), t.settings.global_navigation));

			items.push_back({ .label = tr_dialog("Discord"), .is_header = true });
			items.push_back(make_gui_toggle(gs, gui::m_richPresence, tr_dialog("Use Discord Rich Presence"), t.settings.use_rich_presence));
		}

		return items;
	}

	static std::vector<std::string> game_folders()
	{
		const std::string hdd0 = rpcs3::utils::get_hdd0_dir();
		std::vector<std::string> folders{ rpcs3::utils::get_games_dir() };

		for (const auto& [serial, path] : Emu.GetGamesConfig().get_games())
		{
			if (path.empty() || Emu.IsPathInsideDir(path, hdd0, false))
			{
				continue;
			}

			std::string parent = fs::get_parent_dir(path);
			fmt::trim_back(parent, fs::delim);

			if (parent.size() <= 3 || parent.back() == ':' || !fs::is_dir(parent))
			{
				continue;
			}

			folders.push_back(std::move(parent));
		}

		for (std::string& folder : folders)
		{
			fmt::trim_back(folder, fs::delim);
		}

		std::sort(folders.begin(), folders.end());
		folders.erase(std::unique(folders.begin(), folders.end()), folders.end());

		std::vector<std::string> result;

		for (const std::string& folder : folders)
		{
			if (std::none_of(result.cbegin(), result.cend(), [&](const std::string& outer) { return Emu.IsPathInsideDir(folder, outer, false); }))
			{
				result.push_back(folder);
			}
		}

		return result;
	}

	static void rescan_game_folders(window& win)
	{
		const std::vector<std::string> folders = game_folders();

		gui_log.notice("Big Picture Mode: rescanning %d game folders", folders.size());

		win.run_async<u32>(QCoreApplication::translate("bpm", "Looking for new games..."), [folders]()
		{
			u32 added = 0;

			for (const std::string& folder : folders)
			{
				if (fs::is_dir(folder))
				{
					added += Emu.AddGamesFromDir(folder);
				}
			}

			return added;
		},
		[&win](u32 added)
		{
			gui_log.notice("Big Picture Mode: rescan added %d games", added);

			win.game_list()->Refresh(true);

			win.show_message(QCoreApplication::translate("bpm", "Rescan Game Folders"), added
				? QCoreApplication::translate("bpm", "Games added to the library: %0").arg(added)
				: QCoreApplication::translate("bpm", "No new games were found."));
		});
	}

	static std::vector<list_item> build_bpm_settings_items(window& win)
	{
		std::shared_ptr<gui_settings> settings = win.get_gui_settings();

		const auto toggle = [&win, settings](const gui_save& entry, QString label, QString description)
		{
			list_item item;
			item.label = std::move(label);
			item.description = std::move(description);
			item.checked = [settings, entry]() { return settings->GetValue(entry).toBool(); };
			item.change = [&win, settings, entry](int)
			{
				settings->SetValue(entry, !settings->GetValue(entry).toBool());
				win.apply_settings();
			};
			return item;
		};

		{
			std::vector<list_item> items;

			items.push_back({ .label = QCoreApplication::translate("bpm", "Library"), .is_header = true });

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Game artwork");
				item.description = QCoreApplication::translate("bpm", "Icons show the game's ICON0 like the XMB does.\n\nCovers show your own cover pictures. 3D covers show them on a game case.\n\n"
					"Put the pictures of a game into a folder named after its serial:\n%0<SERIAL>\n\nfront.png - front cover\nback.png - back cover\nspine.png - spine (side) of the case\n3d.png - your own 3D box art\nbackground.png - replaces the game's background picture\n\nJPG and WEBP files work as well.\n\n3D covers put the front and the spine into a picture of an empty case, %0_case_template.png. Without it, only your own 3D box art is shown.")
					.arg(QDir::toNativeSeparators(QString::fromStdString(game_library::user_cover_dir())));
				item.value = [settings]()
				{
					switch (static_cast<art_mode>(settings->GetValue(settings::art).toInt()))
					{
					case art_mode::icons: return QCoreApplication::translate("bpm", "Icons");
					case art_mode::covers: return QCoreApplication::translate("bpm", "Covers");
					case art_mode::covers_3d: return QCoreApplication::translate("bpm", "3D covers");
					}
					return QCoreApplication::translate("bpm", "Icons");
				};
				item.change = [&win, settings](int dir)
				{
					settings->SetValue(settings::art, wrap(settings->GetValue(settings::art).toInt() + dir, 3));
					win.apply_settings();
				};
				make_dropdown(item, []() { return std::vector<QString>{ QCoreApplication::translate("bpm", "Icons"), QCoreApplication::translate("bpm", "Covers"), QCoreApplication::translate("bpm", "3D covers") }; },
					[settings]() { return std::clamp(settings->GetValue(settings::art).toInt(), 0, 2); });
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Library layout");
				item.description = QCoreApplication::translate("bpm", "Grid shows the games as tiles, like Steam.\n\nXMB shows them in a column, like the PS3.\n\nList shows them in rows with details.\n\nThe layout can also be changed in the library with Select.");
				item.value = [settings]()
				{
					switch (static_cast<library_layout>(settings->GetValue(settings::library_layout).toInt()))
					{
					case library_layout::grid: return QCoreApplication::translate("bpm", "Grid");
					case library_layout::xmb: return QCoreApplication::translate("bpm", "XMB");
					case library_layout::list: return QCoreApplication::translate("bpm", "List");
					case library_layout::count: break;
					}
					return QCoreApplication::translate("bpm", "Grid");
				};
				item.change = [&win, settings](int dir)
				{
					settings->SetValue(settings::library_layout, wrap(settings->GetValue(settings::library_layout).toInt() + dir, static_cast<int>(library_layout::count)));
					win.apply_settings();
				};
				make_dropdown(item, []() { return std::vector<QString>{ QCoreApplication::translate("bpm", "Grid"), QCoreApplication::translate("bpm", "XMB"), QCoreApplication::translate("bpm", "List") }; },
					[settings]() { return std::clamp(settings->GetValue(settings::library_layout).toInt(), 0, static_cast<int>(library_layout::count) - 1); });
				items.push_back(std::move(item));
			}

			items.push_back(toggle(settings::download_covers, QCoreApplication::translate("bpm", "Download covers automatically"),
				QCoreApplication::translate("bpm", "Downloads the cover of a disc game from the RPCS3 wiki the first time it's shown with covers or 3D covers. Every cover is only downloaded once.\n\nDigital games have no covers. Covers you added yourself are never replaced.")));

			{
				QStringList folders;
				for (const std::string& folder : game_folders())
				{
					folders << QDir::toNativeSeparators(QString::fromStdString(folder));
				}

				list_item item;
				item.label = QCoreApplication::translate("bpm", "Rescan game folders");
				item.description = QCoreApplication::translate("bpm", "Looks for new games in the folders your games are already in and adds them to the library.\n\n%0").arg(folders.join(QLatin1Char('\n')));
				item.activate = [&win]() { rescan_game_folders(win); };
				items.push_back(std::move(item));
			}

			items.push_back({ .label = QCoreApplication::translate("bpm", "Game Details"), .is_header = true });

			const auto tag_name = [](detail_tag tag) -> QString
			{
				switch (tag)
				{
				case detail_tag::compatibility: return QCoreApplication::translate("game_list_frame", "Compatibility");
				case detail_tag::update: return QCoreApplication::translate("bpm", "Available update");
				case detail_tag::region: return QCoreApplication::translate("bpm", "Region");
				case detail_tag::move: return QCoreApplication::translate("game_list_frame", "PlayStation Move");
				case detail_tag::serial: return QCoreApplication::translate("game_list_frame", "Serial");
				case detail_tag::version: return QCoreApplication::translate("game_list_frame", "Version");
				case detail_tag::category: return QCoreApplication::translate("game_list_frame", "Category");
				case detail_tag::iso: return QStringLiteral("ISO");
				case detail_tag::custom_config: return QCoreApplication::translate("bpm", "Custom configuration");
				case detail_tag::custom_pad_config: return QCoreApplication::translate("bpm", "Custom gamepad configuration");
				case detail_tag::collections: return QCoreApplication::translate("bpm", "Collections");
				case detail_tag::count: break;
				}
				return {};
			};

			for (int i = 0; i < static_cast<int>(detail_tag::count); i++)
			{
				const QString key = detail_tag_key(static_cast<detail_tag>(i));

				list_item item;
				item.label = tag_name(static_cast<detail_tag>(i));
				item.description = QCoreApplication::translate("bpm", "Shows this tag below the title on the details page of a game.");
				item.checked = [settings, key]() { return !settings->GetValue(settings::details_hidden_tags).toStringList().contains(key); };
				item.change = [&win, settings, key](int)
				{
					QStringList hidden = settings->GetValue(settings::details_hidden_tags).toStringList();
					if (!hidden.removeAll(key)) hidden << key;
					settings->SetValue(settings::details_hidden_tags, hidden);
					win.apply_settings();
				};
				items.push_back(std::move(item));
			}

			items.push_back({ .label = QCoreApplication::translate("bpm", "Screenshots"), .is_header = true });

			{
				const auto names = []()
				{
					return std::vector<QString>{ QCoreApplication::translate("bpm", "Right stick"), QCoreApplication::translate("bpm", "Left stick"), QCoreApplication::translate("bpm", "L2 / R2") };
				};
				const auto current = [settings]() { return std::clamp(settings->GetValue(settings::screenshot_zoom).toInt(), 0, static_cast<int>(screenshot_zoom_input::count) - 1); };

				list_item item;
				item.label = QCoreApplication::translate("bpm", "Zoom control");
				item.description = QCoreApplication::translate("bpm", "Zooms into a screenshot in the screenshot viewer. With a stick, push it up to zoom in and down to zoom out, and press it to reset the zoom. The other stick moves the zoomed picture.\n\nThe + and - keys zoom on a keyboard.");
				item.value = [names, current]() { return names()[current()]; };
				item.change = [&win, settings, current](int dir)
				{
					settings->SetValue(settings::screenshot_zoom, wrap(current() + dir, static_cast<int>(screenshot_zoom_input::count)));
					win.apply_settings();
				};
				make_dropdown(item, names, current);
				items.push_back(std::move(item));
			}

			items.push_back({ .label = QCoreApplication::translate("bpm", "Interface"), .is_header = true });

			{
				const auto codes = []()
				{
					QStringList result = gui_application::GetAvailableLanguageCodes();
					const QString english = QLocale(QLocale::English).bcp47Name();

					if (!result.contains(english))
					{
						result.prepend(english);
					}

					return result;
				};

				const auto language_name = [](const QString& code)
				{
					const QLocale locale(code);
					QString name = locale.nativeLanguageName();

					if (name.isEmpty())
					{
						name = QLocale::languageToString(locale.language());
					}

					if (!name.isEmpty())
					{
						name[0] = name[0].toUpper();
					}

					const QString english = QLocale::languageToString(locale.language());
					return name == english ? name : QStringLiteral("%0 (%1)").arg(name, english);
				};

				const auto current = [settings, codes]()
				{
					return static_cast<int>(codes().indexOf(settings->GetValue(gui::loc_language).toString()));
				};

				const auto set_language = [&win, codes](int index)
				{
					const QStringList list = codes();

					if (index >= 0 && index < list.size())
					{
						Q_EMIT win.request_language_change(list[index]);
					}
				};

				list_item item;
				item.label = QCoreApplication::translate("bpm", "Language");
				item.description = QCoreApplication::translate("bpm", "The language of RPCS3 and Big Picture Mode.");
				item.value = [settings, language_name]()
				{
					const QString code = settings->GetValue(gui::loc_language).toString();
					return language_name(code.isEmpty() ? QLocale(QLocale::English).bcp47Name() : code);
				};
				item.change = [current, set_language, codes](int dir)
				{
					const int count = static_cast<int>(codes().size());
					set_language(wrap(std::max(0, current()) + dir, count));
				};
				item.choices = [codes, language_name]()
				{
					std::vector<QString> names;
					for (const QString& code : codes()) names.push_back(language_name(code));
					return names;
				};
				item.chosen = current;
				item.choose = set_language;
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Interface scale");
				item.description = QCoreApplication::translate("bpm", "Makes everything in Big Picture Mode smaller or larger (50% to 200%). The game artwork in the background isn't scaled.");
				item.value = [settings]() { return QStringLiteral("%0%").arg(std::clamp(settings->GetValue(settings::ui_scale).toInt(), settings::ui_scale_min, settings::ui_scale_max)); };
				item.slider = [settings]()
				{
					const int value = std::clamp(settings->GetValue(settings::ui_scale).toInt(), settings::ui_scale_min, settings::ui_scale_max);
					return static_cast<qreal>(value - settings::ui_scale_min) / (settings::ui_scale_max - settings::ui_scale_min);
				};
				item.change = [&win, settings](int dir)
				{
					const int value = std::clamp(settings->GetValue(settings::ui_scale).toInt() + dir * 10, settings::ui_scale_min, settings::ui_scale_max);
					settings->SetValue(settings::ui_scale, value);
					win.apply_settings();
				};
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Date format");
				item.description = QCoreApplication::translate("bpm", "How dates are shown, e.g. for trophies and savestates.");
				const auto date_name = [](int format)
				{
					const QDate sample(2025, 12, 31);

					switch (static_cast<date_format>(format))
					{
					case date_format::dmy: return QCoreApplication::translate("bpm", "DD/MM/YYYY");
					case date_format::ymd: return QCoreApplication::translate("bpm", "YYYY/MM/DD");
					case date_format::mdy: return QCoreApplication::translate("bpm", "MM/DD/YYYY");
					case date_format::system:
					case date_format::count: break;
					}

					return QCoreApplication::translate("bpm", "System (%0)").arg(QLocale::system().toString(sample, QLocale::ShortFormat));
				};
				item.value = [settings, date_name]() { return date_name(settings->GetValue(settings::date_format).toInt()); };
				item.change = [&win, settings](int dir)
				{
					settings->SetValue(settings::date_format, wrap(settings->GetValue(settings::date_format).toInt() + dir, static_cast<int>(date_format::count)));
					win.apply_settings();
				};
				make_dropdown(item, [date_name]()
				{
					std::vector<QString> names;
					for (int i = 0; i < static_cast<int>(date_format::count); i++) names.push_back(date_name(i));
					return names;
				}, [settings]() { return std::clamp(settings->GetValue(settings::date_format).toInt(), 0, static_cast<int>(date_format::count) - 1); });
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Time format");
				item.description = QCoreApplication::translate("bpm", "How times are shown, e.g. the clock at the top and the times of trophies and savestates.");
				const auto time_name = [](int format)
				{
					switch (static_cast<time_format>(format))
					{
					case time_format::h24: return QCoreApplication::translate("bpm", "24-hour (23:59)");
					case time_format::h12: return QCoreApplication::translate("bpm", "12-hour (11:59 PM)");
					case time_format::system:
					case time_format::count: break;
					}

					return QCoreApplication::translate("bpm", "System (%0)").arg(QLocale::system().toString(QTime(23, 59), QLocale::ShortFormat));
				};
				item.value = [settings, time_name]() { return time_name(settings->GetValue(settings::time_format).toInt()); };
				item.change = [&win, settings](int dir)
				{
					settings->SetValue(settings::time_format, wrap(settings->GetValue(settings::time_format).toInt() + dir, static_cast<int>(time_format::count)));
					win.apply_settings();
				};
				make_dropdown(item, [time_name]()
				{
					std::vector<QString> names;
					for (int i = 0; i < static_cast<int>(time_format::count); i++) names.push_back(time_name(i));
					return names;
				}, [settings]() { return std::clamp(settings->GetValue(settings::time_format).toInt(), 0, static_cast<int>(time_format::count) - 1); });
				items.push_back(std::move(item));
			}

			items.push_back(toggle(settings::play_movies, QCoreApplication::translate("bpm", "Animated icons"), QCoreApplication::translate("bpm", "Plays the animated icon (ICON1) of the selected game.")));
			items.push_back(toggle(settings::play_music, QCoreApplication::translate("bpm", "Game music"), QCoreApplication::translate("bpm", "Plays the background music (SND0) of the selected game.")));
			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Icon media playback");
				item.description = QCoreApplication::translate("bpm", "Fade in: the animated icon and the music of the selected game start after a short delay and fade in.\n\nImmediately: they start right away at full volume.");
				item.value = [settings]() { return settings->GetValue(settings::media_fade_in).toBool() ? QCoreApplication::translate("bpm", "Fade in") : QCoreApplication::translate("bpm", "Immediately"); };
				item.change = [&win, settings](int)
				{
					settings->SetValue(settings::media_fade_in, !settings->GetValue(settings::media_fade_in).toBool());
					win.apply_settings();
				};
				item.choices = []() { return std::vector<QString>{ QCoreApplication::translate("bpm", "Fade in"), QCoreApplication::translate("bpm", "Immediately") }; };
				item.chosen = [settings]() { return settings->GetValue(settings::media_fade_in).toBool() ? 0 : 1; };
				item.choose = [&win, settings](int index)
				{
					settings->SetValue(settings::media_fade_in, index == 0);
					win.apply_settings();
				};
				items.push_back(std::move(item));
			}

			items.push_back(toggle(settings::ui_sounds, QCoreApplication::translate("bpm", "Interface sounds"), QCoreApplication::translate("bpm", "Plays the system sound effects (cursor, confirm, back, trophy, ...) while navigating.\n\nThe sounds are taken from the sound effects you installed in the Sound Effect Manager of the regular RPCS3 window.")));

			items.push_back({ .label = QCoreApplication::translate("bpm", "System"), .is_header = true });

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Display");
				item.description = QCoreApplication::translate("bpm", "The monitor Big Picture Mode and the games are shown on.");
				item.value = [&win]()
				{
					const QScreen* screen = win.target_screen();
					return screen ? screen->name() : QCoreApplication::translate("bpm", "Primary");
				};
				item.change = [&win, settings](int dir)
				{
					const QList<QScreen*> screens = QGuiApplication::screens();
					if (screens.size() < 2) return;

					const int current = std::max(0, static_cast<int>(screens.indexOf(win.target_screen())));
					settings->SetValue(settings::screen, screens[wrap(current + dir, static_cast<int>(screens.size()))]->name());
					win.apply_settings();
				};
				make_dropdown(item, []()
				{
					std::vector<QString> names;
					for (const QScreen* screen : QGuiApplication::screens()) names.push_back(screen->name());
					return names;
				}, [&win]() { return std::max(0, static_cast<int>(QGuiApplication::screens().indexOf(win.target_screen()))); });
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Start RPCS3 in Big Picture Mode");
				item.description = Tooltips().settings.start_big_picture_mode_on_boot;
				item.checked = []() { return g_cfg.misc.start_big_picture_mode.get(); };
				item.change = [&win](int)
				{
					const std::string value = g_cfg.misc.start_big_picture_mode ? "false" : "true";

					// Saved right away with its own copy of the config, so unsaved changes of the other settings stay unsaved
					const std::shared_ptr<emu_settings> global = win.get_emu_settings();
					const auto on_disk = std::make_shared<emu_settings>(global->m_render_creator);
					on_disk->LoadSettings("");
					on_disk->SetSetting(emu_settings_type::StartBigPictureModeOnBoot, value);
					on_disk->SaveSettings();

					// The open settings must not turn it back when they are saved
					global->SetSetting(emu_settings_type::StartBigPictureModeOnBoot, value);
					win.notify_emu_settings_changed();
				};
				items.push_back(std::move(item));
			}

			items.push_back(toggle(settings::embed_game, QCoreApplication::translate("bpm", "Show games inside Big Picture Mode"),
				QCoreApplication::translate("bpm", "The game is shown inside the Big Picture Mode window instead of its own game window. The loading screen stays visible until the game finished compiling and loading.\n\nTurn this off if a game shows a black screen.")));
			items.push_back(toggle(settings::play_intro, QCoreApplication::translate("bpm", "Boot animation"), QCoreApplication::translate("bpm", "Plays the short animation when Big Picture Mode starts.")));
			items.push_back(toggle(settings::precompile, QCoreApplication::translate("bpm", "Compile PPU cache before starting"),
				QCoreApplication::translate("bpm", "Compiles the PPU cache of a game inside Big Picture Mode before the game window opens. This only takes long the first time a game (or a game update) is started.\n\nDoes not apply to ISO files and savestates.")));

			return items;
		}
	}

	std::unique_ptr<page> make_bpm_settings_page(window& win)
	{
		auto page = std::make_unique<list_page>(win, QT_TRANSLATE_NOOP("bpm", "Big Picture Mode"), QT_TRANSLATE_NOOP("bpm", "Settings"));
		page->set_builder([&win]() { return build_bpm_settings_items(win); });
		return page;
	}

	static void download_patches(window& win)
	{
		const std::string path = patch_engine::get_patches_path() + "patch.yml";
		std::string url = "https://rpcs3.net/compatibility?patch&api=v1&v=" + patch_engine_version;

		if (fs::is_file(path))
		{
			if (const fs::file patch_file{path})
			{
				url += "&sha256=" + sha256_get_hash(patch_file.to_string().c_str(), patch_file.size(), true);
			}
			else
			{
				win.show_message(QCoreApplication::translate("bpm", "Patch Downloader"), QCoreApplication::translate("bpm", "The current patch file could not be read."), true);
				return;
			}
		}

		gui_log.notice("Big Picture Mode: downloading the latest patches");

		auto* dl = new downloader(&win);

		QObject::connect(dl, &downloader::signal_download_error, &win, [&win, dl](const QString& /*error*/)
		{
			dl->deleteLater();
			win.show_message(QCoreApplication::translate("bpm", "Patch Downloader"), QCoreApplication::translate("patch_manager_dialog", "An error occurred during the download process.\nCheck the log for more information."), true);
		});

		QObject::connect(dl, &downloader::signal_download_canceled, &win, [dl]()
		{
			dl->deleteLater();
		});

		QObject::connect(dl, &downloader::signal_download_finished, &win, [&win, dl](const QByteArray& data)
		{
			dl->deleteLater();

			const QJsonObject json = QJsonDocument::fromJson(data).object();
			const int return_code = json["return_code"].toInt(-255);

			if (return_code == 1)
			{
				win.show_message(QCoreApplication::translate("bpm", "Patch Downloader"), QCoreApplication::translate("patch_manager_dialog", "Your patch file is already up to date."));
				return;
			}

			const std::string content = json["patch"].toString().toStdString();

			if (return_code != 0 || json["version"].toString().toStdString() != patch_engine_version || content.empty()
				|| json["sha256"].toString().toStdString() != sha256_get_hash(content.c_str(), content.size(), true))
			{
				gui_log.error("Big Picture Mode: invalid patch download (return code %d)", return_code);
				win.show_message(QCoreApplication::translate("bpm", "Patch Downloader"), return_code == -1 ? QCoreApplication::translate("bpm", "No patches were found for this version of RPCS3.") : QCoreApplication::translate("patch_manager_dialog", "An error occurred during the download process.\nCheck the log for more information."), true);
				return;
			}

			win.ask(QCoreApplication::translate("bpm", "Update Patches?"), QCoreApplication::translate("patch_manager_dialog", "New patches are available.\n\nDo you want to update?"), QCoreApplication::translate("bpm", "Update"), [&win, content]()
			{
				patch_engine::patch_map patches;
				std::stringstream log_message;

				if (!patch_engine::load(patches, "From Download", content, true, &log_message))
				{
					win.show_message(QCoreApplication::translate("patch_creator_dialog", "Validation Failed"), QCoreApplication::translate("patch_manager_dialog", "Errors were found in the downloaded patch file.\n\nLog:\n%0").arg(QString::fromStdString(log_message.str())), true);
					return;
				}

				const std::string patches_path = patch_engine::get_patches_path();
				const std::string file_path = patches_path + "patch.yml";

				if (!fs::create_path(patches_path) || (fs::is_file(file_path) && !fs::rename(file_path, file_path + ".old", true)))
				{
					win.show_message(QCoreApplication::translate("bpm", "Patch Downloader"), QCoreApplication::translate("bpm", "The patch file could not be saved (%0).").arg(QString::fromStdString(fmt::format("%s", fs::g_tls_error))), true);
					return;
				}

				fs::pending_file patch_file(file_path);

				if (!patch_file.file || !patch_file.file.write(content) || !patch_file.commit())
				{
					win.show_message(QCoreApplication::translate("bpm", "Patch Downloader"), QCoreApplication::translate("bpm", "The patch file could not be saved (%0).").arg(QString::fromStdString(fmt::format("%s", fs::g_tls_error))), true);
					return;
				}

				gui_log.success("Big Picture Mode: downloaded the latest patches");
				win.show_message(QCoreApplication::translate("bpm", "Download Successful"), QCoreApplication::translate("bpm", "Your patch file is now up to date."));
			});
		});

		dl->start(url, true, true, true, QCoreApplication::translate("patch_manager_dialog", "Downloading latest patches"));
	}

	static std::vector<list_item> build_download_items(window& win)
	{
		std::vector<list_item> items;

		items.push_back({ .label = QCoreApplication::translate("bpm", "RPCS3"), .is_header = true });

		{
			list_item item;
			item.label = QCoreApplication::translate("bpm", "Check for updates");
			item.description = QCoreApplication::translate("bpm", "Looks for a new version of RPCS3 and installs it, like Help > Check for Updates of the regular window.");
			item.value = [&win]() { return win.is_update_available() ? QCoreApplication::translate("bpm", "New version available") : QString(); };
			item.activate = [&win]() { win.check_for_updates(); };
			items.push_back(std::move(item));
		}

		items.push_back({ .label = QCoreApplication::translate("bpm", "Databases"), .is_header = true });

		{
			list_item item;
			item.label = QCoreApplication::translate("bpm", "Download compatibility database");
			item.description = QCoreApplication::translate("bpm", "The compatibility status of the games and the newest version of their updates.");
			item.activate = [&win]() { win.game_list()->GetGameCompatibility()->RequestCompatibility(true); };
			items.push_back(std::move(item));
		}

		{
			list_item item;
			item.label = QCoreApplication::translate("bpm", "Download configuration database");
			item.description = QCoreApplication::translate("bpm", "The recommended settings of the games (\"Database + Global Configuration\").");
			item.activate = [&win]() { win.game_list()->GetConfigDatabase()->request_config_database(true); };
			items.push_back(std::move(item));
		}

		{
			list_item item;
			item.label = QCoreApplication::translate("bpm", "Download integrity databases");
			item.description = QCoreApplication::translate("bpm", "Used to check the integrity of ISO files, games, DLC and updates.");
			item.activate = [&win]()
			{
				win.game_list()->GetIsoIntegrity()->download();
				win.game_list()->GetPsnContentIntegrity()->download();
				win.game_list()->GetPsnDlcIntegrity()->download();
				win.game_list()->GetPsnUpdateIntegrity()->download();
			};
			items.push_back(std::move(item));
		}

		{
			list_item item;
			item.label = QCoreApplication::translate("bpm", "Download all covers");
			item.description = QCoreApplication::translate("bpm", "Downloads the front covers and spines of all your disc games from the RPCS3 wiki, and the case template for the 3D covers. Covers you added yourself are never replaced.\n\nThe covers are also downloaded once per game while the covers are shown, if \"Download covers automatically\" is on.");
			item.value = [&win]() { return win.library().covers_download_status(); };
			item.enabled = [&win]() { return !win.library().is_downloading_covers(); };
			item.activate = [&win]() { win.library().download_all_covers(); };
			items.push_back(std::move(item));
		}

		{
			list_item item;
			item.label = QCoreApplication::translate("patch_manager_dialog", "Download latest patches");
			item.description = QCoreApplication::translate("bpm", "Updates the patch file (patch.yml).");
			item.activate = [&win]() { download_patches(win); };
			items.push_back(std::move(item));
		}

		return items;
	}

	std::unique_ptr<page> make_settings_hub_page(window& win, const game_ptr& game, custom_config_source source)
	{
		const bool is_game = !!game;
		const std::string serial = is_game ? game->info->serial : std::string();

		std::shared_ptr<emu_settings> settings;

		if (is_game)
		{
			settings = std::make_shared<emu_settings>(win.get_emu_settings()->m_render_creator);

			std::string db_config;
			if (source == custom_config_source::database)
			{
				if (const auto config = win.game_list()->GetConfigDatabase()->get_config(serial))
				{
					db_config = *config;
				}
			}

			settings->LoadSettings(serial, source == custom_config_source::existing_or_global, db_config);
		}
		else
		{
			settings = win.get_emu_settings();
			settings->LoadSettings("");
		}

		auto page = std::make_unique<list_page>(win, is_game ? QT_TRANSLATE_NOOP("bpm", "Custom Configuration") : QT_TRANSLATE_NOOP("bpm", "Settings"), is_game ? tr_text(game->title) : tr_text(QT_TRANSLATE_NOOP("bpm", "Global settings")), game);
		auto skip_save = std::make_shared<bool>(false);

		std::vector<sidebar_section> sections;

		const bool show_debug = win.get_gui_settings()->GetValue(gui::m_showDebugTab).toBool();

		const auto section_icon = [](section sec) -> QString
		{
			switch (sec)
			{
			case section::cpu: return QStringLiteral("gauge-solid.png");
			case section::gpu: return QStringLiteral("display-solid.png");
			case section::audio: return QStringLiteral("headphones-solid.png");
			case section::io: return QStringLiteral("gamepad-solid.png");
			case section::system: return QStringLiteral("settings.png");
			case section::network: return QStringLiteral("user-group-solid.png");
			case section::advanced: return QStringLiteral("sliders-solid.png");
			case section::emulator: return QStringLiteral("play-button-arrowhead.png");
			case section::gui: return QStringLiteral("maximize-solid.png");
			case section::debug: return QStringLiteral("bug-solid.png");
			case section::count: break;
			}
			return {};
		};

		for (int i = 0; i < static_cast<int>(section::count); i++)
		{
			const section sec = static_cast<section>(i);

			if ((sec == section::gui && is_game) || (sec == section::debug && !show_debug))
			{
				continue;
			}

			sections.push_back({ section_name(sec), section_icon(sec), [&win, settings, sec, is_game]() { return build_section_items(win, settings, sec, is_game); } });
		}

		sections.push_back({ QT_TRANSLATE_NOOP("bpm", "Gamepads"), QStringLiteral("gamepad-solid.png"), nullptr, [&win, game]() { win.open_pad_settings(game); }, true });

		if (is_game)
		{
			sections.push_back({ QT_TRANSLATE_NOOP("bpm", "Configuration"), QStringLiteral("floppy-disk-solid.png"), [&win, game, serial, skip_save]()
			{
				std::vector<list_item> items;

				list_item remove;
				remove.label = QCoreApplication::translate("bpm", "Remove custom configuration");
				remove.description = QCoreApplication::translate("bpm", "Removes the custom configuration of this game, so it uses the global settings again.");
				remove.is_danger = true;
				remove.activate = [&win, game, serial, skip_save]()
				{
					win.ask(QCoreApplication::translate("bpm", "Remove Custom Configuration"), QCoreApplication::translate("bpm", "Remove the custom configuration of %0?").arg(game->title), QCoreApplication::translate("bpm", "Remove"), [&win, game, serial, skip_save]()
					{
						*skip_save = true;

						if (const auto actions = win.game_list()->actions())
						{
							actions->RemoveCustomConfiguration(serial, game->info, false);
						}
						else if (const std::string path = rpcs3::utils::get_custom_config_path(serial); fs::is_file(path))
						{
							fs::remove_file(path);
						}

						game->info->has_custom_config = false;
						win.game_list()->ShowCustomConfigIcon(game->info);
						win.pop_page();
					}, true);
				};
				items.push_back(std::move(remove));
				return items;
			} });
		}
		else
		{
			sections.push_back({ QT_TRANSLATE_NOOP("bpm", "Big Picture Mode"), QStringLiteral("home.png"), [&win]() { return build_bpm_settings_items(win); } });

			sections.push_back({ QT_TRANSLATE_NOOP("bpm", "Game Patches"), QStringLiteral("sliders-solid.png"), nullptr, [&win]() { win.push_page(make_patches_page(win, nullptr)); } });

			sections.push_back({ QT_TRANSLATE_NOOP("bpm", "Updates & Downloads"), QStringLiteral("rotate-left-solid.png"), [&win]() { return build_download_items(win); } });
		}

		page->set_sidebar(std::move(sections));
		page->add_button(button::square, QT_TRANSLATE_NOOP("bpm", "Restore Defaults"), [&win, settings, is_game]()
		{
			win.ask(QCoreApplication::translate("bpm", "Restore Defaults"),
				is_game ? QCoreApplication::translate("bpm", "Reset all settings of this custom configuration to their default values?") : QCoreApplication::translate("bpm", "Reset all emulator settings to their default values?"),
				QCoreApplication::translate("bpm", "Reset"), [settings]()
			{
				settings->RestoreDefaults();
			}, true);
		});

		const auto initial_settings = std::make_shared<const std::string>(settings->GetSettingsString());
		const auto discard = std::make_shared<bool>(false);
		const auto confirmed = std::make_shared<bool>(false);

		const auto has_changes = [settings, initial_settings, game, is_game]()
		{
			return (is_game && !game->info->has_custom_config) || settings->GetSettingsString() != *initial_settings;
		};

		page->set_on_back([&win, has_changes, discard, confirmed, skip_save, is_game]() -> bool
		{
			if (*skip_save || *confirmed || !has_changes())
			{
				return true;
			}

			std::vector<dialog_button> buttons =
			{
				{ QCoreApplication::translate("bpm", "Cancel"), nullptr },
				{ QCoreApplication::translate("bpm", "Discard"), [&win, discard, confirmed]()
				{
					*discard = true;
					*confirmed = true;
					win.pop_page();
				}, button_style::danger },
				{ QCoreApplication::translate("bpm", "Save"), [&win, confirmed]()
				{
					*confirmed = true;
					win.pop_page();
				} },
			};

			win.push_page(std::make_unique<message_dialog>(win, QCoreApplication::translate("bpm", "Save Settings"),
				is_game ? QCoreApplication::translate("bpm", "Do you want to save the changes of this custom configuration?") : QCoreApplication::translate("bpm", "Do you want to save the changes of the settings?"),
				std::move(buttons), 0));
			return false;
		});

		page->set_on_close([&win, settings, game, is_game, serial, skip_save, discard, has_changes]()
		{
			if (*skip_save)
			{
				return;
			}

			if (*discard)
			{
				gui_log.notice("Big Picture Mode: discarding the changes of the %s", is_game ? "custom config for " + serial : std::string("global config"));

				// The global settings are shared, so they are read again
				if (!is_game)
				{
					settings->LoadSettings("");
				}
				return;
			}

			if (!has_changes())
			{
				return;
			}

			gui_log.notice("Big Picture Mode: saving %s", is_game ? "custom config for " + serial : std::string("global config"));
			settings->SaveSettings();

			if (is_game)
			{
				if (!game->info->has_custom_config)
				{
					game->info->has_custom_config = true;
					win.game_list()->ShowCustomConfigIcon(game->info);
				}
			}

			win.notify_emu_settings_changed();
		});

		return page;
	}

	std::unique_ptr<page> make_game_options_page(window& win, const game_ptr& game)
	{
		auto page = std::make_unique<list_page>(win, QT_TRANSLATE_NOOP("bpm", "Settings"), game->title, game);

		page->set_builder([&win, game]()
		{
			const std::string serial = game->info->serial;
			const QString qserial = QString::fromStdString(serial);
			const std::shared_ptr<game_list_actions> actions = win.game_list()->actions();

			std::vector<list_item> items;

			// Boot
			items.push_back({ .label = QCoreApplication::translate("bpm", "Boot"), .is_header = true });

			{
				list_item item;
				item.label = game->info->has_custom_config ? QCoreApplication::translate("bpm", "Boot with custom configuration") : QCoreApplication::translate("bpm", "Boot");
				item.activate = [&win, game]() { win.launch_game(game, {}, cfg_mode::custom); };
				items.push_back(std::move(item));
			}

			if (game->info->has_custom_config)
			{
				list_item item;
				item.label = game->info->has_database_config ? QCoreApplication::translate("bpm", "Boot with database + global configuration") : QCoreApplication::translate("bpm", "Boot with global configuration");
				item.activate = [&win, game]() { win.launch_game(game, {}, cfg_mode::database_config); };
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Boot with default configuration");
				item.activate = [&win, game]() { win.launch_game(game, {}, cfg_mode::default_config); };
				items.push_back(std::move(item));
			}

			if (!game->savestate.empty())
			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Boot with last savestate");
				item.description = QCoreApplication::translate("bpm", "Saved %0").arg(format_date_time(game->savestate_time));
				item.activate = [&win, game]() { win.launch_game(game, {}, cfg_mode::custom, game->savestate); };
				items.push_back(std::move(item));
			}

			// Configuration
			items.push_back({ .label = QCoreApplication::translate("bpm", "Configuration"), .is_header = true });

			if (!game->info->has_custom_config && game->info->has_database_config)
			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Create custom configuration from database settings");
				item.opens_page = true;
				item.activate = [&win, game]() { win.push_page(make_settings_hub_page(win, game, custom_config_source::database)); };
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = game->info->has_custom_config ? QCoreApplication::translate("bpm", "Change custom configuration") : QCoreApplication::translate("bpm", "Create custom configuration from global settings");
				item.description = QCoreApplication::translate("bpm", "All emulator settings of this game, in the same sections as the regular settings: CPU, GPU, Audio, I/O, System, Network, Advanced and Emulator.");
				item.opens_page = true;
				item.activate = [&win, game]() { win.push_page(make_settings_hub_page(win, game, custom_config_source::existing_or_global)); };
				items.push_back(std::move(item));
			}

			if (!game->info->has_custom_config)
			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Create custom configuration from default settings");
				item.opens_page = true;
				item.activate = [&win, game]() { win.push_page(make_settings_hub_page(win, game, custom_config_source::default_settings)); };
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = game->info->has_custom_pad_config ? QCoreApplication::translate("bpm", "Change custom gamepad configuration") : QCoreApplication::translate("bpm", "Create custom gamepad configuration");
				item.description = QCoreApplication::translate("bpm", "Handlers, devices and button bindings of all players, only for this game.");
				item.activate = [&win, game]() { win.open_pad_settings(game); };
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Manage game patches");
				item.opens_page = true;
				item.activate = [&win, game]() { win.push_page(make_patches_page(win, game)); };
				items.push_back(std::move(item));
			}

			// Tools
			items.push_back({ .label = QCoreApplication::translate("bpm", "Tools"), .is_header = true });

			if (!game->info->is_iso_file)
			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Create LLVM cache");
				item.description = QCoreApplication::translate("bpm", "Compiles the PPU and SPU caches of the game now, so it starts faster later.");
				item.enabled = []() { return Emu.IsStopped(); };
				item.activate = [&win, game]() { win.build_cache(game); };
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Collections");
				item.opens_page = true;
				item.activate = [&win, game]() { win.push_page(make_collections_page(win, game)); };
				items.push_back(std::move(item));
			}

			// Remove
			items.push_back({ .label = QCoreApplication::translate("bpm", "Remove"), .is_header = true });

			const auto remove_item = [&win, game](QString label, QString question, std::function<void()> action)
			{
				list_item item;
				item.label = label;
				item.is_danger = true;
				item.enabled = [serial = game->info->serial]() { return !game_list_actions::IsGameRunning(serial); };
				item.activate = [&win, label, question, action = std::move(action), title = game->title]()
				{
					win.ask(label, question.arg(title), QCoreApplication::translate("bpm", "Remove"), [&win, action]()
					{
						action();
						play_ui_sound(ui_sound::ok);
					}, true);
				};
				return item;
			};

			if (actions)
			{
				if (game->info->has_custom_config)
				{
					items.push_back(remove_item(QCoreApplication::translate("bpm", "Remove custom configuration"), QCoreApplication::translate("bpm", "Remove the custom configuration of %0?"), [&win, game, actions, serial]()
					{
						if (actions->RemoveCustomConfiguration(serial, game->info, false))
						{
							win.game_list()->ShowCustomConfigIcon(game->info);
						}
					}));
				}

				if (game->info->has_custom_pad_config)
				{
					items.push_back(remove_item(QCoreApplication::translate("bpm", "Remove custom gamepad configuration"), QCoreApplication::translate("bpm", "Remove the custom gamepad configuration of %0?"), [&win, game, actions, serial]()
					{
						if (actions->RemoveCustomPadConfiguration(serial, game->info, false))
						{
							win.game_list()->ShowCustomConfigIcon(game->info);
						}
					}));
				}

				if (!fs::get_path_if_dir(rpcs3::utils::get_cache_dir_by_serial(serial)).empty())
				{
					items.push_back(remove_item(QCoreApplication::translate("bpm", "Remove shader cache"), QCoreApplication::translate("bpm", "Remove the shader cache of %0?"), [actions, serial]() { actions->RemoveShaderCache(serial, false); }));
					items.push_back(remove_item(QCoreApplication::translate("bpm", "Remove PPU cache"), QCoreApplication::translate("bpm", "Remove the PPU cache of %0?"), [actions, serial]() { actions->RemovePPUCache(serial, false); }));
					items.push_back(remove_item(QCoreApplication::translate("bpm", "Remove SPU cache"), QCoreApplication::translate("bpm", "Remove the SPU cache of %0?"), [actions, serial]() { actions->RemoveSPUCache(serial, false); }));
				}

				if (!rpcs3::utils::get_dir_list(rpcs3::utils::get_hdd1_cache_dir(), serial).empty())
				{
					items.push_back(remove_item(QCoreApplication::translate("bpm", "Remove HDD1 cache"), QCoreApplication::translate("bpm", "Remove the HDD1 cache of %0?"), [actions, serial]() { actions->RemoveHDD1Cache(serial, false); }));
				}

				items.push_back(remove_item(QCoreApplication::translate("bpm", "Remove all caches"), QCoreApplication::translate("bpm", "Remove all caches of %0?"), [actions, serial]() { actions->RemoveAllCaches(serial, false); }));

				if (!fs::get_path_if_dir(rpcs3::utils::get_savestates_dir(serial)).empty())
				{
					items.push_back(remove_item(QCoreApplication::translate("game_list_actions", "Remove savestates"), QCoreApplication::translate("bpm", "Remove all savestates of %0?"), [&win, actions, serial]()
					{
						actions->SetContentList(game_list_actions::content_type::SAVESTATES, {});
						actions->RemoveContentList(serial, false);
						win.library().refresh_stats();
					}));
				}
			}

			// Manage
			items.push_back({ .label = QCoreApplication::translate("bpm", "Manage"), .is_header = true });

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Path");
				item.description = QString::fromStdString(game->info->path);
				item.value = [path = QString::fromStdString(game->info->path)]() { return path; };
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Rename in game list");
				item.description = QCoreApplication::translate("bpm", "Changes the title shown for this game. Clear the text to use the original title.");
				item.activate = [&win, game, qserial]()
				{
					const QString original = QString::fromStdString(game->info->name).simplified();

					win.ask_text({
						.title = QCoreApplication::translate("bpm", "Rename Title"),
						.description = QStringLiteral("%0\n%1").arg(original).arg(qserial),
						.text = game->title,
						.max_length = 128,
						.accepted = [&win, original, qserial](const QString& text)
						{
							const QString new_title = text.simplified();
							game_list_frame* list = win.game_list();

							if (new_title.isEmpty() || new_title == original)
							{
								list->titles().erase(qserial);
								win.get_persistent_settings()->RemoveValue(gui::persistent::titles, qserial);
							}
							else
							{
								list->titles().insert_or_assign(qserial, new_title);
								win.get_persistent_settings()->SetValue(gui::persistent::titles, qserial, new_title);
							}

							list->Refresh(true);
						},
					});
				};
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Reset time played");
				item.activate = [&win, game, qserial]()
				{
					win.ask(QCoreApplication::translate("basic_mouse_settings_dialog", "Confirm Reset"), QCoreApplication::translate("bpm", "Reset time played?\n\n%0 [%1]").arg(game->title).arg(qserial), QCoreApplication::translate("bpm", "Reset"), [&win, qserial]()
					{
						win.get_persistent_settings()->SetPlaytime(qserial, 0, false);
						win.get_persistent_settings()->SetLastPlayed(qserial, 0, true);
						win.game_list()->Refresh();
					}, true);
				};
				items.push_back(std::move(item));
			}

			if (game->hidden)
			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Show game in game list");
				item.description = QCoreApplication::translate("bpm", "Shows this hidden game in the library again.");
				item.activate = [&win, game]()
				{
					win.library().set_hidden(game, false);
					win.pop_to_root();
				};
				items.push_back(std::move(item));
			}
			else
			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Hide game in game list");
				item.description = QCoreApplication::translate("bpm", "Hidden games can be shown again from the filters of the library.");
				item.activate = [&win, game]()
				{
					win.ask(QCoreApplication::translate("bpm", "Hide Game"), QCoreApplication::translate("bpm", "Hide %0 in the game list?").arg(game->title), QCoreApplication::translate("bpm", "Hide"), [&win, game]()
					{
						win.pop_to_root();
						win.library().set_hidden(game, true);
					});
				};
				items.push_back(std::move(item));
			}

			return items;
		});

		return page;
	}

	// Collections
	std::unique_ptr<page> make_collections_page(window& win, const game_ptr& game)
	{
		auto page = std::make_unique<list_page>(win, QT_TRANSLATE_NOOP("bpm", "Collections"), game->title, game);
		page->set_empty_text(QT_TRANSLATE_NOOP("bpm", "There are no collections yet."));

		page->set_builder([&win, game]()
		{
			std::vector<list_item> items;
			game_library& lib = win.library();

			for (const QString& name : lib.collections())
			{
				list_item item;
				item.label = name;
				item.value = [&lib, name]() { return QString::number(lib.collection_games(name).size()); };
				item.checked = [&lib, name, game]() { return lib.in_collection(name, game); };
				item.change = [&lib, name, game](int) { lib.set_in_collection(name, game, !lib.in_collection(name, game)); };
				items.push_back(std::move(item));
			}

			list_item create;
			create.label = QCoreApplication::translate("bpm", "New collection...");
			create.description = QCoreApplication::translate("bpm", "Creates a new collection and adds this game to it.");
			create.activate = [&win, game]()
			{
				win.ask_text({
					.title = QCoreApplication::translate("bpm", "New Collection"),
					.description = QCoreApplication::translate("bpm", "Enter the name of the new collection."),
					.max_length = 64,
					.validate = [&win](const QString& text) -> QString
					{
						if (text.trimmed().isEmpty()) return QCoreApplication::translate("bpm", "The name can't be empty.");
						if (win.library().collections().contains(text.trimmed())) return QCoreApplication::translate("bpm", "A collection with this name already exists.");
						return {};
					},
					.accepted = [&win, game](const QString& text)
					{
						if (win.library().create_collection(text))
						{
							win.library().set_in_collection(text.trimmed(), game, true);
						}
					},
				});
			};
			items.push_back(std::move(create));

			return items;
		});

		return page;
	}

	// Patches
	namespace
	{
		struct patch_ref
		{
			std::string hash;
			std::string description;
			std::string title;
			std::string serial;
			std::string version;
			std::string group;
		};

		std::shared_ptr<patch_engine::patch_map> load_patch_map()
		{
			// Load the patches in the same order as they are applied on boot
			auto map = std::make_shared<patch_engine::patch_map>();
			const std::string patches_path = patch_engine::get_patches_path();

			QStringList files;
			files << "patch.yml" << "imported_patch.yml";
			files << QDir(QString::fromStdString(patches_path)).entryList(QStringList() << "*_patch.yml");
			files.removeDuplicates();

			for (const QString& file : files)
			{
				patch_engine::load(*map, patches_path + file.toStdString());
			}

			return map;
		}

		QString patch_title_name(const std::string& title)
		{
			return title == patch_key::all ? QCoreApplication::translate("main_window", "All Titles") : QString::fromStdString(title);
		}

		QString patch_serial_name(const std::string& serial, const std::string& version)
		{
			const QString s = serial == patch_key::all ? QCoreApplication::translate("bpm", "All Serials") : QString::fromStdString(serial);
			const QString v = version == patch_key::all ? QCoreApplication::translate("bpm", "All Versions") : QCoreApplication::translate("bpm", "Version %0").arg(QString::fromStdString(version));
			return s + QStringLiteral("  |  ") + v;
		}

		// Patches that apply to every title come first, then the titles alphabetically
		bool patch_title_less(const std::string& a, const std::string& b)
		{
			const bool a_all = a == patch_key::all;
			const bool b_all = b == patch_key::all;
			if (a_all != b_all) return a_all;
			return QString::fromStdString(a).compare(QString::fromStdString(b), Qt::CaseInsensitive) < 0;
		}

		enum class patch_grouping
		{
			by_title,
			none,
		};

		bool patch_serial_less(const std::string& serial_a, const std::string& version_a, const std::string& serial_b, const std::string& version_b)
		{
			const bool a_all = serial_a == patch_key::all, b_all = serial_b == patch_key::all;
			if (a_all != b_all) return a_all;
			if (serial_a != serial_b) return serial_a < serial_b;
			const bool av_all = version_a == patch_key::all, bv_all = version_b == patch_key::all;
			if (av_all != bv_all) return av_all;
			return version_a < version_b;
		}

		QString patch_count_text(u32 count, u32 enabled)
		{
			return enabled ? QCoreApplication::translate("bpm", "%0 of %1 enabled").arg(enabled).arg(count) : QCoreApplication::translate("bpm", "%0 patches").arg(count);
		}

		QString format_number(const patch_engine::patch_config_value& v, f64 value)
		{
			return v.type == patch_configurable_type::long_range || v.type == patch_configurable_type::long_enum ? QString::number(static_cast<s64>(value)) : QString::number(value, 'g', 6);
		}

		std::unique_ptr<page> make_patch_list_page(window& win, const QString& subtitle, const game_ptr& game, std::shared_ptr<patch_engine::patch_map> map, std::vector<patch_ref> found, patch_grouping grouping)
		{
			auto page = std::make_unique<list_page>(win, QT_TRANSLATE_NOOP("bpm", "Patches"), subtitle, game);
			page->set_empty_text(QT_TRANSLATE_NOOP("bpm", "There are no patches for this game and version.\nYou can download the latest patches in the Patch Manager of the regular RPCS3 window."));

			std::sort(found.begin(), found.end(), [&](const patch_ref& a, const patch_ref& b)
			{
				if (grouping == patch_grouping::by_title)
				{
					// The patches of the game first, the ones for all titles below them
					const bool a_all = a.title == patch_key::all, b_all = b.title == patch_key::all;
					if (a_all != b_all) return b_all;
					if (a.title != b.title) return patch_title_less(a.title, b.title);
				}

				if (a.description != b.description) return QString::fromStdString(a.description).compare(QString::fromStdString(b.description), Qt::CaseInsensitive) < 0;
				return a.hash < b.hash;
			});

			auto refs = std::make_shared<std::vector<patch_ref>>(std::move(found));

			const auto enabled_ref = [map](const patch_ref& ref) -> bool&
			{
				return (*map)[ref.hash].patch_info_map[ref.description].titles[ref.title][ref.serial][ref.version].enabled;
			};

			std::vector<list_item> items;
			std::string current_section;
			bool first = true;

			if (game && !refs->empty() && std::all_of(refs->cbegin(), refs->cend(), [](const patch_ref& ref) { return ref.title == patch_key::all; }))
			{
				items.push_back({ .label = QCoreApplication::translate("bpm", "There are no patches for this game and version."), .is_header = true });
			}

			for (usz i = 0; i < refs->size(); i++)
			{
				const patch_ref& ref = (*refs)[i];
				const patch_engine::patch_info& info = (*map)[ref.hash].patch_info_map[ref.description];

				if (grouping == patch_grouping::by_title && (first || ref.title != current_section))
				{
					first = false;
					current_section = ref.title;
					items.push_back({ .label = patch_title_name(ref.title), .is_header = true });
				}

				list_item item;
				item.label = QString::fromStdString(ref.description);

				QStringList description;
				if (grouping == patch_grouping::by_title) description << patch_serial_name(ref.serial, ref.version);
				if (!info.default_config_values.empty()) description << QCoreApplication::translate("bpm", "%n option(s) below", nullptr, static_cast<int>(info.default_config_values.size()));
				if (!info.author.empty()) description << QCoreApplication::translate("bpm", "Author: %0").arg(QString::fromStdString(info.author));
				if (!info.patch_version.empty()) description << QCoreApplication::translate("bpm", "Patch version: %0").arg(QString::fromStdString(info.patch_version));
				if (!ref.group.empty()) description << QCoreApplication::translate("bpm", "Group: %0 (only one patch of a group can be enabled)").arg(QString::fromStdString(ref.group));
				if (!info.notes.empty()) description << QString() << QString::fromStdString(info.notes).trimmed();
				item.description = description.join('\n');

				item.checked = [enabled_ref, refs, i]() { return enabled_ref((*refs)[i]); };
				item.change = [enabled_ref, refs, i](int)
				{
					const patch_ref& ref = (*refs)[i];
					bool& enabled = enabled_ref(ref);
					enabled = !enabled;

					if (enabled && !ref.group.empty())
					{
						for (usz j = 0; j < refs->size(); j++)
						{
							const patch_ref& other = (*refs)[j];
							if (j != i && other.hash == ref.hash && other.group == ref.group && other.serial == ref.serial && other.version == ref.version)
							{
								enabled_ref(other) = false;
							}
						}
					}
				};

				items.push_back(std::move(item));

				for (const auto& [key, default_value] : info.default_config_values)
				{
					const auto config_ref = [map, refs, i, key]() -> patch_engine::patch_config_value&
					{
						const patch_ref& ref = (*refs)[i];
						patch_engine::patch_info& patch = (*map)[ref.hash].patch_info_map[ref.description];
						auto& values = patch.titles[ref.title][ref.serial][ref.version].config_values;

						for (const auto& [k, v] : patch.default_config_values)
						{
							if (const auto it = values.find(k); it == values.end())
							{
								values[k] = v;
							}
							else if (!(it->second.type == v.type && it->second.min == v.min && it->second.max == v.max && it->second.allowed_values == v.allowed_values))
							{
								patch_engine::patch_config_value merged = v;
								merged.set_and_check_value(it->second.value, k);
								it->second = std::move(merged);
							}
						}

						return values[key];
					};

					const auto format = [](const patch_engine::patch_config_value& v) -> QString
					{
						switch (v.type)
						{
						case patch_configurable_type::double_enum:
						case patch_configurable_type::long_enum:
							for (const auto& allowed : v.allowed_values)
							{
								if (allowed.value == v.value) return QString::fromStdString(allowed.label);
							}
							break;
						case patch_configurable_type::long_range:
						case patch_configurable_type::double_range:
							break;
						}

						return format_number(v, v.value);
					};

					const bool is_enum = default_value.type == patch_configurable_type::double_enum || default_value.type == patch_configurable_type::long_enum;

					QStringList value_description;
					if (!is_enum && default_value.max > default_value.min)
					{
						value_description << QCoreApplication::translate("bpm", "Range: %0 to %1").arg(format_number(default_value, default_value.min), format_number(default_value, default_value.max));
					}
					value_description << QCoreApplication::translate("bpm", "Default: %0").arg(format(default_value));
					value_description << QCoreApplication::translate("bpm", "Option of \"%0\". It is only used while the patch is enabled.").arg(QString::fromStdString(ref.description));

					list_item value_item;
					value_item.label = QString::fromStdString(key);
					value_item.indent = 1;
					value_item.description = value_description.join('\n');
					value_item.value = [config_ref, format]() { return format(config_ref()); };

					if (is_enum && !default_value.allowed_values.empty())
					{
						value_item.choices = [config_ref]()
						{
							std::vector<QString> result;
							for (const auto& allowed : config_ref().allowed_values) result.push_back(QString::fromStdString(allowed.label));
							return result;
						};
						value_item.chosen = [config_ref]()
						{
							const auto& v = config_ref();
							for (usz j = 0; j < v.allowed_values.size(); j++)
							{
								if (v.allowed_values[j].value == v.value) return static_cast<int>(j);
							}
							return 0;
						};
						value_item.choose = [config_ref, key](int index)
						{
							auto& v = config_ref();
							if (index >= 0 && static_cast<usz>(index) < v.allowed_values.size())
							{
								v.set_and_check_value(v.allowed_values[index].value, key);
							}
						};
						value_item.change = [config_ref, key](int dir)
						{
							auto& v = config_ref();
							const int count = static_cast<int>(v.allowed_values.size());
							if (count <= 0) return;
							int index = 0;
							for (int j = 0; j < count; j++)
							{
								if (v.allowed_values[j].value == v.value) index = j;
							}
							v.set_and_check_value(v.allowed_values[((index + dir) % count + count) % count].value, key);
						};
					}
					else
					{
						const bool is_long = default_value.type == patch_configurable_type::long_range;
						const f64 range = default_value.max - default_value.min;
						const f64 step = is_long ? 1.0 : (range > 0.0 ? std::max(0.01, std::pow(10.0, std::floor(std::log10(range))) / 10.0) : 0.1);

						value_item.change = [config_ref, key, step](int dir)
						{
							auto& v = config_ref();
							v.set_and_check_value(std::clamp(v.value + dir * step, v.min, v.max), key);
						};

						if (range > 0.0)
						{
							value_item.slider = [config_ref]()
							{
								const auto& v = config_ref();
								return v.max > v.min ? (v.value - v.min) / (v.max - v.min) : 0.0;
							};
						}
					}

					items.push_back(std::move(value_item));
				}
			}

			page->set_items(std::move(items));
			page->set_on_close([map]()
			{
				patch_engine::save_config(*map);
			});

			return page;
		}

		std::unique_ptr<page> make_patch_versions_page(window& win, std::shared_ptr<patch_engine::patch_map> map, const std::string& title)
		{
			auto page = std::make_unique<list_page>(win, QT_TRANSLATE_NOOP("bpm", "Patches"), patch_title_name(title));
			page->set_empty_text(QT_TRANSLATE_NOOP("bpm", "There are no patches."));

			page->set_builder([&win, map, title]()
			{
				std::map<std::pair<std::string, std::string>, std::pair<u32, u32>> counts;

				for (const auto& [hash, container] : *map)
				{
					for (const auto& [description, info] : container.patch_info_map)
					{
						if (const auto it = info.titles.find(title); it != info.titles.cend())
						{
							for (const auto& [serial, versions] : it->second)
							{
								for (const auto& [version, config] : versions)
								{
									auto& [count, enabled] = counts[{ serial, version }];
									count++;
									if (config.enabled) enabled++;
								}
							}
						}
					}
				}

				std::vector<std::pair<std::string, std::string>> keys;
				keys.reserve(counts.size());
				for (const auto& [key, c] : counts) keys.push_back(key);
				std::sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) { return patch_serial_less(a.first, a.second, b.first, b.second); });

				const auto in_library = [&win](const std::string& serial, const std::string& version)
				{
					for (const game_ptr& game : win.library().all())
					{
						if (game->info->serial == serial && (version == patch_key::all || game->info->app_ver == version))
						{
							return true;
						}
					}
					return false;
				};

				std::vector<list_item> items;

				for (const auto& [serial, version] : keys)
				{
					const auto [count, enabled] = counts[{ serial, version }];

					list_item item;
					item.label = patch_serial_name(serial, version);
					item.tag = serial != patch_key::all && in_library(serial, version) ? QCoreApplication::translate("bpm", "In library") : QString();
					item.value = [count, enabled]() { return patch_count_text(count, enabled); };
					item.opens_page = true;
					item.activate = [&win, map, title, serial, version]()
					{
						std::vector<patch_ref> found;

						for (const auto& [hash, container] : *map)
						{
							for (const auto& [description, info] : container.patch_info_map)
							{
								const auto title_it = info.titles.find(title);
								if (title_it == info.titles.cend()) continue;
								const auto serial_it = title_it->second.find(serial);
								if (serial_it == title_it->second.cend()) continue;
								if (serial_it->second.contains(version))
								{
									found.push_back({ hash, description, title, serial, version, info.patch_group });
								}
							}
						}

						win.push_page(make_patch_list_page(win, patch_title_name(title) + QStringLiteral("  |  ") + patch_serial_name(serial, version), nullptr, map, std::move(found), patch_grouping::none));
					};
					items.push_back(std::move(item));
				}

				return items;
			});

			return page;
		}

		std::unique_ptr<page> make_patch_titles_page(window& win)
		{
			auto page = std::make_unique<list_page>(win, QT_TRANSLATE_NOOP("bpm", "Game Patches"), QT_TRANSLATE_NOOP("bpm", "All patches"));
			page->set_empty_text(QT_TRANSLATE_NOOP("bpm", "There are no patches.\nYou can download the latest patches in the Patch Manager of the regular RPCS3 window."));

			auto map = load_patch_map();

			page->set_builder([&win, map]()
			{
				const auto& current = map;
				std::map<std::string, std::pair<u32, u32>> counts; // Title -> patches, enabled patches

				for (const auto& [hash, container] : *current)
				{
					for (const auto& [description, info] : container.patch_info_map)
					{
						for (const auto& [title, serials] : info.titles)
						{
							auto& [count, enabled] = counts[title];

							for (const auto& [serial, versions] : serials)
							{
								for (const auto& [version, config] : versions)
								{
									count++;
									if (config.enabled) enabled++;
								}
							}
						}
					}
				}

				std::vector<std::string> names;
				names.reserve(counts.size());
				for (const auto& [title, c] : counts) names.push_back(title);
				std::sort(names.begin(), names.end(), patch_title_less);

				std::vector<list_item> items;
				bool all_header = false;
				bool games_header = false;

				for (const std::string& title : names)
				{
					const bool is_all = title == patch_key::all;

					if (is_all && !std::exchange(all_header, true))
					{
						items.push_back({ .label = QCoreApplication::translate("bpm", "Global"), .is_header = true });
					}
					else if (!is_all && !std::exchange(games_header, true))
					{
						items.push_back({ .label = QCoreApplication::translate("bpm", "Games"), .is_header = true });
					}

					const u32 count = counts[title].first;
					const u32 enabled = counts[title].second;

					list_item item;
					item.label = patch_title_name(title);
					item.description = is_all ? QCoreApplication::translate("bpm", "Patches that can be applied to any game.") : QString();
					item.value = [count, enabled]() { return patch_count_text(count, enabled); };
					item.opens_page = true;
					item.activate = [&win, map, title]() { win.push_page(make_patch_versions_page(win, map, title)); };
					items.push_back(std::move(item));
				}

				return items;
			});

			return page;
		}
	}

	std::unique_ptr<page> make_patches_page(window& win, const game_ptr& game)
	{
		if (!game)
		{
			return make_patch_titles_page(win);
		}

		auto map = load_patch_map();

		const std::string& serial = game->info->serial;
		const std::string& app_version = game->info->app_ver;

		std::vector<patch_ref> found;

		for (const auto& [hash, container] : *map)
		{
			for (const auto& [description, info] : container.patch_info_map)
			{
				for (const auto& [title, serials] : info.titles)
				{
					for (const auto& [patch_serial, versions] : serials)
					{
						if (patch_serial != serial && patch_serial != patch_key::all)
						{
							continue;
						}

						for (const auto& [version, config] : versions)
						{
							if (version == app_version || version == patch_key::all)
							{
								found.push_back({ hash, description, title, patch_serial, version, info.patch_group });
							}
						}
					}
				}
			}
		}

		return make_patch_list_page(win, game->title, game, std::move(map), std::move(found), patch_grouping::by_title);
	}
}
