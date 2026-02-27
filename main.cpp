// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtCore/QCommandLineParser>
#include <QtGui/QGuiApplication>

#include "mcpqthelp.h"

using namespace Qt::Literals::StringLiterals;

int main(int argc, char *argv[])
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    app.setApplicationName(u"mcp-qthelp"_s);
    app.setApplicationVersion(u"1.0"_s);
    app.setOrganizationName(u"Signal Slot Inc."_s);
    app.setOrganizationDomain(u"signal-slot.co.jp"_s);

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption backendOption(QStringList() << u"b"_s << u"backend"_s,
                                    u"Backend to use (stdio/sse)."_s,
                                    u"backend"_s, u"stdio"_s);
    parser.addOption(backendOption);

    QCommandLineOption addressOption(QStringList() << u"a"_s << u"address"_s,
                                    u"Address to listen on (host:port)."_s,
                                    u"address"_s, u"127.0.0.1:8000"_s);
    parser.addOption(addressOption);

    parser.process(app);

    const QString backend = parser.value(backendOption);
    const QString address = parser.value(addressOption);

    McpQtHelp server(backend);
    QObject::connect(&server, &QMcpServer::finished, &app, &QCoreApplication::quit);
    server.start(address);

    return app.exec();
}
