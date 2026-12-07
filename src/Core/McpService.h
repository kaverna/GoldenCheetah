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

class QSettings;

// Streamable HTTP MCP endpoint (POST /mcp) on the shared localhost listener.
// Each athlete opts in with their own bearer token. A token can read only
// that athlete. mcp/readonly is stored (default true) for a future write
// gate. No write tools are published. GET (SSE) is not implemented. The
// REST API is everything except /mcp and is unchanged.
class McpService : public HttpRequestHandler, public McpToolSink
{

    public:

        McpService(QDir home, QSettings *httpSettings, QObject *parent=NULL);

        void service(HttpRequest &request, HttpResponse &response);
        McpToolReply call(const QString &athlete, const QString &name, const QJsonObject &arguments);
        // Empty when httpserver.ini does not bind a loopback address.
        static QString localUrl(const QString &iniPath);

    private:

        QList<McpGrant> loadGrants() const;
        static QByteArray header(HttpRequest &request, const char *name);

        QDir home;
        QSettings *httpSettings;
        McpSessionTable sessions;
};

#endif
