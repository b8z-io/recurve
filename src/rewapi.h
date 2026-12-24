// What Room EQ Wizard says over its REST API, turned into Recurve's own types.
// Pure functions: the connection itself lives in rewsession.h.
#pragma once

#include "band.h"
#include "rew.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

struct RewMeasurement {
    QString uuid;
    QString title;
    QString date;
};

// GET /measurements is an object keyed by index, "1", "2" ... "10".
QVector<RewMeasurement> measurementsFromJson(const QJsonObject &object);

// GET /measurements/:id/filters. Empty slots and disabled filters are left out,
// types the sink cannot run are counted and reported, and when there are more
// than maxBands the ones that move the response least are dropped.
RewResult bandsFromRewFilters(const QJsonArray &filters, int maxBands = kMaxBands);

// The preamp that keeps the highest point of the curve at or below 0 dB. REW's
// API reports filters only, so there is no preamp to read.
double safePreamp(const QVector<Band> &bands, double sampleRate = 48000.0);

// REW sends and takes arrays as Base64 of big-endian 32-bit floats.
QByteArray encodeRewFloats(const QVector<float> &values);
QVector<float> decodeRewFloats(const QByteArray &base64);
