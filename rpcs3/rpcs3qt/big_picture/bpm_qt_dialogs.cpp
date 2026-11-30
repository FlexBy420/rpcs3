#include "stdafx.h"
#include "bpm_window.h"
#include "bpm_dialog.h"
#include "bpm_input.h"

#include "Emu/System.h"

#include <QAbstractButton>
#include <QCoreApplication>
#include <QEvent>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QProgressDialog>
#include <QPushButton>
#include <QTextDocument>

#include <algorithm>

LOG_CHANNEL(gui_log, "GUI");

extern atomic_t<bool> g_frontend_reads_input;
namespace bpm
{
	static QString to_plain_text(const QString& text)
	{
		if (!Qt::mightBeRichText(text))
		{
			return text;
		}

		QTextDocument doc;
		doc.setHtml(text);
		return doc.toPlainText().trimmed();
	}

	namespace
	{
		class qt_progress_page : public page
		{
		public:
			qt_progress_page(window& win, QProgressDialog* dialog)
				: page(win)
				, m_dialog(dialog)
			{
			}

			bool is_overlay() const override { return true; }
			bool is_system_dialog() const override { return true; }
			qreal backdrop_dim() const override { return 0.7; }

			void update(double dt) override
			{
				m_time += dt;
				m_anim = approach(m_anim, 1.0, dt, 12.0);
			}

			bool can_cancel() const
			{
				if (!m_dialog)
				{
					return false;
				}

				const QPushButton* cancel = m_dialog->findChild<QPushButton*>();
				return cancel && !cancel->isHidden() && cancel->isEnabled();
			}

			void on_button(button btn, bool /*is_repeat*/) override
			{
				if (btn == button::cancel && can_cancel())
				{
					play_ui_sound(ui_sound::cancel);
					m_dialog->cancel();
				}
			}

			std::vector<hint> hints() const override
			{
				if (can_cancel())
				{
					return { { button::cancel, QCoreApplication::translate("bpm", "Cancel") } };
				}

				return {};
			}

			void paint(QPainter& p, const QSizeF& size) override
			{
				if (!m_dialog)
				{
					return;
				}

				const qreal t = ease_out_cubic(m_anim);

				p.save();
				p.setRenderHint(QPainter::Antialiasing, true);
				p.setOpacity(p.opacity() * t);
				p.fillRect(QRectF(QPointF(0, 0), size), QColor(0, 0, 0, 150));

				const QString title = m_dialog->windowTitle();
				const QString label = to_plain_text(m_dialog->labelText());
				const qreal w = std::min(1000.0, size.width() - 120.0);
				const QFont label_font = make_font(22);
				const qreal label_h = std::min(260.0, text_height(p, label_font, label, w - 100));
				const qreal h = 100 + label_h + 90;
				const QRectF box((size.width() - w) / 2.0, (size.height() - h) / 2.0 - 20, w, h);

				draw_panel(p, box, 18, 250);
				p.fillRect(QRectF(box.left() + 18, box.top(), box.width() - 36, 3), colors::accent);

				const QFont title_font = make_font(32, QFont::Bold);
				p.setFont(title_font);
				p.setPen(colors::text);
				p.drawText(QRectF(box.left() + 50, box.top() + 28, w - 100, 50), Qt::AlignLeft | Qt::AlignVCenter, elide_text(p, title_font, title.isEmpty() ? QCoreApplication::translate("bpm", "Please wait") : title, w - 100));

				p.save();
				p.setClipRect(QRectF(box.left() + 46, box.top() + 92, w - 92, label_h + 8), Qt::IntersectClip);
				p.setFont(label_font);
				p.setPen(QColor(220, 225, 232));
				p.drawText(QRectF(box.left() + 50, box.top() + 96, w - 100, label_h + 4), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, label);
				p.restore();

				const QRectF bar(box.left() + 50, box.bottom() - 52, w - 100, 10);
				p.setPen(Qt::NoPen);
				p.setBrush(QColor(255, 255, 255, 50));
				p.drawRoundedRect(bar, 5, 5);
				p.setBrush(colors::blueberry);

				const int min = m_dialog->minimum();
				const int max = m_dialog->maximum();

				if (max > min)
				{
					const qreal value = std::clamp(static_cast<qreal>(m_dialog->value() - min) / (max - min), 0.0, 1.0);
					p.drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width() * value, bar.height()), 5, 5);
				}
				else
				{
					const qreal block = bar.width() * 0.25;
					const qreal pos = (std::sin(m_time * 2.5) * 0.5 + 0.5) * (bar.width() - block);
					p.drawRoundedRect(QRectF(bar.left() + pos, bar.top(), block, bar.height()), 5, 5);
				}

				p.restore();
			}

		private:
			QPointer<QProgressDialog> m_dialog;
			double m_time = 0.0;
			qreal m_anim = 0.0;
		};
	}

	bool window::eventFilter(QObject* watched, QEvent* event)
	{
		if (event->type() == QEvent::Show && m_state != state::exiting && watched->isWidgetType())
		{
			QWidget* widget = static_cast<QWidget*>(watched);

			if (widget != this && widget->isWindow() && (qobject_cast<QMessageBox*>(widget) || qobject_cast<QProgressDialog*>(widget)))
			{
				const bool known = std::any_of(m_bridged.cbegin(), m_bridged.cend(), [widget](const bridged_dialog& d) { return d.dialog == widget; });

				if (!known)
				{
					widget->setWindowModality(Qt::NonModal);
					widget->setAttribute(Qt::WA_ShowModal, false);
					widget->setAttribute(Qt::WA_DontShowOnScreen, true);
					m_bridged.push_back({ widget, nullptr });

					QMetaObject::invokeMethod(this, [this, dialog = QPointer<QWidget>(widget)]()
					{
						if (dialog)
						{
							bridge_dialog(dialog);
						}
					}, Qt::QueuedConnection);
				}
			}
		}

		return QWidget::eventFilter(watched, event);
	}

	void window::bridge_dialog(QWidget* dialog)
	{
		const auto it = std::find_if(m_bridged.begin(), m_bridged.end(), [dialog](const bridged_dialog& d) { return d.dialog == dialog; });

		if (it == m_bridged.end() || it->view || !dialog->isVisible())
		{
			return;
		}

		std::unique_ptr<page> view;

		if (QMessageBox* box = qobject_cast<QMessageBox*>(dialog))
		{
			QString text = to_plain_text(box->text());

			if (const QString info = to_plain_text(box->informativeText()); !info.isEmpty())
			{
				text += QStringLiteral("\n\n") + info;
			}

			if (const QString details = box->detailedText(); !details.isEmpty())
			{
				text += QStringLiteral("\n\n") + details;
			}

			gui_log.notice("Big Picture Mode: showing message box '%s'", box->windowTitle());

			std::vector<QAbstractButton*> buttons;

			for (QAbstractButton* b : box->buttons())
			{
				if (b && !b->isHidden())
				{
					buttons.push_back(b);
				}
			}

			const auto rank = [box](QAbstractButton* b)
			{
				switch (box->buttonRole(b))
				{
				case QMessageBox::RejectRole:
				case QMessageBox::NoRole: return 0;
				case QMessageBox::DestructiveRole: return 1;
				case QMessageBox::ResetRole:
				case QMessageBox::ActionRole:
				case QMessageBox::HelpRole: return 2;
				default: return 3;
				}
			};

			std::stable_sort(buttons.begin(), buttons.end(), [&](QAbstractButton* a, QAbstractButton* b) { return rank(a) < rank(b); });

			std::vector<dialog_button> choices;
			usz cancel_index = umax;
			usz selected = buttons.empty() ? 0 : buttons.size() - 1;

			for (usz i = 0; i < buttons.size(); i++)
			{
				QAbstractButton* b = buttons[i];
				const QMessageBox::ButtonRole role = box->buttonRole(b);

				if (b == box->escapeButton() || (cancel_index == umax && (role == QMessageBox::RejectRole || role == QMessageBox::NoRole)))
				{
					cancel_index = i;
				}

				if (b == box->defaultButton())
				{
					selected = i;
				}

				choices.push_back({ QString(b->text()).remove('&'), [this, dialog = QPointer<QWidget>(dialog), b = QPointer<QAbstractButton>(b)]()
				{

					std::erase_if(m_bridged, [&](const bridged_dialog& d) { return d.dialog == dialog; });

					if (b)
					{
						b->click();
					}
				}, role == QMessageBox::DestructiveRole ? button_style::danger : button_style::normal });
			}

			if (choices.empty())
			{
				choices.push_back({ QCoreApplication::translate("bpm", "OK"), [this, box = QPointer<QMessageBox>(box)]()
				{
					std::erase_if(m_bridged, [&](const bridged_dialog& d) { return d.dialog == box; });

					if (box)
					{
						box->accept();
					}
				}});
			}

			const bool is_error = box->icon() == QMessageBox::Critical || box->icon() == QMessageBox::Warning;
			auto msg = std::make_unique<message_dialog>(*this, box->windowTitle().isEmpty() ? QCoreApplication::translate("bpm", "RPCS3") : box->windowTitle(), text, std::move(choices), cancel_index, is_error ? ui_sound::error : ui_sound::ok);
			msg->set_selected(selected);
			msg->set_system_dialog(true);
			view = std::move(msg);
		}
		else if (QProgressDialog* progress = qobject_cast<QProgressDialog*>(dialog))
		{
			gui_log.notice("Big Picture Mode: showing progress dialog '%s'", progress->windowTitle());
			view = std::make_unique<qt_progress_page>(*this, progress);
		}

		if (!view)
		{
			m_bridged.erase(it);
			return;
		}

		it->view = view.get();

		if (m_state == state::game_running && !m_dialog_over_game)
		{
			m_dialog_over_game = true;
			hide_game_window();
		}

		if (!m_input->is_running())
		{
			m_input_for_dialogs = true;

			if (Emu.IsStopped())
			{
				m_input->start();
			}
			else
			{
				g_frontend_reads_input = true;
				m_input->start(true);
			}
		}

		push_page(std::move(view));

		if (!m_timer.isActive())
		{
			m_frame_timer.restart();
			m_timer.start();
		}

		update();
	}

	void window::update_bridged_dialogs()
	{
		if (m_bridged.empty() && !m_dialog_over_game && !m_input_for_dialogs)
		{
			return;
		}

		for (auto it = m_bridged.begin(); it != m_bridged.end();)
		{
			if (!it->dialog || !it->dialog->isVisible())
			{
				if (it->view)
				{
					remove_page(it->view);
				}

				it = m_bridged.erase(it);
				continue;
			}

			++it;
		}

		if (!m_bridged.empty())
		{
			return;
		}

		// All dialogs were answered
		if (std::exchange(m_input_for_dialogs, false))
		{
			if (!m_shader_skip_available)
			{
				g_frontend_reads_input = false;
			}

			if (m_state == state::booting || m_state == state::game_running)
			{
				if (!m_shader_skip_available)
				{
					m_input->stop();
				}
			}
		}

		if (std::exchange(m_dialog_over_game, false) && m_state == state::game_running)
		{
			m_timer.stop();
			show_game_window();
		}
	}

	void window::paint_system_dialogs(QPainter& p)
	{
		page* top = current_page();

		if (!top || !top->is_system_dialog())
		{
			return;
		}

		p.save();
		p.scale(m_ui_scale, m_ui_scale);
		const QSizeF ui = ui_size();

		for (const auto& view : m_pages)
		{
			if (view->is_system_dialog())
			{
				view->paint(p, ui);
			}
		}

		paint_bottom_bar(p, ui);
		p.restore();
	}
}
