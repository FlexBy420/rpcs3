#pragma once

#include "Utilities/mutex.h"

#include <array>
#include <memory>
#include <string>

namespace rsx
{
	struct shader_loading_progress
	{
		atomic_t<u32> active{0};
		std::array<atomic_t<u32>, 2> value{};
		std::array<atomic_t<u32>, 2> limit{};

		shared_mutex mutex;
		std::string text;
		std::array<std::string, 2> message{};

		std::string get_text() { reader_lock lock(mutex); return text; }
		std::string get_message(u32 index) { reader_lock lock(mutex); return index < message.size() ? message[index] : std::string{}; }

		std::shared_ptr<atomic_t<bool>> skip_flag;
		bool can_skip() { reader_lock lock(mutex); return skip_flag && !*skip_flag; }
		void request_skip() { reader_lock lock(mutex); if (skip_flag) *skip_flag = true; }
		void set_skip_flag(std::shared_ptr<atomic_t<bool>> flag) { std::lock_guard lock(mutex); skip_flag = std::move(flag); }
	};

	extern shader_loading_progress g_shader_loading_progress;

	namespace overlays
	{
		class message_dialog;
	}

	class thread;

	struct shader_loading_dialog_native
	{
	public:
		rsx::thread* owner = nullptr;
		std::shared_ptr<rsx::overlays::message_dialog> dlg{};

		shader_loading_dialog_native(rsx::thread* ptr);
		~shader_loading_dialog_native();

		void create(const std::string& msg, const std::string&/* title*/);
		void update_msg(u32 index, std::string msg);
		void inc_value(u32 index, u32 value);
		void set_value(u32 index, u32 value);
		void set_limit(u32 index, u32 limit);
		void refresh();
		void close();
		void enable_hold_to_skip();

		bool skip_requested() const { return *m_skip_requested; }

	private:
		bool m_active = false;

		// Shared with the overlay skip callback so a late callback cannot outlive the dialog object
		std::shared_ptr<atomic_t<bool>> m_skip_requested = std::make_shared<atomic_t<bool>>(false);
	};
}
