// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QStringBuilder>

// Watches an MPEG-TS stream for the stream tables (PAT and PMT) and for packets where a
// keyframe starts. A screen that joins late gets the tables and then the stream from a
// keyframe on, so it can show a picture right away.
class TsScanner
{
public:
    static constexpr int PacketSize = 188;

    // Remembers any PAT and PMT in data and returns the offset of the first keyframe
    // packet, or -1 when there is none or the tables were not seen yet.
    int scan(const QByteArray &data);

    // The latest PAT and PMT packets, to send before the first keyframe.
    QByteArray tables() const
    {
        return QByteArray(m_pat + m_pmt);
    }

private:
    QByteArray m_pat;
    QByteArray m_pmt;
    int m_pmtPid = -1;
};
