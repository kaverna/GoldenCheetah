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

#include <QFileInfo>
#include <QSettings>

// GcUpgrade.h pulls in WebEngine. The protocol only needs a short version string.
static const char *kMcpServerVersion = "V3.9-DEV";

McpService::McpService(QDir home, QSettings *httpSettings, QObject *parent)
    : HttpRequestHandler(parent), home(home), httpSettings(httpSettings)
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
    return mcpReadOnly(home.absolutePath(), athlete, name, arguments);
}

QString
McpService::localUrl(const QString &iniPath)
{
    QString host = QString("127.0.0.1");
    int port = 12021;
    if (QFileInfo(iniPath).isFile()) {
        QSettings ini(iniPath, QSettings::IniFormat);
        ini.setFallbacksEnabled(false);
        if (ini.contains("host")) host = ini.value("host").toString();
        if (ini.contains("port")) port = ini.value("port").toInt();
    }
    QString normalized;
    if (!mcpLoopbackBindAddress(host, normalized) || port <= 0 || port > 65535) return QString();
    if (normalized == QLatin1String("::1")) return QString("http://[::1]:%1/mcp").arg(port);
    return QString("http://%1:%2/mcp").arg(normalized).arg(port);
}

void
McpService::service(HttpRequest &request, HttpResponse &response)
{
    QString bindHost = httpSettings ? httpSettings->value("host").toString() : QString();
    QString normalized;
    if (!mcpLoopbackBindAddress(bindHost, normalized)) {
        response.setStatus(403, "Forbidden");
        response.setHeader("Content-Type", "application/json");
        response.write("{\"error\":\"mcp requires a loopback listener\"}", true);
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
