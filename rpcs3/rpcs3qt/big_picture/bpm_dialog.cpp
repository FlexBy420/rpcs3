#include "stdafx.h"
#include "bpm_dialog.h"
#include "bpm_window.h"

#include <QCoreApplication>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QLocale>
#include <QPainter>

#include "Emu/localized_string.h"
#include "Emu/system_config.h"
#include "rpcs3qt/gui_settings.h"
#include "Emu/Cell/Modules/cellSysutil.h"
#include "Emu/RSX/Overlays/overlay_osk_panel.h"

#include <algorithm>
#include <cmath>

namespace bpm
{
	message_dialog::message_dialog(window& win, QString title, QString text, std::vector<dialog_button> buttons, usz cancel_index, ui_sound sound)
		: page(win)
		, m_title(std::move(title))
		, m_text(std::move(text))
		, m_buttons(std::move(buttons))
		, m_cancel_index(cancel_index)
		, m_sound(sound)
	{
		if (m_buttons.empty())
		{
			m_buttons.push_back({ QCoreApplication::translate("bpm", "OK"), nullptr });
		}
	}

	void message_dialog::on_enter()
	{
		if (!std::exchange(m_sound_played, true))
		{
			play_ui_sound(m_sound);
		}
	}

	void message_dialog::update(double dt)
	{
		m_anim = approach(m_anim, 1.0, dt, 12.0);
		m_text_scroll = approach(m_text_scroll, m_text_scroll_target, dt, 16.0);
	}

	void message_dialog::choose(usz index)
	{
		if (m_done || index >= m_buttons.size())
		{
			return;
		}

		m_done = true;

		// The dialog is gone before the action runs. The action may open new pages.
		const std::function<void()> action = m_buttons[index].action;
		window& win = m_window;
		win.pop_page();

		if (action)
		{
			action();
		}

		win.refresh_current_page();
	}

	void message_dialog::on_button(button btn, bool /*is_repeat*/)
	{
		switch (btn)
		{
		case button::up:
		case button::down:
		case button::l2:
		case button::r2:
		{
			// Scroll long texts
			const qreal step = (btn == button::l2 || btn == button::r2) ? 300.0 : 60.0;
			const qreal dir = (btn == button::down || btn == button::r2) ? 1.0 : -1.0;
			m_text_scroll_target = std::clamp(m_text_scroll_target + dir * step, 0.0, m_text_max_scroll);
			break;
		}
		case button::left:
			if (m_selected > 0)
			{
				m_selected--;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::right:
			if (m_selected + 1 < m_buttons.size())
			{
				m_selected++;
				play_ui_sound(ui_sound::cursor);
			}
			break;
		case button::confirm:
			play_ui_sound(ui_sound::accept);
			choose(m_selected);
			break;
		case button::cancel:
			play_ui_sound(ui_sound::cancel);
			if (m_cancel_index < m_buttons.size())
			{
				choose(m_cancel_index);
			}
			else if (m_buttons.size() == 1)
			{
				choose(0);
			}
			break;
		default:
			break;
		}
	}

	std::vector<hint> message_dialog::hints() const
	{
		std::vector<hint> result;

		if (m_text_max_scroll > 0.0)
		{
			result.push_back({ button::down, QCoreApplication::translate("bpm", "Scroll") });
		}

		result.push_back({ button::confirm, QCoreApplication::translate("bpm", "Select") });

		if (m_cancel_index < m_buttons.size() || m_buttons.size() == 1)
		{
			result.push_back({ button::cancel, QCoreApplication::translate("bpm", "Back") });
		}

		return result;
	}

	void message_dialog::paint(QPainter& p, const QSizeF& size)
	{
		const qreal t = ease_out_cubic(m_anim);

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, static_cast<int>(150 * t)));

		const QFont button_font = make_font(24, QFont::Bold, 1.0);
		std::vector<qreal> button_widths;
		qreal buttons_w = 0.0;
		for (const dialog_button& b : m_buttons)
		{
			button_widths.push_back(std::max(160.0, text_width(p, button_font, b.text.toUpper()) + 70));
			buttons_w += button_widths.back() + 24;
		}

		const qreal w = std::min(size.width() - 100.0, std::max(std::min(1000.0, size.width() - 200.0), buttons_w + 100 - 24));
		const QFont text_font = make_font(24);
		const qreal full_text_h = text_height(p, text_font, m_text, w - 100);
		const qreal max_text_h = std::max(120.0, size.height() - 420.0);
		const qreal text_h = std::min(max_text_h, full_text_h);
		m_text_max_scroll = std::max(0.0, full_text_h - text_h);
		m_text_scroll_target = std::min(m_text_scroll_target, m_text_max_scroll);
		const qreal h = 100 + text_h + 40 + 76 + 50;

		p.setOpacity(p.opacity() * t);
		p.translate(0, (1.0 - t) * 30.0);

		const QRectF box((size.width() - w) / 2.0, (size.height() - h) / 2.0 - 20, w, h);
		draw_panel(p, box, 18, 250);
		p.fillRect(QRectF(box.left() + 18, box.top(), box.width() - 36, 3), m_sound == ui_sound::error ? colors::danger : colors::accent);

		p.setPen(colors::text);
		p.setFont(make_font(34, QFont::Bold));
		p.drawText(QRectF(box.left() + 50, box.top() + 30, w - 100, 50), Qt::AlignLeft | Qt::AlignVCenter, m_title);

		{
			const QRectF text_rect(box.left() + 50, box.top() + 100, w - 100, text_h);
			p.save();
			p.setClipRect(text_rect.adjusted(-4, -4, 4, 4), Qt::IntersectClip);
			p.setFont(text_font);
			p.setPen(QColor(220, 225, 232));
			p.drawText(QRectF(text_rect.left(), text_rect.top() - m_text_scroll, text_rect.width(), full_text_h + 20), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, m_text);
			p.restore();

			if (m_text_max_scroll > 0.0)
			{
				const qreal thumb_h = std::max(30.0, text_h * text_h / (text_h + m_text_max_scroll));
				const qreal thumb_y = text_rect.top() + (text_h - thumb_h) * (m_text_scroll / m_text_max_scroll);
				p.setPen(Qt::NoPen);
				p.setBrush(QColor(255, 255, 255, 40));
				p.drawRoundedRect(QRectF(box.right() - 30, text_rect.top(), 5, text_h), 2.5, 2.5);
				p.setBrush(colors::blueberry);
				p.drawRoundedRect(QRectF(box.right() - 30, thumb_y, 5, thumb_h), 2.5, 2.5);
			}
		}

		// Buttons, right aligned
		p.setFont(button_font);

		qreal x = box.right() - 50;
		const qreal by = box.bottom() - 50 - 66;

		for (usz i = m_buttons.size(); i-- > 0;)
		{
			const QString text = m_buttons[i].text.toUpper();
			const qreal bw = button_widths[i];
			const QRectF rect(x - bw, by, bw, 66);
			const QColor fg = draw_button_plate(p, rect, i == m_selected ? 1.0 : 0.0, m_buttons[i].style);
			p.setPen(fg);
			p.setFont(button_font);
			p.drawText(rect, Qt::AlignCenter | Qt::TextDontClip, text);
			x -= bw + 24;
		}

		p.restore();
	}

	// Dropdown list
	choice_dialog::choice_dialog(window& win, QString title, std::vector<QString> choices, int current, std::function<void(int)> chosen)
		: page(win)
		, m_title(std::move(title))
		, m_choices(std::move(choices))
		, m_current(current)
		, m_selected(std::clamp(current, 0, std::max(0, static_cast<int>(m_choices.size()) - 1)))
		, m_chosen(std::move(chosen))
	{
	}

	void choice_dialog::update(double dt)
	{
		m_anim = approach(m_anim, 1.0, dt, 14.0);
	}

	void choice_dialog::on_button(button btn, bool /*is_repeat*/)
	{
		const int count = static_cast<int>(m_choices.size());

		switch (btn)
		{
		case button::up:
			if (m_selected > 0) { m_selected--; play_ui_sound(ui_sound::cursor); }
			break;
		case button::down:
			if (m_selected + 1 < count) { m_selected++; play_ui_sound(ui_sound::cursor); }
			break;
		case button::l1:
		case button::l2:
			m_selected = std::max(0, m_selected - 8);
			play_ui_sound(ui_sound::cursor);
			break;
		case button::r1:
		case button::r2:
			m_selected = std::min(count - 1, m_selected + 8);
			play_ui_sound(ui_sound::cursor);
			break;
		case button::confirm:
		{
			if (m_done) break;
			m_done = true;
			play_ui_sound(ui_sound::accept);
			const auto chosen = m_chosen;
			const int index = m_selected;
			window& win = m_window;
			win.pop_page();
			if (chosen) chosen(index);
			win.refresh_current_page();
			break;
		}
		case button::cancel:
			if (m_done) break;
			m_done = true;
			play_ui_sound(ui_sound::cancel);
			m_window.pop_page();
			break;
		default:
			break;
		}
	}

	std::vector<hint> choice_dialog::hints() const
	{
		return { { button::confirm, QCoreApplication::translate("bpm", "Select") }, { button::cancel, QCoreApplication::translate("bpm", "Back") } };
	}

	void choice_dialog::paint(QPainter& p, const QSizeF& size)
	{
		const qreal t = ease_out_cubic(m_anim);

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, static_cast<int>(150 * t)));
		p.setOpacity(p.opacity() * t);

		const QFont font = make_font(25);
		qreal w = 560.0;
		for (const QString& choice : m_choices)
		{
			w = std::max(w, text_width(p, font, choice) + 140);
		}
		w = std::min(w, size.width() - 200);

		const qreal item_h = 62.0;
		const qreal separator_h = 18.0;
		const int visible = std::min(static_cast<int>(m_choices.size()), 10);
		const auto separators_before = [this](int index)
		{
			return static_cast<qreal>(std::count_if(m_separators.cbegin(), m_separators.cend(), [index](int after) { return after < index; }));
		};
		const qreal separators_h = separators_before(visible) * separator_h;
		const qreal h = 90 + visible * item_h + separators_h + 20;
		const QRectF box((size.width() - w) / 2, (size.height() - h) / 2 - 20, w, h);

		p.setPen(QPen(QColor(0x68, 0x6D, 0xE0, 90), 1.0));
		p.setBrush(QColor(0x19, 0x1F, 0x36));
		p.drawRoundedRect(box, 10, 10);

		p.setPen(colors::text);
		p.setFont(make_font(28, QFont::Bold));
		p.drawText(QRectF(box.left() + 30, box.top() + 20, w - 60, 50), Qt::AlignLeft | Qt::AlignVCenter, m_title);

		// Keep the selection visible
		const qreal target = std::clamp(static_cast<qreal>(m_selected) - visible / 2, 0.0, std::max(0.0, static_cast<qreal>(m_choices.size() - visible)));
		m_scroll = approach(m_scroll, target, 1.0 / 60.0, 18.0);

		const QRectF list(box.left() + 14, box.top() + 86, w - 28, visible * item_h + separators_h);
		p.save();
		p.setClipRect(list);

		for (int i = 0; i < static_cast<int>(m_choices.size()); i++)
		{
			const qreal y = list.top() + (i - m_scroll) * item_h + (separators_before(i) - separators_before(static_cast<int>(m_scroll))) * separator_h;
			if (y + item_h < list.top() || y > list.bottom()) continue;

			if (std::find(m_separators.cbegin(), m_separators.cend(), i) != m_separators.cend())
			{
				p.fillRect(QRectF(list.left() + 20, y + item_h + separator_h / 2 - 0.5, list.width() - 40, 1), QColor(255, 255, 255, 45));
			}

			const QRectF row(list.left(), y + 3, list.width(), item_h - 6);

			if (i == m_selected)
			{
				p.setPen(QPen(colors::blueberry, 2.5));
				p.setBrush(QColor(0x2A, 0x33, 0x60));
				p.drawRoundedRect(row, 6, 6);
			}

			// The current value has a check mark
			if (i == m_current)
			{
				QPen check(colors::blueberry, 3.5);
				check.setCapStyle(Qt::RoundCap);
				check.setJoinStyle(Qt::RoundJoin);
				p.setPen(check);
				p.setBrush(Qt::NoBrush);
				const qreal cx = row.left() + 26, cy = row.center().y();
				p.drawPolyline(QPolygonF({ QPointF(cx - 9, cy), QPointF(cx - 2, cy + 7), QPointF(cx + 10, cy - 8) }));
			}

			p.setPen(colors::text);
			p.setFont(font);
			p.drawText(row.adjusted(56, 0, -20, 0), Qt::AlignLeft | Qt::AlignVCenter, m_choices[i]);
		}

		p.restore();
		p.restore();
	}

	busy_dialog::busy_dialog(window& win, QString text)
		: page(win)
		, m_text(std::move(text))
	{
	}

	void busy_dialog::update(double dt)
	{
		m_time += dt;
	}

	void busy_dialog::paint(QPainter& p, const QSizeF& size)
	{
		// Don't flash for quick operations
		const qreal t = ease_out_cubic(std::clamp((m_time - 0.15) / 0.25, 0.0, 1.0));

		if (t <= 0.0)
		{
			return;
		}

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setOpacity(p.opacity() * t);
		p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, 150));

		const QRectF box((size.width() - 700) / 2.0, size.height() / 2.0 - 110, 700, 200);
		draw_panel(p, box, 18, 240);

		const QPointF center(box.center().x(), box.top() + 70);
		QPen pen(QColor(255, 255, 255, 230), 5.0);
		pen.setCapStyle(Qt::RoundCap);
		p.setPen(pen);
		p.drawArc(QRectF(center.x() - 22, center.y() - 22, 44, 44), static_cast<int>(-m_time * 360.0 * 16.0), 100 * 16);

		p.setPen(colors::text);
		p.setFont(make_font(24, QFont::DemiBold));
		p.drawText(QRectF(box.left() + 30, center.y() + 40, box.width() - 60, 50), Qt::AlignCenter | Qt::TextWordWrap, m_text);
		p.restore();
	}

	// On-screen keyboard
	namespace
	{
		// Colors of the native OSK
		const QColor osk_frame{ 51, 51, 51 };
		const QColor osk_key_text{ 0, 0, 0 };

		QColor to_qcolor(const color4f& c)
		{
			return QColor::fromRgbF(c.r, c.g, c.b, c.a);
		}

		QString to_qstring(const std::u32string& text)
		{
			return QString::fromUcs4(text.data(), static_cast<qsizetype>(text.size()));
		}
	}

	struct osk_page::osk_panel_data
	{
		rsx::overlays::osk_panel panel;
		QString name;
	};

	osk_page::osk_page(window& win, text_input_options options)
		: page(win)
		, m_options(std::move(options))
		, m_text(m_options.text)
		, m_caret(static_cast<int>(m_text.size()))
	{
		build_panels();
		select_panel(0);
	}

	osk_page::~osk_page() = default;

	static CellSysutilLang interface_language_of(const QString& code)
	{
		const QLocale locale(code.isEmpty() ? QStringLiteral("en") : code);

		switch (locale.language())
		{
		case QLocale::Japanese: return CELL_SYSUTIL_LANG_JAPANESE;
		case QLocale::French: return CELL_SYSUTIL_LANG_FRENCH;
		case QLocale::Spanish: return CELL_SYSUTIL_LANG_SPANISH;
		case QLocale::German: return CELL_SYSUTIL_LANG_GERMAN;
		case QLocale::Italian: return CELL_SYSUTIL_LANG_ITALIAN;
		case QLocale::Dutch: return CELL_SYSUTIL_LANG_DUTCH;
		case QLocale::Portuguese: return locale.territory() == QLocale::Brazil ? CELL_SYSUTIL_LANG_PORTUGUESE_BR : CELL_SYSUTIL_LANG_PORTUGUESE_PT;
		case QLocale::Russian: return CELL_SYSUTIL_LANG_RUSSIAN;
		case QLocale::Polish: return CELL_SYSUTIL_LANG_POLISH;
		case QLocale::Turkish: return CELL_SYSUTIL_LANG_TURKISH;
		case QLocale::Danish: return CELL_SYSUTIL_LANG_DANISH;
		case QLocale::NorwegianBokmal:
		case QLocale::NorwegianNynorsk: return CELL_SYSUTIL_LANG_NORWEGIAN;
		case QLocale::Swedish: return CELL_SYSUTIL_LANG_SWEDISH;
		case QLocale::Finnish: return CELL_SYSUTIL_LANG_FINNISH;
		case QLocale::Korean: return CELL_SYSUTIL_LANG_KOREAN;
		case QLocale::Chinese:
			return locale.script() == QLocale::TraditionalHanScript || locale.territory() == QLocale::Taiwan || locale.territory() == QLocale::HongKong
				? CELL_SYSUTIL_LANG_CHINESE_T : CELL_SYSUTIL_LANG_CHINESE_S;
		default: return CELL_SYSUTIL_LANG_ENGLISH_US;
		}
	}

	CellSysutilLang osk_page::interface_language() const
	{
		const auto settings = m_window.get_gui_settings();
		return interface_language_of(settings ? settings->GetValue(gui::loc_language).toString() : QString());
	}

	void osk_page::build_panels()
	{
		using namespace rsx::overlays;

		const callback_t shift_cb = [this](const std::u32string&) { on_shift(); };
		const callback_t layer_cb = [this](const std::u32string&) { on_layer(); };
		const callback_t space_cb = [this](const std::u32string&) { insert(QStringLiteral(" ")); };
		const callback_t delete_cb = [this](const std::u32string&) { backspace(); };
		const callback_t enter_cb = [this](const std::u32string&) { finish(); };

		const auto add = [this](const osk_panel& panel, const char* name)
		{
			if (std::none_of(m_panels.cbegin(), m_panels.cend(), [&panel](const osk_panel_data& existing) { return existing.panel.osk_panel_mode == panel.osk_panel_mode; }))
			{
				m_panels.push_back({ panel, QString::fromUtf8(name) });
			}
		};

		if (m_options.password)
		{
			add(osk_panel_password(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "ABC");
			return;
		}

		const auto add_language = [&](CellSysutilLang language)
		{
			switch (language)
			{
			case CELL_SYSUTIL_LANG_JAPANESE: add(osk_panel_japanese(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "日本語"); break;
			case CELL_SYSUTIL_LANG_FRENCH: add(osk_panel_french(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Français"); break;
			case CELL_SYSUTIL_LANG_SPANISH: add(osk_panel_spanish(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Español"); break;
			case CELL_SYSUTIL_LANG_GERMAN: add(osk_panel_german(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Deutsch"); break;
			case CELL_SYSUTIL_LANG_ITALIAN: add(osk_panel_italian(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Italiano"); break;
			case CELL_SYSUTIL_LANG_DUTCH: add(osk_panel_dutch(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Nederlands"); break;
			case CELL_SYSUTIL_LANG_PORTUGUESE_PT: add(osk_panel_portuguese_pt(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Português"); break;
			case CELL_SYSUTIL_LANG_PORTUGUESE_BR: add(osk_panel_portuguese_br(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Português (Brasil)"); break;
			case CELL_SYSUTIL_LANG_RUSSIAN: add(osk_panel_russian(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Русский"); break;
			case CELL_SYSUTIL_LANG_POLISH: add(osk_panel_polish(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Polski"); break;
			case CELL_SYSUTIL_LANG_TURKISH: add(osk_panel_turkey(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Türkçe"); break;
			case CELL_SYSUTIL_LANG_DANISH: add(osk_panel_danish(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Dansk"); break;
			case CELL_SYSUTIL_LANG_NORWEGIAN: add(osk_panel_norwegian(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Norsk"); break;
			case CELL_SYSUTIL_LANG_SWEDISH: add(osk_panel_swedish(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Svenska"); break;
			case CELL_SYSUTIL_LANG_FINNISH: add(osk_panel_finnish(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Suomi"); break;
			case CELL_SYSUTIL_LANG_KOREAN: add(osk_panel_korean(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "한국어"); break;
			case CELL_SYSUTIL_LANG_CHINESE_T: add(osk_panel_traditional_chinese(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "繁體中文"); break;
			case CELL_SYSUTIL_LANG_CHINESE_S: add(osk_panel_simplified_chinese(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "简体中文"); break;
			case CELL_SYSUTIL_LANG_ENGLISH_US:
			case CELL_SYSUTIL_LANG_ENGLISH_GB:
			default: add(osk_panel_english(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "English"); break;
			}
		};

		const CellSysutilLang language = interface_language();
		add_language(language);
		add_language(CELL_SYSUTIL_LANG_ENGLISH_US);

		if (language == CELL_SYSUTIL_LANG_JAPANESE)
		{
			add(osk_panel_japanese_hiragana(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "ひらがな");
			add(osk_panel_japanese_katakana(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "カタカナ");
		}

		for (const CellSysutilLang lang : { CELL_SYSUTIL_LANG_JAPANESE, CELL_SYSUTIL_LANG_FRENCH, CELL_SYSUTIL_LANG_SPANISH, CELL_SYSUTIL_LANG_GERMAN, CELL_SYSUTIL_LANG_ITALIAN,
			CELL_SYSUTIL_LANG_DUTCH, CELL_SYSUTIL_LANG_PORTUGUESE_PT, CELL_SYSUTIL_LANG_PORTUGUESE_BR, CELL_SYSUTIL_LANG_RUSSIAN, CELL_SYSUTIL_LANG_POLISH, CELL_SYSUTIL_LANG_TURKISH,
			CELL_SYSUTIL_LANG_DANISH, CELL_SYSUTIL_LANG_NORWEGIAN, CELL_SYSUTIL_LANG_SWEDISH, CELL_SYSUTIL_LANG_FINNISH, CELL_SYSUTIL_LANG_KOREAN, CELL_SYSUTIL_LANG_CHINESE_T, CELL_SYSUTIL_LANG_CHINESE_S })
		{
			add_language(lang);
		}

		add(osk_panel_japanese_hiragana(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "ひらがな");
		add(osk_panel_japanese_katakana(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "カタカナ");
		add(osk_panel_alphabet_full_width(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "Ａａ");
		add(osk_panel_numeral_full_width(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "１２３");
		add(osk_panel_url(shift_cb, layer_cb, space_cb, delete_cb, enter_cb), "URL");
	}

	void osk_page::select_panel(usz index)
	{
		if (m_panels.empty())
		{
			return;
		}

		m_panel = index % m_panels.size();
		const rsx::overlays::osk_panel& panel = m_panels[m_panel].panel;

		m_rows = panel.num_rows;
		m_columns = panel.num_columns;
		m_cell_entry.assign(cell_count(), -1);
		m_shift_layers.clear();

		int cell = 0;

		for (usz entry = 0; entry < panel.layout.size(); entry++)
		{
			const auto& props = panel.layout[entry];

			for (u32 c = 0; c < props.num_cell_hz && cell < cell_count(); c++)
			{
				m_cell_entry[cell++] = static_cast<int>(entry);
			}

			if (props.type_flags != rsx::overlays::button_flags::_default)
			{
				continue;
			}

			for (usz layer = 0; layer < props.outputs.size(); layer++)
			{
				u32 layers = 0;

				for (usz i = 0; i < props.outputs[layer].size(); i++)
				{
					if (!props.outputs[layer][i].empty()) layers = static_cast<u32>(i + 1);
				}

				if (layer >= m_shift_layers.size()) m_shift_layers.push_back(layers);
				else m_shift_layers[layer] = std::max(m_shift_layers[layer], layers);
			}
		}

		if (m_shift_layers.empty())
		{
			m_shift_layers.push_back(1);
		}

		for (u32& layers : m_shift_layers)
		{
			layers = std::max(layers, 1u);
		}

		m_charset = 0;
		m_shift = 0;
		m_row = std::clamp(m_row, 0, m_rows - 1);
		m_col = std::clamp(m_col, 0, m_columns - 1);
		m_col = cell_start(m_row * m_columns + m_col) % std::max(m_columns, 1);
	}

	int osk_page::cell_start(int index) const
	{
		if (index < 0 || index >= cell_count())
		{
			return index;
		}

		const int row_start = index / m_columns * m_columns;

		while (index > row_start && m_cell_entry[index - 1] == m_cell_entry[index])
		{
			index--;
		}

		return index;
	}

	QString osk_page::cell_text(int index) const
	{
		if (m_panels.empty() || index < 0 || index >= cell_count() || m_cell_entry[index] < 0)
		{
			return {};
		}

		const auto& props = m_panels[m_panel].panel.layout[m_cell_entry[index]];

		switch (props.type_flags)
		{
		case rsx::overlays::button_flags::_space: return QString::fromStdString(get_localized_string(localized_string_id::RSX_OVERLAYS_OSK_DIALOG_SPACE));
		case rsx::overlays::button_flags::_return: return QCoreApplication::translate("bpm", "Return");
		case rsx::overlays::button_flags::_default:
			if (props.callback) return QString::fromStdString(get_localized_string(localized_string_id::RSX_OVERLAYS_OSK_DIALOG_BACKSPACE));
			break;
		default:
			break;
		}

		if (m_charset >= props.outputs.size() || props.outputs[m_charset].empty())
		{
			return {};
		}

		const auto& outputs = props.outputs[m_charset];
		return to_qstring(outputs[std::min<usz>(m_shift, outputs.size() - 1)]);
	}

	void osk_page::on_shift()
	{
		m_shift = (m_shift + 1) % m_shift_layers[std::min<usz>(m_charset, m_shift_layers.size() - 1)];
	}

	void osk_page::on_layer()
	{
		m_charset = (m_charset + 1) % static_cast<u32>(m_shift_layers.size());
		m_shift = std::min(m_shift, m_shift_layers[m_charset] - 1);
	}

	void osk_page::insert(const QString& text)
	{
		if (text.isEmpty())
		{
			return;
		}

		if (m_text.size() + text.size() > m_options.max_length)
		{
			play_ui_sound(ui_sound::error);
			return;
		}

		m_text.insert(m_caret, text);
		m_caret += static_cast<int>(text.size());
		m_error.clear();
	}

	void osk_page::backspace()
	{
		if (m_caret > 0)
		{
			// Characters outside of the BMP are two UTF-16 units
			const int size = m_caret >= 2 && m_text.at(m_caret - 1).isLowSurrogate() && m_text.at(m_caret - 2).isHighSurrogate() ? 2 : 1;
			m_text.remove(m_caret - size, size);
			m_caret -= size;
			m_error.clear();
		}
	}

	void osk_page::finish()
	{
		if (m_done)
		{
			return;
		}

		if (m_options.validate)
		{
			if (const QString error = m_options.validate(m_text); !error.isEmpty())
			{
				m_error = error;
				play_ui_sound(ui_sound::error);
				return;
			}
		}

		m_done = true;
		play_ui_sound(ui_sound::osk_accept);

		const auto accepted = m_options.accepted;
		const QString text = m_text;
		m_window.pop_page();

		if (accepted)
		{
			accepted(text);
		}

		m_window.refresh_current_page();
	}

	void osk_page::cancel()
	{
		if (m_done)
		{
			return;
		}

		m_done = true;
		play_ui_sound(ui_sound::osk_cancel);

		const auto canceled = m_options.canceled;
		m_window.pop_page();

		if (canceled)
		{
			canceled();
		}
	}

	void osk_page::press_key()
	{
		const int index = m_row * m_columns + m_col;

		if (m_panels.empty() || index < 0 || index >= cell_count() || m_cell_entry[index] < 0)
		{
			return;
		}

		const auto& props = m_panels[m_panel].panel.layout[m_cell_entry[index]];

		if (props.callback)
		{
			props.callback({});
			return;
		}

		insert(cell_text(index));
	}

	void osk_page::move_horizontal(int dir)
	{
		if (m_columns <= 0)
		{
			return;
		}

		const int row_start = m_row * m_columns;
		int index = cell_start(row_start + m_col);

		if (dir > 0)
		{
			// Skip the rest of a wide key
			const int entry = m_cell_entry[index];
			do { index++; } while (index < row_start + m_columns && m_cell_entry[index] == entry);

			if (index >= row_start + m_columns) index = row_start;
		}
		else
		{
			index = index > row_start ? cell_start(index - 1) : cell_start(row_start + m_columns - 1);
		}

		m_col = index - row_start;
	}

	void osk_page::move_vertical(int dir)
	{
		const int row = std::clamp(m_row + dir, 0, m_rows - 1);

		if (row != m_row)
		{
			m_row = row;
			m_col = cell_start(m_row * m_columns + m_col) - m_row * m_columns;
		}
	}

	void osk_page::on_button(button btn, bool is_repeat)
	{
		// Holding L2/R2 must not keep switching the panels
		if (is_repeat && (btn == button::l2 || btn == button::r2))
		{
			return;
		}

		const int old_row = m_row;
		const int old_col = m_col;

		switch (btn)
		{
		case button::up: move_vertical(-1); break;
		case button::down: move_vertical(1); break;
		case button::left: move_horizontal(-1); break;
		case button::right: move_horizontal(1); break;
		case button::confirm:
			play_ui_sound(ui_sound::osk_accept);
			press_key();
			return;
		case button::cancel: cancel(); return;
		case button::start: finish(); return;
		case button::select: on_shift(); return;
		case button::triangle: insert(QStringLiteral(" ")); return;
		case button::square: backspace(); return;
		case button::l1: m_caret = std::max(0, m_caret - ((m_caret >= 2 && m_text.at(m_caret - 1).isLowSurrogate()) ? 2 : 1)); return;
		case button::r1: m_caret = std::min(static_cast<int>(m_text.size()), m_caret + ((m_caret < m_text.size() && m_text.at(m_caret).isHighSurrogate()) ? 2 : 1)); return;
		case button::l2:
			if (m_panels.size() > 1)
			{
				select_panel(m_panel + m_panels.size() - 1);
				play_ui_sound(ui_sound::cursor);
			}
			return;
		case button::r2:
			if (m_panels.size() > 1)
			{
				select_panel(m_panel + 1);
				play_ui_sound(ui_sound::cursor);
			}
			return;
		default: return;
		}

		if (m_row != old_row || m_col != old_col)
		{
			play_ui_sound(ui_sound::cursor);
		}
	}

	bool osk_page::on_key(QKeyEvent* event)
	{
		switch (event->key())
		{
		case Qt::Key_Return:
		case Qt::Key_Enter:
			finish();
			return true;
		case Qt::Key_Escape:
			cancel();
			return true;
		case Qt::Key_Backspace:
			backspace();
			return true;
		case Qt::Key_Delete:
			if (m_caret < m_text.size()) m_text.remove(m_caret, 1);
			return true;
		case Qt::Key_Home:
			m_caret = 0;
			return true;
		case Qt::Key_End:
			m_caret = static_cast<int>(m_text.size());
			return true;
		case Qt::Key_Left:
			if (event->modifiers() == Qt::NoModifier && !m_text.isEmpty() && get_glyph_set() == glyph_set::keyboard)
			{
				m_caret = std::max(0, m_caret - 1);
				return true;
			}
			return false;
		case Qt::Key_Right:
			if (event->modifiers() == Qt::NoModifier && !m_text.isEmpty() && get_glyph_set() == glyph_set::keyboard)
			{
				m_caret = std::min(static_cast<int>(m_text.size()), m_caret + 1);
				return true;
			}
			return false;
		case Qt::Key_Up:
		case Qt::Key_Down:
		case Qt::Key_F1:
		case Qt::Key_F2:
			return false;
		default:
			break;
		}

		const QString text = event->text();

		if (!text.isEmpty() && text.at(0).isPrint())
		{
			insert(text);
			return true;
		}

		return false;
	}

	std::vector<hint> osk_page::hints() const
	{
		// The control hints are part of the keyboard itself
		return {};
	}

	void osk_page::update(double dt)
	{
		m_time += dt;
		m_anim = approach(m_anim, 1.0, dt, 12.0);
	}

	void osk_page::paint(QPainter& p, const QSizeF& size)
	{
		const qreal t = ease_out_cubic(m_anim);

		p.save();
		p.setRenderHint(QPainter::Antialiasing, false);

		// Dimmed background
		p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, static_cast<int>(204 * t)));
		p.setOpacity(p.opacity() * t);

		const qreal panel_w = 1040.0;
		const qreal cell_w = panel_w / std::max(m_columns, 1);
		const qreal cell_h = m_rows > 5 ? 60.0 : 68.0;
		const qreal panel_h = m_rows * cell_h;
		const qreal tabs_h = m_panels.size() > 1 ? 44.0 : 0.0;
		const qreal title_h = 48.0;
		const qreal preview_h = 84.0;
		const qreal button_h = 56.0;
		const qreal x0 = (size.width() - panel_w) / 2.0;

		// The message of the dialog above the input field
		const QFont desc_font = make_font(21);
		const qreal desc_h = m_options.description.isEmpty() ? 0.0
			: QFontMetricsF(desc_font).boundingRect(QRectF(0, 0, panel_w, 400), Qt::TextWordWrap, m_options.description).height() + 18;

		const qreal total_h = desc_h + title_h + preview_h + 24 + tabs_h + panel_h + 20 + button_h + (m_error.isEmpty() ? 0 : 40);
		qreal y = std::max(90.0, (size.height() - metrics::bottom_bar_height - total_h) / 2.0);

		if (desc_h > 0.0)
		{
			p.setRenderHint(QPainter::Antialiasing, true);
			p.setFont(desc_font);
			p.setPen(QColor(225, 225, 225));
			p.drawText(QRectF(x0, y, panel_w, desc_h - 18), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, m_options.description);
			y += desc_h;
		}

		// Input frame: title and preview
		const QRectF input_frame(x0, y, panel_w, title_h + preview_h);
		p.fillRect(input_frame, osk_frame);
		p.fillRect(QRectF(x0, y, panel_w, title_h), osk_frame.darker(130));

		p.setRenderHint(QPainter::Antialiasing, true);
		p.setPen(colors::text);
		p.setFont(make_font(24, QFont::DemiBold));
		p.drawText(QRectF(x0 + 22, y, panel_w - 44, title_h), Qt::AlignLeft | Qt::AlignVCenter, m_options.title);

		const QRectF preview(x0 + 22, y + title_h, panel_w - 44, preview_h);
		const QFont preview_font = make_font(30);
		p.setFont(preview_font);

		const QString shown = m_options.password ? QString(m_text.size(), QChar(0x2022)) : m_text;
		const QString before_caret = shown.left(m_caret);
		const qreal caret_x_raw = text_width(p, preview_font, before_caret);
		const qreal shift_x = std::max(0.0, caret_x_raw - (preview.width() - 20));

		p.save();
		p.setClipRect(preview);
		p.setPen(colors::text);
		p.drawText(QRectF(preview.left() - shift_x, preview.top(), 100000, preview.height()), Qt::AlignLeft | Qt::AlignVCenter, shown);

		if (std::fmod(m_time, 1.0) < 0.6)
		{
			p.fillRect(QRectF(preview.left() - shift_x + caret_x_raw + 1, preview.center().y() - 18, 2.5, 36), colors::text);
		}
		p.restore();

		y += title_h + preview_h + 24;

		if (tabs_h > 0.0)
		{
			const QFont tab_font = make_font(21, QFont::DemiBold);
			const qreal glyph = 30.0;
			const qreal l2_w = button_glyph_width(button::l2, glyph);
			const qreal r2_w = button_glyph_width(button::r2, glyph);
			const QString name = QStringLiteral("%0  (%1/%2)").arg(m_panels[m_panel].name).arg(m_panel + 1).arg(m_panels.size());
			const qreal name_w = text_width(p, tab_font, name);
			const qreal cy = y + (tabs_h - 10) / 2;

			p.setRenderHint(QPainter::Antialiasing, true);
			draw_button_glyph(p, button::l2, QPointF(x0 + l2_w / 2, cy), glyph);
			p.setFont(tab_font);
			p.setPen(colors::text);
			p.drawText(QRectF(x0 + l2_w + 14, y, name_w + 4, tabs_h - 10), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, name);
			draw_button_glyph(p, button::r2, QPointF(x0 + l2_w + 14 + name_w + 18 + r2_w / 2, cy), glyph);
			y += tabs_h;
		}

		// Key panel
		const QRectF panel(x0, y, panel_w, panel_h);
		p.setRenderHint(QPainter::Antialiasing, false);
		p.fillRect(panel.adjusted(-2, -2, 2, 2), osk_frame);

		const QFont key_font = make_font(28);
		const QFont control_font = make_font(21, QFont::DemiBold);

		// The selected key pulses
		const qreal pulse = 0.5 + 0.5 * std::sin(m_time * 5.0);

		const auto draw_cell = [&](const QRectF& rect, const QColor& back, const QString& text, const QFont& font, bool selected)
		{
			QColor color = back;

			if (selected)
			{
				color = QColor::fromRgbF(
					static_cast<float>(std::min(1.0, back.redF() + 0.25 * pulse)),
					static_cast<float>(std::min(1.0, back.greenF() + 0.25 * pulse)),
					static_cast<float>(std::min(1.0, back.blueF() + 0.25 * pulse)));
			}

			p.fillRect(rect.adjusted(1, 1, -1, -1), color);

			if (selected)
			{
				p.setPen(QPen(colors::purple, 3.0));
				p.setBrush(Qt::NoBrush);
				p.drawRect(rect.adjusted(2.5, 2.5, -2.5, -2.5));
			}

			p.setPen(osk_key_text);
			p.setFont(font);
			p.drawText(rect, Qt::AlignCenter, text);
		};

		for (int index = 0; index < cell_count(); index++)
		{
			const int entry = m_cell_entry[index];

			// Wide keys are drawn once from their first cell
			if (entry < 0 || cell_start(index) != index)
			{
				continue;
			}

			int span = 1;
			while (index + span < cell_count() && (index + span) % m_columns != 0 && m_cell_entry[index + span] == entry) span++;

			const int row = index / m_columns;
			const int col = index % m_columns;
			const auto& props = m_panels[m_panel].panel.layout[entry];
			const bool is_control = props.type_flags != rsx::overlays::button_flags::_default || props.callback;
			const QRectF rect(x0 + col * cell_w, y + row * cell_h, cell_w * span, cell_h);
			draw_cell(rect, to_qcolor(props.color), cell_text(index), is_control ? control_font : key_font, row == m_row && col == m_col);
		}

		y += panel_h + 20;

		// Error of the validation
		if (!m_error.isEmpty())
		{
			p.setRenderHint(QPainter::Antialiasing, true);
			p.setFont(make_font(21, QFont::DemiBold));
			p.setPen(colors::guarana);
			p.drawText(QRectF(x0, y, panel_w, 32), Qt::AlignLeft | Qt::AlignVCenter, m_error);
			y += 40;
		}

		// Control hints below the panel, like the native OSK
		p.setRenderHint(QPainter::Antialiasing, true);
		const QFont hint_font = make_font(21);
		qreal hx = x0;

		const auto hint_button = [&](button btn, const QString& text)
		{
			const qreal glyph = 32.0;
			const qreal gw = button_glyph_width(btn, glyph);
			draw_button_glyph(p, btn, QPointF(hx + gw / 2, y + button_h / 2), glyph);
			p.setFont(hint_font);
			p.setPen(colors::text);
			const qreal tw = text_width(p, hint_font, text);
			p.drawText(QRectF(hx + gw + 10, y, tw + 4, button_h), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, text);
			hx += gw + 10 + tw + 36;
		};

		hint_button(button::cancel, QString::fromStdString(get_localized_string(localized_string_id::RSX_OVERLAYS_OSK_DIALOG_CANCEL)));
		hint_button(button::triangle, QString::fromStdString(get_localized_string(localized_string_id::RSX_OVERLAYS_OSK_DIALOG_SPACE)));
		hint_button(button::square, QString::fromStdString(get_localized_string(localized_string_id::RSX_OVERLAYS_OSK_DIALOG_BACKSPACE)));
		hint_button(button::select, QString::fromStdString(get_localized_string(localized_string_id::RSX_OVERLAYS_OSK_DIALOG_SHIFT)));
		hint_button(button::start, QString::fromStdString(get_localized_string(localized_string_id::RSX_OVERLAYS_OSK_DIALOG_ACCEPT)));

		p.restore();
	}
}
