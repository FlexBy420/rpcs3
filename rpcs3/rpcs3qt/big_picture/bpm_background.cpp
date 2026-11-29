#include "stdafx.h"
#include "bpm_background.h"
#include "bpm_theme.h"

#include <QDateTime>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QRandomGenerator>

#include <cmath>

namespace bpm
{
	background::background()
	{
		QRandomGenerator rng(0x50533321); // Fixed seed: same pattern every time

		m_sparkles.resize(48);
		for (sparkle& s : m_sparkles)
		{
			s.x = rng.generateDouble();
			s.y = 0.38 + rng.generateDouble() * 0.40;
			s.speed = 0.004 + rng.generateDouble() * 0.012;
			s.phase = rng.generateDouble() * 2.0 * M_PI;
			s.size = 1.2 + rng.generateDouble() * 2.6;
		}

		update_color();
	}

	void background::update_color()
	{
		const QDateTime now = QDateTime::currentDateTime();
		const QColor color = xmb_month_color(now.date().month());
		const qreal brightness = xmb_time_of_day_brightness(now.time().hour(), now.time().minute());

		if (color != m_color || std::abs(brightness - m_brightness) > 0.01)
		{
			m_color = color;
			m_brightness = brightness;
			m_gradient_cache = {};
		}
	}

	void background::paint(QPainter& p, const QSizeF& size, double time_s, qreal reveal, qreal wave_opacity)
	{
		paint_gradient(p, size);

		if (reveal <= 0.0 || wave_opacity <= 0.0)
		{
			return;
		}

		p.save();
		p.setOpacity(p.opacity() * wave_opacity);

		if (reveal < 1.0)
		{
			p.setClipRect(QRectF(0, 0, size.width() * reveal, size.height()));
		}

		paint_waves(p, size, time_s);
		paint_sparkles(p, size, time_s);

		p.restore();
	}

	void background::paint_gradient(QPainter& p, const QSizeF& size)
	{
		// The gradient is static, so render it once at device resolution and blit it afterwards
		const qreal device_scale = p.transform().m11() * p.device()->devicePixelRatioF();

		if (m_gradient_cache.isNull() || m_gradient_cache_size != size || m_gradient_cache_dpr != device_scale)
		{
			const QSize pixel_size(static_cast<int>(std::ceil(size.width() * device_scale)), static_cast<int>(std::ceil(size.height() * device_scale)));

			m_gradient_cache = QPixmap(pixel_size);
			m_gradient_cache.setDevicePixelRatio(device_scale);
			m_gradient_cache_size = size;
			m_gradient_cache_dpr = device_scale;

			QPainter gp(&m_gradient_cache);
			gp.setRenderHint(QPainter::Antialiasing, true);

			const auto scaled = [this](const QColor& c, qreal factor)
			{
				const qreal f = factor * m_brightness;
				return QColor::fromRgbF(std::min(1.0f, static_cast<float>(c.redF() * f)), std::min(1.0f, static_cast<float>(c.greenF() * f)), std::min(1.0f, static_cast<float>(c.blueF() * f)));
			};

			const QColor light = scaled(QColor::fromRgbF(
				static_cast<float>(m_color.redF() * 0.7 + 0.3),
				static_cast<float>(m_color.greenF() * 0.7 + 0.3),
				static_cast<float>(m_color.blueF() * 0.7 + 0.3)), 0.95);

			QLinearGradient base(0, 0, 0, size.height());
			base.setColorAt(0.0, light);
			base.setColorAt(0.45, scaled(m_color, 0.85));
			base.setColorAt(1.0, scaled(m_color, 0.28));
			gp.fillRect(QRectF(QPointF(0, 0), size), base);

			// Soft light in the top left corner
			QRadialGradient glow(QPointF(size.width() * 0.25, size.height() * 0.1), size.width() * 0.6);
			glow.setColorAt(0.0, QColor(255, 255, 255, 60));
			glow.setColorAt(1.0, QColor(255, 255, 255, 0));
			gp.fillRect(QRectF(QPointF(0, 0), size), glow);

			// Vignette
			QRadialGradient vignette(QPointF(size.width() / 2, size.height() / 2), size.width() * 0.75);
			vignette.setColorAt(0.55, QColor(0, 0, 0, 0));
			vignette.setColorAt(1.0, QColor(0, 0, 0, 120));
			gp.fillRect(QRectF(QPointF(0, 0), size), vignette);
		}

		p.drawPixmap(QPointF(0, 0), m_gradient_cache);
	}

	void background::paint_waves(QPainter& p, const QSizeF& size, double time_s)
	{
		const qreal w = size.width();
		const qreal h = size.height();
		const qreal t = time_s;
		constexpr qreal step = 12.0;

		struct ribbon
		{
			qreal base_y;
			qreal amp1, freq1, speed1;
			qreal amp2, freq2, speed2, phase2;
			qreal thick, thick_amp, thick_freq, thick_speed;
			int fill_alpha;
			int strands;
		};

		static constexpr ribbon ribbons[] =
		{
			{ 0.58, 70.0, 0.0019,  0.32, 34.0, 0.0047, -0.21, 1.3, 90.0, 60.0, 0.0015, -0.26, 46, 10 },
			{ 0.62, 54.0, 0.0024, -0.24, 28.0, 0.0039,  0.18, 2.6, 60.0, 40.0, 0.0021,  0.31, 30, 6 },
		};

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setCompositionMode(QPainter::CompositionMode_Plus);

		for (const ribbon& r : ribbons)
		{
			const auto top = [&](qreal x)
			{
				return h * r.base_y + r.amp1 * std::sin(x * r.freq1 + t * r.speed1) + r.amp2 * std::sin(x * r.freq2 + t * r.speed2 + r.phase2);
			};
			const auto thickness = [&](qreal x)
			{
				return r.thick + r.thick_amp * std::sin(x * r.thick_freq + t * r.thick_speed + 0.4);
			};

			// Ribbon body
			QPainterPath body;
			body.moveTo(0, top(0));
			for (qreal x = step; x <= w + step; x += step)
			{
				body.lineTo(x, top(x));
			}
			for (qreal x = w + step; x >= 0; x -= step)
			{
				body.lineTo(x, top(x) + thickness(x));
			}
			body.closeSubpath();

			const qreal band_top = h * r.base_y - r.amp1 - r.amp2;
			const qreal band_bottom = h * r.base_y + r.amp1 + r.amp2 + r.thick + r.thick_amp;

			QLinearGradient fill(0, band_top, 0, band_bottom);
			fill.setColorAt(0.0, QColor(255, 255, 255, r.fill_alpha));
			fill.setColorAt(0.5, QColor(255, 255, 255, r.fill_alpha / 3));
			fill.setColorAt(1.0, QColor(255, 255, 255, 4));

			p.setPen(Qt::NoPen);
			p.setBrush(fill);
			p.drawPath(body);

			// Fine strands running along the ribbon
			p.setBrush(Qt::NoBrush);
			for (int i = 0; i <= r.strands; i++)
			{
				const qreal frac = static_cast<qreal>(i) / r.strands;
				QPainterPath strand;
				for (qreal x = 0; x <= w + step; x += step)
				{
					const qreal y = top(x) + thickness(x) * frac + 9.0 * std::sin(x * 0.0031 + t * 0.45 + i * 0.9);
					if (x == 0) strand.moveTo(x, y);
					else strand.lineTo(x, y);
				}

				const int alpha = (i == 0) ? 110 : static_cast<int>(34 * (1.0 - frac * 0.6));
				p.setPen(QPen(QColor(255, 255, 255, alpha), i == 0 ? 1.6 : 1.0));
				p.drawPath(strand);
			}
		}

		p.restore();
	}

	void background::paint_sparkles(QPainter& p, const QSizeF& size, double time_s)
	{
		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setCompositionMode(QPainter::CompositionMode_Plus);
		p.setPen(Qt::NoPen);

		for (const sparkle& s : m_sparkles)
		{
			const qreal x = std::fmod(s.x + s.speed * time_s, 1.0) * size.width();
			const qreal y = (s.y + 0.015 * std::sin(time_s * 0.35 + s.phase)) * size.height();
			const qreal flicker = 0.5 + 0.5 * std::sin(time_s * 1.6 + s.phase * 3.0);
			const qreal radius = s.size * 3.0;

			QRadialGradient g(QPointF(x, y), radius);
			g.setColorAt(0.0, QColor(255, 255, 255, static_cast<int>(150 * flicker)));
			g.setColorAt(0.25, QColor(255, 255, 255, static_cast<int>(45 * flicker)));
			g.setColorAt(1.0, QColor(255, 255, 255, 0));
			p.setBrush(g);
			p.drawEllipse(QPointF(x, y), radius, radius);
		}

		p.restore();
	}
}
