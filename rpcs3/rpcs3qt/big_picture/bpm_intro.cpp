#include "stdafx.h"
#include "bpm_intro.h"
#include "bpm_theme.h"

#include <QPainter>
#include <QRadialGradient>
#include <QSvgRenderer>

#include <algorithm>
#include <cmath>

namespace bpm
{
	static qreal progress(double time, double start, double end)
	{
		return std::clamp((time - start) / (end - start), 0.0, 1.0);
	}

	void intro::start()
	{
		m_time = 0.0;
		m_running = true;
	}

	void intro::skip()
	{
		if (m_running && m_time < logo_out_start)
		{
			// Jump straight to the part where the logo leaves. Keep the waves going smoothly though.
			m_time = logo_out_start;
		}
	}

	void intro::update(double dt)
	{
		if (!m_running)
		{
			return;
		}

		m_time += dt;

		if (m_time >= duration)
		{
			m_running = false;
		}
	}

	qreal intro::black_opacity() const
	{
		if (!m_running) return 0.0;
		return 1.0 - ease_in_out_cubic(progress(m_time, 0.0, 1.1));
	}

	qreal intro::wave_reveal() const
	{
		if (!m_running) return 1.0;
		// When skipped we may already be past this. That's fine, the waves are just fully revealed then.
		return ease_in_out_cubic(progress(m_time, 0.15, 1.7));
	}

	qreal intro::ui_opacity() const
	{
		if (!m_running) return 1.0;
		return ease_out_cubic(progress(m_time, 2.5, duration));
	}

	void intro::paint(QPainter& p, const QSizeF& size)
	{
		if (!m_running)
		{
			return;
		}

		const qreal logo_in = progress(m_time, 0.5, 1.2);
		const qreal logo_out = progress(m_time, logo_out_start, logo_out_start + 0.6);
		const qreal opacity = ease_out_cubic(logo_in) * (1.0 - ease_in_out_cubic(logo_out));

		if (opacity <= 0.0)
		{
			return;
		}

		const qreal scale = (0.82 + 0.18 * ease_out_back(logo_in)) * (1.0 + 0.08 * ease_in_out_cubic(logo_out));
		const qreal logo_size = 220.0 * scale;
		const QPointF center(size.width() / 2.0, size.height() / 2.0 - 60.0 - 30.0 * ease_in_out_cubic(logo_out));

		// Render the logo once at the resolution we need
		const qreal device_scale = p.transform().m11() * p.device()->devicePixelRatioF();
		if (m_logo.isNull() || m_logo_scale != device_scale)
		{
			const int px = static_cast<int>(std::ceil(220.0 * 1.1 * device_scale));
			m_logo = QPixmap(px, px);
			m_logo.fill(Qt::transparent);

			QSvgRenderer renderer(QStringLiteral(":/rpcs3.svg"));
			QPainter lp(&m_logo);
			lp.setRenderHint(QPainter::Antialiasing, true);
			lp.setRenderHint(QPainter::SmoothPixmapTransform, true);
			renderer.render(&lp, QRectF(0, 0, px, px));
			lp.end();

			m_logo_scale = device_scale;
		}

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setRenderHint(QPainter::SmoothPixmapTransform, true);

		// Glow behind the logo
		{
			QRadialGradient glow(center, logo_size * 1.4);
			glow.setColorAt(0.0, QColor(255, 255, 255, static_cast<int>(90 * opacity)));
			glow.setColorAt(1.0, QColor(255, 255, 255, 0));
			p.setPen(Qt::NoPen);
			p.setBrush(glow);
			p.drawEllipse(center, logo_size * 1.4, logo_size * 1.4);
		}

		p.setOpacity(opacity);
		p.drawPixmap(QRectF(center.x() - logo_size / 2, center.y() - logo_size / 2, logo_size, logo_size), m_logo, QRectF(m_logo.rect()));

		// The RPCS3 word mark slides in below the logo
		static const QImage word_mark(QStringLiteral(":/Icons/bpm_logo.png"));
		const qreal text_in = ease_out_cubic(progress(m_time, 0.7, 1.6));
		p.setOpacity(opacity * text_in);

		if (!word_mark.isNull())
		{
			const qreal h = 78.0;
			const qreal w = h * word_mark.width() / word_mark.height();
			const qreal spread = 40.0 * (1.0 - text_in);
			p.drawImage(QRectF(center.x() - w / 2 - spread / 2, center.y() + logo_size / 2 + 40, w + spread, h), word_mark);
		}
		else
		{
			const qreal spacing = 14.0 + 34.0 * (1.0 - text_in);
			p.setFont(make_font(64, QFont::Light, spacing));
			p.setPen(colors::text);
			p.drawText(QRectF(0, center.y() + logo_size / 2 + 30, size.width(), 90), Qt::AlignHCenter | Qt::AlignTop, QStringLiteral("RPCS3"));
		}

		p.restore();
	}
}
