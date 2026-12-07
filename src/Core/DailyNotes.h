/*
 * Copyright (c) 2025 Golden Cheetah contributors
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation; either version 2 of the License, or (at your option)
 * any later version.
 */

#ifndef DAILYNOTES_H
#define DAILYNOTES_H

#include <QDate>
#include <QString>
#include <QCoreApplication>

class AthleteDirectoryStructure;

class DailyNotes
{
    Q_DECLARE_TR_FUNCTIONS(DailyNotes)
public:
    explicit DailyNotes(const AthleteDirectoryStructure *home);

    QString loadDay(const QDate &date) const;
    bool saveDay(const QDate &date, const QString &content) const;

    QString loadPlan() const;
    bool savePlan(const QString &content) const;

    bool dayHasContent(const QDate &date) const;

private:
    const AthleteDirectoryStructure *home;

    QString dayFilePath(const QDate &date) const;
    QString planFilePath() const;
    void ensureNotesDir() const;
    static QString defaultDayTemplate(const QDate &date);
    static QString defaultPlanTemplate();
};

#endif