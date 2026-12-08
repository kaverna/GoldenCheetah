/*
 * Copyright (c) 2026 The GoldenCheetah project
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation; either version 2 of the License, or (at your option)
 * any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc., 51
 * Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 */

#ifndef _GC_McpService_h
#define _GC_McpService_h

#include "httprequesthandler.h"
#include "McpAccess.h"
#include <QDir>

class HttpListener;
class QSettings;

// Streamable HTTP MCP endpoint (POST /mcp) on its own loopback listener
// (mcpserver.ini, default 127.0.0.1:12022). The REST API stays on
// httpserver.ini and is not handled here. Each athlete opts in with their
// own bearer token; a token can access only that athlete. mcp/readonly
// defaults to true (read tools only). When false, gc_write_snippet and
// gc_append_snippet are published and still require confirm=true under
// snippets/. The TCP listener starts only while at least one athlete has
// mcp/enabled. GET (SSE) is not implemented.
class McpService : public HttpRequestHandler, public McpToolSink
{

    public:

        McpService(QDir home, QSettings *mcpSettings, QObject *parent=NULL);

        void service(HttpRequest &request, HttpResponse &response) override;
        McpToolReply call(const QString &athlete, const QString &name,
                          const QJsonObject &arguments, bool readOnly) override;
        // Empty when mcpserver.ini does not bind a loopback address.
        static QString localUrl(const QString &iniPath);
        // Start the loopback listener when any athlete has mcp/enabled; stop
        // otherwise. Creates mcpserver.ini only when starting. Rewrites host/port
        // in that file only when they need correction (preserves comments).
        static QString refreshListener(const QDir &athletesRoot, QObject *parent=NULL);
        static void stopListener();
        static bool isListening();

    private:

        QList<McpGrant> loadGrants() const;
        static QByteArray header(HttpRequest &request, const char *name);

        QDir home;
        QString bindHost;
        McpSessionTable sessions;

        static HttpListener *s_listener;
};

#endif
