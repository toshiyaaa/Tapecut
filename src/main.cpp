// Tapecut - two-channel audio editor
// Copyright (C) 2026 TOSHIYA INOUE
// SPDX-License-Identifier: GPL-3.0-only

#include <QApplication>
#include <QIcon>
#include <QLocale>
#include <QTranslator>

#include "app/DialogFit.h"
#include "app/AppSettings.h"
#include "app/Theme.h"
#include "ui/MainWindow.h"
#include "version.h"

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Tapecut"));
    QApplication::setOrganizationName(QStringLiteral("Tapecut"));
    QApplication::setApplicationVersion(QStringLiteral(TAPECUT_VERSION));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/app_icon.ico")));

    QString lang = AppSettings::language();
    if (lang == QLatin1String("auto"))
        lang = QLocale::system().language() == QLocale::Japanese ? QStringLiteral("ja") : QStringLiteral("en");
    app.setProperty("tc_lang", lang); // help pages
    QTranslator own, qtTexts;
    if (lang == QLatin1String("ja")) {
        if (own.load(QStringLiteral(":/i18n/tapecut_ja.qm")))
            QApplication::installTranslator(&own);
        if (qtTexts.load(QStringLiteral(":/i18n/qtbase_ja.qm"))) // "Yes" / "No" and Qt's own dialogs
            QApplication::installTranslator(&qtTexts);
        QLocale::setDefault(QLocale(QLocale::Japanese, QLocale::Japan));
    } else {
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    }
    Theme::apply(app, AppSettings::theme());

    tc::installDialogFit(app);
    tc::MainWindow window;
    window.show();
    const QStringList args = QApplication::arguments().mid(1);
    for (const QString& a : args) {
        if (a.endsWith(QStringLiteral(".tapecut"), Qt::CaseInsensitive)) {
            window.openProject(a);
            break;
        }
    }
    return app.exec();
}
