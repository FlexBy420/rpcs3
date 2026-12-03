#include "stdafx.h"
#include "bpm_cover_database.h"
#include "bpm_game_library.h"

#include "rpcs3qt/downloader.h"
#include "rpcs3qt/gui_settings.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>

LOG_CHANNEL(gui_log, "GUI");

namespace bpm
{
	static constexpr const char* cover_index_url = "https://api.rpcs3.net/covers/?api=v1";
	static constexpr qint64 cover_index_max_age_days = 7;

	cover_database::cover_database(QObject* owner)
		: m_owner(owner)
	{
		m_index_downloader = new downloader(nullptr);
		m_index_downloader->setParent(owner);

		QObject::connect(m_index_downloader, &downloader::signal_download_finished, m_index_downloader, [this](const QByteArray& data)
		{
			m_downloading_index = false;
			gui_log.notice("Big Picture Mode: cover database download finished");

			if (parse_index(data, true))
			{
				if (QFile file(QString::fromStdString(index_path())); file.open(QIODevice::WriteOnly))
				{
					file.write(data);
				}
				else
				{
					gui_log.error("Big Picture Mode: could not write the cover database to %s", index_path());
				}

				if (on_index_changed) on_index_changed();
			}
		});

		QObject::connect(m_index_downloader, &downloader::signal_download_error, m_index_downloader, [this](const QString& error)
		{
			m_downloading_index = false;
			gui_log.warning("Big Picture Mode: cover database download failed: %s", error);
			if (on_index_error) on_index_error(error);
		});

		m_file_downloader = new downloader(nullptr);
		m_file_downloader->setParent(owner);

		QObject::connect(m_file_downloader, &downloader::signal_download_finished, m_file_downloader, [this](const QByteArray& data) { finish_job(data); });
		QObject::connect(m_file_downloader, &downloader::signal_download_error, m_file_downloader, [this](const QString& error) { fail_job(error); });
	}

	cover_database::~cover_database()
	{
		delete m_index_downloader;
		delete m_file_downloader;
	}

	std::string cover_database::index_path()
	{
		return gui_settings::GetSettingsDir().toStdString() + "covers_database.dat";
	}

	QString cover_database::file_dir(const QString& serial)
	{
		const QString dir = QString::fromStdString(game_library::user_cover_dir());
		return serial.isEmpty() ? dir : dir + serial + "/";
	}

	QString cover_database::file_base_name(kind what)
	{
		switch (what)
		{
		case kind::front: return QStringLiteral("front");
		case kind::spine: return QStringLiteral("spine");
		case kind::case_template: return QStringLiteral("_case_template");
		}
		return {};
	}

	bool cover_database::is_eligible_serial(const QString& serial)
	{
		static const QRegularExpression re(QStringLiteral("^B[A-Z]{3}\\d{5}$"));
		return re.match(serial).hasMatch();
	}

	void cover_database::load_index()
	{
		QFile file(QString::fromStdString(index_path()));

		if (!file.exists())
		{
			gui_log.notice("Big Picture Mode: cover database file not found: %s", index_path());
			return;
		}

		if (!file.open(QIODevice::ReadOnly))
		{
			gui_log.error("Big Picture Mode: could not read the cover database from %s", index_path());
			return;
		}

		if (parse_index(file.readAll(), false))
		{
			gui_log.notice("Big Picture Mode: read the cover database (%d games)", m_games.size());
		}
	}

	bool cover_database::index_is_old() const
	{
		const QFileInfo info(QString::fromStdString(index_path()));
		return !info.exists() || info.lastModified().daysTo(QDateTime::currentDateTime()) >= cover_index_max_age_days;
	}

	void cover_database::download_index()
	{
		if (m_downloading_index)
		{
			return;
		}

		m_downloading_index = true;
		gui_log.notice("Big Picture Mode: downloading the cover database from %s", cover_index_url);
		m_index_downloader->start(cover_index_url, true, false, true);
	}

	bool cover_database::parse_index(const QByteArray& data, bool after_download)
	{
		QJsonParseError error{};
		const QJsonDocument document = QJsonDocument::fromJson(data, &error);

		if (!document.isObject())
		{
			gui_log.error("Big Picture Mode: cover database error - invalid JSON: %s", error.errorString());
			if (after_download && on_index_error) on_index_error(QStringLiteral("Invalid JSON"));
			return false;
		}

		const QJsonObject root = document.object();

		if (const int return_code = root["return_code"].toInt(-255); return_code < 0)
		{
			QString message;
			switch (return_code)
			{
			case -1: message = QStringLiteral("Server Error - Internal Error"); break;
			case -2: message = QStringLiteral("Server Error - Maintenance Mode"); break;
			case -255: message = QStringLiteral("Server Error - Return code not found"); break;
			default: message = QStringLiteral("Server Error - Unknown Error"); break;
			}

			gui_log.error("Big Picture Mode: cover database error - %s (return code %d)", message, return_code);
			if (after_download && on_index_error) on_index_error(message + " " + QString::number(return_code));
			return false;
		}

		if (!root["games"].isObject())
		{
			gui_log.error("Big Picture Mode: cover database error - no games found");
			if (after_download && on_index_error) on_index_error(QStringLiteral("No games found"));
			return false;
		}

		const auto read_file = [](const QJsonValue& value) -> remote_file
		{
			const QJsonObject object = value.toObject();
			remote_file result{ object["url"].toString(), object["sha1"].toString().toLower() };

			if (!result.url.startsWith(QStringLiteral("https://")))
			{
				result.url.clear();
			}

			return result;
		};

		std::map<QString, std::map<kind, remote_file>> games;
		const QJsonObject json_games = root["games"].toObject();

		for (auto it = json_games.begin(); it != json_games.end(); ++it)
		{
			const QString serial = it.key().toUpper();

			if (!is_eligible_serial(serial) || !it.value().isObject())
			{
				continue;
			}

			const QJsonObject game = it.value().toObject();
			const remote_file front = read_file(game["front"]);

			// A game without a front cover is useless
			if (!front.valid())
			{
				continue;
			}

			auto& files = games[serial];
			files[kind::front] = front;

			if (const remote_file spine = read_file(game["spine"]); spine.valid())
			{
				files[kind::spine] = spine;
			}
		}

		m_games = std::move(games);
		m_template = read_file(root["template"]);
		m_index_loaded = true;
		return true;
	}

	cover_database::remote_file cover_database::file(const QString& serial, kind what) const
	{
		if (what == kind::case_template)
		{
			return m_template;
		}

		if (const auto game = m_games.find(serial); game != m_games.cend())
		{
			if (const auto it = game->second.find(what); it != game->second.cend())
			{
				return it->second;
			}
		}

		return {};
	}

	QString cover_database::local_sha1(const QString& serial, kind what)
	{
		QFile file(file_dir(serial) + file_base_name(what) + ".sha1");
		return file.open(QIODevice::ReadOnly) ? QString::fromLatin1(file.readAll()).trimmed().toLower() : QString();
	}

	static QStringList existing_files(const QString& serial, cover_database::kind what)
	{
		QStringList result;
		const QString base = cover_database::file_dir(serial) + cover_database::file_base_name(what);

		for (const char* ext : { ".png", ".jpg", ".jpeg", ".webp", ".PNG", ".JPG", ".JPEG", ".WEBP" })
		{
			if (QFile::exists(base + QString::fromLatin1(ext)))
			{
				result << base + QString::fromLatin1(ext);
			}
		}

		return result;
	}

	bool cover_database::is_user_file(const QString& serial, kind what)
	{
		return !existing_files(serial, what).isEmpty() && local_sha1(serial, what).isEmpty();
	}

	bool cover_database::request(const QString& serial, kind what, bool update)
	{
		if (what != kind::case_template && !is_eligible_serial(serial))
		{
			return false;
		}

		const remote_file remote = file(serial, what);

		if (!remote.valid())
		{
			return false;
		}

		const bool exists = !existing_files(serial, what).isEmpty();

		// Never touch the pictures of the user
		if (exists && local_sha1(serial, what).isEmpty())
		{
			return false;
		}

		if (exists && (!update || local_sha1(serial, what) == remote.sha1))
		{
			return false;
		}

		if (!update && m_attempted.contains({ serial, what }))
		{
			return false;
		}

		const auto same = [&](const job& j) { return j.serial == serial && j.what == what; };

		if ((m_current.active && same(m_current)) || std::any_of(m_queue.cbegin(), m_queue.cend(), same))
		{
			return false;
		}

		m_attempted.insert({ serial, what });
		m_queue.push_back({ serial, what, remote, false });
		m_batch_total++;

		if (!m_current.active)
		{
			start_next();
		}

		return true;
	}

	void cover_database::start_next()
	{
		if (m_queue.empty())
		{
			m_current = {};
			if (on_queue_finished) on_queue_finished();
			return;
		}

		m_current = m_queue.front();
		m_current.active = true;
		m_queue.pop_front();

		gui_log.notice("Big Picture Mode: downloading the %s of %s", file_base_name(m_current.what), m_current.serial.isEmpty() ? QStringLiteral("case template") : m_current.serial);
		m_file_downloader->start(m_current.remote.url.toStdString(), true, false, false);
	}

	void cover_database::fail_job(const QString& error)
	{
		gui_log.warning("Big Picture Mode: could not download %s: %s", m_current.remote.url, error);
		m_batch_done++;
		start_next();
	}

	void cover_database::finish_job(const QByteArray& data)
	{
		const job current = m_current;
		m_batch_done++;

		const QString sha1 = QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex());

		if (sha1 != current.remote.sha1)
		{
			gui_log.warning("Big Picture Mode: the download of %s doesn't match the cover database (sha1 %s, expected %s)", current.remote.url, sha1, current.remote.sha1);
			start_next();
			return;
		}

		if (QImage::fromData(data).isNull())
		{
			gui_log.warning("Big Picture Mode: the download of %s is not a picture", current.remote.url);
			start_next();
			return;
		}

		QString ext = QFileInfo(QUrl(current.remote.url).path()).suffix().toLower();

		if (ext != QStringLiteral("png") && ext != QStringLiteral("jpg") && ext != QStringLiteral("jpeg") && ext != QStringLiteral("webp"))
		{
			ext = QStringLiteral("jpg");
		}

		const QString dir = file_dir(current.serial);
		const QString base = dir + file_base_name(current.what);

		if (!QDir().mkpath(dir))
		{
			gui_log.error("Big Picture Mode: could not create %s", dir);
			start_next();
			return;
		}

		if (!local_sha1(current.serial, current.what).isEmpty())
		{
			for (const QString& old : existing_files(current.serial, current.what))
			{
				QFile::remove(old);
			}
		}
		else if (!existing_files(current.serial, current.what).isEmpty())
		{
			gui_log.notice("Big Picture Mode: keeping the %s of %s from the user", file_base_name(current.what), current.serial);
			start_next();
			return;
		}

		QFile picture(base + "." + ext);
		QFile hash(base + ".sha1");

		if (!picture.open(QIODevice::WriteOnly) || picture.write(data) != data.size() || !hash.open(QIODevice::WriteOnly))
		{
			gui_log.error("Big Picture Mode: could not write %s", picture.fileName());
			picture.remove();
			start_next();
			return;
		}

		picture.close();
		hash.write(sha1.toLatin1());
		hash.close();

		gui_log.success("Big Picture Mode: downloaded %s", picture.fileName());

		if (on_file_downloaded) on_file_downloaded(current.serial, current.what);

		start_next();
	}
}
