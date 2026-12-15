// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "tsscanner.h"

namespace
{

constexpr uchar SyncByte = 0x47;
constexpr uchar HasAdaptationField = 0x20;
constexpr uchar RandomAccess = 0x40;
constexpr int PatPid = 0;

} // namespace

int TsScanner::scan(const QByteArray &data)
{
    const auto *bytes = reinterpret_cast<const uchar *>(data.constData());
    int found = -1;
    for (qsizetype i = 0; i + PacketSize <= data.size(); i += PacketSize) {
        const uchar *p = bytes + i;
        if (p[0] != SyncByte) {
            continue;
        }
        const int pid = ((p[1] & 0x1F) << 8) | p[2];
        const bool adaptation = p[3] & HasAdaptationField;

        if (pid == PatPid) {
            m_pat = data.mid(i, PacketSize);
            // The payload starts after the header, the adaptation field and the pointer field.
            int start = 4 + (adaptation ? 1 + p[4] : 0);
            if (start >= PacketSize) {
                continue;
            }
            start += 1 + p[start];
            // The first program entry: two bytes of program number, then the PMT PID.
            const int entry = start + 8;
            if (entry + 3 < PacketSize) {
                m_pmtPid = ((p[entry + 2] & 0x1F) << 8) | p[entry + 3];
            }
        } else if (pid == m_pmtPid) {
            m_pmt = data.mid(i, PacketSize);
        } else if (found < 0 && adaptation && p[4] > 0 && (p[5] & RandomAccess)) {
            found = int(i);
        }
    }
    return (!m_pat.isEmpty() && !m_pmt.isEmpty()) ? found : -1;
}
