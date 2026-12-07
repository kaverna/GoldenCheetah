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

#include <QSettings>

// GcUpgrade.h pulls in WebEngine. The protocol only needs a short version string.
static const char *kMcpServerVersion = "V3.9-DEV";

McpService::McpService(QDir home, QSettings *mcpSettings, QObject *parent)
    : HttpRequestHandler(parent), home(home), httpSettings(mcpSettings)
{
}

QByteArray
McpService::header(HttpRequest &request, const char *name)
{
    const QByteArray want = QByteArray(name).toLower();
    const QMultiMap<QByteArray, QByteArray> headers = request.getHeaderMap();
    for (QMultiMap<QByteArray, QByteArray>::const_iterator it = headers.constBegin(); it != headers.constEnd(); ++it) {
        if (it.key().toLower() == want) return it.value();
    }
    return QByteArray();
}

QList<McpGrant>
McpService::loadGrants() const
{
    return mcpLoadAthleteGrants(home.absolutePath());
}

McpToolReply
McpService::call(const QString &athlete, const QString &name, const QJsonObject &arguments)
{
    bool readOnly = true;
    const QList<McpGrant> grants = loadGrants();
    foreach (const McpGrant &grant, grants) {
        if (grant.name == athlete) {
            readOnly = grant.readOnly;
            break;
        }
    }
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

    QString bindHost = httpSettings ? httpSettings->value("host").toString() : QString();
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

    McpOutbound out;
    handleMcp(in, loadGrants(), sessions, this, QString(kMcpServerVersion), out);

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
    }
    if (out.wwwAuthenticate) response.setHeader("WWW-Authenticate", "Bearer realm=\"goldencheetah\"");
    if (!out.body.isEmpty()) response.write(out.body, true);
}
