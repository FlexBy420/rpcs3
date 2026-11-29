#pragma once

#include <QColor>
#include <QPixmap>
#include <QSizeF>

#include <vector>

class QPainter;

namespace bpm
{
	// Animated XMB-like backdrop: a month-tinted gradient with flowing translucent wave ribbons and drifting sparkles.
	class background
	{
	public:
		background();

		// Picks the color from the current date and time of day
		void update_color();

		// "reveal" in [0, 1] wipes the waves in from the left (used by the boot animation)
		// "wave_opacity" fades the waves out (e.g. while a game's background picture is shown)
		void paint(QPainter& p, const QSizeF& size, double time_s, qreal reveal = 1.0, qreal wave_opacity = 1.0);

		QColor color() const { return m_color; }

	private:
		void paint_gradient(QPainter& p, const QSizeF& size);
		void paint_waves(QPainter& p, const QSizeF& size, double time_s);
		void paint_sparkles(QPainter& p, const QSizeF& size, double time_s);

		struct sparkle
		{
			qreal x;     // [0, 1]
			qreal y;     // [0, 1]
			qreal speed; // horizontal drift in widths per second
			qreal phase;
			qreal size;
		};

		QColor m_color;
		qreal m_brightness = 1.0;
		QPixmap m_gradient_cache;
		QSizeF m_gradient_cache_size;
		qreal m_gradient_cache_dpr = 0.0;
		std::vector<sparkle> m_sparkles;
	};
}
