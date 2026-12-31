#include "engine.h"

#include <pipewire/pipewire.h>
#include <spa/param/props.h>
#include <spa/pod/builder.h>
#include <spa/pod/iter.h>
#include <spa/pod/parser.h>
#include <spa/utils/hook.h>

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <vector>

struct AudioEngine::Private {
    AudioEngine *q = nullptr;

    pw_thread_loop *loop = nullptr;
    pw_context *context = nullptr;
    pw_core *core = nullptr;
    pw_registry *registry = nullptr;
    pw_node *node = nullptr;
    // Where the chain's sound leaves it. Timing is a second, small chain that is
    // loaded into this node while it runs.
    pw_node *out = nullptr;
    uint32_t outId = 0;
    uint32_t cookie = 0; // this run of the daemon
    bool daemonTakesGraphs = false;
    bool timed = false;  // graph has been decided
    QByteArray graph;

    spa_hook coreHook{};
    spa_hook registryHook{};
    spa_hook nodeHook{};

    std::atomic<uint32_t> sinkId{0};
    uint32_t reportedRate = 0;
    QString sinkName = QStringLiteral("recurve.sink");

    bool buildPod(uint8_t *buffer, size_t size,
                  const QVector<QPair<QString, double>> &controls, const spa_pod **pod);
    void readProps(const spa_pod *param);
    void dropNode();
    void dropOut();
    void sendGraph();
};

namespace {

void readParamsPod(const spa_pod *value, QVariantMap *out) {
    spa_pod_parser parser;
    spa_pod_frame frame;
    spa_pod_parser_pod(&parser, value);
    if (spa_pod_parser_push_struct(&parser, &frame) < 0)
        return;

    const char *name = nullptr;
    while (spa_pod_parser_get_string(&parser, &name) >= 0) {
        float f = 0;
        int32_t i = 0;
        bool b = false;
        if (spa_pod_parser_get_float(&parser, &f) >= 0)
            out->insert(QString::fromUtf8(name), f);
        else if (spa_pod_parser_get_int(&parser, &i) >= 0)
            out->insert(QString::fromUtf8(name), i);
        else if (spa_pod_parser_get_bool(&parser, &b) >= 0)
            out->insert(QString::fromUtf8(name), b);
        else {
            struct spa_pod *skip = nullptr;
            if (spa_pod_parser_get_pod(&parser, &skip) < 0)
                break;
        }
    }
}

void onNodeParam(void *data, int seq, uint32_t id, uint32_t index, uint32_t next,
                 const spa_pod *param) {
    (void)seq;
    (void)id;
    (void)index;
    (void)next;
    auto *d = static_cast<AudioEngine::Private *>(data);
    if (param)
        d->readProps(param);
}

const pw_node_events nodeEvents = {
    PW_VERSION_NODE_EVENTS,
    .param = onNodeParam,
};

void onRegistryGlobal(void *data, uint32_t id, uint32_t permissions, const char *type,
                      uint32_t version, const spa_dict *props) {
    (void)permissions;
    (void)version;
    auto *d = static_cast<AudioEngine::Private *>(data);
    if (std::strcmp(type, PW_TYPE_INTERFACE_Node) != 0)
        return;
    const char *name = props ? spa_dict_lookup(props, PW_KEY_NODE_NAME) : nullptr;
    if (name && !d->out && std::strcmp(name, "recurve.out") == 0) {
        d->out = static_cast<pw_node *>(pw_registry_bind(d->registry, id, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, 0));
        d->outId = id;
        d->sendGraph();
        return;
    }
    if (d->node)
        return;
    if (!name || d->sinkName != QString::fromUtf8(name))
        return;

    d->node = static_cast<pw_node *>(pw_registry_bind(d->registry, id, PW_TYPE_INTERFACE_Node,
                                                      PW_VERSION_NODE, 0));
    if (!d->node)
        return;
    pw_node_add_listener(d->node, &d->nodeHook, &nodeEvents, d);
    d->sinkId.store(id);
    Q_EMIT d->q->sinkFound(static_cast<int>(id));
}

void onRegistryGlobalRemove(void *data, uint32_t id) {
    auto *d = static_cast<AudioEngine::Private *>(data);
    if (d->sinkId.load() == id)
        d->dropNode();
    if (d->out && d->outId == id)
        d->dropOut();
}

void onCoreError(void *data, uint32_t id, int seq, int res, const char *message) {
    (void)id;
    (void)seq;
    auto *d = static_cast<AudioEngine::Private *>(data);
    (void)res;
    // This includes the daemon restarting under us: the connection is gone and
    // the backend has to build a new one.
    Q_EMIT d->q->failed(QStringLiteral("PipeWire: %1").arg(QString::fromUtf8(message ? message : "error")));
}

void onCoreInfo(void *data, const pw_core_info *info) {
    auto *d = static_cast<AudioEngine::Private *>(data);
    d->cookie = info->cookie;
    // The daemon may be older than our library: upgraded, but not restarted.
    const QList<QByteArray> version = QByteArray(info->version ? info->version : "").split('.');
    const int major = version.value(0).toInt(), minor = version.value(1).toInt();
    d->daemonTakesGraphs = major > 1 || (major == 1 && minor >= 6);
    d->sendGraph();
}

const pw_core_events coreEvents = {
    PW_VERSION_CORE_EVENTS,
    .info = onCoreInfo,
    .error = onCoreError,
};

const pw_registry_events registryEvents = {
    PW_VERSION_REGISTRY_EVENTS,
    .global = onRegistryGlobal,
    .global_remove = onRegistryGlobalRemove,
};

} // namespace

bool AudioEngine::Private::buildPod(uint8_t *buffer, size_t size,
                                       const QVector<QPair<QString, double>> &controls,
                                       const spa_pod **pod) {
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, static_cast<uint32_t>(size));
    spa_pod_frame frames[2];

    spa_pod_builder_push_object(&builder, &frames[0], SPA_TYPE_OBJECT_Props, SPA_PARAM_Props);
    spa_pod_builder_prop(&builder, SPA_PROP_params, 0);
    spa_pod_builder_push_struct(&builder, &frames[1]);
    for (const auto &control : controls) {
        const QByteArray name = control.first.toUtf8();
        spa_pod_builder_string(&builder, name.constData());
        spa_pod_builder_float(&builder, static_cast<float>(control.second));
    }
    spa_pod_builder_pop(&builder, &frames[1]);

    const spa_pod *result = static_cast<const spa_pod *>(spa_pod_builder_pop(&builder, &frames[0]));
    if (result == nullptr)
        return false;
    *pod = result;
    return true;
}

void AudioEngine::Private::readProps(const spa_pod *param) {
    if (!spa_pod_is_object_type(param, SPA_TYPE_OBJECT_Props))
        return;
    QVariantMap values;
    const auto *object = reinterpret_cast<const spa_pod_object *>(param);
    const spa_pod_prop *prop;
    SPA_POD_OBJECT_FOREACH(object, prop) {
        if (prop->key == SPA_PROP_params)
            readParamsPod(&prop->value, &values);
        else if (prop->key == SPA_PROP_rate) {
            // The filter chain follows the graph now, so its running rate can
            // change under us: 44.1 kHz for CD material, 88.2/96 for hi-res.
            // The biquad coefficients are rate dependent, so whoever draws or
            // applies the curve needs to hear about it.
            spa_fraction fraction = {0, 1};
            if (spa_pod_get_fraction(&prop->value, &fraction) >= 0 && fraction.num > 0
                && fraction.num != reportedRate) {
                reportedRate = fraction.num;
                Q_EMIT q->rateChanged(static_cast<int>(fraction.num));
            }
        }
    }
    if (!values.isEmpty())
        Q_EMIT q->controlsRead(values);
}

void AudioEngine::Private::dropNode() {
    if (node) {
        spa_hook_remove(&nodeHook);
        pw_proxy_destroy(reinterpret_cast<pw_proxy *>(node));
        node = nullptr;
    }
    sinkId.store(0);
    Q_EMIT q->sinkLost();
}

void AudioEngine::Private::dropOut() {
    if (out)
        pw_proxy_destroy(reinterpret_cast<pw_proxy *>(out));
    out = nullptr;
}

// With the loop locked. Loading a chain restarts its filters, which can be
// heard, so one that is loaded already is left alone. The node cannot be asked,
// and the window and the service both get here; hence the note.
void AudioEngine::Private::sendGraph() {
    if (!out || !timed || !daemonTakesGraphs)
        return;
    const QString place = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    QFile note(place + "/recurve-timing");
    const QByteArray node = QByteArray::number(cookie) + " " + QByteArray::number(outId) + "\n";
    QByteArray before;
    if (note.open(QIODevice::ReadOnly))
        before = note.readAll();
    note.close();
    // Untouched since the daemon started, it has none.
    if (before == node + graph || (graph.isEmpty() && !before.startsWith(node)))
        return;

    std::vector<uint8_t> buffer(size_t(graph.size()) + 1024);
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer.data(), uint32_t(buffer.size()));
    spa_pod_frame frames[2];
    spa_pod_builder_push_object(&builder, &frames[0], SPA_TYPE_OBJECT_Props, SPA_PARAM_Props);
    spa_pod_builder_prop(&builder, SPA_PROP_params, 0);
    spa_pod_builder_push_struct(&builder, &frames[1]);
    spa_pod_builder_string(&builder, "audioconvert.filter-graph.0");
    spa_pod_builder_string(&builder, graph.constData());
    spa_pod_builder_pop(&builder, &frames[1]);
    const auto *pod = static_cast<const spa_pod *>(spa_pod_builder_pop(&builder, &frames[0]));
    if (!pod || pw_node_set_param(out, SPA_PARAM_Props, 0, pod) < 0)
        return;
    if (note.open(QIODevice::WriteOnly | QIODevice::Truncate))
        note.write(node + graph);
}

AudioEngine::AudioEngine(QObject *parent) : QObject(parent), d(new Private) {
    d->q = this;
}

AudioEngine::~AudioEngine() {
    stop();
    delete d;
}

bool AudioEngine::start() {
    if (d->loop)
        return d->core != nullptr;

    pw_init(nullptr, nullptr);

    d->loop = pw_thread_loop_new("recurve", nullptr);
    if (!d->loop)
        return false;
    d->context = pw_context_new(pw_thread_loop_get_loop(d->loop), nullptr, 0);
    if (!d->context) {
        pw_thread_loop_destroy(d->loop);
        d->loop = nullptr;
        return false;
    }
    d->core = pw_context_connect(d->context, nullptr, 0);
    if (!d->core) {
        pw_context_destroy(d->context);
        pw_thread_loop_destroy(d->loop);
        d->context = nullptr;
        d->loop = nullptr;
        return false;
    }

    pw_core_add_listener(d->core, &d->coreHook, &coreEvents, d);
    d->registry = pw_core_get_registry(d->core, PW_VERSION_REGISTRY, 0);
    pw_registry_add_listener(d->registry, &d->registryHook, &registryEvents, d);
    pw_thread_loop_start(d->loop);
    return true;
}

void AudioEngine::stop() {
    if (!d->loop)
        return;
    pw_thread_loop_lock(d->loop);
    d->dropNode();
    d->dropOut();
    pw_thread_loop_unlock(d->loop);
    pw_thread_loop_stop(d->loop);
    if (d->registry) {
        pw_proxy_destroy(reinterpret_cast<pw_proxy *>(d->registry));
        d->registry = nullptr;
    }
    if (d->core) {
        pw_core_disconnect(d->core);
        d->core = nullptr;
    }
    pw_context_destroy(d->context);
    d->context = nullptr;
    pw_thread_loop_destroy(d->loop);
    d->loop = nullptr;
}

bool AudioEngine::connected() const { return d->core != nullptr; }
bool AudioEngine::hasSink() const { return d->node != nullptr; }
int AudioEngine::sinkId() const { return static_cast<int>(d->sinkId.load()); }

void AudioEngine::requestControls() {
    if (!d->loop || !d->node)
        return;
    pw_thread_loop_lock(d->loop);
    pw_node_enum_params(d->node, 0, SPA_PARAM_Props, 0, UINT32_MAX, nullptr);
    pw_thread_loop_unlock(d->loop);
}

QString AudioEngine::state() const {
    return !connected() ? QStringLiteral("offline") : hasSink() ? QStringLiteral("live") : QStringLiteral("missing");
}

// PipeWire 1.4 takes a chain into a running node as well, but falls silent the
// next time something plays.
bool AudioEngine::alignsTime() { return pw_check_library_version(1, 6, 0); }

namespace {

// The timing chain, in PipeWire's own words. Empty when there is nothing to do,
// or when the files cannot be written.
QByteArray timingGraph(const Timing &timing, QString *problem) {
    const bool delays = timing.leftDelayMs > 0.0 || timing.rightDelayMs > 0.0;
    if (!timing.phase() && !delays)
        return {};
    const QByteArray name = phaseName(timing);
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/recurve";
    QByteArray nodes, links;
    for (const bool right : {false, true}) {
        const QByteArray side = right ? "right" : "left";
        const double ms = right ? timing.rightDelayMs : timing.leftDelayMs;
        nodes += "{ type = builtin name = " + side + "Delay label = delay config = { max-delay = 0.06 } control = { "
                 "\"Delay (s)\" = " + QByteArray::number(ms / 1000.0, 'f', 6) + " } } ";
        if (!timing.phase())
            continue;
        // It takes the one made for the rate it runs at.
        QJsonArray files;
        for (const int rate : kPhaseRates) {
            const QString path = folder + "/" + phaseFileName(name, rate, right);
            files.append(path);
            if (QFile::exists(path))
                continue;
            QSaveFile file(path);
            if (!QDir().mkpath(folder) || !file.open(QIODevice::WriteOnly)
                || file.write(wavFile(phaseFilter(right ? timing.right : timing.left, rate, phaseLatencyMs(timing)), rate)) < 0 || !file.commit()) {
                *problem = path;
                return {};
            }
        }
        nodes += "{ type = builtin name = " + side + " label = convolver config = { filename = "
                 + QJsonDocument(files).toJson(QJsonDocument::Compact) + " } } ";
        links += "{ output = \"" + side + ":Out\" input = \"" + side + "Delay:In\" } ";
    }
    if (timing.phase()) {
        // Those of earlier corrections.
        const QDir old(folder);
        for (const QString &file : old.entryList({"recurve-phase-*.wav"}, QDir::Files)) {
            if (!file.startsWith(QString::fromLatin1(name)))
                QFile::remove(old.filePath(file));
        }
    }
    const QByteArray inputs = timing.phase() ? "\"left:In\" \"right:In\"" : "\"leftDelay:In\" \"rightDelay:In\"";
    return "{ nodes = [ " + nodes + "] links = [ " + links + "] inputs = [ " + inputs
           + " ] outputs = [ \"leftDelay:Out\" \"rightDelay:Out\" ] }";
}

} // namespace

void AudioEngine::play(const QVector<Band> &left, const QVector<Band> &right, double preamp, const Timing &timing) {
    QVector<QPair<QString, double>> controls;
    controls.reserve(2 * (kMaxBands * 9 + 1));
    // An engine from before the speakers were separate has only the left
    // names, plays them on both sides and ignores the rest.
    const auto side = [&](const QVector<Band> &bands, const QString &prefix, const QString &preampName, double trim) {
        for (int i = 0; i < bands.size(); ++i) {
            const Band &band = bands[i];
            const QString base = prefix + QString::number(i);

            // Every band owns a low shelf, a peak and a high shelf node, always
            // in the chain. A type with zero gain is transparent, so switching
            // type is just a matter of which one carries the gain.
            const auto node = [&](const char *name, BandType type) {
                controls.append({base + name + ":Freq", band.freq});
                controls.append({base + name + ":Q", band.q});
                controls.append({base + name + ":Gain", band.enabled && band.type == type ? band.gain : 0.0});
            };
            node("ls", BandType::LowShelf);
            node("pk", BandType::Peaking);
            node("hs", BandType::HighShelf);
        }
        // A high shelf at DC is a pure gain, which is exactly what a preamp is.
        controls.append({preampName + ":Gain", preamp + trim});
    };
    side(left, QStringLiteral("b"), QStringLiteral("pre"), timing.leftTrimDb);
    side(right, QStringLiteral("r"), QStringLiteral("rpre"), timing.rightTrimDb);

    if (!d->loop || !d->node)
        return;
    QString problem;
    const QByteArray graph = alignsTime() ? timingGraph(timing, &problem) : QByteArray();
    if (!problem.isEmpty())
        qWarning().noquote() << "Could not write" << problem;
    uint8_t buffer[32768];
    const spa_pod *pod = nullptr;
    if (!d->buildPod(buffer, sizeof(buffer), controls, &pod))
        return;
    pw_thread_loop_lock(d->loop);
    if (d->node)
        pw_node_set_param(d->node, SPA_PARAM_Props, 0, pod);
    if (alignsTime()) {
        d->graph = graph;
        d->timed = true;
        d->sendGraph();
    }
    pw_thread_loop_unlock(d->loop);
}
