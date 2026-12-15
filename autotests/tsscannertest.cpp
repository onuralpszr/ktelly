// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "tsscanner.h"

#include <QTest>

namespace
{

constexpr int Size = TsScanner::PacketSize;
constexpr int PmtPid = 0x1000;
constexpr int VideoPid = 0x100;

QByteArray packet(int pid, bool adaptation = false)
{
    QByteArray p(Size, char(0xFF));
    p[0] = char(0x47);
    p[1] = char((pid >> 8) & 0x1F);
    p[2] = char(pid & 0xFF);
    p[3] = char(adaptation ? 0x30 : 0x10);
    return p;
}

// A PAT that points to one program whose PMT is on PmtPid.
QByteArray pat()
{
    QByteArray p = packet(0);
    p[4] = 0; // pointer field
    p[5] = 0; // table id
    // bytes 6 to 12: section length, stream id, version and section numbers
    p[13] = 0; // program number
    p[14] = 1;
    p[15] = char(0xE0 | ((PmtPid >> 8) & 0x1F));
    p[16] = char(PmtPid & 0xFF);
    return p;
}

QByteArray keyframe()
{
    QByteArray p = packet(VideoPid, true);
    p[4] = 7; // adaptation field length
    p[5] = 0x40; // random access indicator
    return p;
}

QByteArray frame()
{
    return packet(VideoPid);
}

} // namespace

class TsScannerTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void waitsForTables()
    {
        TsScanner scanner;
        QCOMPARE(scanner.scan(keyframe() + frame()), -1);
    }

    void findsKeyframeAfterTables()
    {
        TsScanner scanner;
        const QByteArray data = pat() + packet(PmtPid) + frame() + keyframe() + frame();
        QCOMPARE(scanner.scan(data), 3 * Size);
        QCOMPARE(scanner.tables().size(), 2 * Size);
        QCOMPARE(scanner.tables().left(Size), pat());
    }

    void remembersTablesAcrossChunks()
    {
        TsScanner scanner;
        QCOMPARE(scanner.scan(pat() + packet(PmtPid) + frame()), -1);
        QCOMPARE(scanner.scan(frame() + keyframe()), Size);
    }

    void ignoresFramesWithoutRandomAccess()
    {
        TsScanner scanner;
        QByteArray plain = packet(VideoPid, true);
        plain[4] = 7;
        plain[5] = 0;
        QCOMPARE(scanner.scan(pat() + packet(PmtPid) + plain + frame()), -1);
    }

    void skipsBytesThatAreNotPackets()
    {
        TsScanner scanner;
        QByteArray junk(Size, 'x');
        QCOMPARE(scanner.scan(pat() + packet(PmtPid) + junk + keyframe()), 3 * Size);
    }

    // A PAT whose adaptation field fills the packet must not be read past its end.
    void survivesFullAdaptationField()
    {
        TsScanner scanner;
        QByteArray p = packet(0, true);
        p[4] = char(183);
        QCOMPARE(scanner.scan(p + keyframe()), -1);
    }
};

QTEST_GUILESS_MAIN(TsScannerTest)

#include "tsscannertest.moc"
