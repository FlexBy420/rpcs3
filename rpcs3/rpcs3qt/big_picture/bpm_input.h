#pragma once

#include "bpm_theme.h"

#include "util/types.hpp"
#include "Utilities/Thread.h"

#include <QObject>

#include <array>
#include <chrono>
#include <functional>
#include <memory>

class PadHandlerBase;
struct Pad;

namespace bpm
{
	class input : public QObject
	{
		Q_OBJECT

	public:
		explicit input(QObject* parent = nullptr);
		~input() override;

		void start(bool use_emu_pads = false);
		void stop();
		bool is_running() const { return !!m_thread; }
		bool is_held(button btn) const { return static_cast<usz>(btn) < button_count && m_held[static_cast<usz>(btn)]; }
		QPointF stick(bool right) const;

	Q_SIGNALS:
		void button_pressed(bpm::button btn, bool is_repeat);
		void controller_changed(bool connected);

	private:
		static constexpr usz button_count = static_cast<usz>(button::quick_menu) + 1;

		bool init();
		bool rebind();
		void run();
		void run_with_emu_pads();
		void process(const Pad* pad);
		void handle(button btn, bool pressed);
		void emit_button(button btn, bool is_repeat);

		std::unique_ptr<named_thread<std::function<void()>>> m_thread;
		std::shared_ptr<PadHandlerBase> m_handler;
		std::shared_ptr<Pad> m_pad;

		struct button_state
		{
			bool pressed = false;
			bool seen_released = false; // Ignore buttons that were already held when we started
			std::chrono::steady_clock::time_point next_repeat{};
			u32 repeat_count = 0;
		};

		std::array<button_state, button_count> m_states{};
		std::array<atomic_t<bool>, button_count> m_held{};
		std::array<atomic_t<s32>, 4> m_axes{};
		bool m_connected = false;
		bool m_use_emu_pads = false;
	};
}
