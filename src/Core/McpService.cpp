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

#include "McpService.h"

#include <QCoreApplication>
#include <QSettings>

McpService::McpService(QDir home, QSettings *mcpSettings, QObject *parent)
    : HttpRequestHandler(parent), home(home)
{
    // Snapshot the bind host once. QSettings is not safe to share across
    // QtWebApp worker threads (maxThreads > 1).
    if (mcpSettings) bindHost = mcpSettings->value("host").toString();
}

QByteArray
McpService::header(HttpRequest &request, const char *name)
{
    const QByteArray want = QByteArray(name).toLower();
    const QMultiMap<QByteArray, QByteArray> headers = request.getHeaderMap();
    QByteArray joined;
    for (QMultiMap<QByteArray, QByteArray>::const_iterator it = headers.constBegin(); it != headers.constEnd(); ++it) {
        if (it.key().toLower() != want) continue;
        if (!joined.isEmpty()) joined += ", ";
        joined += it.value();
    }
    return joined;
}

QList<McpGrant>
McpService::loadGrants() const
{
    return mcpLoadAthleteGrants(home.absolutePath());
}

McpToolReply
McpService::call(const QString &athlete, const QString &name, const QJsonObject &arguments, bool readOnly)
{
    return mcpDispatch(home.absolutePath(), athlete, name, arguments, readOnly);
}

QString
McpService::localUrl(const QString &iniPath)
{
    return mcpLocalUrl(iniPath);
}

void
McpService::service(HttpRequest &request, HttpResponse &response)
{
    QByteArray path = request.getPath();
    while (path.endsWith('/')) path.chop(1);
    if (path != "/mcp") {
        response.setStatus(404, "Not Found");
        response.setHeader("Content-Type", "application/json");
        response.write(QByteArray("{\"error\":\"not found\"}"), true);
        return;
    }

    const QByteArray refusal = mcpLoopbackRefusal(bindHost);
    if (!refusal.isEmpty()) {
        response.setStatus(403, "Forbidden");
        response.setHeader("Content-Type", "application/json");
        response.write(refusal, true);
        return;
    }

    McpInbound in;
    in.method = request.getMethod();
    in.origin = header(request, "Origin");
    in.authorization = header(request, "Authorization");
    in.accept = header(request, "Accept");
    in.contentType = header(request, "Content-Type");
    in.protocolHeader = header(request, "MCP-Protocol-Version");
    in.sessionHeader = header(request, "Mcp-Session-Id");
    in.body = request.getBody();

    QString serverVersion = QCoreApplication::applicationVersion();
    if (serverVersion.isEmpty()) serverVersion = QString("V3.9-DEV");

    McpOutbound out;
    handleMcp(in, loadGrants(), sessions, this, serverVersion, out);

    response.setStatus(out.status, out.reason);
    if (!out.contentType.isEmpty()) response.setHeader("Content-Type", out.contentType);
    if (!out.protocol.isEmpty()) response.setHeader("MCP-Protocol-Version", out.protocol);
    if (!out.session.isEmpty()) response.setHeader("Mcp-Session-Id", out.session);
    if (!out.allowMethods.isEmpty()) {
        response.setHeader("Allow", out.allowMethods);
        response.setHeader("Access-Control-Allow-Methods", out.allowMethods);
    }
    if (!out.allowHeaders.isEmpty()) response.setHeader("Access-Control-Allow-Headers", out.allowHeaders);
    if (!out.maxAge.isEmpty()) response.setHeader("Access-Control-Max-Age", out.maxAge);
    if (out.echoOrigin) {
        response.setHeader("Vary", "Origin");
        response.setHeader("Access-Control-Allow-Origin", out.origin);
        response.setHeader("Access-Control-Expose-Headers", "Mcp-Session-Id, MCP-Protocol-Version");
    }
    if (out.wwwAuthenticate) response.setHeader("WWW-Authenticate", "Bearer realm=\"goldencheetah\"");
    if (!out.body.isEmpty()) response.write(out.body, true);
}
