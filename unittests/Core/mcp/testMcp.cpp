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
        void authGate();
        void sessionIsBoundToAthlete();
        void toolsStayOnAuthorizedAthlete();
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
