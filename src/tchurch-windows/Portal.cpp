// SPDX-License-Identifier: GPL-2.0-or-later
#include "Studio.hpp"
#include <QApplication>
#include <QDialog>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QUrl>
#include <QPointer>
#include <QScreen>
#include <algorithm>
#include <QTabBar>
#ifdef BROWSER_AVAILABLE
#include <widgets/OBSBasic.hpp>
#include <docks/BrowserDock.hpp>
#endif

namespace tcwin {
void portal(const QString &section)
{
	const QList<QPair<QString, QString>> pages{{"Agenda", "agenda"},
						   {"Miembros", "equipo"},
						   {"Webinars", "webinars"},
						   {"Audios", "audios"}};
	auto path = [&](int i) {
		return QUrl("https://www.tchurchapp.com/stream/" + pages.at(i).second);
	};
	int start = section == "members" ? 1 : section == "webinars" ? 2 : section == "audios" ? 3 : 0;
#ifdef BROWSER_AVAILABLE
	if (cef) {
		OBSBasic::InitBrowserPanelSafeBlock();
		if (cef && cef->initialized()) {
			QDialog window(QApplication::activeWindow());
			window.setWindowTitle("Mi cuenta · Tchurch");
			const auto area = window.screen()->availableGeometry();
			window.resize(std::min(1140, area.width() - 42), std::min(820, area.height() - 60));
			window.setMinimumSize(640, 420);
			auto *l = new QVBoxLayout(&window);
			auto *top = new QHBoxLayout;
			l->addLayout(top);
			auto *tabs = new QTabBar;
			tabs->setExpanding(false);
			for (const auto &entry : pages) {
				tabs->addTab(entry.first);
			}
			tabs->setCurrentIndex(start);
			top->addWidget(tabs, 1);
			auto *refresh = new QPushButton("Recargar");
			top->addWidget(refresh);
			auto *external = new QPushButton("Abrir en el navegador ↗");
			top->addWidget(external);
			auto *close = new QPushButton("Cerrar");
			top->addWidget(close);
			for (auto *control : {refresh, external, close}) {
				control->setAutoDefault(false);
			}
			auto *site = new QLabel("www.tchurchapp.com");
			site->setTextFormat(Qt::PlainText);
			l->addWidget(site);
			auto *browser = cef->create_widget(
				&window, path(start).toString(QUrl::FullyEncoded).toStdString(), panel_cookies);
			if (browser) {
				browser->allowAllPopups(false);
				l->addWidget(browser, 1);
				QObject::connect(tabs, &QTabBar::currentChanged, &window, [&](int index) {
					if (index >= 0 && index < pages.size()) {
						browser->setURL(path(index).toString(QUrl::FullyEncoded).toStdString());
					}
				});
				QObject::connect(browser, &QCefWidget::urlChanged, &window,
						 [site](const QString &address) {
							 QUrl parsed(address);
							 site->setText(parsed.scheme() == "https"
									       ? parsed.host(QUrl::FullyEncoded)
									       : "Comprobando conexión…");
						 });
				QObject::connect(refresh, &QPushButton::clicked, &window,
						 [browser] { browser->reloadPage(); });
				QObject::connect(external, &QPushButton::clicked, &window,
						 [&] { QDesktopServices::openUrl(path(tabs->currentIndex())); });
				QObject::connect(close, &QPushButton::clicked, &window, &QDialog::accept);
				window.exec();
				browser->closeBrowser();
				return;
			}
		}
	}
#endif
	QDesktopServices::openUrl(path(start));
}
} // namespace tcwin
