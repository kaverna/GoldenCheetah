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

#ifndef _GC_McpAthletePage_h
#define _GC_McpAthletePage_h

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QWidget>

class Context;

// Per-athlete MCP opt-in. The token is stored in config/athlete-private.ini.
class McpAthletePage : public QWidget
{
    Q_OBJECT

    public:
        explicit McpAthletePage(Context *context);
        qint32 saveClicked();

    private slots:
        void generateToken();
        void showToken(bool show);

    private:
        Context *context;
        QCheckBox *enabled;
        QCheckBox *readOnly;
        QLineEdit *tokenEdit;
        QLabel *endpoint;
};

#endif
