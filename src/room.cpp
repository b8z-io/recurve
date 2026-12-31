#include "room.h"

#include <QJsonDocument>
#include <QCoreApplication>
#include <QJsonArray>

#include <algorithm>
#include <cmath>

namespace {

QString tr(const char *text) { return QCoreApplication::translate("Room", text); }
QString metres(double value) { return tr("%1 m").arg(value, 0, 'f', 2); }

Point operator+(const Point &a, const Point &b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Point operator-(const Point &a, const Point &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Point operator*(const Point &a, double by) { return {a.x * by, a.y * by, a.z * by}; }
double dot(const Point &a, const Point &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
double distance(const Point &a, const Point &b) { return std::sqrt(dot(a - b, a - b)); }

// What a soft surface takes from 1 to 6 kHz, where echoes are heard.
constexpr double kSoftDb = 8.0;
// Nearer to a wall than this, a thing stands against it.
constexpr double kAgainst = 0.01;

// A flat rectangle at any angle, so that a scan can bring its own.
struct Surface {
    QString name;
    Point corner, across, along; // the two sides, at right angles
    int owner = 0; // as in Path::surfaces
    bool soft = false;

    Point normal() const {
        const Point n{across.y * along.z - across.z * along.y, across.z * along.x - across.x * along.z,
                      across.x * along.y - across.y * along.x};
        return n * (1.0 / std::sqrt(std::max(dot(n, n), 1e-18)));
    }
    double height(const Point &p) const { return dot(p - corner, normal()); }
    Point mirrored(const Point &p) const { return p - normal() * (2.0 * height(p)); }
    bool level() const { return std::abs(normal().z) > 0.7; }
    // Where the line between two points on opposite sides goes through it.
    bool crossed(const Point &a, const Point &b, Point *where) const {
        const double from = height(a), to = height(b);
        if (from * to >= 0.0 || std::abs(from) < 1e-6 || std::abs(to) < 1e-6)
            return false;
        *where = a + (b - a) * (from / (from - to));
        const double u = dot(*where - corner, across) / dot(across, across);
        const double v = dot(*where - corner, along) / dot(along, along);
        return u >= 0.0 && u <= 1.0 && v >= 0.0 && v <= 1.0;
    }
};

double &part(Point &p, int axis) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; }
double part(const Point &p, int axis) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; }

bool within(const Thing &thing, const Point &p) {
    for (int axis = 0; axis < 3; ++axis) {
        const double from = part(thing.corner, axis), size = part(thing.size, axis);
        if (size <= 0.0 || part(p, axis) <= from || part(p, axis) >= from + size)
            return false;
    }
    return true;
}

// The six walls, then what each thing shows of itself to this speaker and seat.
QVector<Surface> surfacesOf(const Room &room, const Point &speaker) {
    const double w = room.width, l = room.length, h = room.height;
    const Point walls{w, l, h};
    QVector<Surface> all{{tr("left wall"), {0, 0, 0}, {0, l, 0}, {0, 0, h}, 0},
                         {tr("right wall"), {w, 0, 0}, {0, l, 0}, {0, 0, h}, 1},
                         {tr("front wall"), {0, 0, 0}, {w, 0, 0}, {0, 0, h}, 2},
                         {tr("back wall"), {0, l, 0}, {w, 0, 0}, {0, 0, h}, 3},
                         {tr("floor"), {0, 0, 0}, {w, 0, 0}, {0, l, 0}, 4},
                         {tr("ceiling"), {0, 0, h}, {w, 0, 0}, {0, l, 0}, 5}};
    for (int i = 0; i < room.things.size(); ++i) {
        const Thing &thing = room.things[i];
        // A speaker let into a cabinet, or a head among the cushions, is not
        // shut in by them.
        if (within(thing, speaker) || within(thing, room.seat))
            continue;
        for (int axis = 0; axis < 3; ++axis) {
            const int one = (axis + 1) % 3, other = (axis + 2) % 3;
            const double from = part(thing.corner, axis), size = part(thing.size, axis);
            if (part(thing.size, one) <= 0.0 || part(thing.size, other) <= 0.0)
                continue;
            Point across, along;
            part(across, one) = part(thing.size, one);
            part(along, other) = part(thing.size, other);
            const auto add = [&](double at) {
                Point corner = thing.corner;
                part(corner, axis) = at;
                all.append({thing.name, corner, across, along, 6 + i, thing.soft});
            };
            if (size <= 0.0) {
                // A window in a wall counts instead of the wall, so just before it.
                add(std::clamp(from, kAgainst / 2, part(walls, axis) - kAgainst / 2));
                continue;
            }
            // The side against a wall or on the floor is out of reach.
            if (from > kAgainst)
                add(from);
            if (from + size < part(walls, axis) - kAgainst)
                add(from + size);
        }
    }
    return all;
}

bool blocked(const QVector<Surface> &all, const Point &a, const Point &b) {
    for (int i = 6; i < all.size(); ++i) {
        // What it bounces off is touched, not crossed.
        Point where;
        if (all[i].crossed(a, b, &where))
            return true;
    }
    return false;
}

// Where on a surface, in words to find it with a tape measure.
QString place(const Path &path) {
    const Point &at = path.points[1];
    if (path.level)
        return tr("%1 from the left wall and %2 from the front wall").arg(metres(at.x), metres(at.y));
    if (path.surfaces.first() < 2)
        return tr("%1 from the front wall and %2 up").arg(metres(at.y), metres(at.z));
    if (path.surfaces.first() < 4)
        return tr("%1 from the left wall and %2 up").arg(metres(at.x), metres(at.z));
    return tr("%1 from the left wall, %2 from the front wall and %3 up").arg(metres(at.x), metres(at.y), metres(at.z));
}

QVariantList coordinates(const Point &p) { return {p.x, p.y, p.z}; }

} // namespace

QJsonObject roomToJson(const Room &room) {
    const auto point = [](const Point &p) { return QJsonArray{p.x, p.y, p.z}; };
    QJsonArray things;
    for (const Thing &thing : room.things)
        things.append(QJsonObject{{"name", thing.name}, {"corner", point(thing.corner)}, {"size", point(thing.size)},
                                  {"soft", thing.soft}, {"check", thing.check}});
    return {{"use", room.use}, {"width", room.width}, {"length", room.length}, {"height", room.height},
            {"left", point(room.speaker[0])}, {"right", point(room.speaker[1])}, {"seat", point(room.seat)},
            {"things", things}, {"check", QJsonArray::fromStringList(room.check)}};
}

int Room::unchecked() const {
    return int(check.size() + std::count_if(things.begin(), things.end(), [](const Thing &thing) { return thing.check; }));
}

QByteArray roomToFile(const Room &room) {
    QJsonObject object = roomToJson(room);
    object.remove("use");
    object.remove("check");
    QJsonArray things = object.value("things").toArray();
    for (QJsonValueRef value : things) {
        QJsonObject thing = value.toObject();
        thing.remove("check");
        value = thing;
    }
    object.insert("things", things);
    object.insert("recurve_room", 1);
    return QJsonDocument(object).toJson();
}

Room roomFromFile(const QByteArray &bytes, QString *error) {
    const QJsonObject object = QJsonDocument::fromJson(bytes).object();
    if (object.value("recurve_room").toInt(1) > 1) {
        *error = tr("That room file was made by a newer Recurve.");
        return {};
    }
    for (const char *size : {"width", "length", "height"}) {
        if (object.value(size).toDouble() <= 0.0) {
            *error = tr("That is not a room file: it needs a width, a length and a height in metres.");
            return {};
        }
    }
    error->clear();
    Room room = roomFromJson(object);
    room.use = false;
    room.check = QStringList{"walls", "left", "right", "seat"};
    for (Thing &thing : room.things)
        thing.check = true;
    return room;
}

Room roomFromJson(const QJsonObject &object) {
    Room room;
    room.use = object.value("use").toBool();
    room.width = std::clamp(object.value("width").toDouble(room.width), 1.0, 30.0);
    room.length = std::clamp(object.value("length").toDouble(room.length), 1.0, 30.0);
    room.height = std::clamp(object.value("height").toDouble(room.height), 1.5, 12.0);
    // Never quite in a wall, where a reflection has no direction.
    const auto point = [&](const QJsonValue &value, const Point &otherwise) {
        const QJsonArray p = value.toArray();
        return Point{std::clamp(p.at(0).toDouble(otherwise.x), 0.02, room.width - 0.02),
                     std::clamp(p.at(1).toDouble(otherwise.y), 0.02, room.length - 0.02),
                     std::clamp(p.at(2).toDouble(otherwise.z), 0.02, room.height - 0.02)};
    };
    room.speaker[0] = point(object.value("left"), room.speaker[0]);
    room.speaker[1] = point(object.value("right"), room.speaker[1]);
    room.seat = point(object.value("seat"), room.seat);
    for (const QJsonValue &value : object.value("things").toArray()) {
        if (room.things.size() >= kMostThings)
            break;
        const QJsonObject one = value.toObject();
        Thing thing;
        thing.name = one.value("name").toString().simplified().left(40);
        if (thing.name.isEmpty())
            thing.name = tr("something");
        thing.soft = one.value("soft").toBool();
        thing.check = one.value("check").toBool();
        const QJsonArray corner = one.value("corner").toArray(), size = one.value("size").toArray();
        thing.corner = {corner.at(0).toDouble(0.5), corner.at(1).toDouble(0.5), corner.at(2).toDouble()};
        thing.size = {size.at(0).toDouble(0.5), size.at(1).toDouble(0.5), size.at(2).toDouble(0.5)};
        if (size.isEmpty() && one.contains("across")) {
            // As 0.8.0 wrote it: something level, or upright and facing the seat.
            const double across = one.value("across").toDouble(), along = one.value("along").toDouble();
            thing.size = one.value("upright").toBool() ? Point{across, 0.0, along} : Point{across, along, 0.0};
        }
        const Point walls{room.width, room.length, room.height};
        bool flat = false;
        for (int axis = 0; axis < 3; ++axis) {
            double &wide = part(thing.size, axis), &from = part(thing.corner, axis);
            // Flat in one direction at most.
            const bool none = wide <= 0.0 && !flat;
            flat = flat || none;
            wide = none ? 0.0 : std::clamp(wide, 0.05, part(walls, axis));
            from = std::clamp(from, 0.0, part(walls, axis) - wide);
        }
        room.things.append(thing);
    }
    for (const char *part : {"walls", "left", "right", "seat"}) {
        if (object.value("check").toArray().contains(QString(part)))
            room.check.append(part);
    }
    room.use = room.use && room.unchecked() == 0;
    return room;
}

QVector<Path> soundPaths(const Room &room, bool right) {
    const Point from = room.speaker[right], to = room.seat;
    const QVector<Surface> all = surfacesOf(room, from);
    const double direct = std::max(distance(from, to), 0.05);
    QVector<Path> paths;
    const auto add = [&](const QVector<int> &over, const QVector<Point> &points) {
        Path path;
        path.points = points;
        double length = 0.0;
        for (int i = 1; i < points.size(); ++i) {
            length += distance(points[i - 1], points[i]);
            path.blocked = path.blocked || blocked(all, points[i - 1], points[i]);
        }
        for (const int i : over) {
            path.off << all[i].name;
            path.surfaces << all[i].owner;
            path.soft = path.soft || all[i].soft;
        }
        path.level = all[over.first()].level();
        path.extra = length - direct;
        path.db = 20.0 * std::log10(direct / length) - (path.soft ? kSoftDb : 0.0);
        paths.append(path);
    };
    // The way over a mirror is the straight line from the speaker's reflection.
    for (int i = 0; i < all.size(); ++i) {
        Point hit;
        if (all[i].height(from) * all[i].height(to) > 0.0 && all[i].crossed(all[i].mirrored(from), to, &hit))
            add({i}, {from, hit, to});
    }
    for (int i = 0; i < 6; ++i) {
        for (int k = 0; k < 6; ++k) {
            if (i == k)
                continue;
            const Point once = all[i].mirrored(from);
            Point first, second;
            if (all[k].crossed(all[k].mirrored(once), to, &second) && all[i].crossed(once, second, &first))
                add({i, k}, {from, first, second, to});
        }
    }
    std::sort(paths.begin(), paths.end(), [](const Path &a, const Path &b) { return a.extra < b.extra; });
    return paths;
}

QStringList inTheWay(const Room &room, bool right) {
    QStringList names;
    const QVector<Surface> all = surfacesOf(room, room.speaker[right]);
    for (int i = 6; i < all.size(); ++i) {
        Point where;
        if (all[i].crossed(room.speaker[right], room.seat, &where) && !names.contains(all[i].name))
            names << all[i].name;
    }
    return names;
}

QVector<Mode> roomModes(const Room &room, double highestHz) {
    QVector<Mode> modes;
    const auto most = [&](double size) { return int(highestHz * 2.0 * size / kSoundSpeed); };
    for (int x = 0; x <= most(room.width); ++x) {
        for (int y = 0; y <= most(room.length); ++y) {
            for (int z = 0; z <= most(room.height); ++z) {
                const double freq = kSoundSpeed / 2.0
                                    * std::sqrt(std::pow(x / room.width, 2) + std::pow(y / room.length, 2)
                                                + std::pow(z / room.height, 2));
                if (x + y + z > 0 && freq <= highestHz)
                    modes.append({x, y, z, freq});
            }
        }
    }
    std::sort(modes.begin(), modes.end(), [](const Mode &a, const Mode &b) { return a.freq < b.freq; });
    return modes;
}

double modeAt(const Room &room, const Mode &mode, const Point &at) {
    return std::abs(std::cos(M_PI * mode.x * at.x / room.width) * std::cos(M_PI * mode.y * at.y / room.length)
                    * std::cos(M_PI * mode.z * at.z / room.height));
}

namespace {

// How to be rid of a single reflection, and where.
QString remedy(const Path &path) {
    const QString where = place(path);
    if (path.soft)
        return tr("It lands %1.").arg(where);
    if (path.surfaces.first() > 5)
        return path.level ? tr("It lands %1. Something soft on it, or moving it, quietens the echo.").arg(where)
                          : tr("It lands %1. Turning or moving it a little sends the echo elsewhere.").arg(where);
    return tr("It lands %1. Something soft there quietens it.").arg(where);
}

QString named(const Path &path) {
    return path.off.size() == 1 ? path.off.first() : tr("%1, then %2").arg(path.off.first(), path.off.last());
}

// At this level, in dB, it is not a reflection of the direct sound.
constexpr double kLoudestEcho = -1.0;
// A second way whose score is this near the best may just as well be the one.
constexpr double kRival = 0.6;

QVariantList explainEchoes(const QVector<Path> &paths, const QVariantList &echoes, QVector<int> *used) {
    struct Match { int echo, path; double score; };
    QVector<Match> matches;
    for (int e = 0; e < echoes.size(); ++e) {
        const QVariantMap echo = echoes[e].toMap();
        const double heard = echo.value("ms").toDouble() * kSoundSpeed / 1000.0, db = echo.value("db").toDouble();
        for (int p = 0; p < paths.size(); ++p) {
            // A tape measure and the middle of a speaker are only so exact.
            const double allowed = 0.12 + 0.03 * paths[p].extra;
            const double off = std::abs(paths[p].extra - heard) / allowed;
            // A speaker turned away from the seat makes echoes seem louder, but
            // only so much, and never louder than itself.
            if (off > 1.0 || paths[p].blocked || db > kLoudestEcho || db > paths[p].db + 6.0)
                continue;
            // Two bounces are weaker than one, and none is louder than its way allows.
            const double louder = std::max(0.0, db - paths[p].db - 2.0) / 6.0;
            matches.append({e, p, off + 0.5 * (paths[p].off.size() - 1) + louder});
        }
    }
    std::sort(matches.begin(), matches.end(), [](const Match &a, const Match &b) { return a.score < b.score; });
    QVector<int> chosen(echoes.size(), -1), also(echoes.size(), -1);
    used->fill(-1, paths.size());
    QVector<double> score(echoes.size(), 0.0);
    for (const Match &match : std::as_const(matches)) {
        if (chosen[match.echo] < 0 && (*used)[match.path] < 0) {
            chosen[match.echo] = match.path;
            score[match.echo] = match.score;
            (*used)[match.path] = match.echo;
        }
    }
    for (const Match &match : std::as_const(matches)) {
        if (chosen[match.echo] >= 0 && match.path != chosen[match.echo] && also[match.echo] < 0
            && match.score < score[match.echo] + kRival)
            also[match.echo] = match.path;
    }
    QVariantList list;
    for (int e = 0; e < echoes.size(); ++e) {
        const QVariantMap echo = echoes[e].toMap();
        const double heard = echo.value("ms").toDouble() * kSoundSpeed / 1000.0;
        const QString what = tr("%1 ms, %2 dB").arg(echo.value("ms").toDouble(), 0, 'f', 1).arg(qRound(echo.value("db").toDouble()));
        QString title, text;
        if (chosen[e] < 0) {
            title = tr("%1: not found").arg(what);
            // Three bounces and more are too many to tell apart.
            text = echo.value("db").toDouble() > kLoudestEcho
                       ? tr("As loud as the speaker itself, which no single bounce is. Something may stand in the "
                            "speaker's way, or the sweep was disturbed.")
                   : heard > 3.5 ? tr("It travelled %1 further. This late, sound has usually bounced three times or more.").arg(metres(heard))
                               : tr("It travelled %1 further, and nothing entered here fits that. If the room holds more than "
                                    "is entered, add it under Measurements.").arg(metres(heard));
        } else {
            const Path &path = paths[chosen[e]];
            // So many ways have two bounces that one always comes close, and
            // a thing nobody entered can be about as far as a wall.
            // And in a small room several walls are.
            const bool sure = path.off.size() == 1 && std::abs(path.extra - heard) < 0.07 && also[e] < 0;
            title = (!sure ? tr("%1: perhaps %2") : tr("%1: %2")).arg(what, named(path));
            text = tr("Heard %1 further than the direct sound; this way is %2.").arg(metres(heard), metres(path.extra));
            if (also[e] >= 0)
                text += " " + tr("It could also be: %1.").arg(named(paths[also[e]]));
            if (path.off.size() == 1)
                text += " " + remedy(path);
        }
        list.append(QVariantMap{{"number", e + 1}, {"title", title}, {"text", text}, {"path", chosen[e]}});
    }
    return list;
}

// What the room does to a boom or a dip of the fit, or an empty map.
QVariantMap cause(const Room &room, bool right, const QVector<Path> &paths, const QVariantMap &hint) {
    const double freq = hint.value("freq").toDouble();
    if (hint.value("kind") == "boom") {
        const Mode *best = nullptr;
        double bestScore = 0.0;
        const QVector<Mode> modes = roomModes(room, 260.0);
        for (const Mode &mode : modes) {
            // Walls give a little, so a note is never quite where a ruler puts it.
            const double off = std::abs(std::log2(mode.freq / freq)) / 0.09;
            if (off > 1.0)
                continue;
            const double heard = std::sqrt(modeAt(room, mode, room.seat) * modeAt(room, mode, room.speaker[right]));
            const double score = (1.0 - 0.7 * off) * (0.2 + heard) / mode.directions();
            if (score > bestScore) {
                bestScore = score;
                best = &mode;
            }
        }
        if (!best || freq > 250.0)
            return {};
        QString text;
        if (best->directions() == 1) {
            const int times = best->x + best->y + best->z;
            const double size = best->x ? room.width : best->y ? room.length : room.height;
            text = (best->x   ? tr("The left and right walls are %1 apart, which holds a note near %2 Hz.")
                    : best->y ? tr("The front and back walls are %1 apart, which holds a note near %2 Hz.")
                              : tr("Floor and ceiling are %1 apart, which holds a note near %2 Hz."))
                       .arg(metres(size)).arg(qRound(best->freq));
            // The quiet spots are at odd quarters of its wave; the one nearest the seat.
            const double here = best->x ? room.seat.x : best->y ? room.seat.y : room.seat.z;
            double quiet = 0.0;
            for (int k = 0; k < times; ++k) {
                const double at = size * (2 * k + 1) / (2.0 * times);
                if (k == 0 || std::abs(at - here) < std::abs(quiet - here))
                    quiet = at;
            }
            text += " " + (best->x   ? tr("It is loudest at the walls and quietest %1 from the left wall; you sit at %2.")
                           : best->y ? tr("It is loudest at the walls and quietest %1 from the front wall; you sit at %2.")
                                     : tr("It is loudest at floor and ceiling and quietest %1 up; your ears are at %2."))
                              .arg(metres(quiet), metres(here));
        } else {
            text = tr("A note near %1 Hz fits this room by bouncing off several walls in turn. It is loudest in the corners.")
                       .arg(qRound(best->freq));
        }
        return {{"title", hint.value("title")}, {"text", text}, {"path", -1},
                {"mode", QVariantList{best->x, best->y, best->z}}};
    }
    if (hint.value("kind") == "dip") {
        int best = -1;
        double bestScore = 1e9;
        for (int p = 0; p < paths.size(); ++p) {
            if (paths[p].off.size() > 1 || paths[p].extra < 0.05)
                continue;
            for (const int half : {1, 3}) {
                const double off = std::abs(std::log2(half * kSoundSpeed / (2.0 * paths[p].extra) / freq)) / 0.13;
                // Weak copies cannot cancel much.
                const double score = off + (half == 3 ? 0.4 : 0.0) + std::max(0.0, -9.0 - paths[p].db) / 4.0;
                if (off < 1.0 && score < bestScore) {
                    bestScore = score;
                    best = p;
                }
            }
        }
        if (best < 0)
            return {};
        return {{"title", hint.value("title")},
                {"text", tr("The %1 returns the sound %2 later, just out of step with the direct sound at this note, "
                            "so the two cancel. Moving the speaker or the seat moves the dip; a boost does not fill it.")
                             .arg(paths[best].off.first(), metres(paths[best].extra))},
                {"path", best}, {"mode", QVariantList()}};
    }
    return {};
}

} // namespace

QVariantMap explainPlace(const Room &room, const QVariantMap &curves, bool timed, double rightLaterMs) {
    QVariantMap found;
    QVariantList notes;
    const auto note = [&](const QString &title, const QString &text) {
        notes.append(QVariantMap{{"title", title}, {"text", text}});
    };
    for (const bool right : {false, true}) {
        const QString side = right ? "right" : "left";
        QVariantMap curve = curves.value(side).toMap();
        if (curve.isEmpty())
            curve = curves.value(side + "Shared").toMap();
        const QVector<Path> paths = soundPaths(room, right);
        QVector<int> used(paths.size(), -1);
        QVariantList echoes, causes, ways;
        if (room.use) {
            const double slipped = curve.value("slippedMs").toDouble();
            // Nothing in it is where it seems to be.
            echoes = explainEchoes(slipped != 0.0 ? QVector<Path>() : paths, curve.value("echoes").toList(), &used);
            if (slipped != 0.0) {
                for (QVariant &echo : echoes) {
                    QVariantMap one = echo.toMap();
                    one.insert("text", tr("Not matched, because this sweep slipped."));
                    echo = one;
                }
                note(right ? tr("The right sweep slipped") : tr("The left sweep slipped"),
                     tr("Its treble and midrange came %1 ms apart, which no room does, so its echoes cannot be named. "
                        "Start over and measure again.").arg(std::abs(slipped), 0, 'f', 1));
            }
            for (const QVariant &hint : curve.value("hints").toList()) {
                QVariantMap one = cause(room, right, paths, hint.toMap());
                if (one.isEmpty())
                    continue;
                one.insert("letter", hint.toMap().value("number"));
                causes.append(one);
            }
        }
        used.resize(paths.size(), -1);
        for (int p = 0; p < paths.size(); ++p) {
            QVariantList points;
            for (const Point &point : paths[p].points)
                points.append(QVariant(coordinates(point)));
            ways.append(QVariantMap{{"name", named(paths[p])}, {"points", points}, {"extra", paths[p].extra},
                                    {"db", paths[p].db}, {"blocked", paths[p].blocked}, {"echo", used[p]}});
        }
        found.insert(side, QVariantMap{{"paths", ways}, {"echoes", echoes}, {"causes", causes}});
        if (room.use && !inTheWay(room, right).isEmpty())
            note(right ? tr("The right speaker is hidden") : tr("The left speaker is hidden"),
                 tr("Straight from it to your seat, the %1 is in the way. That dulls the treble, and no filter brings "
                    "back a clear view.").arg(inTheWay(room, right).join(", ")));
    }
    if (room.use && timed) {
        const double measured = rightLaterMs * kSoundSpeed / 10.0; // cm
        const double entered = 100.0 * (distance(room.speaker[1], room.seat) - distance(room.speaker[0], room.seat));
        const auto further = [](double cm) {
            return cm >= 0 ? tr("the right speaker is %1 cm further away").arg(cm, 0, 'f', 0)
                           : tr("the left speaker is %1 cm further away").arg(-cm, 0, 'f', 0);
        };
        if (std::abs(measured - entered) > 6.0)
            note(tr("Check the tape measure"),
                 tr("Timed by sound, %1. By the numbers here, %2. The echoes below are only as good as those numbers.")
                     .arg(further(measured), further(entered)));
        else
            note(tr("The numbers fit"), tr("The difference between the speakers agrees with the sound to within %1 cm.")
                                            .arg(std::max(1.0, std::ceil(std::abs(measured - entered))), 0, 'f', 0));
    }
    if (room.use) {
        const auto alike = [](double a, double b) { return std::abs(a / b - 1.0) < 0.04; };
        if (alike(room.width, room.length) || alike(room.width, room.height) || alike(room.length, room.height))
            note(tr("Two sides are the same length"),
                 tr("Both hold the same notes, so those are twice as strong. Bass traps in the corners help most here."));
    }
    QVariantList modes;
    double last = 0.0;
    for (const Mode &mode : roomModes(room, 200.0)) {
        if (mode.directions() == 1 && mode.freq > last * 1.01)
            modes.append(last = mode.freq);
    }
    found.insert("modes", modes);
    found.insert("notes", notes);
    return found;
}
