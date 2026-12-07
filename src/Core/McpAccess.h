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

#ifndef _GC_McpAccess_h
#define _GC_McpAccess_h

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QMutex>
#include <QString>
#include <QStringList>

struct McpGrant {
    QString name;
    bool enabled;
    QString token;
    // Missing ini key stays true. Stored for a future write gate. No write tools are published.
    bool readOnly;
};

struct McpAuth {
    bool anyEnabled;
    bool anyToken;
    bool ambiguous;
    QString athlete;
};

struct McpSession {
    QString athlete;
    QString protocol;
};

struct McpInbound {
    QByteArray method;
    QByteArray origin;
    QByteArray authorization;
    QByteArray accept;
    QByteArray contentType;
    QByteArray protocolHeader;
    QByteArray sessionHeader;
    QByteArray body;
};

struct McpOutbound {
    int status;
    QByteArray reason;
    QByteArray contentType;
    QByteArray body;
    QByteArray protocol;
    QByteArray session;
    QByteArray allowMethods;
    QByteArray allowHeaders;
    QByteArray maxAge;
    bool echoOrigin;
    QByteArray origin;
    bool wwwAuthenticate;
};

struct McpToolReply {
    QString text;
    bool isError;
};

class McpToolSink {
    public:
        virtual ~McpToolSink() {}
        // `athlete` is the bearer-token match. Implementations must not
        // substitute a name supplied by the client.
        virtual McpToolReply call(const QString &athlete, const QString &name, const QJsonObject &arguments) = 0;
};

class McpSessionTable {
    public:
        QString issue(const QString &athlete, const QString &protocol);
        bool lookup(const QString &id, McpSession &out) const;
        void clear();

    private:
        mutable QMutex mutex;
        QHash<QString, McpSession> sessions;
        QStringList order;
};

McpGrant mcpMakeGrant(const QString &name, bool enabled, const QString &token);
McpGrant mcpGrantFromIni(const QString &athleteName, const QString &iniPath);
// Athlete folders under `athletesRoot` that contain cache/rideDB.json.
// Tokens are read from config/athlete-private.ini. There is no global token.
QList<McpGrant> mcpLoadAthleteGrants(const QString &athletesRoot);
bool mcpTokensEqual(const QByteArray &a, const QByteArray &b);
bool mcpLoopbackBindAddress(const QString &host, QString &normalized);
// Printed endpoint. A missing file defaults to http://127.0.0.1:12022/mcp
// (dedicated MCP port; not the REST API on 12021).
// Empty when the host is not loopback or the port is unusable.
// McpService::localUrl forwards here.
QString mcpLocalUrl(const QString &iniPath);
// JSON body served with HTTP 403 when `host` is not a loopback bind address.
// Empty when /mcp may be served. McpService::service writes this body.
QByteArray mcpLoopbackRefusal(const QString &bindHost);
McpAuth authorizeBearer(const QList<McpGrant> &grants, const QByteArray &presentedToken);
// `label` "token" checks a bearer secret. Any other label checks one path segment.
QString mcpCheckPathToken(const QString &value, const QString &label, bool required);
QStringList mcpReadOnlyToolNames();
// Empty until a write tool is published. tools/list stays the read catalog until then.
QStringList mcpWriteToolNames();
// `athlete` is the bearer-token match. `readOnly` is reported by gc_whoami.
// No tool writes athlete files.
McpToolReply mcpDispatch(const QString &athletesRoot, const QString &athlete,
                         const QString &name, const QJsonObject &arguments,
                         bool readOnly);
// Reads only the named athlete's files. Unknown names, including former write tools, error.
McpToolReply mcpReadOnly(const QString &athletesRoot, const QString &athlete,
                         const QString &name, const QJsonObject &arguments);
void handleMcp(const McpInbound &in, const QList<McpGrant> &grants,
               McpSessionTable &sessions, McpToolSink *tools,
               const QString &serverVersion, McpOutbound &out);

#endif
