#include <QTemporaryDir>
#include <QtTest>

#include "dsp.h"
#include "presets.h"
#include "rew.h"

class EqomarchyTests : public QObject {
    Q_OBJECT

private slots:
    void peakingHitsItsGainAtTheCentre();
    void lowShelfReachesItsGainAtDc();
    void highShelfReachesItsGainAtNyquist();
    void aFlatBandChangesNothing();
    void slopeConvertsToQ();
    void parsesRewExport();
    void parsesAutoEqAndPreamp();
    void parsesChainStyle();
    void explainsAnEmptyFile();
    void presetRoundTrip();
};

void EqomarchyTests::peakingHitsItsGainAtTheCentre() {
    Band band;
    band.enabled = true;
    band.type = BandType::Peaking;
    band.freq = 1000.0;
    band.gain = -8.33;
    band.q = 9.11;

    QCOMPARE(qRound(bandMagnitudeDb(band, 48000.0, 1000.0) * 100) / 100.0, -8.33);
    QVERIFY(std::abs(bandMagnitudeDb(band, 48000.0, 20.0)) < 0.1);
}

void EqomarchyTests::lowShelfReachesItsGainAtDc() {
    Band band;
    band.enabled = true;
    band.type = BandType::LowShelf;
    band.freq = 40.0;
    band.gain = 5.03;
    band.q = 0.707;

    QVERIFY(std::abs(bandMagnitudeDb(band, 48000.0, 12.0) - 5.03) < 0.1);
    QVERIFY(std::abs(bandMagnitudeDb(band, 48000.0, 20000.0)) < 0.1);
}

void EqomarchyTests::highShelfReachesItsGainAtNyquist() {
    Band band;
    band.enabled = true;
    band.type = BandType::HighShelf;
    band.freq = 8000.0;
    band.gain = 4.0;
    band.q = 0.707;

    QVERIFY(std::abs(bandMagnitudeDb(band, 48000.0, 23999.0) - 4.0) < 0.05);
    QVERIFY(std::abs(bandMagnitudeDb(band, 48000.0, 20.0)) < 0.1);
}

void EqomarchyTests::aFlatBandChangesNothing() {
    Band band;
    band.enabled = false;
    band.gain = -9.0;
    QCOMPARE(bandMagnitudeDb(band, 48000.0, 1000.0), 0.0);
}

void EqomarchyTests::slopeConvertsToQ() {
    // A shelf slope of 1 is the butterworth-ish middle, Q = 1/sqrt(2).
    QVERIFY(std::abs(slopeToQ(1.0, 6.0) - 0.7071) < 0.001);
    // A steeper slope means a higher Q.
    QVERIFY(slopeToQ(0.5, 6.0) < slopeToQ(1.0, 6.0));
}

void EqomarchyTests::parsesRewExport() {
    const QString text = QStringLiteral(
        "Filter  1: ON  LS       Fc    40.0 Hz  Gain   5.03 dB  Q  0.707\n"
        "Filter  2: ON  PK       Fc    31.6 Hz  Gain  -5.31 dB  Q  4.640\n"
        "Filter  3: ON  PK       Fc    38.7 Hz  Gain  -5.03 dB  Q  2.810\n"
        "Filter  4: ON  PK       Fc    64.0 Hz  Gain   3.00 dB  Q  2.340\n"
        "Filter  5: ON  PK       Fc    66.5 Hz  Gain  -8.33 dB  Q  9.110\n"
        "Filter  6: ON  PK       Fc   145.9 Hz  Gain  -4.87 dB  Q 11.370\n"
        "Filter  7: ON  PK       Fc   155.6 Hz  Gain   3.00 dB  Q  7.400\n"
        "Filter  8: ON  PK       Fc   180.3 Hz  Gain  -9.24 dB  Q  6.620\n"
        "Filter  9: ON  PK       Fc   390.1 Hz  Gain  -6.52 dB  Q  7.710\n"
        "Filter 10: ON  PK       Fc  1102.7 Hz  Gain  -3.98 dB  Q  6.600\n");

    const RewResult result = parseRewText(text);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.bands.size(), 10);
    QCOMPARE(result.bands.at(0).type, BandType::LowShelf);
    QCOMPARE(result.bands.at(0).freq, 40.0);
    QCOMPARE(result.bands.at(0).gain, 5.03);
    QCOMPARE(result.bands.at(0).q, 0.707);
    QCOMPARE(result.bands.at(4).freq, 66.5);
    QCOMPARE(result.bands.at(4).gain, -8.33);
    QCOMPARE(result.bands.at(4).q, 9.11);
    QCOMPARE(result.bands.at(9).freq, 1102.7);
    QCOMPARE(result.bands.size(), 10);
}

void EqomarchyTests::parsesAutoEqAndPreamp() {
    const QString text = QStringLiteral(
        "Preamp: -6.0 dB\n"
        "Filter 1: ON PK Fc 105 Hz Gain 5.5 dB Q 0.70\n"
        "Filter 2: ON PK Fc 1200 Hz Gain -2.5 dB Q 1.41\n");

    const RewResult result = parseRewText(text);
    QVERIFY2(result.ok, qPrintable(result.error));
    QVERIFY(result.hasPreamp);
    QCOMPARE(result.preamp, -6.0);
    QCOMPARE(result.bands.size(), 2);
    QCOMPARE(result.bands.at(1).freq, 1200.0);
    QCOMPARE(result.bands.at(1).gain, -2.5);
}

void EqomarchyTests::parsesChainStyle() {
    const QString text = QStringLiteral(
        "{ type = bq_peaking freq = 100 q = 1.4 gain = -3.0 }\n"
        "{ type = bq_highshelf freq = 8000 q = 0.7 gain = 2.0 }\n");

    const RewResult result = parseRewText(text);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.bands.size(), 2);
    QCOMPARE(result.bands.at(0).type, BandType::Peaking);
    QCOMPARE(result.bands.at(0).freq, 100.0);
    QCOMPARE(result.bands.at(1).type, BandType::HighShelf);
}

void EqomarchyTests::explainsAnEmptyFile() {
    const RewResult result = parseRewText(QStringLiteral("nothing to see here\n"));
    QVERIFY(!result.ok);
    QVERIFY(result.error.contains("REW"));
}

void EqomarchyTests::presetRoundTrip() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    PresetStore store(directory.filePath("presets"));

    Preset preset;
    preset.name = "Office 13 Sep";
    preset.preamp = -5.0;

    Band shelf;
    shelf.enabled = true;
    shelf.type = BandType::LowShelf;
    shelf.freq = 40.0;
    shelf.gain = 5.03;
    shelf.q = 0.707;
    preset.bands.append(shelf);

    Band peak;
    peak.enabled = true;
    peak.freq = 66.5;
    peak.gain = -8.33;
    peak.q = 9.11;
    preset.bands.append(peak);

    QString error;
    QVERIFY2(store.save(preset, &error), qPrintable(error));
    QCOMPARE(store.names(), QStringList{"office-13-sep"});

    Preset loaded;
    QVERIFY2(store.load("Office 13 Sep", &loaded, &error), qPrintable(error));
    QCOMPARE(loaded.name, QString("Office 13 Sep"));
    QCOMPARE(loaded.preamp, -5.0);
    QCOMPARE(loaded.bands.size(), 2);
    QCOMPARE(loaded.bands.at(0).type, BandType::LowShelf);
    QCOMPARE(loaded.bands.at(1).gain, -8.33);

    QVERIFY(store.saveState(loaded));
    Preset state;
    QVERIFY(store.loadState(&state));
    QCOMPARE(state.bands.size(), 2);
}

QTEST_GUILESS_MAIN(EqomarchyTests)

#include "eqomarchy_tests.moc"
