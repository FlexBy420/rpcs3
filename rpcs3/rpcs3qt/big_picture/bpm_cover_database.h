#pragma once

#include "util/types.hpp"

#include <QString>

#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>

class downloader;
class QByteArray;
class QObject;

namespace bpm
{
	class cover_database
	{
	public:
		enum class kind
		{
			front,
			spine,
			case_template,
		};

		struct remote_file
		{
			QString url;
			QString sha1;

			bool valid() const { return !url.isEmpty() && !sha1.isEmpty(); }
		};

		explicit cover_database(QObject* owner);
		~cover_database();

		cover_database(const cover_database&) = delete;
		cover_database& operator=(const cover_database&) = delete;

		std::function<void()> on_index_changed;
		std::function<void(const QString& error)> on_index_error;
		std::function<void(const QString& serial, kind what)> on_file_downloaded;
		std::function<void()> on_queue_finished;

		void load_index();
		void download_index();
		bool is_downloading_index() const { return m_downloading_index; }

		bool has_index() const { return m_index_loaded; }
		bool index_is_old() const; // Missing or older than a week

		bool has(const QString& serial) const { return m_games.contains(serial); }
		remote_file file(const QString& serial, kind what) const;

		static bool is_eligible_serial(const QString& serial);
		static bool is_user_file(const QString& serial, kind what);

		bool request(const QString& serial, kind what, bool update = false);

		usz queued() const { return m_queue.size() + (m_current.active ? 1 : 0); }
		usz finished_in_batch() const { return m_batch_done; }
		usz total_in_batch() const { return m_batch_total; }
		void reset_batch() { m_batch_done = 0; m_batch_total = queued(); }

		static std::string index_path();
		static QString file_dir(const QString& serial);
		static QString file_base_name(kind what);

	private:
		struct job
		{
			QString serial;
			kind what = kind::front;
			remote_file remote;
			bool active = false;
		};

		bool parse_index(const QByteArray& data, bool after_download);
		void start_next();
		void finish_job(const QByteArray& data);
		void fail_job(const QString& error);
		static QString local_sha1(const QString& serial, kind what);

		QObject* m_owner = nullptr;
		downloader* m_index_downloader = nullptr;
		downloader* m_file_downloader = nullptr;
		bool m_downloading_index = false;

		bool m_index_loaded = false;
		remote_file m_template;
		std::map<QString, std::map<kind, remote_file>> m_games;

		std::deque<job> m_queue;
		job m_current;
		std::set<std::pair<QString, kind>> m_attempted;
		usz m_batch_done = 0;
		usz m_batch_total = 0;
	};
}
