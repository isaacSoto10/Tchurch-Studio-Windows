// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QDockWidget>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMainWindow>
#include <QApplication>
#include <QScreen>
#include <functional>
namespace tcwin::ui {
inline QString style()
{
	return QStringLiteral(R"CSS(
QWidget#tcPanel{background:#181923;color:#f4f4f9;font:13px "Segoe UI";border:0}
QWidget#tcPanel QLabel{color:#f1f1f7;background:transparent;font-size:13px;border:0;padding:0}
QWidget#tcPanel QLabel[role="muted"]{color:#b8bacb;font-size:12px}
QWidget#tcPanel QLabel[role="title"]{font-size:16px;font-weight:650;color:#fff}
QWidget#tcPanel QLabel[role="label"]{color:#c5baf5;font-size:11px;font-weight:700;letter-spacing:0.6px;padding-top:5px}
QWidget#tcPanel QLabel[role="notice"]{color:#92e2c5;font-size:12px}
QWidget#tcPanel QPushButton{background:#303141;border:1px solid #3b3e4e;color:#f7f7ff;font-size:12px;font-weight:600;border-radius:6px;min-height:29px;padding:1px 7px}
QWidget#tcPanel QPushButton:hover{background:#424458;border-color:#8c80d7}
QWidget#tcPanel QPushButton:checked{background:#453989;color:#fff;border-color:#8472dc}
QWidget#tcPanel QPushButton[role="primary"]{background:#6755cd;color:#fff;border-color:#8975ed}
QWidget#tcPanel QPushButton[role="primary"]:hover{background:#7763db}
QWidget#tcPanel QPushButton[role="good"]{background:#19463d;color:#bef7e4;border-color:#326559}
QWidget#tcPanel QPushButton[role="warn"]{background:#4b2934;color:#ffc6cf;border-color:#713f4f}
QWidget#tcPanel QPushButton[role="quiet"]{background:transparent;border:0;color:#d2c9ff;padding:0 3px}
QWidget#tcPanel QPushButton:disabled{background:#232431;color:#8e91a4;border-color:#303141}
QWidget#tcPanel QLineEdit,QWidget#tcPanel QSpinBox,QWidget#tcPanel QPlainTextEdit,QWidget#tcPanel QTextEdit,QWidget#tcPanel QComboBox,
QWidget#tcPanel QListWidget{background:#11131c;border:1px solid #414458;border-radius:6px;color:#f4f3f8;padding:6px;font-size:13px;selection-background-color:#5f50b0}
QWidget#tcPanel QLineEdit:focus,QWidget#tcPanel QPlainTextEdit:focus,QWidget#tcPanel QComboBox:focus{border-color:#9c8bff}
QWidget#tcPanel QCheckBox{background:transparent;color:#eceaf9;font-size:12px;spacing:6px}
QWidget#tcPanel QCheckBox::indicator{width:15px;height:15px}
QWidget#tcPanel QScrollArea,QWidget#tcPanel QWidget#tcSheet,QWidget#tcPanel QTabWidget::pane{background:transparent;border:0}
QWidget#tcPanel QTabBar::tab{padding:8px 9px;font-size:12px;font-weight:600;color:#adb0c6;background:transparent;border:0;border-bottom:2px solid #373849}
QWidget#tcPanel QTabBar::tab:selected{color:#d5caff;border-bottom:2px solid #9d88ff}
QWidget#tcPanel QFrame[role="card"]{background:#232532;border:1px solid #373848;border-radius:8px}
QWidget#tcPanel QScrollBar:vertical{width:9px;background:transparent}
QWidget#tcPanel QScrollBar::handle:vertical{background:#56576a;border-radius:3px;min-height:30px}
QWidget#tcPanel QScrollBar::add-line:vertical,QWidget#tcPanel QScrollBar::sub-line:vertical{height:0}
QWidget#tcPanel QScrollBar::add-page:vertical,QWidget#tcPanel QScrollBar::sub-page:vertical{background:transparent}
QWidget#tcPanel QToolTip{background:#252430;color:white;border:1px solid #565575}
)CSS");
}
inline QLabel *label(QBoxLayout *l, const QString &text, const char *role = "muted", bool wrap = true)
{
	auto *w = new QLabel(text);
	w->setTextFormat(Qt::PlainText);
	w->setProperty("role", role);
	w->setWordWrap(wrap);
	w->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
	l->addWidget(w);
	return w;
}
inline QHBoxLayout *row(QBoxLayout *l)
{
	auto *r = new QHBoxLayout;
	r->setSpacing(6);
	l->addLayout(r);
	return r;
}
inline QPushButton *button(QBoxLayout *l, const QString &text, const std::function<void()> &handler,
			   const char *role = "normal")
{
	auto *b = new QPushButton(text);
	b->setProperty("role", role);
	b->setAutoDefault(false);
	b->setCursor(Qt::PointingHandCursor);
	b->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
	if (handler) {
		QObject::connect(b, &QPushButton::clicked, b, handler);
	}
	l->addWidget(b);
	return b;
}
inline QLineEdit *input(QBoxLayout *l, const QString &placeholder, int len = 180)
{
	auto *field = new QLineEdit;
	field->setPlaceholderText(placeholder);
	field->setAccessibleName(placeholder);
	field->setMaxLength(len);
	field->setMinimumHeight(22);
	field->setClearButtonEnabled(true);
	l->addWidget(field, 1);
	return field;
}
inline QScrollArea *sheet(QVBoxLayout *&l)
{
	auto *scroll = new QScrollArea;
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	auto *body = new QWidget;
	body->setObjectName("tcSheet");
	l = new QVBoxLayout(body);
	l->setAlignment(Qt::AlignTop);
	l->setContentsMargins(0, 9, 5, 5);
	l->setSpacing(7);
	scroll->setWidget(body);
	return scroll;
}
inline void showDock(QMainWindow *main, QDockWidget *dock, int width = 322)
{
	if (!dock->isFloating()) {
		// Compact notebooks retain the stage. Secondary tools take the place of the left menu.
		if (main->width() < 1480) {
			if (auto *tools = main->findChild<QDockWidget *>("tcProductionDock")) {
				tools->hide();
			}
		}
		main->addDockWidget(Qt::RightDockWidgetArea, dock);
	}
	dock->show();
	dock->raise();
	if (!dock->isFloating()) {
		main->resizeDocks({dock}, {width}, Qt::Horizontal);
	}
}
inline QVBoxLayout *body(QWidget *page, int margin = 12)
{
	page->setObjectName("tcPanel");
	page->setAttribute(Qt::WA_StyledBackground, true);
	page->setStyleSheet(style());
	auto *l = new QVBoxLayout(page);
	l->setContentsMargins(margin, margin, margin, margin);
	l->setSpacing(8);
	return l;
}
inline void header(QBoxLayout *l, QDockWidget *dock, const QString &name)
{
	auto *top = row(l);
	auto *title = label(top, name, "title", false);
	top->setStretchFactor(title, 1);
	auto *floatButton = button(top, "Separar", [dock] { dock->setFloating(!dock->isFloating()); }, "quiet");
	floatButton->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
	QObject::connect(dock, &QDockWidget::topLevelChanged, floatButton,
			 [floatButton](bool floating) { floatButton->setText(floating ? "Acoplar" : "Separar"); });
	auto *close = button(top, "×", [dock] { dock->hide(); }, "quiet");
	close->setFixedWidth(25);
	close->setAccessibleName("Cerrar " + name);
}
inline void titleless(QDockWidget *dock)
{
	auto *bar = new QWidget(dock);
	bar->setFixedHeight(1);
	dock->setTitleBarWidget(bar);
	QObject::connect(dock, &QDockWidget::topLevelChanged, dock,
			 [dock, bar](bool floating) { dock->setTitleBarWidget(floating ? nullptr : bar); });
}
} // namespace tcwin::ui
