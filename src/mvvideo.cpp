#include "mvvideo.h"
#include "mpvoptions.h"

#include <MpvController>

#include <QDebug>
#include <algorithm>

namespace {
bool isMpvError(const QVariant &r) { return r.metaType() == QMetaType::fromType<ErrorReturn>(); }
} // namespace

MvVideo::MvVideo(QQuickItem *parent) : MpvAbstractItem(parent)
{
    const auto option = [this](const QString &name, const QVariant &value) {
        if (const int err = setPropertyBlocking(name, value); err < 0) qWarning() << "MvVideo option" << name << "failed:" << MpvController::getError(err);
    };
    for (const auto &[name, value] : sharedMpvOptions()) option(name, value);
    for (const auto &[k, v] : {std::pair{"demuxer-max-bytes", QVariant(64 * 1024 * 1024)}, {"demuxer-max-back-bytes", QVariant(8 * 1024 * 1024)},
                                {"gapless-audio", QVariant(QStringLiteral("weak"))}, {"volume", QVariant(80)}, {"hwdec", QVariant(QStringLiteral("auto-safe"))}})
        option(QString::fromLatin1(k), v);

    for (const auto &[prop, fmt] : {std::pair{"time-pos", MPV_FORMAT_DOUBLE}, {"duration", MPV_FORMAT_DOUBLE},
                                    {"pause", MPV_FORMAT_FLAG}, {"eof-reached", MPV_FORMAT_FLAG}})
        observeProperty(QString::fromLatin1(prop), fmt);

    MpvController *c = mpvController();
    connect(c, &MpvController::propertyChanged, this, &MvVideo::onPropertyChanged, Qt::QueuedConnection);
    connect(c, &MpvController::fileLoaded, this, &MvVideo::onFileLoaded, Qt::QueuedConnection);
    connect(c, &MpvController::endFile, this, &MvVideo::onEndFile, Qt::QueuedConnection);
    connect(this, &MpvAbstractItem::ready, this, &MvVideo::onRendererReady);
}

void MvVideo::setSource(const QUrl &source)
{
    if (source == m_source) return;
    m_source = source; m_position = m_duration = 0; m_pendingSeek = -1;
    m_fileLoaded = m_atEof = m_loadPending = false; m_stopped = true;
    setPlaying(false); setHasFrame(false); setError({});
    emit sourceChanged(); emit positionChanged(); emit durationChanged();
    command(QStringList{QStringLiteral("stop")});
    if (!m_source.isEmpty()) { m_loadPending = true; if (m_rendererReady) load(); }
}

void MvVideo::setAmbient(bool ambient)
{
    if (ambient == m_ambient) return;
    m_ambient = ambient;
    setProperty(QStringLiteral("aid"), ambient ? QStringLiteral("no") : QStringLiteral("auto"));
    setProperty(QStringLiteral("loop-file"), ambient ? QStringLiteral("inf") : QStringLiteral("no"));
    emit ambientChanged();
}

void MvVideo::setPosition(double ms)
{
    const double target = m_duration > 0 ? std::clamp(ms, 0.0, m_duration) : std::max(0.0, ms);
    if (!m_fileLoaded) { m_pendingSeek = target; m_position = target; emit positionChanged(); return; }
    m_position = target; emit positionChanged();
    command(QStringList{QStringLiteral("seek"), QString::number(target / 1000.0, 'f', 3), QStringLiteral("absolute"), QStringLiteral("exact")});
}

void MvVideo::play()
{
    if (m_source.isEmpty()) return;
    if (m_atEof || m_stopped) { m_loadPending = true; if (m_rendererReady) load(); return; }
    setPaused(false); setPlaying(true);
}

void MvVideo::pause() { if (!m_source.isEmpty()) { setPaused(true); setPlaying(false); } }

void MvVideo::stop()
{
    command(QStringList{QStringLiteral("stop")});
    m_fileLoaded = m_atEof = m_loadPending = false; m_stopped = true; m_pendingSeek = -1;
    setPlaying(false); setHasFrame(false);
    if (m_position != 0) { m_position = 0; emit positionChanged(); }
}

void MvVideo::load()
{
    if (!m_rendererReady) { m_loadPending = true; return; }
    m_loadPending = m_fileLoaded = m_stopped = m_atEof = false;
    setHasFrame(false); setError({}); setProperty(QStringLiteral("pause"), false);
    if (isMpvError(commandBlocking(QStringList{QStringLiteral("loadfile"), m_source.toString(), QStringLiteral("replace")}))) {
        setError(QStringLiteral("这个 MV 无法播放")); m_stopped = true; setPlaying(false); return;
    }
    setPlaying(true);
}

void MvVideo::onRendererReady() { m_rendererReady = true; if (m_loadPending) load(); }
void MvVideo::setPaused(bool p) { setProperty(QStringLiteral("pause"), p); }
void MvVideo::setPlaying(bool p) { if (p != m_playing) { m_playing = p; emit playingChanged(); } }
void MvVideo::setHasFrame(bool f) { if (f != m_hasFrame) { m_hasFrame = f; emit hasFrameChanged(); } }
void MvVideo::setError(const QString &msg) { if (msg != m_errorString) { m_errorString = msg; emit errorStringChanged(); } }

void MvVideo::onPropertyChanged(const QString &name, const QVariant &value)
{
    if (!value.isValid()) return;
    if (name == QLatin1String("time-pos")) {
        m_position = value.toDouble() * 1000.0; emit positionChanged();
        if (m_fileLoaded && m_position > 0) setHasFrame(true);
    } else if (name == QLatin1String("duration")) {
        if (const double d = value.toDouble() * 1000.0; d > 0) { m_duration = d; emit durationChanged(); }
    } else if (name == QLatin1String("pause")) {
        if (m_fileLoaded && !m_stopped) setPlaying(!value.toBool());
    } else if (name == QLatin1String("eof-reached")) {
        m_atEof = value.toBool();
    }
}

void MvVideo::onFileLoaded()
{
    m_fileLoaded = true; m_stopped = false;
    if (const QVariant d = getProperty(QStringLiteral("duration")); !isMpvError(d) && d.toDouble() > 0) {
        m_duration = d.toDouble() * 1000.0; emit durationChanged();
    }
    if (m_pendingSeek >= 0) {
        const double target = std::exchange(m_pendingSeek, -1);
        m_position = target; emit positionChanged();
        command(QStringList{QStringLiteral("seek"), QString::number(target / 1000.0, 'f', 3), QStringLiteral("absolute"), QStringLiteral("exact")});
    }
    if (m_playing) setPaused(false);
}

void MvVideo::onEndFile(const QString &reason)
{
    m_fileLoaded = false;
    if (reason == QLatin1String("eof")) {
        m_atEof = m_stopped = true; setPlaying(false);
        if (m_duration > 0 && m_position != m_duration) { m_position = m_duration; emit positionChanged(); }
    } else if (reason == QLatin1String("error")) {
        m_stopped = true; setPlaying(false); setError(QStringLiteral("这个 MV 无法播放"));
    }
}
