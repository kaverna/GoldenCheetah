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

#include "McpAccess.h"
#include "McpKeys.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMutexLocker>
#include <QSettings>
#include <QStringDecoder>
#include <QUrl>
#include <QUuid>

#ifdef Q_OS_UNIX
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#elif defined(Q_OS_WIN)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace {

const int kMaxFileBytes = 1024 * 1024;
const int kMaxActivityBytes = 8 * 1024 * 1024;
const int kMaxSnippetBytes = 64 * 1024;
const int kMaxListEntries = 5000;
const int kMaxSessionsPerAthlete = 32;
const int kMaxSessionsGlobal = 256;
const char *kProtocols[] = { "2025-03-26", "2025-06-18" };

QJsonObject stringProp(const char *description)
{
    QJsonObject prop;
    prop.insert("type", QString("string"));
    prop.insert("description", QString(description));
    return prop;
}

QJsonObject makeTool(const char *name, const char *description, const QJsonObject &properties, const QStringList &required,
                     bool readOnlyTool = true, bool destructive = false, bool idempotent = true)
{
    QJsonObject schema;
    schema.insert("type", QString("object"));
    schema.insert("properties", properties);
    schema.insert("additionalProperties", false);
    if (!required.isEmpty()) {
        QJsonArray req;
        for (const QString &item : required) req.append(item);
        schema.insert("required", req);
    }

    QJsonObject annotations;
    annotations.insert("title", QString(name));
    annotations.insert("readOnlyHint", readOnlyTool);
    annotations.insert("destructiveHint", destructive);
    annotations.insert("idempotentHint", idempotent);
    annotations.insert("openWorldHint", false);

    QJsonObject tool;
    tool.insert("name", QString(name));
    tool.insert("description", QString(description));
    tool.insert("inputSchema", schema);
    tool.insert("annotations", annotations);
    return tool;
}

QJsonObject snippetWriteProperties()
{
    QJsonObject confirm;
    confirm.insert("type", QString("boolean"));
    confirm.insert("description", QString("Must be JSON true. Any other value refuses the write."));

    QJsonObject props;
    props.insert("filename", stringProp("File name in the athlete's snippets folder. No directories."));
    props.insert("text", stringProp("Snippet text, UTF-8, at most 64 KiB per call."));
    props.insert("confirm", confirm);
    return props;
}

QJsonArray toolCatalog(bool readOnly)
{
    QJsonArray tools;

    tools.append(makeTool(
        "gc_whoami",
        "Return the athlete bound to this bearer token. The token cannot name a different athlete.",
        QJsonObject(), QStringList()));

    tools.append(makeTool(
        "gc_list_activities",
        "List activity file names for the authenticated athlete.",
        QJsonObject(), QStringList()));

    QJsonObject activityProps;
    activityProps.insert("filename", stringProp("Activity file name in the athlete's activities folder. No directories."));
    tools.append(makeTool(
        "gc_get_activity",
        "Read one UTF-8 activity file for the authenticated athlete (at most 8 MiB). Binary files such as .fit are refused. Same paths as GET /<athlete>/activity/<filename> on the REST API; this slice returns file text rather than a converted export.",
        activityProps, QStringList() << "filename"));

    QJsonObject zoneProps;
    zoneProps.insert("type", stringProp("Zone file to read: power, hr, pace, or swimpace."));
    zoneProps.insert("sport", stringProp("Optional sport for power and hr files. Bike is the default. Letters and digits only."));
    tools.append(makeTool(
        "gc_get_zones",
        "Read one zone file from the authenticated athlete's config directory (power.zones, hr.zones, run-pace.zones, swim-pace.zones, or a sport-specific variant).",
        zoneProps, QStringList() << "type"));

    QJsonObject measureProps;
    measureProps.insert("group", stringProp("Measure group such as Body or Hrv. Omit to list group files."));
    tools.append(makeTool(
        "gc_get_measures",
        "List or read <group>measures.json for the authenticated athlete.",
        measureProps, QStringList()));

    if (!readOnly) {
        const QJsonObject props = snippetWriteProperties();
        const QStringList required = QStringList() << "filename" << "text" << "confirm";
        tools.append(makeTool(
            "gc_write_snippet",
            "Create or replace a file under snippets/ for the authenticated athlete. Requires confirm=true. Hidden while this athlete is read-only.",
            props, required, false, true, true));
        tools.append(makeTool(
            "gc_append_snippet",
            "Append UTF-8 text to a file under snippets/ for the authenticated athlete. Requires confirm=true. Hidden while this athlete is read-only.",
            props, required, false, false, false));
    }

    return tools;
}

bool writeTool(const QString &name)
{
    return name == QLatin1String("gc_write_snippet") || name == QLatin1String("gc_append_snippet");
}

bool knownTool(const QString &name)
{
    const QJsonArray catalog = toolCatalog(false);
    for (const QJsonValue &value : catalog) {
        if (value.toObject().value("name").toString() == name) return true;
    }
    return false;
}

bool grantIsReadOnly(const QList<McpGrant> &grants, const QString &athlete)
{
    for (const McpGrant &grant : grants) {
        if (grant.name == athlete) return grant.readOnly;
    }
    return true;
}

QByteArray jsonBytes(const QJsonObject &object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

void fillJson(McpOutbound &out, int status, const char *reason, const QJsonObject &object, bool authenticate)
{
    out.status = status;
    out.reason = reason;
    out.contentType = "application/json";
    out.body = jsonBytes(object);
    out.wwwAuthenticate = authenticate;
}

QJsonObject rpcError(const QJsonValue &id, int code, const QString &message)
{
    QJsonObject error;
    error.insert("code", code);
    error.insert("message", message);
    QJsonObject object;
    object.insert("jsonrpc", QString("2.0"));
    object.insert("id", id);
    object.insert("error", error);
    return object;
}

QJsonObject rpcResult(const QJsonValue &id, const QJsonObject &result)
{
    QJsonObject object;
    object.insert("jsonrpc", QString("2.0"));
    object.insert("id", id);
    object.insert("result", result);
    return object;
}

bool originAllowed(const QByteArray &origin)
{
    if (origin.trimmed().isEmpty()) return true;
    QUrl url(QString::fromUtf8(origin));
    if (!url.isValid()) return false;
    if (!url.userInfo().isEmpty()) return false;
    const QString scheme = url.scheme().toLower();
    if (scheme != "http" && scheme != "https") return false;
    const QString host = url.host().toLower();
    return host == "localhost" || host == "127.0.0.1" || host == "::1";
}

bool headerLists(const QByteArray &header, const char *token)
{
    const QByteArray want = QByteArray(token).toLower();
    const QList<QByteArray> parts = header.toLower().split(',');
    for (QByteArray part : parts) {
        part = part.trimmed();
        const int semi = part.indexOf(';');
        if (semi >= 0) part = part.left(semi).trimmed();
        if (part == want) return true;
    }
    return false;
}

bool acceptsMcp(const QByteArray &accept)
{
    return headerLists(accept, "application/json") && headerLists(accept, "text/event-stream");
}

bool jsonContentType(const QByteArray &contentType)
{
    const QByteArray lowered = contentType.trimmed().toLower();
    return lowered == "application/json" || lowered.startsWith("application/json;");
}

QByteArray bearerToken(const QByteArray &authorization, bool &schemeOk)
{
    const QByteArray value = authorization.trimmed();
    if (value.size() >= 7 && value.left(7).toLower() == "bearer ") {
        schemeOk = true;
        return value.mid(7).trimmed();
    }
    schemeOk = false;
    return QByteArray();
}

bool supportedProtocol(const QString &protocol)
{
    for (unsigned i = 0; i < sizeof(kProtocols) / sizeof(kProtocols[0]); ++i) {
        if (protocol == QLatin1String(kProtocols[i])) return true;
    }
    return false;
}

QString athleteMismatch(const QString &athlete, const QJsonObject &arguments)
{
    if (!arguments.contains("athlete")) return QString();
    if (!arguments.value("athlete").isString()) return QString("athlete must be a string");
    if (arguments.value("athlete").toString() != athlete) return QString("token is bound to a different athlete");
    return QString();
}

QString unexpectedArgument(const QJsonObject &arguments, const QStringList &allowed)
{
    for (QJsonObject::const_iterator it = arguments.constBegin(); it != arguments.constEnd(); ++it) {
        if (!allowed.contains(it.key())) return QString("unexpected argument %1").arg(it.key());
    }
    return QString();
}

bool takeString(const QJsonObject &arguments, const char *key, bool required, QString &value, QString &error)
{
    if (!arguments.contains(key)) {
        if (required) error = QString("%1 is required").arg(key);
        return !required;
    }
    if (!arguments.value(key).isString()) {
        error = QString("%1 must be a string").arg(key);
        return false;
    }
    value = arguments.value(key).toString();
    if (required && value.isEmpty()) {
        error = QString("%1 is required").arg(key);
        return false;
    }
    return true;
}

bool directChild(const QString &parentCanon, const QString &candidate, QString &canon, QString &error)
{
    QFileInfo info(candidate);
    if (info.isSymLink()) {
        error = QString("invalid path");
        return false;
    }
    canon = info.canonicalFilePath();
    if (canon.isEmpty() || !info.exists()) {
        error = QString("not found");
        return false;
    }
    if (QFileInfo(canon).isSymLink()) {
        error = QString("invalid path");
        return false;
    }
    const QString parentOfCanon = QFileInfo(canon).dir().canonicalPath();
    if (parentOfCanon != parentCanon) {
        error = QString("invalid path");
        return false;
    }
    return true;
}

bool athleteDirectory(const QString &athletesRoot, const QString &athlete, QString &dir, QString &error)
{
    if (!mcpCheckPathToken(athlete, QString("athlete"), true).isEmpty()) {
        error = QString("invalid athlete");
        return false;
    }
    QDir root(athletesRoot);
    const QString rootCanon = root.canonicalPath();
    if (rootCanon.isEmpty() || !root.exists()) {
        error = QString("unknown athlete");
        return false;
    }
    return directChild(rootCanon, root.absoluteFilePath(athlete), dir, error);
}

bool readCapped(const QString &path, QString &text, QString &error, int maxBytes = kMaxFileBytes)
{
    QFile file(path);
    if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
        error = QString("not found");
        return false;
    }
    const QByteArray raw = file.read(static_cast<qint64>(maxBytes) + 1);
    if (raw.size() > maxBytes) {
        error = QString("file is larger than %1 MiB").arg(maxBytes / (1024 * 1024));
        return false;
    }
    if (raw.contains('\0')) {
        error = QString("binary file is not supported");
        return false;
    }
    QStringDecoder decoder(QStringDecoder::Utf8);
    text = decoder.decode(raw);
    if (decoder.hasError()) {
        error = QString("file is not valid UTF-8");
        return false;
    }
    return true;
}

QString zoneFileName(const QString &type, const QString &sport, QString &error)
{
    const QString kind = type.trimmed().toLower();
    QString sportName = sport.trimmed();
    if (!sportName.isEmpty()) {
        for (int i = 0; i < sportName.size(); ++i) {
            const QChar c = sportName.at(i);
            const bool ok = c.isLetterOrNumber();
            if (!ok) {
                error = QString("invalid sport");
                return QString();
            }
        }
    }
    if (kind == "power") {
        if (sportName.isEmpty() || sportName.compare("Bike", Qt::CaseInsensitive) == 0) return QString("power.zones");
        return sportName.toLower() + "-power.zones";
    }
    if (kind == "hr") {
        if (sportName.isEmpty() || sportName.compare("Bike", Qt::CaseInsensitive) == 0) return QString("hr.zones");
        return sportName.toLower() + "-hr.zones";
    }
    if (kind == "pace") {
        if (!sportName.isEmpty() && sportName.compare("Run", Qt::CaseInsensitive) != 0) {
            error = QString("pace zones are stored as run-pace.zones");
            return QString();
        }
        return QString("run-pace.zones");
    }
    if (kind == "swimpace") {
        if (!sportName.isEmpty() && sportName.compare("Swim", Qt::CaseInsensitive) != 0) {
            error = QString("swim pace zones are stored as swim-pace.zones");
            return QString();
        }
        return QString("swim-pace.zones");
    }
    error = QString("type must be power, hr, pace, or swimpace");
    return QString();
}

McpToolReply textReply(const QJsonObject &payload, bool isError)
{
    McpToolReply reply;
    reply.text = QString::fromUtf8(jsonBytes(payload));
    reply.isError = isError;
    return reply;
}

McpToolReply errorReply(const QString &message)
{
    QJsonObject payload;
    payload.insert("error", message);
    return textReply(payload, true);
}

bool confirmAccepted(const QJsonObject &arguments, QString &error)
{
    if (!arguments.contains(QLatin1String("confirm")) || !arguments.value(QLatin1String("confirm")).isBool()
        || !arguments.value(QLatin1String("confirm")).toBool()) {
        error = QString("confirm=true is required");
        return false;
    }
    return true;
}

bool prepareSnippet(const QString &athleteDir, const QString &filename, QString &snippetsCanon, QString &error)
{
    if (!mcpCheckPathToken(filename, QString("filename"), true).isEmpty()) {
        error = QString("invalid filename");
        return false;
    }
    const QString athleteCanon = QDir(athleteDir).canonicalPath();
    if (athleteCanon.isEmpty() || athleteCanon != athleteDir) {
        error = QString("invalid path");
        return false;
    }
    const QString snippetsPath = athleteCanon + "/snippets";
    QFileInfo snippetsInfo(snippetsPath);
    if (snippetsInfo.isSymLink()) {
        error = QString("invalid path");
        return false;
    }
    if (!snippetsInfo.exists()) {
        if (!QDir(athleteCanon).mkdir(QString("snippets"))) {
            snippetsInfo.setFile(snippetsPath);
            if (!snippetsInfo.exists() || !snippetsInfo.isDir() || snippetsInfo.isSymLink()) {
                error = QString("write failed");
                return false;
            }
        } else {
            QFile::setPermissions(snippetsPath, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            snippetsInfo.setFile(snippetsPath);
        }
    }
    if (snippetsInfo.isSymLink() || !snippetsInfo.isDir()) {
        error = QString("invalid path");
        return false;
    }
    snippetsCanon = snippetsInfo.canonicalFilePath();
    if (snippetsCanon != snippetsPath) {
        error = QString("invalid path");
        return false;
    }
    const QString target = snippetsCanon + "/" + filename;
    QFileInfo fileInfo(target);
    if (fileInfo.isSymLink() || (fileInfo.exists() && !fileInfo.isFile())) {
        error = QString("invalid path");
        return false;
    }
    if (fileInfo.exists() && fileInfo.canonicalFilePath() != target) {
        error = QString("invalid path");
        return false;
    }
    if (QFileInfo(target).dir().canonicalPath() != snippetsCanon
        || !target.startsWith(athleteCanon + "/snippets/")) {
        error = QString("invalid path");
        return false;
    }
    return true;
}

bool writeSnippetBytes(const QString &snippetsCanon, const QString &fileName, const QByteArray &bytes, bool append, QString &error)
{
    if (fileName.contains(QLatin1Char('/')) || fileName.contains(QLatin1Char('\\')) || fileName.contains(QLatin1String(".."))) {
        error = QString("invalid path");
        return false;
    }
    if (!append && static_cast<qint64>(bytes.size()) > kMaxFileBytes) {
        error = QString("file is larger than 1 MiB");
        return false;
    }
#ifdef Q_OS_UNIX
    const int dirfd = ::open(snippetsCanon.toUtf8().constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dirfd < 0) {
        error = QString("invalid path");
        return false;
    }
    int flags = O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC;
    flags |= append ? O_APPEND : O_TRUNC;
    const int fd = ::openat(dirfd, fileName.toUtf8().constData(), flags, 0600);
    if (fd < 0) {
        ::close(dirfd);
        error = QString("invalid path");
        return false;
    }
    if (append) {
        struct stat st;
        const qint64 add = static_cast<qint64>(bytes.size());
        if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
            ::close(fd);
            ::close(dirfd);
            error = QString("invalid path");
            return false;
        }
        const qint64 have = static_cast<qint64>(st.st_size);
        if (have < 0 || have > kMaxFileBytes || have + add > kMaxFileBytes) {
            ::close(fd);
            ::close(dirfd);
            error = QString("file is larger than 1 MiB");
            return false;
        }
    }
    qint64 off = 0;
    const qint64 total = static_cast<qint64>(bytes.size());
    while (off < total) {
        const ssize_t n = ::write(fd, bytes.constData() + off, static_cast<size_t>(total - off));
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            ::close(fd);
            ::close(dirfd);
            error = QString("write failed");
            return false;
        }
        off += n;
    }
    if (::fchmod(fd, 0600) != 0) {
        ::close(fd);
        ::close(dirfd);
        error = QString("write failed");
        return false;
    }
    const int closed = ::close(fd);
    ::close(dirfd);
    if (closed != 0) {
        error = QString("write failed");
        return false;
    }
    return true;
#elif defined(Q_OS_WIN)
    // Open the leaf without following reparse points, then reject if the
    // handle is still a reparse point/directory. Checking isSymLink() before
    // QFile::open() leaves a TOCTOU window on Windows.
    const QString target = QDir::toNativeSeparators(snippetsCanon + QLatin1Char('/') + fileName);
    const DWORD creation = append ? OPEN_ALWAYS : CREATE_ALWAYS;
    const DWORD flags = FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT;
    HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(target.utf16()),
                                GENERIC_WRITE,
                                0,
                                NULL,
                                creation,
                                flags,
                                NULL);
    if (handle == INVALID_HANDLE_VALUE) {
        error = QString("invalid path");
        return false;
    }

    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(handle, &info)
        || (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        CloseHandle(handle);
        error = QString("invalid path");
        return false;
    }

    wchar_t finalPath[MAX_PATH * 4];
    const DWORD pathLen = GetFinalPathNameByHandleW(handle, finalPath, MAX_PATH * 4, FILE_NAME_NORMALIZED);
    if (pathLen == 0 || pathLen >= MAX_PATH * 4) {
        CloseHandle(handle);
        error = QString("invalid path");
        return false;
    }
    QString opened = QString::fromWCharArray(finalPath, static_cast<int>(pathLen));
    if (opened.startsWith(QLatin1String("\\\\?\\UNC\\"), Qt::CaseInsensitive))
        opened = QLatin1Char('\\') + opened.mid(7);
    else if (opened.startsWith(QLatin1String("\\\\?\\"), Qt::CaseInsensitive))
        opened = opened.mid(4);
    const QString expected = QDir::toNativeSeparators(QDir::cleanPath(snippetsCanon)
                                                      + QLatin1Char('/') + fileName);
    if (QDir::toNativeSeparators(QDir::cleanPath(opened)).compare(expected, Qt::CaseInsensitive) != 0) {
        CloseHandle(handle);
        error = QString("invalid path");
        return false;
    }

    if (append) {
        LARGE_INTEGER size;
        if (!GetFileSizeEx(handle, &size)
            || size.QuadPart < 0
            || size.QuadPart > kMaxFileBytes
            || size.QuadPart + static_cast<qint64>(bytes.size()) > kMaxFileBytes) {
            CloseHandle(handle);
            error = QString("file is larger than 1 MiB");
            return false;
        }
        LARGE_INTEGER zero;
        zero.QuadPart = 0;
        if (!SetFilePointerEx(handle, zero, NULL, FILE_END)) {
            CloseHandle(handle);
            error = QString("write failed");
            return false;
        }
    }

    const char *data = bytes.constData();
    qint64 remaining = static_cast<qint64>(bytes.size());
    while (remaining > 0) {
        const DWORD chunk = remaining > 0x40000000 ? 0x40000000 : static_cast<DWORD>(remaining);
        DWORD wrote = 0;
        if (!WriteFile(handle, data, chunk, &wrote, NULL) || wrote == 0) {
            CloseHandle(handle);
            error = QString("write failed");
            return false;
        }
        data += wrote;
        remaining -= static_cast<qint64>(wrote);
    }
    if (!FlushFileBuffers(handle)) {
        CloseHandle(handle);
        error = QString("write failed");
        return false;
    }
    CloseHandle(handle);
    QFile::setPermissions(target, QFile::ReadOwner | QFile::WriteOwner);
    return true;
#else
    error = QString("write failed");
    return false;
#endif
}

void rememberSession(McpOutbound &out, const QString &sessionId, const QString &protocol)
{
    out.session = sessionId.toUtf8();
    out.protocol = protocol.toUtf8();
}

} // namespace

QString McpSessionTable::issue(const QString &athlete, const QString &protocol)
{
    QString id = QUuid::createUuid().toString();
    id.remove(QLatin1Char('{'));
    id.remove(QLatin1Char('}'));

    QMutexLocker lock(&mutex);
    int owned = 0;
    for (const QString &existing : order) {
        if (sessions.value(existing).athlete == athlete) ++owned;
    }
    while (owned >= kMaxSessionsPerAthlete) {
        for (int i = 0; i < order.size(); ++i) {
            const QString oldId = order.at(i);
            if (sessions.value(oldId).athlete != athlete) continue;
            order.removeAt(i);
            sessions.remove(oldId);
            --owned;
            break;
        }
    }
    while (order.size() >= kMaxSessionsGlobal) {
        sessions.remove(order.takeFirst());
    }

    McpSession session;
    session.athlete = athlete;
    session.protocol = protocol;
    sessions.insert(id, session);
    order.append(id);
    return id;
}

bool McpSessionTable::lookup(const QString &id, McpSession &out) const
{
    QMutexLocker lock(&mutex);
    QHash<QString, McpSession>::const_iterator it = sessions.constFind(id);
    if (it == sessions.constEnd()) return false;
    out = it.value();
    return true;
}

void McpSessionTable::clear()
{
    QMutexLocker lock(&mutex);
    sessions.clear();
    order.clear();
}

int McpSessionTable::count() const
{
    QMutexLocker lock(&mutex);
    return sessions.size();
}

int McpSessionTable::countForAthlete(const QString &athlete) const
{
    QMutexLocker lock(&mutex);
    int n = 0;
    for (QHash<QString, McpSession>::const_iterator it = sessions.constBegin(); it != sessions.constEnd(); ++it) {
        if (it.value().athlete == athlete) ++n;
    }
    return n;
}

McpGrant mcpMakeGrant(const QString &name, bool enabled, const QString &token)
{
    McpGrant grant;
    grant.name = name.trimmed();
    grant.enabled = enabled;
    grant.token = token.trimmed();
    grant.readOnly = true;
    return grant;
}

bool mcpParseReadOnly(const QString &text)
{
    const QString value = text.trimmed().toLower();
    if (value == QLatin1String("false") || value == QLatin1String("0")
        || value == QLatin1String("no") || value == QLatin1String("off"))
        return false;
    return true;
}

McpGrant mcpGrantFromIni(const QString &athleteName, const QString &iniPath)
{
    McpGrant grant = mcpMakeGrant(athleteName, false, QString());
    QFileInfo info(iniPath);
    if (!info.exists() || !info.isFile() || info.isSymLink()) return grant;

    QSettings ini(iniPath, QSettings::IniFormat);
    ini.setFallbacksEnabled(false);
    grant.enabled = ini.value(MCP_ATHLETE_ENABLED_KEY, false).toBool();
    grant.token = ini.value(MCP_ATHLETE_TOKEN_KEY).toString().trimmed();
    grant.readOnly = true;
    if (ini.contains(MCP_ATHLETE_READONLY_KEY))
        grant.readOnly = mcpParseReadOnly(ini.value(MCP_ATHLETE_READONLY_KEY).toString());
    return grant;
}

bool mcpAnyAthleteEnabled(const QString &athletesRoot)
{
    for (const McpGrant &grant : mcpLoadAthleteGrants(athletesRoot)) {
        if (grant.enabled) return true;
    }
    return false;
}

QList<McpGrant> mcpLoadAthleteGrants(const QString &athletesRoot)
{
    QList<McpGrant> grants;
    QDir root(athletesRoot);
    const QString rootCanon = root.canonicalPath();
    if (rootCanon.isEmpty() || !root.exists()) return grants;

    const QStringList names = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &name : names) {
        if (!mcpCheckPathToken(name, QString("athlete"), true).isEmpty()) continue;
        QString athleteDir;
        QString error;
        if (!directChild(rootCanon, root.absoluteFilePath(name), athleteDir, error)) continue;
        // Official athletes have config/ and cache/ even before rideDB.json exists.
        if (!QDir(athleteDir + "/config").exists() || !QDir(athleteDir + "/cache").exists()) continue;

        const QString iniPath = athleteDir + "/config/athlete-private.ini";
        QFileInfo iniInfo(iniPath);
        if (iniInfo.exists()) {
            if (iniInfo.isSymLink()) continue;
            const QString iniCanon = iniInfo.canonicalFilePath();
            if (!iniCanon.startsWith(athleteDir + "/")) continue;
        }
        grants.append(mcpGrantFromIni(name, iniPath));
    }
    return grants;
}

bool mcpTokensEqual(const QByteArray &a, const QByteArray &b)
{
    if (a.isEmpty() || b.isEmpty()) return false;
    const int n = qMax(a.size(), b.size());
    unsigned int diff = static_cast<unsigned int>(a.size()) ^ static_cast<unsigned int>(b.size());
    for (int i = 0; i < n; ++i) {
        const unsigned char ca = i < a.size() ? static_cast<unsigned char>(a.at(i)) : 0;
        const unsigned char cb = i < b.size() ? static_cast<unsigned char>(b.at(i)) : 0;
        diff |= static_cast<unsigned int>(ca ^ cb);
    }
    return diff == 0;
}

bool mcpLoopbackBindAddress(const QString &host, QString &normalized)
{
    QString value = host.trimmed();
    if (value.startsWith(QLatin1Char('[')) && value.endsWith(QLatin1Char(']')))
        value = value.mid(1, value.size() - 2);
    if (value.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0) {
        normalized = QString("127.0.0.1");
        return true;
    }
    if (value == QLatin1String("127.0.0.1")) {
        normalized = value;
        return true;
    }
    if (value == QLatin1String("::1") || value == QLatin1String("0:0:0:0:0:0:0:1")) {
        normalized = QString("::1");
        return true;
    }
    normalized.clear();
    return false;
}

bool hostPortAllowed(const QString &portText)
{
    if (portText.isEmpty()) return false;
    bool ok = false;
    const int port = portText.toInt(&ok);
    return ok && port >= 1 && port <= 65535;
}

bool mcpHostHeaderAllowed(const QByteArray &hostHeader)
{
    QString value = QString::fromUtf8(hostHeader).trimmed();
    if (value.isEmpty()) return true;
    if (value.startsWith(QLatin1Char('['))) {
        const int close = value.indexOf(QLatin1Char(']'));
        if (close < 0) return false;
        const QString after = value.mid(close + 1);
        if (!after.isEmpty()) {
            if (!after.startsWith(QLatin1Char(':'))) return false;
            if (!hostPortAllowed(after.mid(1))) return false;
        }
        value = value.left(close + 1);
    } else {
        const int colon = value.lastIndexOf(QLatin1Char(':'));
        if (colon > 0) {
            if (!hostPortAllowed(value.mid(colon + 1))) return false;
            value = value.left(colon);
        }
    }
    QString normalized;
    return mcpLoopbackBindAddress(value, normalized);
}

QString mcpLocalUrl(const QString &iniPath)
{
    // Dedicated MCP listener (mcpserver.ini). Default port 12022 — not the REST API.
    QString host = QString("127.0.0.1");
    int port = 12022;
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

QByteArray mcpLoopbackRefusal(const QString &bindHost)
{
    QString normalized;
    if (mcpLoopbackBindAddress(bindHost, normalized)) return QByteArray();
    return QByteArray("{\"error\":\"mcp requires a loopback listener\"}");
}

McpAuth authorizeBearer(const QList<McpGrant> &grants, const QByteArray &presentedToken)
{
    McpAuth auth;
    auth.anyEnabled = false;
    auth.anyToken = false;
    auth.ambiguous = false;

    QStringList matches;
    for (const McpGrant &grant : grants) {
        if (!grant.enabled || grant.name.isEmpty()) continue;
        auth.anyEnabled = true;
        if (grant.token.isEmpty()) continue;
        auth.anyToken = true;
        if (mcpTokensEqual(grant.token.toUtf8(), presentedToken)) matches.append(grant.name);
    }
    if (matches.size() > 1) auth.ambiguous = true;
    else if (matches.size() == 1) auth.athlete = matches.first();
    return auth;
}

bool windowsReservedFileName(const QString &value)
{
    QString stem = value;
    const int dot = stem.indexOf(QLatin1Char('.'));
    if (dot > 0) stem = stem.left(dot);
    stem = stem.toUpper();
    static const char *const reserved[] = {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
    };
    for (unsigned i = 0; i < sizeof(reserved) / sizeof(reserved[0]); ++i) {
        if (stem == QLatin1String(reserved[i])) return true;
    }
    return false;
}

QString mcpCheckPathToken(const QString &value, const QString &label, bool required)
{
    if (value.isEmpty()) {
        if (required) return QString("%1 is required").arg(label);
        return QString();
    }
    if (label.compare(QLatin1String("token"), Qt::CaseInsensitive) == 0) {
        if (value.size() < 16 || value.size() > 128) return QString("token must be 16 to 128 characters");
        for (int i = 0; i < value.size(); ++i) {
            const ushort u = value.at(i).unicode();
            const bool ok = (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9')
                || value.at(i) == QLatin1Char('.') || value.at(i) == QLatin1Char('_')
                || value.at(i) == QLatin1Char('-') || value.at(i) == QLatin1Char('~');
            if (!ok) return QString("token has an unsupported character");
        }
        return QString();
    }
    if (value == QLatin1String(".") || value == QLatin1String("..") || value.contains(QLatin1String(".."))
        || value.contains(QLatin1Char('/')) || value.contains(QLatin1Char('\\')) || value.contains(QChar(0)))
        return QString("%1 is not a single path segment").arg(label);
    if (value.size() > 128) return QString("%1 is too long").arg(label);
    for (int i = 0; i < value.size(); ++i) {
        if (value.at(i).category() == QChar::Other_Control) return QString("%1 contains a control character").arg(label);
    }
    if (label.compare(QLatin1String("filename"), Qt::CaseInsensitive) == 0) {
        if (value.endsWith(QLatin1Char('.')) || value.endsWith(QLatin1Char(' ')))
            return QString("%1 has a trailing dot or space").arg(label);
        for (int i = 0; i < value.size(); ++i) {
            const QChar c = value.at(i);
            if (c == QLatin1Char('<') || c == QLatin1Char('>') || c == QLatin1Char(':') || c == QLatin1Char('"')
                || c == QLatin1Char('|') || c == QLatin1Char('?') || c == QLatin1Char('*'))
                return QString("%1 contains an unsupported character").arg(label);
        }
        if (windowsReservedFileName(value)) return QString("%1 is a reserved name").arg(label);
    }
    return QString();
}

QStringList mcpReadOnlyToolNames()
{
    QStringList names;
    const QJsonArray catalog = toolCatalog(true);
    for (const QJsonValue &value : catalog)
        names.append(value.toObject().value("name").toString());
    return names;
}

QStringList mcpWriteToolNames()
{
    const QStringList reads = mcpReadOnlyToolNames();
    QStringList names;
    const QJsonArray catalog = toolCatalog(false);
    for (const QJsonValue &value : catalog) {
        const QString name = value.toObject().value("name").toString();
        if (!reads.contains(name)) names.append(name);
    }
    return names;
}

McpToolReply mcpDispatch(const QString &athletesRoot, const QString &athlete, const QString &name,
                         const QJsonObject &arguments, bool readOnly)
{
    if (!knownTool(name)) return errorReply(QString("unknown tool"));
    if (writeTool(name) && readOnly) return errorReply(QString("read only"));

    const QString mismatch = athleteMismatch(athlete, arguments);
    if (!mismatch.isEmpty()) return errorReply(mismatch);

    if (name == QLatin1String("gc_whoami") || name == QLatin1String("gc_list_activities")) {
        const QString extra = unexpectedArgument(arguments, QStringList() << "athlete");
        if (!extra.isEmpty()) return errorReply(extra);
    }

    QString athleteDir;
    QString error;
    if (name != QLatin1String("gc_whoami")) {
        if (!athleteDirectory(athletesRoot, athlete, athleteDir, error)) return errorReply(error);
    } else if (!mcpCheckPathToken(athlete, QString("athlete"), true).isEmpty()) {
        return errorReply(QString("invalid athlete"));
    }

    if (name == QLatin1String("gc_whoami")) {
        QJsonObject payload;
        payload.insert("athlete", athlete);
        payload.insert("readOnly", readOnly);
        return textReply(payload, false);
    }

    if (name == QLatin1String("gc_list_activities")) {
        QDir activities(athleteDir + "/activities");
        QJsonArray rows;
        bool truncated = false;
        if (activities.exists()) {
            const QString base = activities.canonicalPath();
            const QStringList files = activities.entryList(QDir::Files, QDir::Name | QDir::Reversed);
            for (const QString &fileName : files) {
                if (rows.size() >= kMaxListEntries) {
                    truncated = true;
                    break;
                }
                QString canon;
                QString fileError;
                if (!directChild(base, activities.absoluteFilePath(fileName), canon, fileError)) continue;
                QFileInfo info(canon);
                if (!info.isFile()) continue;
                QJsonObject row;
                row.insert("name", fileName);
                row.insert("bytes", static_cast<double>(info.size()));
                rows.append(row);
            }
        }
        QJsonObject payload;
        payload.insert("athlete", athlete);
        payload.insert("activities", rows);
        payload.insert("truncated", truncated);
        return textReply(payload, false);
    }

    if (name == QLatin1String("gc_get_activity")) {
        const QString extra = unexpectedArgument(arguments, QStringList() << "athlete" << "filename");
        if (!extra.isEmpty()) return errorReply(extra);
        QString filename;
        if (!takeString(arguments, "filename", true, filename, error)) return errorReply(error);
        if (!mcpCheckPathToken(filename, QString("filename"), true).isEmpty()) return errorReply(QString("invalid filename"));
        QDir activities(athleteDir + "/activities");
        const QString base = activities.canonicalPath();
        if (base.isEmpty()) return errorReply(QString("not found"));
        QString canon;
        if (!directChild(base, activities.absoluteFilePath(filename), canon, error)) return errorReply(error);
        QString text;
        if (!readCapped(canon, text, error, kMaxActivityBytes)) return errorReply(error);
        QJsonObject payload;
        payload.insert("athlete", athlete);
        payload.insert("filename", filename);
        payload.insert("text", text);
        return textReply(payload, false);
    }

    if (name == QLatin1String("gc_get_zones")) {
        const QString extra = unexpectedArgument(arguments, QStringList() << "athlete" << "type" << "sport");
        if (!extra.isEmpty()) return errorReply(extra);
        QString type;
        QString sport;
        if (!takeString(arguments, "type", true, type, error)) return errorReply(error);
        if (!takeString(arguments, "sport", false, sport, error)) return errorReply(error);
        const QString fileName = zoneFileName(type, sport, error);
        if (fileName.isEmpty()) return errorReply(error);
        QDir config(athleteDir + "/config");
        const QString base = config.canonicalPath();
        if (base.isEmpty()) return errorReply(QString("not found"));
        QString canon;
        if (!directChild(base, config.absoluteFilePath(fileName), canon, error)) return errorReply(error);
        QString text;
        if (!readCapped(canon, text, error)) return errorReply(error);
        QJsonObject payload;
        payload.insert("athlete", athlete);
        payload.insert("file", fileName);
        payload.insert("text", text);
        return textReply(payload, false);
    }

    if (name == QLatin1String("gc_get_measures")) {
        const QString extra = unexpectedArgument(arguments, QStringList() << "athlete" << "group");
        if (!extra.isEmpty()) return errorReply(extra);
        QString group;
        if (!takeString(arguments, "group", false, group, error)) return errorReply(error);
        QDir config(athleteDir + "/config");
        const QString base = config.canonicalPath();
        if (base.isEmpty()) return errorReply(QString("not found"));

        if (group.isEmpty()) {
            QJsonArray groups;
            if (config.exists()) {
                const QStringList files = config.entryList(QStringList() << "*measures.json", QDir::Files, QDir::Name);
                for (const QString &fileName : files) {
                    QString canon;
                    QString fileError;
                    if (!directChild(base, config.absoluteFilePath(fileName), canon, fileError)) continue;
                    groups.append(fileName);
                }
            }
            QJsonObject payload;
            payload.insert("athlete", athlete);
            payload.insert("groups", groups);
            return textReply(payload, false);
        }

        if (group.size() > 32) return errorReply(QString("invalid group"));
        for (int i = 0; i < group.size(); ++i) {
            if (!group.at(i).isLetterOrNumber()) return errorReply(QString("invalid group"));
        }
        const QString fileName = group.toLower() + "measures.json";
        QString canon;
        if (!directChild(base, config.absoluteFilePath(fileName), canon, error)) return errorReply(error);
        QString text;
        if (!readCapped(canon, text, error)) return errorReply(error);
        QJsonObject payload;
        payload.insert("athlete", athlete);
        payload.insert("file", fileName);
        payload.insert("text", text);
        return textReply(payload, false);
    }

    if (writeTool(name)) {
        const bool append = name == QLatin1String("gc_append_snippet");
        const QString extra = unexpectedArgument(arguments, QStringList() << "athlete" << "filename" << "text" << "confirm");
        if (!extra.isEmpty()) return errorReply(extra);
        QString filename;
        QString note;
        if (!takeString(arguments, "filename", true, filename, error)) return errorReply(error);
        if (!takeString(arguments, "text", true, note, error)) return errorReply(error);
        if (!confirmAccepted(arguments, error)) return errorReply(error);
        const QByteArray bytes = note.toUtf8();
        if (static_cast<qint64>(bytes.size()) > kMaxSnippetBytes) return errorReply(QString("snippet is larger than 64 KiB"));
        QString snippetsCanon;
        if (!prepareSnippet(athleteDir, filename, snippetsCanon, error)) return errorReply(error);
        if (!writeSnippetBytes(snippetsCanon, filename, bytes, append, error)) return errorReply(error);
        QJsonObject payload;
        payload.insert("athlete", athlete);
        payload.insert("file", filename);
        payload.insert("path", QString("snippets/") + filename);
        payload.insert("bytes", static_cast<double>(bytes.size()));
        payload.insert("append", append);
        return textReply(payload, false);
    }

    return errorReply(QString("unknown tool"));
}

McpToolReply mcpReadOnly(const QString &athletesRoot, const QString &athlete, const QString &name, const QJsonObject &arguments)
{
    return mcpDispatch(athletesRoot, athlete, name, arguments, true);
}

void handleMcp(const McpInbound &in, const QList<McpGrant> &grants, McpSessionTable &sessions,
               McpToolSink *tools, const QString &serverVersion, McpOutbound &out)
{
    out = McpOutbound();
    out.status = 500;
    out.reason = "Internal Server Error";
    out.echoOrigin = false;
    out.wwwAuthenticate = false;

    if (!originAllowed(in.origin)) {
        QJsonObject body;
        body.insert("error", QString("origin is not allowed"));
        fillJson(out, 403, "Forbidden", body, false);
        return;
    }
    if (!mcpHostHeaderAllowed(in.host)) {
        QJsonObject body;
        body.insert("error", QString("Host must be a loopback address"));
        fillJson(out, 403, "Forbidden", body, false);
        return;
    }
    if (!in.origin.trimmed().isEmpty()) {
        out.echoOrigin = true;
        out.origin = in.origin;
    }

    if (in.method == "OPTIONS") {
        out.status = 204;
        out.reason = "No Content";
        out.allowMethods = "POST, OPTIONS";
        out.allowHeaders = "Authorization, Content-Type, Accept, Mcp-Session-Id, MCP-Protocol-Version";
        out.maxAge = "600";
        return;
    }

    if (in.method != "POST") {
        QJsonObject body;
        body.insert("error", QString("method not allowed"));
        fillJson(out, 405, "Method Not Allowed", body, false);
        out.allowMethods = "POST, OPTIONS";
        return;
    }

    if (!acceptsMcp(in.accept)) {
        QJsonObject body;
        body.insert("error", QString("Accept must include application/json and text/event-stream"));
        fillJson(out, 406, "Not Acceptable", body, false);
        return;
    }
    if (!jsonContentType(in.contentType)) {
        QJsonObject body;
        body.insert("error", QString("Content-Type must be application/json"));
        fillJson(out, 415, "Unsupported Media Type", body, false);
        return;
    }

    bool schemeOk = false;
    const QByteArray presented = bearerToken(in.authorization, schemeOk);
    const McpAuth auth = authorizeBearer(grants, schemeOk ? presented : QByteArray());
    if (!auth.anyEnabled) {
        QJsonObject body;
        body.insert("error", QString("mcp is not enabled for any athlete"));
        fillJson(out, 403, "Forbidden", body, false);
        return;
    }
    if (auth.ambiguous) {
        QJsonObject body;
        body.insert("error", QString("token matches more than one athlete"));
        fillJson(out, 401, "Unauthorized", body, true);
        return;
    }
    if (!schemeOk || auth.athlete.isEmpty()) {
        QJsonObject body;
        body.insert("error", QString("unauthorized"));
        fillJson(out, 401, "Unauthorized", body, true);
        return;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(in.body, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        fillJson(out, 400, "Bad Request", rpcError(QJsonValue(), -32700, QString("parse error")), false);
        return;
    }
    if (document.isArray() || !document.isObject()) {
        fillJson(out, 400, "Bad Request", rpcError(QJsonValue(), -32600, QString("invalid request")), false);
        return;
    }
    const QJsonObject message = document.object();
    if (message.value("jsonrpc").toString() != QLatin1String("2.0") || !message.value("method").isString()) {
        const QJsonValue id = message.contains("id") ? message.value("id") : QJsonValue();
        fillJson(out, 400, "Bad Request", rpcError(id, -32600, QString("invalid request")), false);
        return;
    }
    const QString method = message.value("method").toString();
    const bool notification = !message.contains("id");
    const QJsonValue id = message.contains("id") ? message.value("id") : QJsonValue();
    if (!notification && !(id.isDouble() || id.isString() || id.isNull())) {
        fillJson(out, 400, "Bad Request", rpcError(QJsonValue(), -32600, QString("invalid request")), false);
        return;
    }
    QJsonObject params;
    if (message.contains("params")) {
        if (!message.value("params").isObject()) {
            fillJson(out, 400, "Bad Request", rpcError(notification ? QJsonValue() : id, -32602, QString("invalid params")), false);
            return;
        }
        params = message.value("params").toObject();
    }

    const QString sessionHeader = QString::fromUtf8(in.sessionHeader).trimmed();
    if (method == QLatin1String("initialize")) {
        if (notification) {
            fillJson(out, 400, "Bad Request", rpcError(QJsonValue(), -32600, QString("invalid request")), false);
            return;
        }
        if (!sessionHeader.isEmpty()) {
            QJsonObject body;
            body.insert("error", QString("initialize must not include a session"));
            fillJson(out, 400, "Bad Request", body, false);
            return;
        }
        const QString protocol = params.value("protocolVersion").toString();
        if (!supportedProtocol(protocol)) {
            fillJson(out, 200, "OK", rpcError(id, -32602, QString("unsupported protocol version")), false);
            return;
        }
        const QString sessionId = sessions.issue(auth.athlete, protocol);
        QJsonObject capabilities;
        QJsonObject toolCaps;
        toolCaps.insert("listChanged", false);
        capabilities.insert("tools", toolCaps);
        QJsonObject serverInfo;
        serverInfo.insert("name", QString("GoldenCheetah"));
        serverInfo.insert("version", serverVersion);
        QJsonObject result;
        result.insert("protocolVersion", protocol);
        result.insert("capabilities", capabilities);
        result.insert("serverInfo", serverInfo);
        const bool readOnly = grantIsReadOnly(grants, auth.athlete);
        result.insert("instructions", readOnly
            ? QString("Read-only. The bearer token selects one athlete. Tools cannot read another athlete.")
            : QString("Writes are enabled for this athlete. Write tools require confirm=true and only create snippets/<filename>. Tools cannot touch another athlete."));
        fillJson(out, 200, "OK", rpcResult(id, result), false);
        rememberSession(out, sessionId, protocol);
        return;
    }

    McpSession session;
    if (sessionHeader.isEmpty() || !sessions.lookup(sessionHeader, session) || session.athlete != auth.athlete) {
        QJsonObject body;
        body.insert("error", QString("session not found"));
        fillJson(out, 404, "Not Found", body, false);
        return;
    }
    const QString protocolHeader = QString::fromUtf8(in.protocolHeader).trimmed();
    // MCP-Protocol-Version arrived in 2025-06-18. Clients on 2025-03-26 may omit it.
    const bool protocolOk = protocolHeader == session.protocol
        || (protocolHeader.isEmpty() && session.protocol == QLatin1String("2025-03-26"));
    if (!protocolOk) {
        QJsonObject body;
        body.insert("error", QString("protocol version mismatch"));
        fillJson(out, 400, "Bad Request", body, false);
        return;
    }

    if (notification) {
        out.status = 202;
        out.reason = "Accepted";
        rememberSession(out, sessionHeader, session.protocol);
        return;
    }

    if (method == QLatin1String("ping") || method == QLatin1String("logging/setLevel")) {
        fillJson(out, 200, "OK", rpcResult(id, QJsonObject()), false);
        rememberSession(out, sessionHeader, session.protocol);
        return;
    }

    if (method == QLatin1String("tools/list")) {
        QJsonObject result;
        result.insert("tools", toolCatalog(grantIsReadOnly(grants, auth.athlete)));
        fillJson(out, 200, "OK", rpcResult(id, result), false);
        rememberSession(out, sessionHeader, session.protocol);
        return;
    }

    if (method == QLatin1String("tools/call")) {
        const QString toolName = params.value("name").toString();
        if (!params.value("name").isString() || toolName.isEmpty()) {
            fillJson(out, 200, "OK", rpcError(id, -32602, QString("invalid params")), false);
            rememberSession(out, sessionHeader, session.protocol);
            return;
        }
        QJsonObject arguments;
        if (params.contains("arguments")) {
            if (!params.value("arguments").isObject()) {
                fillJson(out, 200, "OK", rpcError(id, -32602, QString("invalid params")), false);
                rememberSession(out, sessionHeader, session.protocol);
                return;
            }
            arguments = params.value("arguments").toObject();
        }
        const bool readOnly = grantIsReadOnly(grants, auth.athlete);
        McpToolReply reply;
        if (!knownTool(toolName)) reply = errorReply(QString("unknown tool"));
        else if (readOnly && writeTool(toolName)) reply = errorReply(QString("read only"));
        else if (!tools) reply = errorReply(QString("tools are unavailable"));
        else reply = tools->call(auth.athlete, toolName, arguments, readOnly);

        QJsonObject item;
        item.insert("type", QString("text"));
        item.insert("text", reply.text);
        QJsonArray content;
        content.append(item);
        QJsonObject result;
        result.insert("content", content);
        result.insert("isError", reply.isError);
        fillJson(out, 200, "OK", rpcResult(id, result), false);
        rememberSession(out, sessionHeader, session.protocol);
        return;
    }

    fillJson(out, 200, "OK", rpcError(id, -32601, QString("method not found")), false);
    rememberSession(out, sessionHeader, session.protocol);
}
