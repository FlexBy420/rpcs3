#pragma once

#include <QColor>
#include <QDateTime>
#include <QImage>
#include <QFont>
#include <QPainter>
#include <QPointF>
#include <QString>

namespace bpm
{
	constexpr qreal virtual_height = 1080.0;

	enum class button
	{
		up,
		down,
		left,
		right,
		confirm,  // Cross (or Circle with the japanese button layout)
		cancel,   // Circle (or Cross with the japanese button layout)
		triangle,
		square,
		l1,
		r1,
		l2,
		r2,
		l3,
		r3,
		start,
		select,
		ps,
		quick_menu, // A special button (e.g. Share/Capture). Opens the quick menu of a running game.
	};

	namespace colors
	{
		inline const QColor purple{ 0x68, 0x6D, 0xE0 };
		inline const QColor deep_purple{ 0x4E, 0x34, 0xC9 };
		inline const QColor deepest_purple{ 0x2E, 0x1F, 0x78 };
		inline const QColor midnight{ 0x21, 0x29, 0x47 };
		inline const QColor deep_midnight{ 0x19, 0x1F, 0x36 };
		inline const QColor deepest_midnight{ 0x11, 0x15, 0x25 };
		inline const QColor blueberry{ 0x03, 0xA9, 0xF4 };
		inline const QColor guarana{ 0xFF, 0x34, 0x34 };
		inline const QColor peach{ 0xFF, 0x9F, 0x43 };

		inline const QColor text{ 240, 242, 250 };
		inline const QColor text_dim{ 170, 176, 204 };
		inline const QColor accent = purple;
		inline const QColor focus{ 255, 255, 255 };
		inline const QColor tile_back{ 255, 255, 255, 20 };
		inline const QColor bar{ 0x11, 0x15, 0x25, 235 };
		inline const QColor pill = midnight;
		inline const QColor plate{ 0x19, 0x1F, 0x36, 240 };       // Backing of buttons and rows, so they stand out on bright pictures
		inline const QColor plate_border{ 0x68, 0x6D, 0xE0, 110 };
		inline const QColor focus_plate = purple;                  // Focused buttons and rows
		inline const QColor focus_text{ 255, 255, 255 };
		inline const QColor focus_dim{ 226, 228, 255 };            // Secondary text on a focused row
		inline const QColor play = deep_purple;
		inline const QColor play_focus = blueberry;
		inline const QColor danger = guarana;
	}

	enum class glyph_set
	{
		pad,
		keyboard,
	};

	void set_glyph_set(glyph_set set);
	glyph_set get_glyph_set();
	QString keyboard_key_name(button btn);

	enum class ui_sound
	{
		cursor,
		accept,
		cancel,
		osk_accept,
		osk_cancel,
		ok,
		error,
		trophy,
	};

	void set_ui_sounds_enabled(bool enabled);
	void play_ui_sound(ui_sound sound);

	enum class button_style
	{
		normal,
		primary,
		danger,
	};

	QColor draw_button_plate(QPainter& p, const QRectF& rect, qreal focus, button_style style = button_style::normal, qreal radius = 10.0);
	void draw_panel(QPainter& p, const QRectF& rect, qreal radius = 14.0, int alpha = 170);

	namespace metrics
	{
		constexpr qreal margin = 48.0;
		constexpr qreal top_bar_height = 84.0;
		constexpr qreal bottom_bar_height = 60.0;
		constexpr qreal logo_height = 42.0;
	}

	constexpr qreal icon_max_width = 320.0;
	constexpr qreal icon_max_height = 176.0;

	QColor xmb_month_color(int month);
	qreal xmb_time_of_day_brightness(int hour, int minute);

	QFont make_font(qreal pixel_size, int weight = QFont::Normal, qreal letter_spacing = 0.0);
	QImage load_ui_image(const QString& relative_path);

	qreal button_glyph_width(button btn, qreal size);
	void draw_button_glyph(QPainter& p, button btn, const QPointF& center, qreal size, qreal opacity = 1.0);

	enum class tile_style
	{
		flat,
		fallback,
		box_3d,
	};

	void draw_game_tile(QPainter& p, const QRectF& rect, const QPixmap& art, const QString& title, qreal focus, tile_style style = tile_style::flat);
	QRectF draw_pixmap_contain(QPainter& p, const QRectF& rect, const QPixmap& pixmap);
	void draw_pixmap_cover(QPainter& p, const QRectF& rect, const QPixmap& pixmap);

	void draw_soft_shadow(QPainter& p, const QRectF& rect, qreal radius, qreal blur, qreal offset_y, qreal opacity);
	void draw_text_shadowed(QPainter& p, const QRectF& rect, int flags, const QString& text, const QColor& color);
	void draw_marquee_text(QPainter& p, const QRectF& rect, const QFont& f, const QString& text, const QColor& color, double time, Qt::Alignment align = Qt::AlignLeft);
	qreal text_width(const QPainter& p, const QFont& f, const QString& text);
	qreal text_height(const QPainter& p, const QFont& f, const QString& text, qreal width);
	QString elide_text(const QPainter& p, const QFont& f, const QString& text, qreal width, Qt::TextElideMode mode = Qt::ElideRight);

	enum class date_format
	{
		system = 0, // Short format of the system language
		dmy = 1,    // 31/12/2025
		ymd = 2,    // 2025/12/31
		mdy = 3,    // 12/31/2025
		count
	};

	enum class time_format
	{
		h24 = 0, // 23:59
		h12 = 1, // 11:59 PM
		system = 2,
		count
	};

	// Dates and times everywhere in Big Picture Mode use the format chosen in the settings
	void set_date_time_format(date_format date, time_format time);
	QString format_date(const QDate& date);
	QString format_time(const QTime& time);
	QString format_date_time(const QDateTime& date_time);

	qreal ease_out_cubic(qreal t);
	qreal ease_in_out_cubic(qreal t);
	qreal ease_out_back(qreal t);

	qreal approach(qreal value, qreal target, qreal dt, qreal speed);
}
