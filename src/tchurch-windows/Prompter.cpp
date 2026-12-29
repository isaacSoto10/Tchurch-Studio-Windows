// SPDX-License-Identifier: GPL-2.0-or-later
#include "Studio.hpp"
#include "Panel.hpp"
#include <QTimer>
#include <QPushButton>
#include <QScrollBar>
#include <QTextEdit>
#include <QSlider>
#include <QSpinBox>
#include <QFileDialog>
#include <QMessageBox>
#include <QLabel>
#include <QShortcut>
#include <QFont>
#include <QFile>

namespace tcwin {
void prompter(QMainWindow *main)
{
	const auto id = "tcWindowsPrompter";
	if (auto *dock = main->findChild<QDockWidget *>(id)) {
		ui::showDock(main, dock, 420);
		return;
	}
	auto *dock = new QDockWidget("Teleprompter privado", main);
	dock->setObjectName(id);
	auto *panel = new QWidget;
	auto *l = ui::body(panel);
	dock->setWidget(panel);
	ui::titleless(dock);
	ui::header(l, dock, "Guion privado");
	ui::label(l, "Solo para ti. Evita compartir la pantalla que muestra este panel.");
	auto *r = ui::row(l);
	auto *content = new QTextEdit;
	content->setAcceptRichText(false);
	content->setPlaceholderText("Escribe o pega aquí tu guion…");
	auto *load = ui::button(r, "Abrir texto…", [content, dock] {
		auto path = QFileDialog::getOpenFileName(dock, "Abrir guion", {}, "Texto (*.txt *.md)");
		if (path.isEmpty()) {
			return;
		}
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly) || file.size() > 2 * 1024 * 1024) {
			QMessageBox::warning(dock, "Guion", "Elige un texto de hasta 2 MB.");
			return;
		}
		if (!content->toPlainText().isEmpty() &&
		    QMessageBox::question(dock, "Abrir texto", "¿Sustituir el guion que tienes abierto?",
					  QMessageBox::Yes | QMessageBox::Cancel,
					  QMessageBox::Cancel) != QMessageBox::Yes) {
			return;
		}
		content->setPlainText(QString::fromUtf8(file.readAll()));
	});
	auto *size = new QSpinBox;
	size->setRange(15, 72);
	size->setSuffix(" px");
	size->setAccessibleName("Tamaño del texto");
	r->addWidget(size);
	QObject::connect(size, &QSpinBox::valueChanged, dock, [content](int n) {
		content->setStyleSheet(
			QString("QWidget#tcPanel QTextEdit{font-size:%1px;background:#0c0d14;color:white;}").arg(n));
		prefs().setValue("prompter/font", n);
	});
	size->setValue(prefs().value("prompter/font", 28).toInt());
	l->addWidget(content, 1);
	auto *speed = new QSlider(Qt::Horizontal);
	speed->setRange(5, 100);
	speed->setValue(24);
	speed->setAccessibleName("Velocidad del guion");
	r = ui::row(l);
	ui::label(r, "Lento", "muted", false);
	r->addWidget(speed, 1);
	ui::label(r, "Rápido", "muted", false);
	auto *clock = new QTimer(dock);
	clock->setInterval(20);
	auto *run = ui::button(l, "Iniciar lectura", {}, "primary");
	run->setCheckable(true);
	QObject::connect(run, &QPushButton::toggled, dock, [=](bool on) {
		content->setReadOnly(on);
		load->setEnabled(!on);
		run->setText(on ? "Pausar lectura" : "Iniciar lectura");
		if (on) {
			if (content->verticalScrollBar()->value() == content->verticalScrollBar()->maximum()) {
				content->verticalScrollBar()->setValue(0);
			}
			clock->start();
		} else {
			clock->stop();
		}
	});
	QObject::connect(clock, &QTimer::timeout, dock, [content, speed, run, step = 0]() mutable {
		step += speed->value();
		auto *bar = content->verticalScrollBar();
		if (step >= 50) {
			bar->setValue(bar->value() + step / 50);
			step %= 50;
		}
		if (bar->value() >= bar->maximum()) {
			run->setChecked(false);
		}
	});
	QObject::connect(dock, &QDockWidget::visibilityChanged, dock, [run](bool on) {
		if (!on) {
			run->setChecked(false);
		}
	});
	ui::showDock(main, dock, 420);
}
} // namespace tcwin
