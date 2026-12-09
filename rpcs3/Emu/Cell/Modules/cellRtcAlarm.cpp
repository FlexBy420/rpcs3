#include "stdafx.h"
#include "Emu/VFS.h"
#include "Emu/IdManager.h"
#include "Emu/Cell/PPUModule.h"
#include "Utilities/mutex.h"
#include "Utilities/StrUtil.h"

#include "cellRtc.h"
#include "cellSysutil.h"

LOG_CHANNEL(cellRtcAlarm);

enum CellRtcAlarmError : u32
{
	CELL_RTCALARM_ERROR_NO_SPACE    = 0x80022601,
	CELL_RTCALARM_ERROR_NOT_FOUND   = 0x80022602,
	CELL_RTCALARM_ERROR_AUTH_FAILED = 0x80022603,
};

template<>
void fmt_class_string<CellRtcAlarmError>::format(std::string& out, u64 arg)
{
	format_enum(out, arg, [](auto error)
	{
		switch (error)
		{
			STR_CASE(CELL_RTCALARM_ERROR_NO_SPACE);
			STR_CASE(CELL_RTCALARM_ERROR_NOT_FOUND);
			STR_CASE(CELL_RTCALARM_ERROR_AUTH_FAILED);
		}

		return unknown;
	});
}

enum
{
	CELL_RTCALARM_APP_ID_MAX_LEN  = 9,
	CELL_RTCALARM_MODULE_MAX_LEN  = 0x4f,
	CELL_RTCALARM_MESSAGE_MAX_LEN = 0x1ff,
	CELL_RTCALARM_SLOT_COUNT      = 256,
};

struct CellRtcAlarmParam
{
	CellRtcDateTime time;
	u8 type;
	s8 priority;
	u8 reserved0[2];
	vm::bcptr<char> module;
	be_t<u32> flags;
	be_t<u32> reserved1;
	vm::bcptr<char> message;
	vm::bcptr<char> messageBusy;
	u8 reserved2[0x14];
	u8 userData[0x10];
};

CHECK_SIZE(CellRtcAlarmParam, 0x4c);

struct CellRtcAlarmStatus
{
	char appId[CELL_RTCALARM_APP_ID_MAX_LEN + 1];
	u8 reserved[2];
	be_t<u32> flags;
	be_t<u16> title[0x60];
	be_t<u16> detail[0x80];
};

CHECK_SIZE(CellRtcAlarmStatus, 0x1d0);

struct rtcalarm_record
{
	char app_id[CELL_RTCALARM_APP_ID_MAX_LEN + 1];
	u8 type;
	s8 priority;
	CellRtcDateTime time;
	char module[CELL_RTCALARM_MODULE_MAX_LEN + 1];
	be_t<u32> flags;
	u8 reserved0[0x20];
	char message[CELL_RTCALARM_MESSAGE_MAX_LEN + 1];
	char message_busy[CELL_RTCALARM_MESSAGE_MAX_LEN + 1];
	u8 reserved1[0x400];
	u8 user_data[0x10];
};

CHECK_SIZE(rtcalarm_record, 0x8a0);

struct rtcalarm_file_block
{
	char magic[4];
	be_t<u32> count;
	u8 reserved[0x38];
};

CHECK_SIZE(rtcalarm_file_block, 0x40);

struct rtcalarm_manager
{
	static constexpr std::string_view path = "/dev_hdd0/vsh/rtcalarm.dat";
	static constexpr char magic[4] = {'R', 'T', 'C', 'A'};

	shared_mutex mutex;
	bool loaded = false;
	std::array<rtcalarm_record, CELL_RTCALARM_SLOT_COUNT> records{};
	rtcalarm_record running{};

	static bool validate(const fs::file& file, u32& count)
	{
		rtcalarm_file_block header{};
		rtcalarm_file_block footer{};

		if (file.read_at(0, &header, sizeof(header)) != sizeof(header) || std::memcmp(header.magic, magic, sizeof(magic)) != 0)
		{
			return false;
		}

		count = header.count;

		if (file.read_at(sizeof(header) + u64{count} * sizeof(rtcalarm_record), &footer, sizeof(footer)) != sizeof(footer))
		{
			return false;
		}

		return std::memcmp(reinterpret_cast<const u8*>(&footer) + sizeof(footer) - sizeof(magic), magic, sizeof(magic)) == 0;
	}

	static bool create_file()
	{
		const std::string dir = vfs::get("/dev_hdd0/vsh");

		if (!fs::create_path(dir))
		{
			cellRtcAlarm.error("Failed to create directory '%s' (%s)", dir, fs::g_tls_error);
			return false;
		}

		std::vector<u8> data(sizeof(rtcalarm_file_block) * 2 + sizeof(rtcalarm_record) * CELL_RTCALARM_SLOT_COUNT);

		rtcalarm_file_block header{};
		std::memcpy(header.magic, magic, sizeof(magic));
		header.count = CELL_RTCALARM_SLOT_COUNT;
		std::memcpy(data.data(), &header, sizeof(header));
		std::memcpy(data.data() + data.size() - sizeof(magic), magic, sizeof(magic));

		if (!fs::write_file(vfs::get(path), fs::rewrite, data))
		{
			cellRtcAlarm.error("Failed to create '%s' (%s)", path, fs::g_tls_error);
			return false;
		}

		return true;
	}

	bool load_file()
	{
		records = {};

		const fs::file file(vfs::get(path));

		if (!file)
		{
			return false;
		}

		u32 count = 0;

		if (!validate(file, count))
		{
			return false;
		}

		for (u32 i = 0; i < count; i++)
		{
			rtcalarm_record record{};

			if (file.read_at(sizeof(rtcalarm_file_block) + u64{i} * sizeof(rtcalarm_record), &record, sizeof(record)) != sizeof(record))
			{
				return false;
			}

			if (i < records.size())
			{
				record.app_id[CELL_RTCALARM_APP_ID_MAX_LEN] = '\0';
				records[i] = record;
			}
		}

		return true;
	}

	void load()
	{
		if (loaded)
		{
			return;
		}

		loaded = true;

		if (!load_file())
		{
			cellRtcAlarm.notice("'%s' is missing or corrupted, recreating it", path);
			create_file();
			load_file();
		}
	}

	bool write_record(u32 index) const
	{
		fs::file file(vfs::get(path), fs::read + fs::write);

		u32 count = 0;

		if (!file || !validate(file, count) || index >= count)
		{
			cellRtcAlarm.error("Failed to write alarm record %u to '%s'", index, path);
			return false;
		}

		file.seek(sizeof(rtcalarm_file_block) + u64{index} * sizeof(rtcalarm_record));

		if (file.write(&records[index], sizeof(rtcalarm_record)) != sizeof(rtcalarm_record))
		{
			cellRtcAlarm.error("Failed to write alarm record %u to '%s'", index, path);
			return false;
		}

		return true;
	}

	void update_rtc_alarm() const
	{
		const rtcalarm_record* next = nullptr;

		for (const rtcalarm_record& record : records)
		{
			if (record.app_id[0] && (!next || date_time_to_tick(record.time) < date_time_to_tick(next->time)))
			{
				next = &record;
			}
		}

		if (next)
		{
			cellRtcAlarm.notice("Next wake-up alarm: '%s' at %04u-%02u-%02u %02u:%02u:%02u", next->app_id,
				next->time.year, next->time.month, next->time.day, next->time.hour, next->time.minute, next->time.second);
		}
	}

	error_code add(const rtcalarm_record& record)
	{
		std::lock_guard lock(mutex);
		load();

		auto it = std::find_if(records.begin(), records.end(), [&](const rtcalarm_record& r)
		{
			return std::strcmp(r.app_id, record.app_id) == 0;
		});

		if (it == records.end())
		{
			it = std::find_if(records.begin(), records.end(), [](const rtcalarm_record& r)
			{
				return r.app_id[0] == '\0';
			});
		}

		if (it == records.end())
		{
			return CELL_RTCALARM_ERROR_NO_SPACE;
		}

		*it = record;
		write_record(static_cast<u32>(it - records.begin()));
		update_rtc_alarm();

		return CELL_OK;
	}

	error_code remove(std::string_view app_id)
	{
		std::lock_guard lock(mutex);
		load();

		const auto it = std::find_if(records.begin(), records.end(), [&](const rtcalarm_record& r)
		{
			return app_id == r.app_id;
		});

		if (it == records.end())
		{
			return CELL_RTCALARM_ERROR_NOT_FOUND;
		}

		*it = {};
		write_record(static_cast<u32>(it - records.begin()));
		update_rtc_alarm();

		return CELL_OK;
	}

	error_code stop(std::string_view app_id)
	{
		std::lock_guard lock(mutex);

		if (!running.app_id[0] || app_id != running.app_id)
		{
			return CELL_RTCALARM_ERROR_NOT_FOUND;
		}

		running = {};

		return CELL_OK;
	}

	error_code get_status(CellRtcAlarmStatus& status)
	{
		std::lock_guard lock(mutex);

		if (!running.app_id[0])
		{
			return CELL_RTCALARM_ERROR_NOT_FOUND;
		}

		status = {};
		strcpy_trunc(status.appId, running.app_id);
		status.flags = running.flags;

		return CELL_OK;
	}
};

static bool read_alarm_string(vm::cptr<char> str, u32 max_len, std::string& out)
{
	return str && vm::read_string(str.addr(), max_len + 1, out) && out.size() <= max_len;
}

error_code cellRtcAlarmRegister(vm::cptr<char> appId, vm::cptr<CellRtcAlarmParam> param)
{
	cellRtcAlarm.warning("cellRtcAlarmRegister(appId=%s, param=*0x%x)", appId, param);

	if (!param)
	{
		return CELL_EINVAL;
	}

	std::string app_id, module, message, message_busy;

	if (!read_alarm_string(appId, CELL_RTCALARM_APP_ID_MAX_LEN, app_id) ||
		!read_alarm_string(param->module, CELL_RTCALARM_MODULE_MAX_LEN, module) ||
		!read_alarm_string(param->message, CELL_RTCALARM_MESSAGE_MAX_LEN, message) ||
		!read_alarm_string(param->messageBusy, CELL_RTCALARM_MESSAGE_MAX_LEN, message_busy))
	{
		return CELL_EINVAL;
	}

	cellRtcAlarm.notice("cellRtcAlarmRegister: time=%04u-%02u-%02u %02u:%02u:%02u, type=%u, priority=%d, module='%s', flags=0x%x, message='%s', messageBusy='%s'",
		param->time.year, param->time.month, param->time.day, param->time.hour, param->time.minute, param->time.second,
		param->type, param->priority, module, param->flags, message, message_busy);

	rtcalarm_record record{};
	strcpy_trunc(record.app_id, app_id);
	record.type = param->type;
	record.priority = param->priority;
	record.time = param->time;
	strcpy_trunc(record.module, module);
	record.flags = param->flags;
	strcpy_trunc(record.message, message);
	strcpy_trunc(record.message_busy, message_busy);
	std::memcpy(record.user_data, param->userData, sizeof(record.user_data));

	return g_fxo->get<rtcalarm_manager>().add(record);
}

error_code cellRtcAlarmUnregister(vm::cptr<char> appId)
{
	cellRtcAlarm.warning("cellRtcAlarmUnregister(appId=%s)", appId);

	std::string app_id;

	if (!appId || !vm::read_string(appId.addr(), 0x100, app_id))
	{
		return CELL_EINVAL;
	}

	return g_fxo->get<rtcalarm_manager>().remove(app_id);
}

error_code cellRtcAlarmNotification(u32 reserved, vm::cptr<char> message)
{
	cellRtcAlarm.warning("cellRtcAlarmNotification(reserved=0x%x, message=%s)", reserved, message);

	return cellSysutilNotification(message);
}

error_code cellRtcAlarmStopRunning(vm::cptr<char> appId)
{
	cellRtcAlarm.warning("cellRtcAlarmStopRunning(appId=%s)", appId);

	std::string app_id;

	if (!appId || !vm::read_string(appId.addr(), 0x100, app_id))
	{
		return CELL_EINVAL;
	}

	return g_fxo->get<rtcalarm_manager>().stop(app_id);
}

error_code cellRtcAlarmGetStatus(vm::ptr<CellRtcAlarmStatus> status)
{
	cellRtcAlarm.warning("cellRtcAlarmGetStatus(status=*0x%x)", status);

	CellRtcAlarmStatus result{};

	if (const error_code err = g_fxo->get<rtcalarm_manager>().get_status(result))
	{
		return err;
	}

	if (!status)
	{
		return CELL_EINVAL;
	}

	*status = result;

	return CELL_OK;
}

DECLARE(ppu_module_manager::cellRtcAlarm)("cellRtcAlarm", []()
{
	REG_FUNC(cellRtcAlarm, cellRtcAlarmRegister);
	REG_FUNC(cellRtcAlarm, cellRtcAlarmUnregister);
	REG_FUNC(cellRtcAlarm, cellRtcAlarmNotification);
	REG_FUNC(cellRtcAlarm, cellRtcAlarmStopRunning);
	REG_FUNC(cellRtcAlarm, cellRtcAlarmGetStatus);
});
