#include "McpAccess.h"
#include "McpKeys.h"
#include "McpService.h"

#include <QAbstractSocket>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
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
        bool readOnly;

        RecordingSink() : calls(0), readOnly(true) {}

        McpToolReply call(const QString &athlete, const QString &name, const QJsonObject &arguments, bool grantReadOnly)
        {
            ++calls;
            seenAthlete = athlete;
            seenName = name;
            readOnly = grantReadOnly;
            return mcpDispatch(root, athlete, name, arguments, grantReadOnly);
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
        void hostHeader();
        void grantFile();
        void authorize();
        void anyAthleteEnabled();
        void loadIgnoresStrayDirectories();
        void symlinksIgnored();
        void authGate();
        void originPolicy();
        void emptyTokenAndBearerCase();
        void protocolAndMediaType();
        void sessionIsBoundToAthlete();
        void sessionLimitPerAthlete();
        void pathTraversalAlone();
        void toolsStayOnAuthorizedAthlete();
        void fileAndListLimits();
        void zoneAndMeasureNames();
        void listenerAndLocalUrl();
        void readOnlyCatalog();
        void defaultReadOnly();
        void readOnlyBlocksWriteTools();
        void writeToolsListedWhenUnlocked();
        void writeSnippetConfirmAndScope();
        void jsonArrayIsInvalidRequest();
        void httpListenerIntegration();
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
    QVERIFY(!mcpCheckPathToken(QString("note.md:hidden"), "filename", true).isEmpty());
    QVERIFY(!mcpCheckPathToken(QString("CON"), "filename", true).isEmpty());
    QVERIFY(!mcpCheckPathToken(QString("nul.txt"), "filename", true).isEmpty());
    QVERIFY(!mcpCheckPathToken(QString("CON.backup.md"), "filename", true).isEmpty());
    QVERIFY(!mcpCheckPathToken(QString("NUL.tar.gz"), "filename", true).isEmpty());
    QVERIFY(!mcpCheckPathToken(QString("bad|name.md"), "filename", true).isEmpty());
    QVERIFY(!mcpCheckPathToken(QString("trailing."), "filename", true).isEmpty());
    QCOMPARE(mcpCheckPathToken(QString("agent.md"), "filename", true), QString());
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

void TestMcp::hostHeader()
{
    QVERIFY(mcpHostHeaderAllowed(QByteArray()));
    QVERIFY(mcpHostHeaderAllowed(QByteArray("127.0.0.1")));
    QVERIFY(mcpHostHeaderAllowed(QByteArray("127.0.0.1:12022")));
    QVERIFY(mcpHostHeaderAllowed(QByteArray("localhost")));
    QVERIFY(mcpHostHeaderAllowed(QByteArray("LOCALHOST:12022")));
    QVERIFY(mcpHostHeaderAllowed(QByteArray("[::1]")));
    QVERIFY(mcpHostHeaderAllowed(QByteArray("[::1]:12022")));
    QVERIFY(!mcpHostHeaderAllowed(QByteArray("evil.example")));
    QVERIFY(!mcpHostHeaderAllowed(QByteArray("evil.example:12022")));
    QVERIFY(!mcpHostHeaderAllowed(QByteArray("192.168.1.20:12022")));
    QVERIFY(!mcpHostHeaderAllowed(QByteArray("[::1]evil.com")));
    QVERIFY(!mcpHostHeaderAllowed(QByteArray("[::1]:abc")));
    QVERIFY(!mcpHostHeaderAllowed(QByteArray("127.0.0.1:-1")));
    QVERIFY(!mcpHostHeaderAllowed(QByteArray("127.0.0.1:99999")));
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
    QVERIFY(grant.readOnly);

    const McpGrant missing = mcpGrantFromIni("Ann", dir.filePath("missing.ini"));
    QVERIFY(!missing.enabled);
    QVERIFY(missing.token.isEmpty());
    QVERIFY(missing.readOnly);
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

void TestMcp::anyAthleteEnabled()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QDir root(dir.path());
    QVERIFY(root.mkpath("Ann/cache"));
    QVERIFY(root.mkpath("Ann/config"));
    // New athletes may not have rideDB.json yet.
    QVERIFY(!mcpAnyAthleteEnabled(dir.path()));

    QVERIFY(writeBytes(root.filePath("Ann/config/athlete-private.ini"),
                       QByteArray("[mcp]\nenabled=false\ntoken=") + kTokenA + "\n"));
    QVERIFY(!mcpAnyAthleteEnabled(dir.path()));

    QVERIFY(writeBytes(root.filePath("Ann/config/athlete-private.ini"),
                       QByteArray("[mcp]\nenabled=true\ntoken=") + kTokenA + "\n"));
    QVERIFY(mcpAnyAthleteEnabled(dir.path()));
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

    McpInbound badHost = post(QByteArray("Bearer ") + kTokenA, initBody());
    badHost.host = "evil.example:12022";
    handleMcp(badHost, grants, sessions, &sink, "test", out);
    QCOMPARE(out.status, 403);
    QVERIFY(out.body.contains("Host must be a loopback address"));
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

void TestMcp::sessionLimitPerAthlete()
{
    QList<McpGrant> grants;
    grants << mcpMakeGrant("Ann", true, kTokenA) << mcpMakeGrant("Zoe", true, kTokenB);
    McpSessionTable sessions;
    RecordingSink sink;

    QByteArray firstAnn;
    for (int i = 0; i < 33; ++i) {
        McpOutbound out;
        handleMcp(post(QByteArray("Bearer ") + kTokenA, initBody()), grants, sessions, &sink, "test", out);
        QCOMPARE(out.status, 200);
        QVERIFY(!out.session.isEmpty());
        if (i == 0) firstAnn = out.session;
    }
    QCOMPARE(sessions.countForAthlete(QString("Ann")), 32);
    QVERIFY(sessions.countForAthlete(QString("Ann")) <= 32);

    McpOutbound zoeOut;
    handleMcp(post(QByteArray("Bearer ") + kTokenB, initBody()), grants, sessions, &sink, "test", zoeOut);
    QCOMPARE(zoeOut.status, 200);
    QCOMPARE(sessions.countForAthlete(QString("Zoe")), 1);

    McpOutbound stale;
    const QByteArray call = "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}";
    handleMcp(post(QByteArray("Bearer ") + kTokenA, call, firstAnn, "2025-06-18"),
              grants, sessions, &sink, "test", stale);
    QCOMPARE(stale.status, 404);

    handleMcp(post(QByteArray("Bearer ") + kTokenB, call, zoeOut.session, "2025-06-18"),
              grants, sessions, &sink, "test", stale);
    QCOMPARE(stale.status, 200);
}

void TestMcp::jsonArrayIsInvalidRequest()
{
    QList<McpGrant> grants;
    grants << mcpMakeGrant("Ann", true, kTokenA);
    McpSessionTable sessions;
    RecordingSink sink;
    McpOutbound out;
    handleMcp(post(QByteArray("Bearer ") + kTokenA, "[]"), grants, sessions, &sink, "test", out);
    QCOMPARE(out.status, 400);
    QCOMPARE(bodyObject(out).value("error").toObject().value("code").toInt(), -32600);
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
    QVERIFY(root.mkpath("Zoe/config"));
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
        QVERIFY2(out.echoOrigin, allowed[i]);
        QCOMPARE(out.origin, QByteArray(allowed[i]));
    }

    const char *denied[] = {
        "file://localhost/etc/passwd",
        "ftp://127.0.0.1/",
        "ws://127.0.0.1/mcp",
        "http://evil.example",
        "http://127.0.0.1.evil.example",
        "http://evil@localhost",
        "http://user:pass@127.0.0.1"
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

    McpInbound acceptPatch = post(QByteArray("Bearer ") + kTokenA, initBody());
    acceptPatch.accept = "application/json-patch+json, text/event-stream";
    handleMcp(acceptPatch, grants, fresh, &sink, "test", out);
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

    McpSessionTable legacy;
    handleMcp(post(QByteArray("Bearer ") + kTokenA, initBody("2025-03-26")), grants, legacy, &sink, "test", out);
    QCOMPARE(out.status, 200);
    const QByteArray legacySession = out.session;
    QVERIFY(!legacySession.isEmpty());
    handleMcp(post(QByteArray("Bearer ") + kTokenA, list, legacySession, QByteArray()),
              grants, legacy, &sink, "test", out);
    QCOMPARE(out.status, 200);
    handleMcp(post(QByteArray("Bearer ") + kTokenA, list, legacySession, "2025-06-18"),
              grants, legacy, &sink, "test", out);
    QCOMPARE(out.status, 400);
    QVERIFY(out.body.contains("protocol version mismatch"));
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
    QVERIFY(writeBytes(root.filePath("Ann/activities/exact.json"), QByteArray(8 * 1024 * 1024, 'A')));
    QByteArray over(8 * 1024 * 1024 + 1, 'B');
    over.replace(0, 16, "SECRET-OVERSIZED");
    QVERIFY(writeBytes(root.filePath("Ann/activities/over.json"), over));
    QByteArray zoneOver(1024 * 1024 + 1, 'C');
    zoneOver.replace(0, 16, "SECRET-OVERSIZED");
    QVERIFY(writeBytes(root.filePath("Ann/config/power.zones"), zoneOver));
    QByteArray binary;
    binary.append("FIT");
    binary.append('\0');
    binary.append("x");
    QVERIFY(writeBytes(root.filePath("Ann/activities/ride.fit"), binary));

    QJsonObject exactArgs;
    exactArgs.insert("filename", QString("exact.json"));
    const McpToolReply exact = mcpReadOnly(dir.path(), "Ann", "gc_get_activity", exactArgs);
    QVERIFY(!exact.isError);
    QCOMPARE(toolPayload(exact).value("text").toString().size(), 8 * 1024 * 1024);

    QJsonObject overArgs;
    overArgs.insert("filename", QString("over.json"));
    const McpToolReply tooBig = mcpReadOnly(dir.path(), "Ann", "gc_get_activity", overArgs);
    QVERIFY(tooBig.isError);
    QVERIFY(tooBig.text.contains("8 MiB"));
    QVERIFY(!tooBig.text.contains("SECRET-OVERSIZED"));

    QJsonObject fitArgs;
    fitArgs.insert("filename", QString("ride.fit"));
    const McpToolReply fit = mcpReadOnly(dir.path(), "Ann", "gc_get_activity", fitArgs);
    QVERIFY(fit.isError);
    QVERIFY(fit.text.contains("binary"));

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
    QCOMPARE(listedObject.value("activities").toArray().size(), 3);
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
    QCOMPARE(fullObject.value("activities").toArray().first().toObject().value("name").toString(),
             QString("a4999.json"));

    QVERIFY(writeBytes(manyRoot.filePath("Ann/activities/a5000.json"), "{}\n"));
    const McpToolReply capped = mcpReadOnly(manyDir.path(), "Ann", "gc_list_activities", QJsonObject());
    QVERIFY(!capped.isError);
    const QJsonObject cappedObject = toolPayload(capped);
    const QJsonArray rows = cappedObject.value("activities").toArray();
    QCOMPARE(rows.size(), 5000);
    QVERIFY(cappedObject.value("truncated").toBool());
    QCOMPARE(rows.first().toObject().value("name").toString(), QString("a5000.json"));
    QCOMPARE(rows.last().toObject().value("name").toString(), QString("a0001.json"));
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
    QCOMPARE(mcpLocalUrl(dir.filePath("missing.ini")), QString("http://127.0.0.1:12022/mcp"));

    const QString loopback = dir.filePath("loopback.ini");
    QVERIFY(writeIniFile(loopback, "host=127.0.0.1\nport=12022\n"));
    QCOMPARE(mcpLocalUrl(loopback), QString("http://127.0.0.1:12022/mcp"));

    const QString localName = dir.filePath("localname.ini");
    QVERIFY(writeIniFile(localName, "host=localhost\nport=9\n"));
    QCOMPARE(mcpLocalUrl(localName), QString("http://127.0.0.1:9/mcp"));

    const QString folded = dir.filePath("folded.ini");
    QVERIFY(writeIniFile(folded, "host=LOCALHOST\nport=12022\n"));
    QCOMPARE(mcpLocalUrl(folded), QString("http://127.0.0.1:12022/mcp"));

    const QString v6 = dir.filePath("v6.ini");
    QVERIFY(writeIniFile(v6, "host=::1\nport=12022\n"));
    QCOMPARE(mcpLocalUrl(v6), QString("http://[::1]:12022/mcp"));

    const QString v6brackets = dir.filePath("v6brackets.ini");
    QVERIFY(writeIniFile(v6brackets, "host=[::1]\nport=12022\n"));
    QCOMPARE(mcpLocalUrl(v6brackets), QString("http://[::1]:12022/mcp"));

    const QString expanded = dir.filePath("expanded.ini");
    QVERIFY(writeIniFile(expanded, "host=0:0:0:0:0:0:0:1\nport=12022\n"));
    QCOMPARE(mcpLocalUrl(expanded), QString("http://[::1]:12022/mcp"));

    const QString any = dir.filePath("any.ini");
    QVERIFY(writeIniFile(any, "host=0.0.0.0\nport=12022\n"));
    QCOMPARE(mcpLocalUrl(any), QString());

    const QString lan = dir.filePath("lan.ini");
    QVERIFY(writeIniFile(lan, "host=192.168.1.20\nport=12022\n"));
    QCOMPARE(mcpLocalUrl(lan), QString());

    const QString emptyHost = dir.filePath("empty-host.ini");
    QVERIFY(writeIniFile(emptyHost, "host=\nport=12022\n"));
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
    QVERIFY(!names.contains("gc_write_snippet"));
    QVERIFY(!names.contains("gc_append_snippet"));
    QVERIFY(!names.contains("gc_write_note"));
    QVERIFY(!names.contains("gc_append_note"));
    QCOMPARE(mcpWriteToolNames().size(), 2);
    QVERIFY(mcpWriteToolNames().contains("gc_write_snippet"));
    QVERIFY(mcpWriteToolNames().contains("gc_append_snippet"));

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

static bool makeAthlete(QDir root, const QString &name)
{
    return root.mkpath(name + "/activities")
        && root.mkpath(name + "/config")
        && root.mkpath(name + "/cache")
        && writeBytes(root.filePath(name + "/cache/rideDB.json"), "{}\n");
}

static QByteArray callTool(const QString &name, const QJsonObject &arguments, int id)
{
    QJsonObject params;
    params.insert("name", name);
    params.insert("arguments", arguments);
    QJsonObject message;
    message.insert("jsonrpc", QString("2.0"));
    message.insert("id", id);
    message.insert("method", QString("tools/call"));
    message.insert("params", params);
    return QJsonDocument(message).toJson(QJsonDocument::Compact);
}

static QString toolText(const McpOutbound &out)
{
    return bodyObject(out).value("result").toObject().value("content").toArray().at(0).toObject().value("text").toString();
}

static QString readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return QString();
    return QString::fromUtf8(file.readAll());
}

void TestMcp::defaultReadOnly()
{
    QVERIFY(mcpMakeGrant("Ann", true, kTokenA).readOnly);
    QVERIFY(mcpParseReadOnly(QString()));
    QVERIFY(mcpParseReadOnly(QString("true")));
    QVERIFY(mcpParseReadOnly(QString("yes")));
    QVERIFY(mcpParseReadOnly(QString("1")));
    QVERIFY(mcpParseReadOnly(QString("nope")));
    QVERIFY(!mcpParseReadOnly(QString("false")));
    QVERIFY(!mcpParseReadOnly(QString("FALSE")));
    QVERIFY(!mcpParseReadOnly(QString("0")));
    QVERIFY(!mcpParseReadOnly(QString("no")));
    QVERIFY(!mcpParseReadOnly(QString("off")));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QDir root(dir.path());
    QVERIFY(makeAthlete(root, "Ann"));
    const QString iniPath = root.filePath("Ann/config/athlete-private.ini");
    QVERIFY(writeBytes(iniPath, QByteArray("[mcp]\nenabled=true\ntoken=") + kTokenA + "\n"));
    QVERIFY(mcpGrantFromIni("Ann", iniPath).readOnly);
    const QList<McpGrant> loaded = mcpLoadAthleteGrants(dir.path());
    QCOMPARE(loaded.size(), 1);
    QVERIFY(loaded.first().readOnly);

    const char *stayOn[] = {
        "true", "TRUE", "yes", "1", "", "nope"
    };
    for (unsigned i = 0; i < sizeof(stayOn) / sizeof(stayOn[0]); ++i) {
        const QString path = dir.filePath(QString("stay-%1.ini").arg(i));
        QVERIFY(writeBytes(path, QByteArray("[mcp]\nenabled=true\ntoken=") + kTokenA + "\nreadonly=" + stayOn[i] + "\n"));
        QVERIFY2(mcpGrantFromIni("Ann", path).readOnly, stayOn[i]);
        QVERIFY2(mcpParseReadOnly(QString(stayOn[i])), stayOn[i]);
    }

    const char *unlock[] = {
        "false", "FALSE", "0", "no", "off"
    };
    for (unsigned i = 0; i < sizeof(unlock) / sizeof(unlock[0]); ++i) {
        const QString path = dir.filePath(QString("unlock-%1.ini").arg(i));
        QVERIFY(writeBytes(path, QByteArray("[mcp]\nenabled=true\ntoken=") + kTokenA + "\nreadonly=" + unlock[i] + "\n"));
        QVERIFY2(!mcpGrantFromIni("Ann", path).readOnly, unlock[i]);
        QVERIFY2(!mcpParseReadOnly(QString(unlock[i])), unlock[i]);
    }
}

static QJsonObject snippetArgs(const char *filename, const char *text)
{
    QJsonObject args;
    args.insert("filename", QString(filename));
    args.insert("text", QString(text));
    return args;
}

void TestMcp::readOnlyBlocksWriteTools()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QDir root(dir.path());
    QVERIFY(makeAthlete(root, "Ann"));
    QVERIFY(makeAthlete(root, "Zoe"));

    QList<McpGrant> grants;
    grants << mcpMakeGrant("Ann", true, kTokenA);
    QVERIFY(grants.first().readOnly);
    McpSessionTable sessions;
    RecordingSink sink;
    sink.root = dir.path();
    McpOutbound init;
    handleMcp(post(QByteArray("Bearer ") + kTokenA, initBody()), grants, sessions, &sink, "test", init);
    QCOMPARE(init.status, 200);
    QVERIFY(init.body.contains("Read-only."));
    QVERIFY(!QString::fromUtf8(init.body).contains("snippets/"));
    const QByteArray session = init.session;

    McpOutbound out;
    handleMcp(post(QByteArray("Bearer ") + kTokenA,
                   "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}",
                   session, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    const QJsonArray tools = bodyObject(out).value("result").toObject().value("tools").toArray();
    QCOMPARE(tools.size(), 5);
    const QString listed = QString::fromUtf8(out.body);
    QVERIFY(!listed.contains("gc_write_snippet"));
    QVERIFY(!listed.contains("gc_append_snippet"));
    QVERIFY(!listed.contains("snippets/"));

    QJsonObject args = snippetArgs("agent.md", "secret note");
    args.insert("confirm", true);
    const int before = sink.calls;
    handleMcp(post(QByteArray("Bearer ") + kTokenA, callTool("gc_write_snippet", args, 3), session, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    QCOMPARE(sink.calls, before);
    QVERIFY(bodyObject(out).value("result").toObject().value("isError").toBool());
    QVERIFY(toolText(out).contains("read only"));
    QVERIFY(!QFile::exists(root.filePath("Ann/snippets/agent.md")));
    QVERIFY(!QFile::exists(root.filePath("Zoe/snippets/agent.md")));

    handleMcp(post(QByteArray("Bearer ") + kTokenA, callTool("gc_append_snippet", args, 4), session, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    QCOMPARE(sink.calls, before);
    QVERIFY(toolText(out).contains("read only"));

    const McpToolReply direct = mcpReadOnly(dir.path(), "Ann", "gc_write_snippet", args);
    QVERIFY(direct.isError);
    QVERIFY(direct.text.contains("read only"));
    QVERIFY(!QFile::exists(root.filePath("Ann/snippets/agent.md")));

    const McpToolReply dispatched = mcpDispatch(dir.path(), "Ann", "gc_append_snippet", args, true);
    QVERIFY(dispatched.isError);
    QVERIFY(dispatched.text.contains("read only"));
}

void TestMcp::writeToolsListedWhenUnlocked()
{
    QList<McpGrant> grants;
    McpGrant ann = mcpMakeGrant("Ann", true, kTokenA);
    ann.readOnly = false;
    grants << ann;

    McpSessionTable sessions;
    RecordingSink sink;
    sink.readOnly = false;
    McpOutbound init;
    handleMcp(post(QByteArray("Bearer ") + kTokenA, initBody()), grants, sessions, &sink, "test", init);
    QCOMPARE(init.status, 200);
    QVERIFY(init.body.contains("confirm=true"));
    QVERIFY(init.body.contains("snippets/"));
    QVERIFY(!QString::fromUtf8(init.body).contains("Read-only."));
    QVERIFY(!QString::fromUtf8(init.body).contains("notes/"));

    McpOutbound out;
    handleMcp(post(QByteArray("Bearer ") + kTokenA,
                   "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}",
                   init.session, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    const QJsonArray tools = bodyObject(out).value("result").toObject().value("tools").toArray();
    QCOMPARE(tools.size(), 7);
    bool sawWrite = false;
    bool sawAppend = false;
    for (const QJsonValue &value : tools) {
        const QJsonObject tool = value.toObject();
        const QString name = tool.value("name").toString();
        const QJsonObject annotations = tool.value("annotations").toObject();
        if (name == QLatin1String("gc_write_snippet") || name == QLatin1String("gc_append_snippet")) {
            QVERIFY(!annotations.value("readOnlyHint").toBool());
            if (name == QLatin1String("gc_write_snippet")) {
                sawWrite = true;
                QVERIFY(annotations.value("destructiveHint").toBool());
                QVERIFY(annotations.value("idempotentHint").toBool());
            } else {
                sawAppend = true;
                QVERIFY(!annotations.value("destructiveHint").toBool());
                QVERIFY(!annotations.value("idempotentHint").toBool());
            }
        } else {
            QVERIFY(annotations.value("readOnlyHint").toBool());
            QVERIFY(!annotations.value("destructiveHint").toBool());
        }
    }
    QVERIFY(sawWrite);
    QVERIFY(sawAppend);

    handleMcp(post(QByteArray("Bearer ") + kTokenA,
                   "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"gc_whoami\",\"arguments\":{}}}",
                   init.session, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    QVERIFY(toolText(out).contains("\"readOnly\":false"));
}

void TestMcp::writeSnippetConfirmAndScope()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QDir root(dir.path());
    QVERIFY(makeAthlete(root, "Ann"));
    QVERIFY(makeAthlete(root, "Zoe"));
    const QString ride = root.filePath("Ann/activities/ride.json");
    QVERIFY(writeBytes(ride, "RIDE\n"));
    QVERIFY(writeBytes(root.filePath("Zoe/activities/zoe.json"), "ZOE\n"));

    QList<McpGrant> grants;
    McpGrant ann = mcpMakeGrant("Ann", true, kTokenA);
    ann.readOnly = false;
    McpGrant zoe = mcpMakeGrant("Zoe", true, kTokenB);
    zoe.readOnly = false;
    grants << ann << zoe;

    McpSessionTable sessions;
    RecordingSink sink;
    sink.root = dir.path();
    sink.readOnly = false;
    const QByteArray annSession = openSession(grants, sessions, &sink, kTokenA);
    const QByteArray zoeSession = openSession(grants, sessions, &sink, kTokenB);
    QVERIFY(!annSession.isEmpty());
    QVERIFY(!zoeSession.isEmpty());

    const QString annSnippet = root.filePath("Ann/snippets/agent.md");
    const QString zoeSnippet = root.filePath("Zoe/snippets/agent.md");
    McpOutbound out;

    QJsonObject missing = snippetArgs("agent.md", "ann-note\n");
    const int callsBefore = sink.calls;
    handleMcp(post(QByteArray("Bearer ") + kTokenA, callTool("gc_write_snippet", missing, 3), annSession, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    QCOMPARE(sink.calls, callsBefore + 1);
    QVERIFY(bodyObject(out).value("result").toObject().value("isError").toBool());
    QVERIFY(toolText(out).contains("confirm=true is required"));
    QVERIFY(!QFile::exists(annSnippet));

    QJsonObject denied = missing;
    denied.insert("confirm", false);
    handleMcp(post(QByteArray("Bearer ") + kTokenA, callTool("gc_write_snippet", denied, 4), annSession, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    QVERIFY(toolText(out).contains("confirm=true is required"));
    QVERIFY(!QFile::exists(annSnippet));

    QJsonObject asString = missing;
    asString.insert("confirm", QString("true"));
    handleMcp(post(QByteArray("Bearer ") + kTokenA, callTool("gc_write_snippet", asString, 5), annSession, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    QVERIFY(toolText(out).contains("confirm=true is required"));
    QVERIFY(!QFile::exists(annSnippet));

    QJsonObject ok = missing;
    ok.insert("confirm", true);
    handleMcp(post(QByteArray("Bearer ") + kTokenA, callTool("gc_write_snippet", ok, 6), annSession, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    QVERIFY(!bodyObject(out).value("result").toObject().value("isError").toBool());
    QCOMPARE(readFile(annSnippet), QString("ann-note\n"));
    QVERIFY(!QFile::exists(zoeSnippet));
    QCOMPARE(sink.seenAthlete, QString("Ann"));

    QJsonObject extra = ok;
    extra.insert("text", QString("more\n"));
    handleMcp(post(QByteArray("Bearer ") + kTokenA, callTool("gc_append_snippet", extra, 7), annSession, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    QVERIFY(!bodyObject(out).value("result").toObject().value("isError").toBool());
    QCOMPARE(readFile(annSnippet), QString("ann-note\nmore\n"));

    QJsonObject replaced = ok;
    replaced.insert("text", QString("replaced\n"));
    handleMcp(post(QByteArray("Bearer ") + kTokenA, callTool("gc_write_snippet", replaced, 8), annSession, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    QCOMPARE(readFile(annSnippet), QString("replaced\n"));

    QJsonObject other = ok;
    other.insert("athlete", QString("Zoe"));
    other.insert("text", QString("should-not-land"));
    handleMcp(post(QByteArray("Bearer ") + kTokenA, callTool("gc_write_snippet", other, 9), annSession, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    QVERIFY(toolText(out).contains("token is bound to a different athlete"));
    QCOMPARE(readFile(annSnippet), QString("replaced\n"));
    QVERIFY(!QFile::exists(zoeSnippet));

    QJsonObject badName = ok;
    badName.insert("filename", QString("../Zoe"));
    badName.insert("text", QString("escaped"));
    const McpToolReply escaped = mcpDispatch(dir.path(), "Ann", "gc_write_snippet", badName, false);
    QVERIFY(escaped.isError);
    QVERIFY(escaped.text.contains("invalid filename"));
    QVERIFY(!QFile::exists(root.filePath("Zoe/snippets/../Zoe")));
    QCOMPARE(readFile(annSnippet), QString("replaced\n"));

    QJsonObject slashed = ok;
    slashed.insert("filename", QString("agent.md/../../Zoe/activities/zoe.json"));
    const McpToolReply slashedReply = mcpDispatch(dir.path(), "Ann", "gc_write_snippet", slashed, false);
    QVERIFY(slashedReply.isError);
    QVERIFY(slashedReply.text.contains("invalid filename"));
    QCOMPARE(readFile(root.filePath("Zoe/activities/zoe.json")), QString("ZOE\n"));

    QJsonObject zoeWrite = snippetArgs("zoe.md", "zoe-note\n");
    zoeWrite.insert("confirm", true);
    handleMcp(post(QByteArray("Bearer ") + kTokenB, callTool("gc_write_snippet", zoeWrite, 10), zoeSession, "2025-06-18"),
              grants, sessions, &sink, "test", out);
    QVERIFY(!bodyObject(out).value("result").toObject().value("isError").toBool());
    QCOMPARE(sink.seenAthlete, QString("Zoe"));
    QCOMPARE(readFile(root.filePath("Zoe/snippets/zoe.md")), QString("zoe-note\n"));
    QCOMPARE(readFile(annSnippet), QString("replaced\n"));
    QVERIFY(!readFile(annSnippet).contains("zoe-note"));

    QJsonObject tooLong = ok;
    tooLong.insert("text", QString(64 * 1024 + 1, QLatin1Char('a')));
    const McpToolReply huge = mcpDispatch(dir.path(), "Ann", "gc_write_snippet", tooLong, false);
    QVERIFY(huge.isError);
    QVERIFY(huge.text.contains("64 KiB"));
    QCOMPARE(readFile(annSnippet), QString("replaced\n"));

    QDir annSnippets(root.filePath("Ann/snippets"));
    QVERIFY(annSnippets.removeRecursively());
    QVERIFY(root.mkpath("Zoe/snippets"));
    QVERIFY(writeBytes(root.filePath("Zoe/snippets/marker.txt"), "ZOE-MARKER\n"));
    QVERIFY(QFile::link(root.filePath("Zoe/snippets"), root.filePath("Ann/snippets")));
    QJsonObject pwn = ok;
    pwn.insert("text", QString("PWNED"));
    const McpToolReply viaLink = mcpDispatch(dir.path(), "Ann", "gc_write_snippet", pwn, false);
    QVERIFY(viaLink.isError);
    QVERIFY(viaLink.text.contains("invalid path"));
    QVERIFY(!QFile::exists(root.filePath("Zoe/snippets/agent.md")));
    QCOMPARE(readFile(root.filePath("Zoe/snippets/marker.txt")), QString("ZOE-MARKER\n"));

    QVERIFY(QFile::remove(root.filePath("Ann/snippets")));
    QVERIFY(root.mkpath("Ann/snippets"));
    QVERIFY(writeBytes(root.filePath("Zoe/secret.md"), "ZOE-SECRET\n"));
    QVERIFY(QFile::link(root.filePath("Zoe/secret.md"), root.filePath("Ann/snippets/agent.md")));
    const McpToolReply viaFile = mcpDispatch(dir.path(), "Ann", "gc_write_snippet", pwn, false);
    QVERIFY(viaFile.isError);
    QVERIFY(viaFile.text.contains("invalid path"));
    QCOMPARE(readFile(root.filePath("Zoe/secret.md")), QString("ZOE-SECRET\n"));

    const McpToolReply badAthlete = mcpDispatch(dir.path(), "../Zoe", "gc_write_snippet", ok, false);
    QVERIFY(badAthlete.isError);
    QVERIFY(badAthlete.text.contains("invalid athlete"));
    QCOMPARE(readFile(root.filePath("Zoe/secret.md")), QString("ZOE-SECRET\n"));
    QCOMPARE(readFile(ride), QString("RIDE\n"));
    QVERIFY(!QFile::exists(root.filePath("Ann/notes")));
    QVERIFY(!QFile::exists(root.filePath("Zoe/notes")));
}

struct McpListenerGuard {
    ~McpListenerGuard() { McpService::stopListener(); }
};

static quint16 freeLoopbackPort()
{
    QTcpServer probe;
    if (!probe.listen(QHostAddress::LocalHost, 0)) return 0;
    const quint16 port = probe.serverPort();
    probe.close();
    return port;
}

static bool writeMcpServerIni(const QString &path, quint16 port, int maxRequestSize)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    const QByteArray body =
        QByteArray("host=127.0.0.1\nport=") + QByteArray::number(port)
        + "\nminThreads=1\nmaxThreads=2\ncleanupInterval=1000\nreadTimeout=5000\nmaxRequestSize="
        + QByteArray::number(maxRequestSize) + "\nmaxMultiPartSize=1000000\n";
    return file.write(body) == body.size();
}

static QByteArray rawHttpExchange(const QString &host, quint16 port, const QByteArray &request, int timeoutMs = 5000)
{
    QTcpSocket socket;
    socket.connectToHost(host, port);
    if (!socket.waitForConnected(timeoutMs)) return QByteArray();
    if (socket.write(request) != request.size()) return QByteArray();
    if (!socket.waitForBytesWritten(timeoutMs)) return QByteArray();

    QByteArray response;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        if (socket.waitForReadyRead(50)) response += socket.readAll();
        if (response.contains("\r\n\r\n")) {
            const int headerEnd = response.indexOf("\r\n\r\n");
            const QByteArray headers = response.left(headerEnd).toLower();
            int contentLength = 0;
            const int cl = headers.indexOf("\ncontent-length:");
            const int clStart = (cl >= 0) ? cl + 16 : (headers.startsWith("content-length:") ? 15 : -1);
            if (clStart >= 0) {
                const int lineEnd = headers.indexOf("\r\n", clStart);
                contentLength = headers.mid(clStart, lineEnd > clStart ? lineEnd - clStart : -1).trimmed().toInt();
            }
            const int bodyStart = headerEnd + 4;
            if (response.size() >= bodyStart + contentLength) break;
        }
        if (socket.state() != QAbstractSocket::ConnectedState) {
            response += socket.readAll();
            break;
        }
    }
    response += socket.readAll();
    return response;
}

static int httpStatus(const QByteArray &response)
{
    if (!response.startsWith("HTTP/1.")) return 0;
    const int sp1 = response.indexOf(' ');
    if (sp1 < 0) return 0;
    return response.mid(sp1 + 1, 3).toInt();
}

static QByteArray httpHeaderValue(const QByteArray &response, const QByteArray &name)
{
    const int headerEnd = response.indexOf("\r\n\r\n");
    if (headerEnd < 0) return QByteArray();
    const QByteArray headers = response.left(headerEnd);
    const QByteArray want = name.toLower() + ":";
    int pos = 0;
    while (pos < headers.size()) {
        const int lineEnd = headers.indexOf("\r\n", pos);
        const QByteArray line = lineEnd < 0 ? headers.mid(pos) : headers.mid(pos, lineEnd - pos);
        if (line.toLower().startsWith(want)) return line.mid(want.size()).trimmed();
        if (lineEnd < 0) break;
        pos = lineEnd + 2;
    }
    return QByteArray();
}

void TestMcp::httpListenerIntegration()
{
    McpListenerGuard guard;
    McpService::stopListener();
    QVERIFY(!McpService::isListening());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QDir root(dir.path());
    QVERIFY(makeAthlete(root, "Ann"));
    QVERIFY(writeBytes(root.filePath("Ann/config/athlete-private.ini"),
                       QByteArray("[mcp]\nenabled=false\ntoken=") + kTokenA + "\nreadonly=true\n"));

    const quint16 port = freeLoopbackPort();
    QVERIFY(port > 0);
    const QString iniPath = root.filePath("mcpserver.ini");
    QVERIFY(writeMcpServerIni(iniPath, port, 4096));

    QCOMPARE(McpService::refreshListener(QDir(dir.path())), QString());
    QVERIFY(!McpService::isListening());

    QVERIFY(writeBytes(root.filePath("Ann/config/athlete-private.ini"),
                       QByteArray("[mcp]\nenabled=true\ntoken=") + kTokenA + "\nreadonly=true\n"));
    const QString url = McpService::refreshListener(QDir(dir.path()));
    QCOMPARE(url, QString("http://127.0.0.1:%1/mcp").arg(port));
    QVERIFY(McpService::isListening());

    const QByteArray initReqBody = initBody();
    const QByteArray initReq =
        "POST /mcp HTTP/1.1\r\n"
        "Host: 127.0.0.1:" + QByteArray::number(port) + "\r\n"
        "Authorization: Bearer " + QByteArray(kTokenA) + "\r\n"
        "Accept: application/json, text/event-stream\r\n"
        "Content-Type: application/json\r\n"
        "MCP-Protocol-Version: 2025-06-18\r\n"
        "Content-Length: " + QByteArray::number(initReqBody.size()) + "\r\n"
        "Connection: close\r\n"
        "\r\n" + initReqBody;
    const QByteArray initResponse = rawHttpExchange(QString("127.0.0.1"), port, initReq);
    QCOMPARE(httpStatus(initResponse), 200);
    const QByteArray session = httpHeaderValue(initResponse, "Mcp-Session-Id");
    QVERIFY(!session.isEmpty());
    QVERIFY(initResponse.contains("\"protocolVersion\""));

    const QByteArray missingReq =
        "POST /not-mcp HTTP/1.1\r\n"
        "Host: 127.0.0.1:" + QByteArray::number(port) + "\r\n"
        "Authorization: Bearer " + QByteArray(kTokenA) + "\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: 2\r\n"
        "Connection: close\r\n"
        "\r\n"
        "{}";
    QCOMPARE(httpStatus(rawHttpExchange(QString("127.0.0.1"), port, missingReq)), 404);

    const QByteArray hostAttack =
        "POST /mcp HTTP/1.1\r\n"
        "Host: 127.0.0.1:" + QByteArray::number(port) + "\r\n"
        "Host: evil.example\r\n"
        "Authorization: Bearer " + QByteArray(kTokenA) + "\r\n"
        "Accept: application/json, text/event-stream\r\n"
        "Content-Type: application/json\r\n"
        "MCP-Protocol-Version: 2025-06-18\r\n"
        "Mcp-Session-Id: " + session + "\r\n"
        "Content-Length: 2\r\n"
        "Connection: close\r\n"
        "\r\n"
        "{}";
    const QByteArray hostResponse = rawHttpExchange(QString("127.0.0.1"), port, hostAttack);
    QCOMPARE(httpStatus(hostResponse), 403);
    QVERIFY(hostResponse.contains("Host must be a loopback address"));

    const QByteArray oversizedBody(5000, 'x');
    const QByteArray oversized =
        "POST /mcp HTTP/1.1\r\n"
        "Host: 127.0.0.1:" + QByteArray::number(port) + "\r\n"
        "Authorization: Bearer " + QByteArray(kTokenA) + "\r\n"
        "Accept: application/json, text/event-stream\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: " + QByteArray::number(oversizedBody.size()) + "\r\n"
        "Connection: close\r\n"
        "\r\n" + oversizedBody;
    QCOMPARE(httpStatus(rawHttpExchange(QString("127.0.0.1"), port, oversized)), 413);

    QVERIFY(writeMcpServerIni(iniPath, port, 262144));
    McpService::stopListener();
    QVERIFY(!McpService::isListening());
    QCOMPARE(McpService::refreshListener(QDir(dir.path())), QString("http://127.0.0.1:%1/mcp").arg(port));
    QVERIFY(McpService::isListening());

    // 20 KiB exceeds the previous 4 KiB / default 16 KiB caps but fits mcpserver.ini's 262144.
    const QByteArray largeInit =
        QByteArray("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"initialize\",\"params\":{"
                   "\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},"
                   "\"clientInfo\":{\"name\":\"test\",\"version\":\"0\"},\"padding\":\"")
        + QByteArray(20000, 'a') + "\"}}";
    QVERIFY(largeInit.size() > 16000);
    QVERIFY(largeInit.size() < 262144);
    const QByteArray largeReq =
        "POST /mcp HTTP/1.1\r\n"
        "Host: 127.0.0.1:" + QByteArray::number(port) + "\r\n"
        "Authorization: Bearer " + QByteArray(kTokenA) + "\r\n"
        "Accept: application/json, text/event-stream\r\n"
        "Content-Type: application/json\r\n"
        "MCP-Protocol-Version: 2025-06-18\r\n"
        "Content-Length: " + QByteArray::number(largeInit.size()) + "\r\n"
        "Connection: close\r\n"
        "\r\n" + largeInit;
    const QByteArray largeResponse = rawHttpExchange(QString("127.0.0.1"), port, largeReq);
    QCOMPARE(httpStatus(largeResponse), 200);
    QVERIFY(!httpHeaderValue(largeResponse, "Mcp-Session-Id").isEmpty());

    McpService::stopListener();
    QVERIFY(!McpService::isListening());
}

QTEST_GUILESS_MAIN(TestMcp)
#include "testMcp.moc"
