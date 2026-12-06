#include "stdafx.h"
#include "bpm_theme.h"
#include "Emu/system_config.h"
#include "Emu/RSX/Overlays/overlays.h"
#include "Emu/emu_callbacks.h"
#include "Utilities/File.h"

#include <atomic>
#include <cmath>

#include <QApplication>
#include <QAudioSink>
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QMediaDevices>
#include <QImage>
#include <map>
#include <mutex>

#include <QPainterPath>
#include <QRadialGradient>

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>
#include <vector>

namespace bpm
{
	QColor xmb_month_color(int month)
	{
		static const std::array<QColor, 12> month_colors =
		{
			QColor(176, 176, 182), // January   - silver
			QColor(196, 168,  28), // February  - gold
			QColor( 96, 164,  20), // March     - green
			QColor(214, 112, 140), // April     - pink
			QColor( 26, 132,  60), // May       - dark green
			QColor(140,  86, 196), // June      - purple
			QColor( 10, 170, 178), // July      - teal
			QColor( 20, 104, 190), // August    - blue
			QColor(110,  60, 190), // September - violet
			QColor(212, 138,  14), // October   - amber
			QColor(130,  84,  44), // November  - brown
			QColor(196,  38,  34), // December  - red
		};

		return month_colors[std::clamp(month, 1, 12) - 1];
	}

	qreal xmb_time_of_day_brightness(int hour, int minute)
	{
		// Brightest around noon, darkest around midnight
		const qreal time = hour + minute / 60.0;
		const qreal day = 0.5 - 0.5 * std::cos((time / 24.0) * 2.0 * M_PI);
		return 0.55 + 0.45 * day;
	}

	QFont make_font(qreal pixel_size, int weight, qreal letter_spacing)
	{
		QFont f;
		f.setPixelSize(std::max(1, static_cast<int>(std::lround(pixel_size))));
		f.setWeight(static_cast<QFont::Weight>(weight));
		f.setHintingPreference(QFont::PreferNoHinting);
		if (letter_spacing != 0.0)
		{
			f.setLetterSpacing(QFont::AbsoluteSpacing, letter_spacing);
		}
		return f;
	}

	static void draw_pill_glyph(QPainter& p, const QString& text, const QPointF& center, qreal size, qreal opacity)
	{
		const QFont f = make_font(size * 0.42, QFont::Bold);
		const QFontMetricsF fm(f);
		const qreal w = std::max(size, fm.horizontalAdvance(text) + size * 0.5);
		const QRectF rect(center.x() - w / 2, center.y() - size / 2, w, size);

		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255, static_cast<int>(230 * opacity)));
		p.drawRoundedRect(rect, size * 0.25, size * 0.25);

		p.setFont(f);
		p.setPen(QColor(12, 14, 20, static_cast<int>(255 * opacity)));
		p.drawText(rect, Qt::AlignCenter, text);
	}

	static std::atomic<glyph_set> s_glyph_set = glyph_set::pad;
	static std::atomic<bool> s_ui_sounds = true;

	void set_glyph_set(glyph_set set)
	{
		s_glyph_set = set;
	}

	glyph_set get_glyph_set()
	{
		return s_glyph_set;
	}

	QString keyboard_key_name(button btn)
	{
		switch (btn)
		{
		case button::up: return QStringLiteral("\u2191");
		case button::down: return QStringLiteral("\u2193");
		case button::left: return QStringLiteral("\u2190");
		case button::right: return QStringLiteral("\u2192");
		case button::confirm: return QStringLiteral("Enter");
		case button::cancel: return QStringLiteral("Esc");
		case button::triangle: return QStringLiteral("Tab");
		case button::square: return QStringLiteral("X");
		case button::l1: return QStringLiteral("Q");
		case button::r1: return QStringLiteral("E");
		case button::l2: return QStringLiteral("PgUp");
		case button::r2: return QStringLiteral("PgDn");
		case button::l3: return QStringLiteral("Z");
		case button::r3: return QStringLiteral("C");
		case button::start: return QStringLiteral("F1");
		case button::select: return QStringLiteral("F2");
		case button::ps: return QStringLiteral("Home");
		case button::quick_menu: return QStringLiteral("F3");
		}

		return {};
	}

	void set_ui_sounds_enabled(bool enabled)
	{
		s_ui_sounds = enabled;
	}

	namespace
	{
		struct wav_data
		{
			QAudioFormat format;
			QByteArray pcm;
			qint64 file_size = -1;
		};

		bool load_wav(const QString& path, wav_data& out)
		{
			QFile file(path);
			if (!file.open(QIODevice::ReadOnly))
			{
				return false;
			}

			const QByteArray data = file.readAll();
			if (data.size() < 12 || !data.startsWith("RIFF") || data.mid(8, 4) != "WAVE")
			{
				return false;
			}

			const auto u16 = [&](qsizetype pos) { return static_cast<quint16>(static_cast<quint8>(data[pos]) | (static_cast<quint8>(data[pos + 1]) << 8)); };
			const auto u32 = [&](qsizetype pos) { return static_cast<quint32>(u16(pos) | (static_cast<quint32>(u16(pos + 2)) << 16)); };

			int channels = 0, rate = 0, bits = 0, fmt = 0;
			qsizetype pos = 12;

			while (pos + 8 <= data.size())
			{
				const QByteArray id = data.mid(pos, 4);
				const qsizetype size = u32(pos + 4);
				const qsizetype body = pos + 8;

				if (id == "fmt " && body + 16 <= data.size())
				{
					fmt = u16(body);
					channels = u16(body + 2);
					rate = static_cast<int>(u32(body + 4));
					bits = u16(body + 14);
				}
				else if (id == "data")
				{
					out.pcm = data.mid(body, std::min<qsizetype>(size, data.size() - body));
				}

				pos = body + size + (size & 1);
			}

			if ((fmt != 1 && fmt != 3) || !channels || !rate || out.pcm.isEmpty())
			{
				return false;
			}

			out.format.setChannelCount(channels);
			out.format.setSampleRate(rate);

			if (fmt == 3 && bits == 32) out.format.setSampleFormat(QAudioFormat::Float);
			else if (bits == 8) out.format.setSampleFormat(QAudioFormat::UInt8);
			else if (bits == 16) out.format.setSampleFormat(QAudioFormat::Int16);
			else if (bits == 32) out.format.setSampleFormat(QAudioFormat::Int32);
			else return false;

			out.file_size = file.size();
			return true;
		}

		void play_wav(const QString& path, f32 volume)
		{
			static std::map<QString, wav_data> s_cache;

			wav_data& wav = s_cache[path];
			const qint64 size = QFileInfo(path).size();

			if (wav.file_size != size)
			{
				wav = {};
				if (!load_wav(path, wav))
				{
					return;
				}
			}

			QAudioSink* sink = new QAudioSink(QMediaDevices::defaultAudioOutput(), wav.format, qApp);
			QBuffer* buffer = new QBuffer(sink);
			buffer->setData(wav.pcm);
			buffer->open(QIODevice::ReadOnly);

			sink->setVolume(volume);

			QObject::connect(sink, &QAudioSink::stateChanged, sink, [sink](QAudio::State state)
			{
				if (state == QAudio::IdleState || state == QAudio::StoppedState)
				{
					sink->stop();
					sink->deleteLater();
				}
			});

			sink->start(buffer);
		}
	}

	void play_ui_sound(ui_sound sound)
	{
		if (!s_ui_sounds)
		{
			return;
		}

		using rsx::overlays::sound_effect;

		sound_effect effect = sound_effect::cursor;

		switch (sound)
		{
		case ui_sound::cursor: effect = sound_effect::cursor; break;
		case ui_sound::accept: effect = sound_effect::accept; break;
		case ui_sound::cancel: effect = sound_effect::cancel; break;
		case ui_sound::osk_accept: effect = sound_effect::osk_accept; break;
		case ui_sound::osk_cancel: effect = sound_effect::osk_cancel; break;
		case ui_sound::ok: effect = sound_effect::dialog_ok; break;
		case ui_sound::error: effect = sound_effect::dialog_error; break;
		case ui_sound::trophy: effect = sound_effect::trophy; break;
		}

		const QString path = QString::fromStdString(rsx::overlays::get_sound_filepath(effect));

		if (!QFile::exists(path))
		{
			return;
		}

		play_wav(path, std::clamp(static_cast<f32>(g_cfg.audio.volume) / 100.0f, 0.0f, 1.0f));
	}

	QColor draw_button_plate(QPainter& p, const QRectF& rect, qreal focus, button_style style, qreal radius)
	{
		focus = std::clamp(focus, 0.0, 1.0);

		const auto mix = [](const QColor& a, const QColor& b, qreal t)
		{
			return QColor::fromRgbF(
				static_cast<float>(a.redF() + (b.redF() - a.redF()) * t),
				static_cast<float>(a.greenF() + (b.greenF() - a.greenF()) * t),
				static_cast<float>(a.blueF() + (b.blueF() - a.blueF()) * t),
				static_cast<float>(a.alphaF() + (b.alphaF() - a.alphaF()) * t));
		};

		QColor back;
		QColor focus_back;

		switch (style)
		{
		case button_style::primary:
			back = colors::play;
			focus_back = colors::play_focus;
			break;
		case button_style::danger:
			back = QColor(110, 24, 34, 240);
			focus_back = colors::danger;
			break;
		case button_style::normal:
			back = colors::plate;
			focus_back = colors::focus_plate;
			break;
		}

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);

		// Soft shadow so the button lifts off the background
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0, 0, 0, static_cast<int>(60 + 50 * focus)));
		p.drawRoundedRect(rect.translated(0, 3 + 3 * focus), radius, radius);

		p.setBrush(mix(back, focus_back, focus));
		p.setPen(QPen(focus > 0.5 ? QColor(255, 255, 255, 255) : colors::plate_border, 1.5));
		p.drawRoundedRect(rect, radius, radius);

		p.restore();

		return focus > 0.5 ? colors::focus_text : colors::text;
	}

	void draw_panel(QPainter& p, const QRectF& rect, qreal radius, int alpha)
	{
		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setPen(QPen(QColor(0x68, 0x6D, 0xE0, 70), 1.0));
		QColor back = colors::deepest_midnight;
		back.setAlpha(alpha);
		p.setBrush(back);
		p.drawRoundedRect(rect, radius, radius);
		p.restore();
	}

	static qreal keycap_width(button btn, qreal size)
	{
		const QString label = keyboard_key_name(btn);
		const QFont f = make_font(size * 0.42, QFont::Bold);
		return std::max(size, QFontMetricsF(f).horizontalAdvance(label) + size * 0.6);
	}

	static void draw_keycap(QPainter& p, button btn, const QPointF& center, qreal size, qreal opacity)
	{
		const QString label = keyboard_key_name(btn);
		const qreal w = keycap_width(btn, size);
		const QRectF rect(center.x() - w / 2, center.y() - size / 2, w, size);

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0, 0, 0, static_cast<int>(140 * opacity)));
		p.drawRoundedRect(rect.translated(0, size * 0.08), size * 0.2, size * 0.2);
		p.setBrush(QColor(235, 238, 242, static_cast<int>(245 * opacity)));
		p.setPen(QPen(QColor(120, 126, 136, static_cast<int>(255 * opacity)), 1.2));
		p.drawRoundedRect(rect, size * 0.2, size * 0.2);

		p.setPen(QColor(16, 18, 24, static_cast<int>(255 * opacity)));
		p.setFont(make_font(size * (label.size() == 1 ? 0.5 : 0.4), QFont::Bold));
		p.drawText(rect, Qt::AlignCenter, label);
		p.restore();
	}

	QImage load_ui_image(const QString& relative_path)
	{
		static std::map<QString, QImage> s_cache;
		static std::mutex s_mutex;

		std::lock_guard lock(s_mutex);

		if (const auto it = s_cache.find(relative_path); it != s_cache.cend())
		{
			return it->second;
		}

		std::vector<std::string> dirs;
		dirs.push_back(fs::get_config_dir() + "Icons/ui/");
#if !defined(_WIN32) && !defined(__APPLE__) && defined(DATADIR)
		dirs.push_back(std::string(DATADIR) + "/Icons/ui/");
#endif
		dirs.push_back("Icons/ui/");
#ifndef _WIN32
		if (const std::string& resources_dir = fs::get_resources_dir(); !resources_dir.empty())
		{
			dirs.push_back(resources_dir + "Icons/ui/");
		}
#endif
		if (const std::string& executable_dir = fs::get_real_executable_dir(); !executable_dir.empty())
		{
			dirs.push_back(executable_dir + "/Icons/ui/");
		}

		QImage image;

		for (const std::string& dir : dirs)
		{
			if (image.load(QString::fromStdString(dir) + relative_path))
			{
				break;
			}
		}

		s_cache[relative_path] = image;
		return image;
	}

	static QString glyph_file(button btn)
	{
		const bool circle_is_enter = g_cfg.sys.enter_button_assignment == enter_button_assign::circle;

		switch (btn)
		{
		case button::confirm: return circle_is_enter ? QStringLiteral("circle.png") : QStringLiteral("cross.png");
		case button::cancel: return circle_is_enter ? QStringLiteral("cross.png") : QStringLiteral("circle.png");
		case button::triangle: return QStringLiteral("triangle.png");
		case button::square: return QStringLiteral("square.png");
		case button::l1: return QStringLiteral("L1.png");
		case button::r1: return QStringLiteral("R1.png");
		case button::l2: return QStringLiteral("L2.png");
		case button::r2: return QStringLiteral("R2.png");
		case button::l3: return QStringLiteral("left_stick.png");
		case button::r3: return QStringLiteral("right_stick.png");
		case button::start: return QStringLiteral("start.png");
		case button::select: return QStringLiteral("select.png");
		case button::up: return QStringLiteral("dpad_up.png");
		case button::down: return QStringLiteral("dpad_down.png");
		case button::left: return QStringLiteral("dpad_left.png");
		case button::right: return QStringLiteral("dpad_right.png");
		case button::ps: return {};
		case button::quick_menu: return {};
		}

		return {};
	}

	static QImage load_outlined_glyph(const QString& file)
	{
		static std::map<QString, QImage> s_cache;
		static std::mutex s_mutex;

		if (file.isEmpty())
		{
			return {};
		}

		std::lock_guard lock(s_mutex);

		if (const auto it = s_cache.find(file); it != s_cache.cend())
		{
			return it->second;
		}

		const QImage source = load_ui_image(file).convertToFormat(QImage::Format_ARGB32_Premultiplied);
		QImage result;

		if (!source.isNull())
		{
			QImage silhouette = source;
			{
				QPainter sp(&silhouette);
				sp.setCompositionMode(QPainter::CompositionMode_SourceIn);
				sp.fillRect(silhouette.rect(), QColor(255, 255, 255, 210));
			}

			const int border = std::max(2, source.height() / 22);
			result = QImage(source.size(), QImage::Format_ARGB32_Premultiplied);
			result.fill(Qt::transparent);

			QPainter rp(&result);
			rp.setRenderHint(QPainter::SmoothPixmapTransform, true);

			const QRectF inner = QRectF(result.rect()).adjusted(border, border, -border, -border);
			for (int i = 0; i < 12; i++)
			{
				const qreal angle = i * M_PI / 6.0;
				rp.drawImage(inner.translated(std::cos(angle) * border, std::sin(angle) * border), silhouette);
			}
			rp.drawImage(inner, source);
		}

		s_cache[file] = result;
		return result;
	}

	qreal button_glyph_width(button btn, qreal size)
	{
		if (get_glyph_set() == glyph_set::keyboard)
		{
			return keycap_width(btn, size);
		}

		const QImage image = load_ui_image(glyph_file(btn));

		if (image.isNull() || image.height() == 0)
		{
			return (btn == button::start || btn == button::select) ? size * 2.4 : size;
		}

		return size * image.width() / image.height();
	}

	void draw_button_glyph(QPainter& p, button btn, const QPointF& center, qreal size, qreal opacity)
	{
		if (get_glyph_set() == glyph_set::keyboard)
		{
			draw_keycap(p, btn, center, size, opacity);
			return;
		}

		if (const QImage image = load_outlined_glyph(glyph_file(btn)); !image.isNull())
		{
			const qreal w = button_glyph_width(btn, size);
			p.save();
			p.setRenderHint(QPainter::SmoothPixmapTransform, true);
			p.setOpacity(p.opacity() * opacity);
			p.drawImage(QRectF(center.x() - w / 2, center.y() - size / 2, w, size), image);
			p.restore();
			return;
		}

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);

		const auto face_button = [&](const QColor& symbol_color, auto&& draw_symbol)
		{
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255, static_cast<int>(235 * opacity)));
			p.drawEllipse(center, size / 2, size / 2);

			QColor c = symbol_color;
			c.setAlphaF(opacity);
			QPen pen(c, size * 0.09);
			pen.setCapStyle(Qt::RoundCap);
			pen.setJoinStyle(Qt::RoundJoin);
			p.setPen(pen);
			p.setBrush(Qt::NoBrush);
			draw_symbol(size * 0.22);
		};

		switch (btn)
		{
		case button::confirm:
		case button::cancel:
		{
			const bool circle_is_enter = g_cfg.sys.enter_button_assignment == enter_button_assign::circle;
			const bool draw_cross = (btn == button::confirm) != circle_is_enter;

			if (draw_cross)
			{
				face_button(QColor(60, 110, 220), [&](qreal r)
				{
					p.drawLine(QPointF(center.x() - r, center.y() - r), QPointF(center.x() + r, center.y() + r));
					p.drawLine(QPointF(center.x() + r, center.y() - r), QPointF(center.x() - r, center.y() + r));
				});
			}
			else
			{
				face_button(QColor(220, 60, 70), [&](qreal r)
				{
					p.drawEllipse(center, r, r);
				});
			}
			break;
		}
		case button::triangle:
		{
			face_button(QColor(30, 170, 130), [&](qreal r)
			{
				QPolygonF tri;
				tri << QPointF(center.x(), center.y() - r * 1.05)
				    << QPointF(center.x() + r * 1.1, center.y() + r * 0.8)
				    << QPointF(center.x() - r * 1.1, center.y() + r * 0.8);
				p.drawPolygon(tri);
			});
			break;
		}
		case button::square:
		{
			face_button(QColor(210, 90, 170), [&](qreal r)
			{
				p.drawRect(QRectF(center.x() - r * 0.9, center.y() - r * 0.9, r * 1.8, r * 1.8));
			});
			break;
		}
		case button::up:
		case button::down:
		case button::left:
		case button::right:
		{
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255, static_cast<int>(235 * opacity)));
			p.drawEllipse(center, size / 2, size / 2);

			const qreal r = size * 0.22;
			QPolygonF arrow;
			arrow << QPointF(0, -r) << QPointF(r, r * 0.6) << QPointF(-r, r * 0.6);

			const qreal angle = btn == button::up ? 0 : btn == button::right ? 90 : btn == button::down ? 180 : 270;
			QTransform t;
			t.translate(center.x(), center.y());
			t.rotate(angle);

			p.setBrush(QColor(12, 14, 20, static_cast<int>(255 * opacity)));
			p.drawPolygon(t.map(arrow));
			break;
		}
		case button::l1: draw_pill_glyph(p, QStringLiteral("L1"), center, size, opacity); break;
		case button::r1: draw_pill_glyph(p, QStringLiteral("R1"), center, size, opacity); break;
		case button::l2: draw_pill_glyph(p, QStringLiteral("L2"), center, size, opacity); break;
		case button::r2: draw_pill_glyph(p, QStringLiteral("R2"), center, size, opacity); break;
		case button::l3: draw_pill_glyph(p, QStringLiteral("L3"), center, size, opacity); break;
		case button::r3: draw_pill_glyph(p, QStringLiteral("R3"), center, size, opacity); break;
		case button::start: draw_pill_glyph(p, QStringLiteral("START"), center, size, opacity); break;
		case button::select: draw_pill_glyph(p, QStringLiteral("SELECT"), center, size, opacity); break;
		case button::ps: draw_pill_glyph(p, QStringLiteral("PS"), center, size, opacity); break;
		case button::quick_menu: draw_pill_glyph(p, QStringLiteral("···"), center, size, opacity); break;
		}

		p.restore();
	}

	void draw_pixmap_cover(QPainter& p, const QRectF& rect, const QPixmap& pixmap)
	{
		if (pixmap.isNull() || rect.isEmpty())
		{
			return;
		}

		const QSizeF src_size = pixmap.deviceIndependentSize();
		const qreal scale = std::max(rect.width() / src_size.width(), rect.height() / src_size.height());
		const QSizeF visible(rect.width() / scale, rect.height() / scale);
		const QRectF source((src_size.width() - visible.width()) / 2.0, (src_size.height() - visible.height()) / 2.0, visible.width(), visible.height());
		const qreal dpr = pixmap.devicePixelRatioF();

		p.drawPixmap(rect, pixmap, QRectF(source.topLeft() * dpr, source.size() * dpr));
	}

	QRectF draw_pixmap_contain(QPainter& p, const QRectF& rect, const QPixmap& pixmap)
	{
		if (pixmap.isNull() || rect.isEmpty())
		{
			return {};
		}

		const QSizeF src_size = pixmap.deviceIndependentSize();
		const qreal scale = std::min(rect.width() / src_size.width(), rect.height() / src_size.height());
		const QSizeF size = src_size * scale;
		const QRectF target(rect.center().x() - size.width() / 2.0, rect.center().y() - size.height() / 2.0, size.width(), size.height());

		p.drawPixmap(target, pixmap, QRectF(pixmap.rect()));
		return target;
	}

	static QImage make_shadow_image(int core_w, int core_h, int box, qreal corner)
	{
		const int pad = box * 3 + 2;
		const int w = core_w + 2 * pad;
		const int h = core_h + 2 * pad;

		QImage shape(w, h, QImage::Format_ARGB32_Premultiplied);
		shape.fill(Qt::transparent);
		{
			QPainter sp(&shape);
			sp.setRenderHint(QPainter::Antialiasing, true);
			sp.setPen(Qt::NoPen);
			sp.setBrush(Qt::black);
			sp.drawRoundedRect(QRectF(pad, pad, core_w, core_h), corner, corner);
		}

		std::vector<float> alpha(static_cast<usz>(w) * h);
		std::vector<float> temp(alpha.size());

		for (int y = 0; y < h; y++)
		{
			const QRgb* line = reinterpret_cast<const QRgb*>(shape.constScanLine(y));
			for (int x = 0; x < w; x++)
			{
				alpha[static_cast<usz>(y) * w + x] = qAlpha(line[x]) / 255.0f;
			}
		}

		const auto blur = [&](int length, int lines, int step, int line_step)
		{
			const float scale = 1.0f / (2 * box + 1);

			for (int line = 0; line < lines; line++)
			{
				const usz base = static_cast<usz>(line) * line_step;
				float sum = 0.0f;

				for (int i = 0; i <= box && i < length; i++)
				{
					sum += alpha[base + static_cast<usz>(i) * step];
				}

				for (int i = 0; i < length; i++)
				{
					temp[base + static_cast<usz>(i) * step] = sum * scale;

					if (const int add = i + box + 1; add < length)
					{
						sum += alpha[base + static_cast<usz>(add) * step];
					}

					if (const int sub = i - box; sub >= 0)
					{
						sum -= alpha[base + static_cast<usz>(sub) * step];
					}
				}
			}

			alpha.swap(temp);
		};

		for (int pass = 0; pass < 3; pass++)
		{
			blur(w, h, 1, w);
			blur(h, w, w, 1);
		}

		QImage result(w, h, QImage::Format_ARGB32_Premultiplied);
		for (int y = 0; y < h; y++)
		{
			QRgb* line = reinterpret_cast<QRgb*>(result.scanLine(y));
			for (int x = 0; x < w; x++)
			{
				line[x] = qRgba(0, 0, 0, std::clamp(static_cast<int>(alpha[static_cast<usz>(y) * w + x] * 255.0f + 0.5f), 0, 255));
			}
		}

		return result;
	}

	void draw_soft_shadow(QPainter& p, const QRectF& rect, qreal radius, qreal blur, qreal offset_y, qreal opacity)
	{
		if (opacity <= 0.0 || blur <= 0.0 || rect.isEmpty())
		{
			return;
		}

		constexpr qreal resolution = 0.25;
		const int core_w = std::max(1, static_cast<int>(std::lround(rect.width() * resolution)));
		const int core_h = std::max(1, static_cast<int>(std::lround(rect.height() * resolution)));
		const int box = std::max(1, static_cast<int>(std::lround(blur * resolution / 3.0)));
		const int pad = box * 3 + 2;

		static std::map<std::tuple<int, int, int>, QImage> cache;
		auto it = cache.find({ core_w, core_h, box });
		if (it == cache.end())
		{
			if (cache.size() > 64)
			{
				cache.clear();
			}

			it = cache.emplace(std::make_tuple(core_w, core_h, box), make_shadow_image(core_w, core_h, box, radius * resolution)).first;
		}

		const qreal sx = rect.width() / core_w;
		const qreal sy = rect.height() / core_h;
		const QRectF target = rect.adjusted(-pad * sx, -pad * sy + offset_y, pad * sx, pad * sy + offset_y);

		QPainterPath outside;
		outside.addRect(target.united(rect));
		QPainterPath tile;
		tile.addRoundedRect(rect, radius, radius);

		p.save();
		p.setClipPath(outside.subtracted(tile), Qt::IntersectClip);
		p.setOpacity(p.opacity() * std::min(opacity, 1.0));
		p.setRenderHint(QPainter::SmoothPixmapTransform, true);
		p.drawImage(target, it->second);
		p.restore();
	}

	void draw_game_tile(QPainter& p, const QRectF& rect, const QPixmap& art, const QString& title, qreal focus, tile_style style)
	{
		constexpr qreal radius = 8.0;

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setRenderHint(QPainter::SmoothPixmapTransform, true);

		if (style == tile_style::box_3d && !art.isNull())
		{
			if (focus > 0.0)
			{
				QRadialGradient glow(rect.center(), rect.height() * 0.62);
				glow.setColorAt(0.0, QColor(255, 255, 255, static_cast<int>(70 * focus)));
				glow.setColorAt(1.0, QColor(255, 255, 255, 0));
				p.setPen(Qt::NoPen);
				p.setBrush(glow);
				p.drawEllipse(rect.center(), rect.height() * 0.62, rect.height() * 0.62);
			}

			draw_pixmap_contain(p, rect, art);
			p.restore();
			return;
		}

		if (focus > 0.0)
		{
			draw_soft_shadow(p, rect, radius, 10.0 + 16.0 * focus, 10.0 * focus, 0.6 * focus);
		}

		QPainterPath clip;
		clip.addRoundedRect(rect, radius, radius);

		p.save();
		p.setClipPath(clip, Qt::IntersectClip);

		if (art.isNull())
		{
			p.fillRect(rect, QColor(34, 38, 48, 235));
			p.setPen(colors::text_dim);
			p.setFont(make_font(std::clamp(rect.height() * 0.09, 14.0, 30.0), QFont::DemiBold));
			p.drawText(rect.adjusted(16, 16, -16, -16), Qt::AlignCenter | Qt::TextWordWrap, title);
		}
		else if (style == tile_style::fallback)
		{
			// Show the icon on a plain case-like tile with the title below it
			QLinearGradient back(rect.topLeft(), rect.bottomLeft());
			back.setColorAt(0.0, QColor(44, 50, 64, 240));
			back.setColorAt(1.0, QColor(20, 23, 30, 240));
			p.fillRect(rect, back);

			const QRectF icon_area(rect.left() + rect.width() * 0.06, rect.top() + rect.height() * 0.18, rect.width() * 0.88, rect.height() * 0.42);
			draw_pixmap_contain(p, icon_area, art);

			p.setPen(colors::text);
			p.setFont(make_font(std::clamp(rect.height() * 0.06, 12.0, 26.0), QFont::DemiBold));
			p.drawText(QRectF(rect.left() + 12, icon_area.bottom() + 12, rect.width() - 24, rect.bottom() - icon_area.bottom() - 24), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, title);
		}
		else
		{
			const QSizeF art_size = art.deviceIndependentSize();
			const qreal art_aspect = art_size.width() / std::max(1.0, art_size.height());
			const qreal rect_aspect = rect.width() / std::max(1.0, rect.height());

			if (std::abs(art_aspect / rect_aspect - 1.0) > 0.08)
			{
				p.save();
				p.setOpacity(p.opacity() * 0.3);
				draw_pixmap_cover(p, rect, art);
				p.restore();
				draw_pixmap_contain(p, rect, art);
			}
			else
			{
				draw_pixmap_cover(p, rect, art);
			}
		}

		p.restore();

		// Focus frame
		if (focus > 0.0)
		{
			QColor c = colors::focus;
			c.setAlphaF(static_cast<float>(focus));
			p.setPen(QPen(c, 3.0));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(rect.adjusted(-1.5, -1.5, 1.5, 1.5), radius + 1.5, radius + 1.5);
		}

		p.restore();
	}

	void draw_text_shadowed(QPainter& p, const QRectF& rect, int flags, const QString& text, const QColor& color)
	{
		const int alpha = static_cast<int>(150 * color.alphaF());
		p.setPen(QColor(0, 0, 0, alpha / 2));
		p.drawText(rect.translated(0, 3), flags | Qt::TextDontClip, text);
		p.setPen(QColor(0, 0, 0, alpha));
		p.drawText(rect.translated(1.5, 1.5), flags | Qt::TextDontClip, text);
		p.setPen(color);
		p.drawText(rect, flags | Qt::TextDontClip, text);
	}

	void draw_marquee_text(QPainter& p, const QRectF& rect, const QFont& f, const QString& text, const QColor& color, double time, Qt::Alignment align)
	{
		const qreal overflow = text_width(p, f, text) - rect.width();
		p.setFont(f);
		p.setPen(color);

		if (overflow <= 0.0)
		{
			p.drawText(rect, align | Qt::AlignVCenter | Qt::TextDontClip, text);
			return;
		}

		constexpr double pause = 1.5;
		constexpr double speed = 50.0;
		const double travel = overflow / speed;
		const double t = std::fmod(std::max(0.0, time), pause * 2 + travel);
		const qreal offset = t < pause ? 0.0 : t < pause + travel ? (t - pause) * speed : overflow;

		p.save();
		p.setClipRect(rect, Qt::IntersectClip);
		p.drawText(QRectF(rect.left() - offset, rect.top(), rect.width() + overflow + 4, rect.height()), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, text);
		p.restore();
	}

	qreal text_width(const QPainter& p, const QFont& f, const QString& text)
	{
		QPainter& painter = const_cast<QPainter&>(p);
		const QFont old_font = painter.font();
		const QPen old_pen = painter.pen();
		painter.setFont(f);
		painter.setPen(Qt::white);
		const qreal width = painter.boundingRect(QRectF(0, 0, 100000, 10000), Qt::AlignLeft | Qt::AlignTop | Qt::TextSingleLine, text).width();
		painter.setPen(old_pen);
		painter.setFont(old_font);
		return width;
	}

	qreal text_height(const QPainter& p, const QFont& f, const QString& text, qreal width)
	{
		QPainter& painter = const_cast<QPainter&>(p);
		const QFont old_font = painter.font();
		const QPen old_pen = painter.pen();
		painter.setFont(f);
		painter.setPen(Qt::white);
		const qreal height = painter.boundingRect(QRectF(0, 0, width, 100000), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, text).height();
		painter.setPen(old_pen);
		painter.setFont(old_font);
		return height;
	}

	QString elide_text(const QPainter& p, const QFont& f, const QString& text, qreal width, Qt::TextElideMode mode)
	{
		if (width <= 0.0)
		{
			return {};
		}

		const qreal rendered = text_width(p, f, text);

		if (rendered <= width)
		{
			return text;
		}

		const QFontMetricsF fm(f);
		const qreal metrics_w = fm.horizontalAdvance(text);
		qreal factor = rendered > 0.0 ? metrics_w / rendered : 1.0;
		QString result;

		for (int i = 0; i < 6; i++)
		{
			result = fm.elidedText(text, mode, width * factor);

			if (result.isEmpty() || text_width(p, f, result) <= width)
			{
				break;
			}

			factor *= 0.96;
		}

		return result;
	}

	qreal ease_out_cubic(qreal t)
	{
		t = std::clamp(t, 0.0, 1.0);
		const qreal f = 1.0 - t;
		return 1.0 - f * f * f;
	}

	qreal ease_in_out_cubic(qreal t)
	{
		t = std::clamp(t, 0.0, 1.0);
		return t < 0.5 ? 4.0 * t * t * t : 1.0 - std::pow(-2.0 * t + 2.0, 3.0) / 2.0;
	}

	qreal ease_out_back(qreal t)
	{
		t = std::clamp(t, 0.0, 1.0);
		constexpr qreal c1 = 1.70158;
		constexpr qreal c3 = c1 + 1.0;
		return 1.0 + c3 * std::pow(t - 1.0, 3.0) + c1 * std::pow(t - 1.0, 2.0);
	}

	qreal approach(qreal value, qreal target, qreal dt, qreal speed)
	{
		const qreal factor = 1.0 - std::exp(-dt * speed);
		const qreal result = value + (target - value) * factor;
		return std::abs(target - result) < 0.01 ? target : result;
	}

	static date_format s_date_format = date_format::dmy;
	static time_format s_time_format = time_format::h24;

	void set_date_time_format(date_format date, time_format time)
	{
		s_date_format = date;
		s_time_format = time;
	}

	QString format_date(const QDate& date)
	{
		switch (s_date_format)
		{
		case date_format::dmy: return date.toString(QStringLiteral("dd/MM/yyyy"));
		case date_format::ymd: return date.toString(QStringLiteral("yyyy/MM/dd"));
		case date_format::mdy: return date.toString(QStringLiteral("MM/dd/yyyy"));
		case date_format::system:
		case date_format::count: break;
		}

		return QLocale::system().toString(date, QLocale::ShortFormat);
	}

	QString format_time(const QTime& time)
	{
		switch (s_time_format)
		{
		case time_format::h24: return time.toString(QStringLiteral("HH:mm"));
		case time_format::h12: return QLocale(QLocale::English).toString(time, QStringLiteral("h:mm AP"));
		case time_format::system:
		case time_format::count: break;
		}

		return QLocale::system().toString(time, QLocale::ShortFormat);
	}

	QString format_date_time(const QDateTime& date_time)
	{
		return format_date(date_time.date()) + QStringLiteral(" ") + format_time(date_time.time());
	}
}
