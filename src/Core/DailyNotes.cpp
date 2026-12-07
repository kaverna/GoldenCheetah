/*
 * Copyright (c) 2025 Golden Cheetah contributors
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation; either version 2 of the License, or (at your option)
 * any later version.
 */

#include "DailyNotes.h"

#include "Athlete.h"

#include <QFile>
#include <QSaveFile>
#include <QTextStream>

DailyNotes::DailyNotes(const AthleteDirectoryStructure *home)
: home(home)
{
}

QString
DailyNotes::dayFilePath(const QDate &date) const
{
    return home->notes().absoluteFilePath(date.toString(Qt::ISODate) + ".md");
}

QString
DailyNotes::planFilePath() const
{
    return home->notes().absoluteFilePath("plan.md");
}

void
DailyNotes::ensureNotesDir() const
{
    home->notes().mkpath(".");
}

QString
DailyNotes::defaultDayTemplate(const QDate &date)
{
    return QString(
        "# %1\n"
        "\n"
        "## %2\n"
        "\n"
        "## %3\n"
    ).arg(date.toString(Qt::ISODate),
         tr("Life context"),
         tr("Nutrition"));
}

QString
DailyNotes::defaultPlanTemplate()
{
    return QString(
        "# %1\n"
        "\n"
        "## %2\n"
        "\n"
        "## %3\n"
        "\n"
        "## %4\n"
        "\n"
        "## %5\n"
        "\n"
        "## %6\n"
    ).arg(tr("Training plan"),
         tr("Goals"),
         tr("Historical data (reference)"),
         tr("Macrocycle"),
         tr("Mesocycles"),
         tr("Recommendations"));
}

QString
DailyNotes::loadDay(const QDate &date) const
{
    if (! date.isValid() || home == nullptr) {
        return QString();
    }
    QFile file(dayFilePath(date));
    if (! file.exists()) {
        return defaultDayTemplate(date);
    }
    if (! file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return defaultDayTemplate(date);
    }
    QTextStream in(&file);
    return in.readAll();
}

bool
DailyNotes::saveDay(const QDate &date, const QString &content) const
{
    if (! date.isValid() || home == nullptr) {
        return false;
    }
    ensureNotesDir();
    QSaveFile file(dayFilePath(date));
    if (! file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }
    QTextStream out(&file);
    out << content;
    return file.commit();
}

QString
DailyNotes::loadPlan() const
{
    if (home == nullptr) {
        return QString();
    }
    QFile file(planFilePath());
    if (! file.exists()) {
        return defaultPlanTemplate();
    }
    if (! file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return defaultPlanTemplate();
    }
    QTextStream in(&file);
    return in.readAll();
}

bool
DailyNotes::savePlan(const QString &content) const
{
    if (home == nullptr) {
        return false;
    }
    ensureNotesDir();
    QSaveFile file(planFilePath());
    if (! file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }
    QTextStream out(&file);
    out << content;
    return file.commit();
}

bool
DailyNotes::dayHasContent(const QDate &date) const
{
    if (! date.isValid() || home == nullptr) {
        return false;
    }
    QFile file(dayFilePath(date));
    return file.exists() && file.size() > 0;
}