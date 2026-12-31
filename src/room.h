// The room itself, from a tape measure: which surface each echo came off, which
// walls hold on to a note, and what cancels another. It explains what was
// measured and never changes the correction.
//
// Metres, facing the speakers: x from the left wall, y from the wall in front,
// z from the floor.
#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>

inline constexpr double kSoundSpeed = 343.0; // m/s
inline constexpr int kMostThings = 12;

struct Point {
    double x = 0.0, y = 0.0, z = 0.0;
};

// Something in the room: a box, or a flat panel when one of its sizes is 0.
struct Thing {
    QString name;
    Point corner; // the lowest numbers of it
    Point size{0.5, 0.5, 0.5}; // left to right, front to back, up
    bool soft = false; // soaks up most of the treble instead of returning it
    bool check = false; // came from a file, and nobody has said yet that it is right
};

struct Room {
    bool use = false; // the numbers are real, not the ones to start from
    double width = 4.0, length = 5.0, height = 2.4;
    Point speaker[2] = {{1.0, 0.6, 1.0}, {3.0, 0.6, 1.0}};
    Point seat{2.0, 3.0, 1.1};
    QVector<Thing> things;
    QStringList check; // as Thing::check: "walls", "left", "right" and "seat"
    int unchecked() const; // of the walls, places and things; a room is not used before it is 0
};
QJsonObject roomToJson(const Room &room);
Room roomFromJson(const QJsonObject &object); // everything held inside the walls

// A room as a file, for another computer or from a scan; docs/measuring.md has the format.
// Everything read has still to be checked. An empty `error` means that it worked.
QByteArray roomToFile(const Room &room);
Room roomFromFile(const QByteArray &bytes, QString *error);

// A way from a speaker to the seat by one or two surfaces.
struct Path {
    QStringList off;       // their names, in order
    QVector<int> surfaces; // 0 to 5 are left, right, front, back, floor, ceiling; then the things
    bool level = false;    // the first of them lies flat
    bool soft = false;
    QVector<Point> points; // speaker, where it bounces, seat
    double extra = 0.0;    // metres beyond the direct sound
    double db = 0.0;       // against the direct sound, if only soft things soaked it up
    bool blocked = false;  // something stands in the way
};
QVector<Path> soundPaths(const Room &room, bool right);
// Names of the things standing between a speaker and the seat.
QStringList inTheWay(const Room &room, bool right);

// A note that fits between the walls, by how often it does in each direction.
struct Mode {
    int x = 0, y = 0, z = 0;
    double freq = 0.0;
    int directions() const { return (x > 0) + (y > 0) + (z > 0); }
};
QVector<Mode> roomModes(const Room &room, double highestHz);
// 0 to 1: how loud the mode is at a place.
double modeAt(const Room &room, const Mode &mode, const Point &at);

// Matches the room to what was heard. `curves` is Measurer's, `rightLaterMs` the
// measured gap between the speakers. Returns, as maps for the window:
// notes: [{title, text}], modes: [Hz], and left and right, each with paths:
// [{name, points, extra, db, blocked, echo}], echoes: [{number, title, text,
// path}] with path -1 when nothing fits, and causes: [{letter, title, text,
// path, mode}] for the booms and dips of the fit.
QVariantMap explainPlace(const Room &room, const QVariantMap &curves, bool timed, double rightLaterMs);
