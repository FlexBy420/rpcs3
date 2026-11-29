#pragma once

#include <QPixmap>
#include <QSizeF>

class QPainter;

namespace bpm
{
	// The short boot animation: the XMB waves sweep in while the RPCS3 logo fades in and out.
	class intro
	{
	public:
		void start();
		void skip();
		void update(double dt);
		void paint(QPainter& p, const QSizeF& size);

		bool is_running() const { return m_running; }

		// Black overlay drawn on top of the background, [0, 1]
		qreal black_opacity() const;

		// How far the waves have swept in, [0, 1]
		qreal wave_reveal() const;

		// Opacity of the regular UI (bars, screens), [0, 1]
		qreal ui_opacity() const;

		static constexpr double duration = 3.2;

	private:
		static constexpr double logo_out_start = 2.3;

		double m_time = 0.0;
		bool m_running = false;

		QPixmap m_logo;
		qreal m_logo_scale = 0.0;
	};
}
