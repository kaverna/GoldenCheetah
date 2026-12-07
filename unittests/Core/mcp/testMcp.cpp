#include "McpAccess.h"
#include "McpKeys.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

static const char *kTokenA = "0123456789abcdef";
static const char *kTokenB = "fedcba9876543210";

class RecordingSink : public McpToolSink
{
    public:
        QString root;
        int calls;
        QString seenAthlete;
        QString seenName;

        RecordingSink() : calls(0) {}

        McpToolReply call(const QString &athlete, const QString &name, const QJsonObject &arguments)
        {
            ++calls;
            seenAthlete = athlete;
            seenName = name;
            return mcpReadOnly(root, athlete, name, arguments);
        }
};

static McpInbound post(const QByteArray &authorization, const QByteArray &body,
                       const QByteArray &session = QByteArray(), const QByteArray &protocol = QByteArray())
{
    McpInbound in;
    in.method = "POST";
    in.authorization = authorization;
    in.accept = "application/json, text/event-stream";
    in.contentType = "application/json";
    in.body = body;
    in.sessionHeader = session;
    in.protocolHeader = protocol;
    return in;
}

static QByteArray initBody(const char *protocol = "2025-06-18")
{
    return QString("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"%1\",\"capabilities\":{},\"clientInfo\":{\"name\":\"test\",\"version\":\"0\"}}}")
        .arg(protocol).toUtf8();
}

static QJsonObject bodyObject(const McpOutbound &out)
{
    return QJsonDocument::fromJson(out.body).object();
}

class TestMcp : public QObject
{
    Q_OBJECT

    private slots:
        void tokensEqual();
        void pathToken();
        void loopbackBind();
        void grantFile();
        void authorize();
        void loadIgnoresStrayDirectories();
        void symlinksIgnored();
        void authGate();
        void originPolicy();
        void emptyTokenAndBearerCase();
        void protocolAndMediaType();
        void sessionIsBoundToAthlete();
        void pathTraversalAlone();
        void toolsStayOnAuthorizedAthlete();
        void fileAndListLimits();
        void zoneAndMeasureNames();
        void listenerAndLocalUrl();
        void readOnlyCatalog();
};

void TestMcp::tokensEqual()
{
    QVERIFY(!mcpTokensEqual(QByteArray(), QByteArray()));
    QVERIFY(!mcpTokensEqual(QByteArray(kTokenA), QByteArray()));
    QVERIFY(mcpTokensEqual(QByteArray(kTokenA), QByteArray(kTokenA)));
    QVERIFY(!mcpTokensEqual(QByteArray(kTokenA), QByteArray(kTokenB)));
    QVERIFY(!mcpTokensEqual(QByteArray(kTokenA), QByteArray("0123456789abcdee")));
    QVERIFY(!mcpTokensEqual(QByteArray(kTokenA), QByteArray("0123456789abcdef0")));
}

void TestMcp::pathToken()
{
    QCOMPARE(mcpCheckPathToken(QString(), "token", false), QString());
    QVERIFY(!mcpCheckPathToken(QString(), "token", true).isEmpty());
    QVERIFY(!mcpCheckPathToken(QString("short"), "token", true).isEmpty());
    QCOMPARE(mcpCheckPathToken(QString(kTokenA), "token", true), QString());
    QVERIFY(!mcpCheckPathToken(QString("0123456789abcdef token"), "token", true).isEmpty());
    QCOMPARE(mcpCheckPathToken(QString("Ann"), "athlete", true), QString());
    QCOMPARE(mcpCheckPathToken(QString("Ann Rider"), "athlete", true), QString());
    QVERIFY(!mcpCheckPathToken(QString("../Ann"), "athlete", true).isEmpty());
    QVERIFY(!mcpCheckPathToken(QString("Ann/secret"), "filename", true).isEmpty());
    QVERIFY(!mcpCheckPathToken(QString(".."), "filename", true).isEmpty());
}

void TestMcp::loopbackBind()
{
    QString normalized;
    QVERIFY(mcpLoopbackBindAddress("127.0.0.1", normalized));
    QCOMPARE(normalized, QString("127.0.0.1"));
    QVERIFY(mcpLoopbackBindAddress("localhost", normalized));
    QCOMPARE(normalized, QString("127.0.0.1"));
    QVERIFY(mcpLoopbackBindAddress("::1", normalized));
    QCOMPARE(normalized, QString("::1"));
    QVERIFY(mcpLoopbackBindAddress("[::1]", normalized));
    QCOMPARE(normalized, QString("::1"));
    QVERIFY(mcpLoopbackBindAddress("0:0:0:0:0:0:0:1", normalized));
    QCOMPARE(normalized, QString("::1"));
    QVERIFY(mcpLoopbackBindAddress("[0:0:0:0:0:0:0:1]", normalized));
    QCOMPARE(normalized, QString("::1"));
    QVERIFY(mcpLoopbackBindAddress("LOCALHOST", normalized));
    QCOMPARE(normalized, QString("127.0.0.1"));
    QVERIFY(mcpLoopbackBindAddress("LocalHost", normalized));
    QCOMPARE(normalized, QString("127.0.0.1"));
    QVERIFY(!mcpLoopbackBindAddress("0.0.0.0", normalized));
    QVERIFY(normalized.isEmpty());
    QVERIFY(!mcpLoopbackBindAddress(QString(), normalized));
    QVERIFY(!mcpLoopbackBindAddress("192.168.1.20", normalized));
    QVERIFY(!mcpLoopbackBindAddress("::", normalized));
}

void TestMcp::grantFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString iniPath = dir.filePath("athlete-private.ini");
    QSettings ini(iniPath, QSettings::IniFormat);
    ini.setValue(MCP_ATHLETE_ENABLED_KEY, true);
    ini.setValue(MCP_ATHLETE_TOKEN_KEY, QString(kTokenA));
    ini.sync();

    const McpGrant grant = mcpGrantFromIni("Ann", iniPath);
    QCOMPARE(grant.name, QString("Ann"));
    QVERIFY(grant.enabled);
    QCOMPARE(grant.token, QString(kTokenA));

    const McpGrant missing = mcpGrantFromIni("Ann", dir.filePath("missing.ini"));
    QVERIFY(!missing.enabled);
    QVERIFY(missing.token.isEmpty());
}

void TestMcp::authorize()
{
    const McpGrant ann = mcpMakeGrant("Ann", true, kTokenA);
    const McpGrant zoeOff = mcpMakeGrant("Zoe", false, kTokenB);
    QList<McpGrant> grants;
    grants << ann << zoeOff;

    McpAuth auth = authorizeBearer(grants, QByteArray(kTokenA));
    QVERIFY(auth.anyEnabled);
    QVERIFY(auth.anyToken);
    QVERIFY(!auth.ambiguous);
    QCOMPARE(auth.athlete, QString("Ann"));

    auth = authorizeBearer(grants, QByteArray(kTokenB));
    QVERIFY(auth.athlete.isEmpty());

    auth = authorizeBearer(grants, QByteArray("not-a-real-token!"));
    QVERIFY(auth.athlete.isEmpty());

    grants << mcpMakeGrant("Sam", true, kTokenA);
    auth = authorizeBearer(grants, QByteArray(kTokenA));
    QVERIFY(auth.ambiguous);
    QVERIFY(auth.athlete.isEmpty());

    QList<McpGrant> none;
    none << mcpMakeGrant("Ann", false, kTokenA);
    auth = authorizeBearer(none, QByteArray(kTokenA));
    QVERIFY(!auth.anyEnabled);
    QVERIFY(auth.athlete.isEmpty());
}

void TestMcp::loadIgnoresStrayDirectories()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QDir root(dir.path());
    QVERIFY(root.mkpath("Ann/cache"));
    QVERIFY(root.mkpath("Ann/config"));
    QVERIFY(root.mkpath("Notes/config"));
    QFile ride(root.filePath("Ann/cache/rideDB.json"));
    QVERIFY(ride.open(QIODevice::WriteOnly));
    ride.write("{}\n");
    ride.close();

    QSettings ini(root.filePath("Ann/config/athlete-private.ini"), QSettings::IniFormat);
    ini.setValue(MCP_ATHLETE_ENABLED_KEY, true);
    ini.setValue(MCP_ATHLETE_TOKEN_KEY, QString(kTokenA));
    ini.sync();
    QSettings stray(root.filePath("Notes/config/athlete-private.ini"), QSettings::IniFormat);
    stray.setValue(MCP_ATHLETE_ENABLED_KEY, true);
    stray.setValue(MCP_ATHLETE_TOKEN_KEY, QString(kTokenB));
    stray.sync();

    const QList<McpGrant> grants = mcpLoadAthleteGrants(dir.path());
    QCOMPARE(grants.size(), 1);
    QCOMPARE(grants.first().name, QString("Ann"));
    QCOMPARE(grants.first().token, QString(kTokenA));
}

static bool writeBytes(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    return file.write(data) == data.size();
}

void TestMcp::symlinksIgnored()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QDir root(dir.path());
    QVERIFY(root.mkpath("Zoe/cache"));
    QVERIFY(root.mkpath("Zoe/config"));
    QVERIFY(root.mkpath("Ann/cache"));
    QVERIFY(root.mkpath("Ann/config"));
    QVERIFY(writeBytes(root.filePath("Zoe/cache/rideDB.json"), "{}\n"));
    QVERIFY(writeBytes(root.filePath("Ann/cache/rideDB.json"), "{}\n"));
    QVERIFY(writeBytes(root.filePath("Zoe/config/athlete-private.ini"),
                       QByteArray("[mcp]\nenabled=true\ntoken=") + kTokenB + "\n"));
    QVERIFY(writeBytes(root.filePath("Ann/config/backup.ini"),
                       QByteArray("[mcp]\nenabled=true\ntoken=") + kTokenA + "\n"));
    QVERIFY(QFile::link(root.filePath("Ann/config/backup.ini"), root.filePath("Ann/config/athlete-private.ini")));
    QVERIFY(QFile::link(root.filePath("Zoe"), root.filePath("LinkedZoe")));

    const McpGrant fromLink = mcpGrantFromIni("Ann", root.filePath("Ann/config/athlete-private.ini"));
    QVERIFY(!fromLink.enabled);
    QVERIFY(fromLink.token.isEmpty());

    const QList<McpGrant> grants = mcpLoadAthleteGrants(dir.path());
    QCOMPARE(grants.size(), 1);
    QCOMPARE(grants.first().name, QString("Zoe"));
    QCOMPARE(grants.first().token, QString(kTokenB));
}

static QByteArray openSession(const QList<McpGrant> &grants, McpSessionTable &sessions, McpToolSink *sink, const char *token)
{
    McpOutbound out;
    handleMcp(post(QByteArray("Bearer ") + token, initBody()), grants, sessions, sink, "test", out);
    if (out.status != 200) return QByteArray();
    return out.session;
}

void TestMcp::authGate()
{
    QList<McpGrant> grants;
    grants << mcpMakeGrant("Ann", true, kTokenA);
    McpSessionTable sessions;
    RecordingSink sink;

    McpOutbound out;
    handleMcp(post(QByteArray(), initBody()), grants, sessions, &sink, "test", out);
    QCOMPARE(out.status, 401);
    QVERIFY(out.wwwAuthenticate);
    QVERIFY(bodyObject(out).value("error").toString().contains("unauthorized"));
    QVERIFY(!out.body.contains("Ann"));
    QCOMPARE(sink.calls, 0);

    handleMcp(post("Bearer wrong-token-value", initBody()), grants, sessions, &sink, "test", out);
    QCOMPARE(out.status, 401);
    QCOMPARE(sink.calls, 0);

    QList<McpGrant> off;
    off << mcpMakeGrant("Ann", false, kTokenA);
    handleMcp(post(QByteArray("Bearer ") + kTokenA, initBody()), off, sessions, &sink, "test", out);
    QCOMPARE(out.status, 403);
    QVERIFY(bodyObject(out).value("error").toString().contains("not enabled"));

    QList<McpGrant> both;
    both << mcpMakeGrant("Ann", true, kTokenA) << mcpMakeGrant("Zoe", true, kTokenA);
    handleMcp(post(QByteArray("Bearer ") + kTokenA, initBody()), both, sessions, &sink, "test", out);
    QCOMPARE(out.status, 401);
    QVERIFY(bodyObject(out).value("error").toString().contains("more than one"));
    QVERIFY(!out.body.contains("Ann"));
    QVERIFY(!out.body.contains("Zoe"));

    McpInbound evil = post(QByteArray("Bearer ") + kTokenA, initBody());
    evil.origin = "http://evil.example";
    handleMcp(evil, grants, sessions, &sink, "test", out);
    QCOMPARE(out.status, 403);
    QCOMPARE(sink.calls, 0);

    McpInbound options;
    options.method = "OPTIONS";
    options.origin = "http://127.0.0.1:12021";
    handleMcp(options, grants, sessions, &sink, "test", out);
    QCOMPARE(out.status, 204);
    QVERIFY(out.echoOrigin);
    QCOMPARE(out.allowMethods, QByteArray("POST, OPTIONS"));

    McpInbound get;
    get.method = "GET";
    handleMcp(get, grants, sessions, &sink, "test", out);
    QCOMPARE(out.status, 405);
}

void TestMcp::sessionIsBoundToAthlete()
{
    QList<McpGrant> grants;
    grants << mcpMakeGrant("Ann", true, kTokenA) << mcpMakeGrant("Zoe", true, kTokenB);
    McpSessionTable sessions;
    RecordingSink sink;
    const QByteArray session = openSession(grants, sessions, &sink, kTokenA);
    QVERIFY(!session.isEmpty());

    McpOutbound out;
    const QByteArray call = "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"gc_whoami\",\"arguments\":{}}}";
    handleMcp(post(QByteArray("Bearer ") + kTokenB, call, session, "2025-06-18"), grants, sessions, &sink, "test", out);
    QCOMPARE(out.status, 404);
    QCOMPARE(sink.calls, 0);

    handleMcp(post(QByteArray("Bearer ") + kTokenA, call, session, "2025-03-26"), grants, sessions, &sink, "test", out);
    QCOMPARE(out.status, 400);

    handleMcp(post(QByteArray("Bearer ") + kTokenA, call, session, "2025-06-18"), grants, sessions, &sink, "test", out);
    QCOMPARE(out.status, 200);
    QCOMPARE(sink.calls, 1);
    QCOMPARE(sink.seenAthlete, QString("Ann"));
    const QJsonObject result = bodyObject(out).value("result").toObject();
    QVERIFY(!result.value("isError").toBool());
    const QString text = result.value("content").toArray().at(0).toObject().value("text").toString();
    QVERIFY(text.contains("Ann"));
    QVERIFY(!text.contains("Zoe"));

    const QByteArray note = "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}";
    handleMcp(post(QByteArray("Bearer ") + kTokenA, note, session, "2025-06-18"), grants, sessions, &sink, "test", out);
    QCOMPARE(out.status, 202);
    QVERIFY(out.body.isEmpty());
}

void TestMcp::toolsStayOnAuthorizedAthlete()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QDir root(dir.path());
    QVERIFY(root.mkpath("Ann/activities"));
    QVERIFY(root.mkpath("Ann/config"));
    QVERIFY(root.mkpath("Ann/cache"));
    QVERIFY(root.mkpath("Zoe/activities"));
    QVERIFY(root.mkpath("Zoe/cache"));

    QFile ride(root.filePath("Ann/cache/rideDB.json"));
    QVERIFY(ride.open(QIODevice::WriteOnly));
    ride.close();
    QFile zoeRide(root.filePath("Zoe/cache/rideDB.json"));
    QVERIFY(zoeRide.open(QIODevice::WriteOnly));
    zoeRide.close();

    QFile activity(root.filePath("Ann/activities/ride.json"));
    QVERIFY(activity.open(QIODevice::WriteOnly));
    activity.write("{\"ride\":\"ann\"}\n");
    activity.close();
    QFile zoeActivity(root.filePath("Zoe/activities/zoe-only.json"));
    QVERIFY(zoeActivity.open(QIODevice::WriteOnly));
    zoeActivity.write("ZOE-SECRET\n");
    zoeActivity.close();
    QFile zones(root.filePath("Ann/config/power.zones"));
    QVERIFY(zones.open(QIODevice::WriteOnly));
    zones.write("ZONE-DATA\n");
    zones.close();
    QFile measures(root.filePath("Ann/config/bodymeasures.json"));
    QVERIFY(measures.open(QIODevice::WriteOnly));
    measures.write("{\"weight\":1}\n");
    measures.close();
    QFile ini(root.filePath("Ann/config/athlete-private.ini"));
    QVERIFY(ini.open(QIODevice::WriteOnly));
    ini.write("[mcp]\nenabled=true\ntoken=");
    ini.write(kTokenA);
    ini.write("\nPRIVATE-MARKER\n");
    ini.close();
    QVERIFY(QFile::link(QString("../config/athlete-private.ini"), root.filePath("Ann/activities/evil.json")));

    QList<McpGrant> grants = mcpLoadAthleteGrants(dir.path());
    QCOMPARE(grants.size(), 2);

    McpSessionTable sessions;
    RecordingSink sink;
    sink.root = dir.path();
    const QByteArray session = openSession(grants, sessions, &sink, kTokenA);
    QVERIFY(!session.isEmpty());

    McpOutbound out;
    QByteArray call = "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"gc_get_activity\",\"arguments\":{\"filename\":\"../config/athlete-private.ini\",\"athlete\":\"Zoe\"}}}";
    handleMcp(post(QByteArray("Bearer ") + kTokenA, call, session, "2025-06-18"), grants, sessions, &sink, "test", out);
    QCOMPARE(out.status, 200);
    QVERIFY(bodyObject(out).value("result").toObject().value("isError").toBool());
    QVERIFY(!out.body.contains("PRIVATE-MARKER"));
    QVERIFY(!out.body.contains("ZOE-SECRET"));
    QCOMPARE(sink.seenAthlete, QString("Ann"));

    call = "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"gc_get_activity\",\"arguments\":{\"filename\":\"evil.json\"}}}";
    handleMcp(post(QByteArray("Bearer ") + kTokenA, call, session, "2025-06-18"), grants, sessions, &sink, "test", out);
    QVERIFY(bodyObject(out).value("result").toObject().value("isError").toBool());
    QVERIFY(!out.body.contains("PRIVATE-MARKER"));

    call = "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/call\",\"params\":{\"name\":\"gc_get_activity\",\"arguments\":{\"filename\":\"ride.json\"}}}";
    handleMcp(post(QByteArray("Bearer ") + kTokenA, call, session, "2025-06-18"), grants, sessions, &sink, "test", out);
    QVERIFY(!bodyObject(out).value("result").toObject().value("isError").toBool());
    QVERIFY(out.body.contains("ann"));
    QVERIFY(!out.body.contains("ZOE-SECRET"));

    call = "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"tools/call\",\"params\":{\"name\":\"gc_list_activities\",\"arguments\":{}}}";
    handleMcp(post(QByteArray("Bearer ") + kTokenA, call, session, "2025-06-18"), grants, sessions, &sink, "test", out);
    QVERIFY(out.body.contains("ride.json"));
    QVERIFY(!out.body.contains("zoe-only.json"));
    QVERIFY(!out.body.contains("evil.json"));

    call = "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/call\",\"params\":{\"name\":\"gc_get_zones\",\"arguments\":{\"type\":\"power\"}}}";
    handleMcp(post(QByteArray("Bearer ") + kTokenA, call, session, "2025-06-18"), grants, sessions, &sink, "test", out);
    QVERIFY(out.body.contains("ZONE-DATA"));

    call = "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"tools/call\",\"params\":{\"name\":\"gc_get_measures\",\"arguments\":{\"group\":\"Body\"}}}";
    handleMcp(post(QByteArray("Bearer ") + kTokenA, call, session, "2025-06-18"), grants, sessions, &sink, "test", out);
    QVERIFY(out.body.contains("weight"));

    call = "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"tools/call\",\"params\":{\"name\":\"gc_save_workout\",\"arguments\":{\"confirm\":true}}}";
    const int callsBefore = sink.calls;
    handleMcp(post(QByteArray("Bearer ") + kTokenA, call, session, "2025-06-18"), grants, sessions, &sink, "test", out);
    QCOMPARE(sink.calls, callsBefore);
    QVERIFY(bodyObject(out).value("result").toObject().value("isError").toBool());
}

void TestMcp::originPolicy()
{
    QList<McpGrant> grants;
    grants << mcpMakeGrant("Ann", true, kTokenA);
    RecordingSink sink;
    McpOutbound out;

    const char *allowed[] = {
        "http://localhost",
        "http://localhost:12021",
        "https://127.0.0.1",
        "http://[::1]:12021",
        "https://[::1]/mcp",
        "HTTP://LOCALHOST:12021"
    };
    for (unsigned i = 0; i < sizeof(allowed) / sizeof(allowed[0]); ++i) {
        McpSessionTable sessions;
        McpInbound in = post(QByteArray("Bearer ") + kTokenA, initBody());
        in.origin = allowed[i];
        handleMcp(in, grants, sessions, &sink, "test", out);
        if (out.status != 200)
            QFAIL(qPrintable(QString("origin %1 status %2").arg(allowed[i]).arg(out.status)));
        QVERIFY(!out.session.isEmpty());
    }

    const char *denied[] = {
        "file://localhost/etc/passwd",
        "ftp://127.0.0.1/",
        "ws://127.0.0.1/mcp",
        "http://evil.example",
        "http://127.0.0.1.evil.example"
    };
    for (unsigned i = 0; i < sizeof(denied) / sizeof(denied[0]); ++i) {
        McpSessionTable sessions;
        McpInbound in = post(QByteArray("Bearer ") + kTokenA, initBody());
        in.origin = denied[i];
        handleMcp(in, grants, sessions, &sink, "test", out);
        if (out.status != 403)
            QFAIL(qPrintable(QString("origin %1 status %2").arg(denied[i]).arg(out.status)));
        QVERIFY(out.body.contains("origin is not allowed"));
        QVERIFY(!out.body.contains("Ann"));
        QCOMPARE(sink.calls, 0);
    }
}

void TestMcp::emptyTokenAndBearerCase()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString iniPath = dir.filePath("athlete-private.ini");
    QSettings ini(iniPath, QSettings::IniFormat);
    ini.setValue(MCP_ATHLETE_ENABLED_KEY, true);
    ini.setValue(MCP_ATHLETE_TOKEN_KEY, QString());
    ini.sync();
    const McpGrant blank = mcpGrantFromIni("Ann", iniPath);
    QVERIFY(blank.enabled);
    QVERIFY(blank.token.isEmpty());

    QCOMPARE(mcpMakeGrant("Ann", true, "   ").token, QString());

    QList<McpGrant> empty;
    empty << mcpMakeGrant("Ann", true, QString());
    McpAuth auth = authorizeBearer(empty, QByteArray(kTokenA));
    QVERIFY(auth.anyEnabled);
    QVERIFY(!auth.anyToken);
    QVERIFY(auth.athlete.isEmpty());
    auth = authorizeBearer(empty, QByteArray());
    QVERIFY(auth.athlete.isEmpty());

    McpSessionTable sessions;
    RecordingSink sink;
    McpOutbound out;
    handleMcp(post(QByteArray("Bearer ") + kTokenA, initBody()), empty, sessions, &sink, "test", out);
    QCOMPARE(out.status, 401);
    QVERIFY(bodyObject(out).value("error").toString().contains("unauthorized"));
    QVERIFY(!out.body.contains("Ann"));
    QCOMPARE(sink.calls, 0);

    handleMcp(post("Bearer ", initBody()), empty, sessions, &sink, "test", out);
    QCOMPARE(out.status, 401);

    QList<McpGrant> real;
    real << mcpMakeGrant("Ann", true, kTokenA);
    handleMcp(post(QByteArray("BEARER ") + kTokenA, initBody()), real, sessions, &sink, "test", out);
    QCOMPARE(out.status, 200);
    QVERIFY(!out.session.isEmpty());

    McpSessionTable mixed;
    handleMcp(post(QByteArray("bEaReR ") + kTokenA, initBody()), real, mixed, &sink, "test", out);
    QCOMPARE(out.status, 200);

    McpSessionTable basic;
    handleMcp(post(QByteArray("Basic ") + kTokenA, initBody()), real, basic, &sink, "test", out);
    QCOMPARE(out.status, 401);
    QVERIFY(!out.body.contains("Ann"));

    McpSessionTable upper;
    handleMcp(post(QByteArray("Bearer 0123456789ABCDEF"), initBody()), real, upper, &sink, "test", out);
    QCOMPARE(out.status, 401);
}

void TestMcp::protocolAndMediaType()
{
    QList<McpGrant> grants;
    grants << mcpMakeGrant("Ann", true, kTokenA);
    McpSessionTable sessions;
    RecordingSink sink;
    const QByteArray session = openSession(grants, sessions, &sink, kTokenA);
    QVERIFY(!session.isEmpty());

    McpOutbound out;
    handleMcp(post(QByteArray("Bearer ") + kTokenA, initBody(), session, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    QCOMPARE(out.status, 400);
    QVERIFY(out.body.contains("initialize must not include a session"));

    const QByteArray list = "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}";
    handleMcp(post(QByteArray("Bearer ") + kTokenA, list, session, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    QCOMPARE(out.status, 200);

    McpSessionTable fresh;
    handleMcp(post(QByteArray("Bearer ") + kTokenA, initBody("1999-01-01")), grants, fresh, &sink, "test", out);
    QCOMPARE(out.status, 200);
    QVERIFY(out.session.isEmpty());
    const QJsonObject error = bodyObject(out).value("error").toObject();
    QCOMPARE(error.value("code").toInt(), -32602);
    QVERIFY(error.value("message").toString().contains("unsupported protocol"));
    QVERIFY(!out.body.contains("Ann"));

    McpInbound acceptJson = post(QByteArray("Bearer ") + kTokenA, initBody());
    acceptJson.accept = "application/json";
    handleMcp(acceptJson, grants, fresh, &sink, "test", out);
    QCOMPARE(out.status, 406);
    QVERIFY(out.body.contains("Accept"));

    McpInbound acceptSse = post(QByteArray("Bearer ") + kTokenA, initBody());
    acceptSse.accept = "text/event-stream";
    handleMcp(acceptSse, grants, fresh, &sink, "test", out);
    QCOMPARE(out.status, 406);

    McpInbound plain = post(QByteArray("Bearer ") + kTokenA, initBody());
    plain.contentType = "text/plain";
    handleMcp(plain, grants, fresh, &sink, "test", out);
    QCOMPARE(out.status, 415);
    QVERIFY(out.body.contains("Content-Type"));
    QVERIFY(!out.body.contains("Ann"));

    McpInbound charset = post(QByteArray("Bearer ") + kTokenA, initBody());
    charset.contentType = "application/json; charset=utf-8";
    handleMcp(charset, grants, fresh, &sink, "test", out);
    QCOMPARE(out.status, 200);
    QVERIFY(!out.session.isEmpty());
}

void TestMcp::pathTraversalAlone()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QDir root(dir.path());
    QVERIFY(root.mkpath("Ann/activities"));
    QVERIFY(root.mkpath("Ann/config"));
    QVERIFY(writeBytes(root.filePath("Ann/activities/ride.json"), "ANN-RIDE\n"));
    QVERIFY(writeBytes(root.filePath("Ann/config/athlete-private.ini"), "PRIVATE-MARKER\n"));

    const char *names[] = {
        "..",
        "../config/athlete-private.ini",
        "..\\config\\athlete-private.ini",
        "foo/bar",
        "ride.json/../ride.json"
    };
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        QJsonObject arguments;
        arguments.insert("filename", QString(names[i]));
        const McpToolReply reply = mcpReadOnly(dir.path(), "Ann", "gc_get_activity", arguments);
        QVERIFY(reply.isError);
        QVERIFY(!reply.text.contains("PRIVATE-MARKER"));
        QVERIFY(!reply.text.contains("ANN-RIDE"));
        const QString error = QJsonDocument::fromJson(reply.text.toUtf8()).object().value("error").toString();
        QVERIFY2(error.contains("invalid filename"), qPrintable(error));
        QVERIFY(!error.contains("different athlete"));
    }

    QJsonObject ok;
    ok.insert("filename", QString("ride.json"));
    const McpToolReply ride = mcpReadOnly(dir.path(), "Ann", "gc_get_activity", ok);
    QVERIFY(!ride.isError);
    QVERIFY(ride.text.contains("ANN-RIDE"));
    QVERIFY(!ride.text.contains("PRIVATE-MARKER"));
}

static QJsonObject toolPayload(const McpToolReply &reply)
{
    return QJsonDocument::fromJson(reply.text.toUtf8()).object();
}

void TestMcp::fileAndListLimits()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QDir root(dir.path());
    QVERIFY(root.mkpath("Ann/activities"));
    QVERIFY(root.mkpath("Ann/config"));
    QVERIFY(writeBytes(root.filePath("Ann/activities/exact.json"), QByteArray(1024 * 1024, 'A')));
    QByteArray over(1024 * 1024 + 1, 'B');
    over.replace(0, 16, "SECRET-OVERSIZED");
    QVERIFY(writeBytes(root.filePath("Ann/activities/over.json"), over));
    QVERIFY(writeBytes(root.filePath("Ann/config/power.zones"), over));

    QJsonObject exactArgs;
    exactArgs.insert("filename", QString("exact.json"));
    const McpToolReply exact = mcpReadOnly(dir.path(), "Ann", "gc_get_activity", exactArgs);
    QVERIFY(!exact.isError);
    QCOMPARE(toolPayload(exact).value("text").toString().size(), 1024 * 1024);

    QJsonObject overArgs;
    overArgs.insert("filename", QString("over.json"));
    const McpToolReply tooBig = mcpReadOnly(dir.path(), "Ann", "gc_get_activity", overArgs);
    QVERIFY(tooBig.isError);
    QVERIFY(tooBig.text.contains("1 MiB"));
    QVERIFY(!tooBig.text.contains("SECRET-OVERSIZED"));

    QJsonObject zoneArgs;
    zoneArgs.insert("type", QString("power"));
    const McpToolReply zone = mcpReadOnly(dir.path(), "Ann", "gc_get_zones", zoneArgs);
    QVERIFY(zone.isError);
    QVERIFY(zone.text.contains("1 MiB"));
    QVERIFY(!zone.text.contains("SECRET-OVERSIZED"));

    QJsonObject listArgs;
    const McpToolReply listed = mcpReadOnly(dir.path(), "Ann", "gc_list_activities", listArgs);
    QVERIFY(!listed.isError);
    const QJsonObject listedObject = toolPayload(listed);
    QCOMPARE(listedObject.value("activities").toArray().size(), 2);
    QVERIFY(!listedObject.value("truncated").toBool());

    QTemporaryDir manyDir;
    QVERIFY(manyDir.isValid());
    QDir manyRoot(manyDir.path());
    QVERIFY(manyRoot.mkpath("Ann/activities"));
    for (int i = 0; i < 5000; ++i) {
        const QString name = QString("a%1.json").arg(i, 4, 10, QLatin1Char('0'));
        QVERIFY2(writeBytes(manyRoot.filePath("Ann/activities/" + name), "{}\n"), qPrintable(name));
    }
    const McpToolReply full = mcpReadOnly(manyDir.path(), "Ann", "gc_list_activities", QJsonObject());
    QVERIFY(!full.isError);
    const QJsonObject fullObject = toolPayload(full);
    QCOMPARE(fullObject.value("activities").toArray().size(), 5000);
    QVERIFY(!fullObject.value("truncated").toBool());

    QVERIFY(writeBytes(manyRoot.filePath("Ann/activities/a5000.json"), "{}\n"));
    const McpToolReply capped = mcpReadOnly(manyDir.path(), "Ann", "gc_list_activities", QJsonObject());
    QVERIFY(!capped.isError);
    const QJsonObject cappedObject = toolPayload(capped);
    const QJsonArray rows = cappedObject.value("activities").toArray();
    QCOMPARE(rows.size(), 5000);
    QVERIFY(cappedObject.value("truncated").toBool());
    QCOMPARE(rows.first().toObject().value("name").toString(), QString("a0000.json"));
    QCOMPARE(rows.last().toObject().value("name").toString(), QString("a4999.json"));
}

void TestMcp::zoneAndMeasureNames()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QDir root(dir.path());
    QVERIFY(root.mkpath("Ann/config"));
    QVERIFY(writeBytes(root.filePath("Ann/config/power.zones"), "POWER\n"));
    QVERIFY(writeBytes(root.filePath("Ann/config/hr.zones"), "HR\n"));
    QVERIFY(writeBytes(root.filePath("Ann/config/run-pace.zones"), "PACE\n"));
    QVERIFY(writeBytes(root.filePath("Ann/config/swim-pace.zones"), "SWIM\n"));
    QVERIFY(writeBytes(root.filePath("Ann/config/run-power.zones"), "RUN-POWER\n"));
    QVERIFY(writeBytes(root.filePath("Ann/config/run-hr.zones"), "RUN-HR\n"));
    QVERIFY(writeBytes(root.filePath("Ann/config/bodymeasures.json"), "BODY\n"));
    QVERIFY(writeBytes(root.filePath("Ann/config/hrvmeasures.json"), "HRV\n"));
    QVERIFY(writeBytes(root.filePath("Ann/config/../secret-zones"), "SECRET-ZONES\n"));

    struct Case {
        const char *type;
        const char *sport;
        const char *file;
        const char *marker;
    };
    const Case ok[] = {
        { "power", "", "power.zones", "POWER" },
        { "power", "Bike", "power.zones", "POWER" },
        { "power", "bike", "power.zones", "POWER" },
        { "hr", "", "hr.zones", "HR" },
        { "hr", "Run", "run-hr.zones", "RUN-HR" },
        { "pace", "", "run-pace.zones", "PACE" },
        { "pace", "Run", "run-pace.zones", "PACE" },
        { "swimpace", "", "swim-pace.zones", "SWIM" },
        { "swimpace", "Swim", "swim-pace.zones", "SWIM" },
        { "power", "Run", "run-power.zones", "RUN-POWER" }
    };
    for (unsigned i = 0; i < sizeof(ok) / sizeof(ok[0]); ++i) {
        QJsonObject arguments;
        arguments.insert("type", QString(ok[i].type));
        if (ok[i].sport[0] != '\0') arguments.insert("sport", QString(ok[i].sport));
        const McpToolReply reply = mcpReadOnly(dir.path(), "Ann", "gc_get_zones", arguments);
        const QJsonObject payload = toolPayload(reply);
        if (reply.isError)
            QFAIL(qPrintable(QString("%1 %2: %3").arg(ok[i].type, ok[i].sport, reply.text)));
        QCOMPARE(payload.value("file").toString(), QString(ok[i].file));
        QVERIFY(payload.value("text").toString().contains(ok[i].marker));
    }

    const char *badSports[] = { "../Bike", "..", "Run/Bike", "Run.Bike", "Run Bike", "bike/../run" };
    for (unsigned i = 0; i < sizeof(badSports) / sizeof(badSports[0]); ++i) {
        QJsonObject arguments;
        arguments.insert("type", QString("power"));
        arguments.insert("sport", QString(badSports[i]));
        const McpToolReply reply = mcpReadOnly(dir.path(), "Ann", "gc_get_zones", arguments);
        QVERIFY(reply.isError);
        QVERIFY(reply.text.contains("invalid sport"));
        QVERIFY(!reply.text.contains("POWER"));
        QVERIFY(!reply.text.contains("SECRET-ZONES"));
        QVERIFY(!reply.text.contains("RUN-POWER"));
    }

    QJsonObject paceBike;
    paceBike.insert("type", QString("pace"));
    paceBike.insert("sport", QString("Bike"));
    const McpToolReply pace = mcpReadOnly(dir.path(), "Ann", "gc_get_zones", paceBike);
    QVERIFY(pace.isError);
    QVERIFY(pace.text.contains("run-pace.zones"));
    QVERIFY(!pace.text.contains("PACE"));

    QJsonObject body;
    body.insert("group", QString("Body"));
    const McpToolReply bodyReply = mcpReadOnly(dir.path(), "Ann", "gc_get_measures", body);
    QVERIFY(!bodyReply.isError);
    QVERIFY(toolPayload(bodyReply).value("text").toString().contains("BODY"));

    QJsonObject hrv;
    hrv.insert("group", QString("Hrv"));
    const McpToolReply hrvReply = mcpReadOnly(dir.path(), "Ann", "gc_get_measures", hrv);
    QVERIFY(!hrvReply.isError);
    QCOMPARE(toolPayload(hrvReply).value("file").toString(), QString("hrvmeasures.json"));

    const char *badGroups[] = { "../Body", "..", "Body/Hrv", "Bad Group", "body.measures" };
    for (unsigned i = 0; i < sizeof(badGroups) / sizeof(badGroups[0]); ++i) {
        QJsonObject arguments;
        arguments.insert("group", QString(badGroups[i]));
        const McpToolReply reply = mcpReadOnly(dir.path(), "Ann", "gc_get_measures", arguments);
        QVERIFY2(reply.isError, badGroups[i]);
        QVERIFY(reply.text.contains("invalid group"));
        QVERIFY(!reply.text.contains("BODY"));
        QVERIFY(!reply.text.contains("SECRET-ZONES"));
    }

    QJsonObject tooLong;
    tooLong.insert("group", QString(33, QLatin1Char('A')));
    const McpToolReply longGroup = mcpReadOnly(dir.path(), "Ann", "gc_get_measures", tooLong);
    QVERIFY(longGroup.isError);
    QVERIFY(longGroup.text.contains("invalid group"));

    const McpToolReply groups = mcpReadOnly(dir.path(), "Ann", "gc_get_measures", QJsonObject());
    QVERIFY(!groups.isError);
    QVERIFY(groups.text.contains("bodymeasures.json"));
    QVERIFY(groups.text.contains("hrvmeasures.json"));
    QVERIFY(!groups.text.contains("SECRET-ZONES"));
}

static bool writeIniFile(const QString &path, const char *contents)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    const QByteArray data(contents);
    return file.write(data) == data.size();
}

void TestMcp::listenerAndLocalUrl()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QCOMPARE(mcpLocalUrl(dir.filePath("missing.ini")), QString("http://127.0.0.1:12021/mcp"));

    const QString loopback = dir.filePath("loopback.ini");
    QVERIFY(writeIniFile(loopback, "host=127.0.0.1\nport=12021\n"));
    QCOMPARE(mcpLocalUrl(loopback), QString("http://127.0.0.1:12021/mcp"));

    const QString localName = dir.filePath("localname.ini");
    QVERIFY(writeIniFile(localName, "host=localhost\nport=9\n"));
    QCOMPARE(mcpLocalUrl(localName), QString("http://127.0.0.1:9/mcp"));

    const QString folded = dir.filePath("folded.ini");
    QVERIFY(writeIniFile(folded, "host=LOCALHOST\nport=12021\n"));
    QCOMPARE(mcpLocalUrl(folded), QString("http://127.0.0.1:12021/mcp"));

    const QString v6 = dir.filePath("v6.ini");
    QVERIFY(writeIniFile(v6, "host=::1\nport=12021\n"));
    QCOMPARE(mcpLocalUrl(v6), QString("http://[::1]:12021/mcp"));

    const QString v6brackets = dir.filePath("v6brackets.ini");
    QVERIFY(writeIniFile(v6brackets, "host=[::1]\nport=12021\n"));
    QCOMPARE(mcpLocalUrl(v6brackets), QString("http://[::1]:12021/mcp"));

    const QString expanded = dir.filePath("expanded.ini");
    QVERIFY(writeIniFile(expanded, "host=0:0:0:0:0:0:0:1\nport=12021\n"));
    QCOMPARE(mcpLocalUrl(expanded), QString("http://[::1]:12021/mcp"));

    const QString any = dir.filePath("any.ini");
    QVERIFY(writeIniFile(any, "host=0.0.0.0\nport=12021\n"));
    QCOMPARE(mcpLocalUrl(any), QString());

    const QString lan = dir.filePath("lan.ini");
    QVERIFY(writeIniFile(lan, "host=192.168.1.20\nport=12021\n"));
    QCOMPARE(mcpLocalUrl(lan), QString());

    const QString emptyHost = dir.filePath("empty-host.ini");
    QVERIFY(writeIniFile(emptyHost, "host=\nport=12021\n"));
    QCOMPARE(mcpLocalUrl(emptyHost), QString());

    const QString badPort = dir.filePath("bad-port.ini");
    QVERIFY(writeIniFile(badPort, "host=127.0.0.1\nport=65536\n"));
    QCOMPARE(mcpLocalUrl(badPort), QString());

    const QString zeroPort = dir.filePath("zero-port.ini");
    QVERIFY(writeIniFile(zeroPort, "host=127.0.0.1\nport=0\n"));
    QCOMPARE(mcpLocalUrl(zeroPort), QString());

    QCOMPARE(mcpLoopbackRefusal(QString("0.0.0.0")),
             QByteArray("{\"error\":\"mcp requires a loopback listener\"}"));
    QCOMPARE(mcpLoopbackRefusal(QString("192.168.1.20")),
             QByteArray("{\"error\":\"mcp requires a loopback listener\"}"));
    QCOMPARE(mcpLoopbackRefusal(QString()),
             QByteArray("{\"error\":\"mcp requires a loopback listener\"}"));
    QVERIFY(mcpLoopbackRefusal(QString("127.0.0.1")).isEmpty());
    QVERIFY(mcpLoopbackRefusal(QString("localhost")).isEmpty());
    QVERIFY(mcpLoopbackRefusal(QString("LOCALHOST")).isEmpty());
    QVERIFY(mcpLoopbackRefusal(QString("::1")).isEmpty());
    QVERIFY(mcpLoopbackRefusal(QString("[::1]")).isEmpty());
    QVERIFY(mcpLoopbackRefusal(QString("0:0:0:0:0:0:0:1")).isEmpty());
}

void TestMcp::readOnlyCatalog()
{
    const QStringList names = mcpReadOnlyToolNames();
    QCOMPARE(names.size(), 5);
    QVERIFY(names.contains("gc_whoami"));
    QVERIFY(names.contains("gc_list_activities"));
    QVERIFY(names.contains("gc_get_activity"));
    QVERIFY(names.contains("gc_get_zones"));
    QVERIFY(names.contains("gc_get_measures"));
    QVERIFY(!names.contains("gc_save_workout"));
    QVERIFY(!names.contains("gc_create_workout_draft"));
    QVERIFY(!names.contains("gc_delete_workout"));

    QList<McpGrant> grants;
    grants << mcpMakeGrant("Ann", true, kTokenA);
    McpSessionTable sessions;
    RecordingSink sink;
    const QByteArray session = openSession(grants, sessions, &sink, kTokenA);
    McpOutbound out;
    handleMcp(post(QByteArray("Bearer ") + kTokenA,
                   "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}",
                   session, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    const QJsonArray tools = bodyObject(out).value("result").toObject().value("tools").toArray();
    QCOMPARE(tools.size(), 5);
    for (const QJsonValue &tool : tools) {
        QVERIFY(tool.toObject().value("annotations").toObject().value("readOnlyHint").toBool());
        QVERIFY(!tool.toObject().value("annotations").toObject().value("destructiveHint").toBool());
    }
}

QTEST_GUILESS_MAIN(TestMcp)
#include "testMcp.moc"
