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

#include "McpAthletePage.h"

#include "Athlete.h"
#include "Context.h"
#include "McpAccess.h"
#include "McpService.h"
#include "Settings.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QRandomGenerator>
#include <QVBoxLayout>

static QString newToken()
{
    QByteArray raw(32, Qt::Uninitialized);
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(raw.data()),
                                          static_cast<qsizetype>(raw.size() / sizeof(quint32)));
    return QString::fromLatin1(raw.toHex());
}

McpAthletePage::McpAthletePage(Context *context) : QWidget(NULL), context(context)
{
    const QString athlete = context->athlete->cyclist;
    enabled = new QCheckBox(tr("Allow MCP clients for this athlete"), this);
    enabled->setChecked(appsettings->cvalue(athlete, GC_MCP_ENABLED, false).toBool());

    readOnly = new QCheckBox(tr("Read only"), this);
    readOnly->setChecked(mcpParseReadOnly(appsettings->cvalue(athlete, GC_MCP_READONLY, true).toString()));
    readOnly->setToolTip(tr("Checked by default. Uncheck to publish gc_write_snippet and gc_append_snippet for this athlete. Those tools still require confirm=true."));

    tokenEdit = new QLineEdit(this);
    tokenEdit->setEchoMode(QLineEdit::Password);
    tokenEdit->setText(appsettings->cvalue(athlete, GC_MCP_TOKEN, "").toString());

    QPushButton *generate = new QPushButton(tr("Generate"), this);
    QCheckBox *reveal = new QCheckBox(tr("Show"), this);
    QHBoxLayout *tokenRow = new QHBoxLayout();
    tokenRow->addWidget(tokenEdit, 1);
    tokenRow->addWidget(generate);
    tokenRow->addWidget(reveal);

    QDir library(context->athlete->home->root());
    library.cdUp();
    const QString url = McpService::localUrl(library.absoluteFilePath("mcpserver.ini"));
    endpoint = new QLabel(url.isEmpty()
        ? tr("MCP stays off because mcpserver.ini is not bound to loopback.")
        : tr("Endpoint: %1 (listens only while at least one athlete has MCP enabled)").arg(url), this);
    endpoint->setWordWrap(true);
    endpoint->setTextInteractionFlags(Qt::TextSelectableByMouse);

    QLabel *help = new QLabel(tr("The token is stored in this athlete's config/athlete-private.ini. "
                                 "A client must send Authorization: Bearer and can access only this athlete. "
                                 "MCP listens on its own loopback port (default http://127.0.0.1:12022/mcp), "
                                 "separate from the REST API on 12021. The port opens only while at least one "
                                 "athlete has MCP enabled (including after you save this page). "
                                 "Leave Read only checked for the five read tools. Uncheck it to also publish "
                                 "gc_write_snippet and gc_append_snippet, which write only under this athlete's "
                                 "snippets/ folder and require confirm=true on every call."), this);
    help->setWordWrap(true);

    QFormLayout *form = new QFormLayout();
    form->addRow("", help);
    form->addRow("", enabled);
    form->addRow("", readOnly);
    form->addRow(tr("Bearer token"), tokenRow);
    form->addRow("", endpoint);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addStretch();

    connect(generate, &QPushButton::clicked, this, &McpAthletePage::generateToken);
    connect(reveal, &QCheckBox::toggled, this, &McpAthletePage::showToken);
}

void
McpAthletePage::generateToken()
{
    tokenEdit->setText(newToken());
}

void
McpAthletePage::showToken(bool show)
{
    tokenEdit->setEchoMode(show ? QLineEdit::Normal : QLineEdit::Password);
}

qint32
McpAthletePage::saveClicked()
{
    const QString athlete = context->athlete->cyclist;
    const QString token = tokenEdit->text().trimmed();
    const bool turnOn = enabled->isChecked();
    const QString problem = mcpCheckPathToken(token, QString("token"), turnOn || !token.isEmpty());
    if (!problem.isEmpty()) {
        QMessageBox::warning(this, tr("MCP token"), problem);
        enabled->setChecked(appsettings->cvalue(athlete, GC_MCP_ENABLED, false).toBool());
        readOnly->setChecked(mcpParseReadOnly(appsettings->cvalue(athlete, GC_MCP_READONLY, true).toString()));
        tokenEdit->setText(appsettings->cvalue(athlete, GC_MCP_TOKEN, "").toString());
        return 0;
    }

    appsettings->setCValue(athlete, GC_MCP_ENABLED, turnOn);
    appsettings->setCValue(athlete, GC_MCP_READONLY, readOnly->isChecked());
    appsettings->setCValue(athlete, GC_MCP_TOKEN, token);
    appsettings->syncQSettingsAllAthletes();

    const QString iniPath = context->athlete->home->config().absoluteFilePath("athlete-private.ini");
    QFile::setPermissions(iniPath, QFile::ReadOwner | QFile::WriteOwner);

    QDir library(context->athlete->home->root());
    library.cdUp();
    const QString url = McpService::refreshListener(library, qApp);
    if (endpoint) {
        endpoint->setText(url.isEmpty()
            ? (McpService::localUrl(library.absoluteFilePath("mcpserver.ini")).isEmpty()
                ? tr("MCP stays off because mcpserver.ini is not bound to loopback.")
                : tr("MCP is not listening. Enable MCP for at least one athlete to open the port."))
            : tr("Endpoint: %1 (listens only while at least one athlete has MCP enabled)").arg(url));
    }
    return 0;
}
