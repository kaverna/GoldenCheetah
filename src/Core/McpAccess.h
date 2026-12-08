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
    // Missing ini key stays true. false unlocks snippet write tools (confirm=true).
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
    QByteArray host;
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
        // substitute a name supplied by the client. `readOnly` comes from the
        // already-authorized grant for this request.
        virtual McpToolReply call(const QString &athlete, const QString &name,
                                  const QJsonObject &arguments, bool readOnly) = 0;
};

class McpSessionTable {
    public:
        QString issue(const QString &athlete, const QString &protocol);
        bool lookup(const QString &id, McpSession &out) const;
        void clear();
        int count() const;
        int countForAthlete(const QString &athlete) const;

    private:
        mutable QMutex mutex;
        QHash<QString, McpSession> sessions;
        QStringList order;
};

McpGrant mcpMakeGrant(const QString &name, bool enabled, const QString &token);
// Default true. Only false/0/no/off (any case) unlock writes.
bool mcpParseReadOnly(const QString &text);
McpGrant mcpGrantFromIni(const QString &athleteName, const QString &iniPath);
// Athlete folders under `athletesRoot` that contain config/ and cache/
// (rideDB.json is not required). Tokens come from athlete-private.ini.
QList<McpGrant> mcpLoadAthleteGrants(const QString &athletesRoot);
// True when at least one grant has enabled=true (token may still be empty).
bool mcpAnyAthleteEnabled(const QString &athletesRoot);
bool mcpTokensEqual(const QByteArray &a, const QByteArray &b);
bool mcpLoopbackBindAddress(const QString &host, QString &normalized);
// Empty Host is allowed. Non-empty must be loopback (optional :port / [IPv6]).
bool mcpHostHeaderAllowed(const QByteArray &hostHeader);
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
// gc_write_snippet and gc_append_snippet when the catalog is unlocked.
QStringList mcpWriteToolNames();
// `athlete` is the bearer-token match. `readOnly` is reported by gc_whoami.
// Write tools only mutate snippets/<filename> when readOnly is false and confirm=true.
McpToolReply mcpDispatch(const QString &athletesRoot, const QString &athlete,
                         const QString &name, const QJsonObject &arguments,
                         bool readOnly);
// Forces readOnly=true for the dispatch (write tools return "read only").
McpToolReply mcpReadOnly(const QString &athletesRoot, const QString &athlete,
                         const QString &name, const QJsonObject &arguments);
void handleMcp(const McpInbound &in, const QList<McpGrant> &grants,
               McpSessionTable &sessions, McpToolSink *tools,
               const QString &serverVersion, McpOutbound &out);

#endif
