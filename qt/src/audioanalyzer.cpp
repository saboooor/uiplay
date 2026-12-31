#include "audioanalyzer.h"

#include <QStandardPaths>
#include <QtConcurrentRun>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <cmath>

namespace {
constexpr int bandCount = 12;
constexpr int sampleRate = 44100;
constexpr int framesPerAnalysis = 2048;
constexpr int bytesPerFrame = 4;
constexpr double pi = 3.14159265358979323846;

struct AnalysisCoefficients
{
    std::array<double, framesPerAnalysis> window;
    std::array<double, bandCount> bands;

    AnalysisCoefficients()
    {
        for (int frame = 0; frame < framesPerAnalysis; ++frame)
            window[frame] = 0.5 - 0.5 * std::cos(2.0 * pi * frame / (framesPerAnalysis - 1));
        for (int band = 0; band < bandCount; ++band) {
            const double fraction = double(band) / double(bandCount - 1);
            const double frequency = 60.0 * std::pow(14000.0 / 60.0, fraction);
            bands[band] = 2.0 * std::cos(2.0 * pi * frequency / sampleRate);
        }
    }
};
}

AudioAnalyzer::AudioAnalyzer(QObject *parent) : QObject(parent)
{
    for (int index = 0; index < bandCount; ++index) {
        m_levels.append(0.0);
        m_bandPeaks.append(0.001);
    }
    m_capture.setStandardErrorFile(QProcess::nullDevice());
    connect(&m_capture, &QProcess::readyReadStandardOutput, this, &AudioAnalyzer::consumeAudio);
    connect(&m_capture, &QProcess::started, this, [this] {
        if (m_stopping)
            m_capture.kill();
    });
    connect(&m_capture, &QProcess::finished, this, &AudioAnalyzer::captureFinished);
    connect(&m_capture, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            captureFinished();
    });
    connect(&m_analysis, &QFutureWatcherBase::finished, this, [this] {
        const bool current = m_analysisState == AnalysisState::Pending;
        m_analysisState = AnalysisState::Idle;
        if (current) {
            const auto result = m_analysis.result();
            m_levels = result.first;
            m_bandPeaks = result.second;
            emit levelsChanged();
        }
        if (!m_buffer.isEmpty())
            consumeAudio();
    });
}

AudioAnalyzer::~AudioAnalyzer()
{
    // Stop capture before its finished signal can access destroyed level data.
    disconnect(&m_capture, nullptr, this, nullptr);
    if (m_capture.state() != QProcess::NotRunning) {
        m_capture.kill();
        m_capture.waitForFinished(1000);
    }
}

void AudioAnalyzer::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    // A quick resume must wait for the previous process to finish, without blocking the UI.
    if (m_stopping)
        return;
    if (active) {
        startCapture();
        return;
    }
    m_stopping = m_capture.state() != QProcess::NotRunning;
    if (m_capture.state() == QProcess::Running)
        m_capture.kill();
    setSilent();
}

void AudioAnalyzer::captureFinished()
{
    if (m_stopping) {
        m_stopping = false;
        if (m_active)
            startCapture();
    } else {
        m_active = false;
        setSilent();
    }
}

void AudioAnalyzer::startCapture()
{
    QString program = QStandardPaths::findExecutable(QStringLiteral("parec"));
    if (program.isEmpty() && !qEnvironmentVariableIsSet("FLATPAK_ID")) {
        setSilent();
        return;
    }

    QStringList arguments{QStringLiteral("--device=@DEFAULT_MONITOR@"), QStringLiteral("--raw"),
                          QStringLiteral("--format=s16le"), QStringLiteral("--rate=44100"),
                          QStringLiteral("--channels=2"), QStringLiteral("--latency-msec=20"),
                          QStringLiteral("--process-time-msec=10")};
    if (qEnvironmentVariableIsSet("FLATPAK_ID")) {
        arguments.prepend(QStringLiteral("parec"));
        arguments.prepend(QStringLiteral("--watch-bus"));
        arguments.prepend(QStringLiteral("--host"));
        program = QStringLiteral("flatpak-spawn");
    }
    m_buffer.clear();
    m_capture.start(program, arguments);
}

void AudioAnalyzer::consumeAudio()
{
    const auto samples = m_capture.readAllStandardOutput();
    if (!m_active || m_stopping)
        return;
    m_buffer += samples;
    constexpr int analysisBytes = framesPerAnalysis * bytesPerFrame;
    // Pipe reads can end in the middle of a stereo frame. Keep those bytes
    // for the next read, even when discarding a backlog.
    const qsizetype completeBytes = m_buffer.size() - m_buffer.size() % bytesPerFrame;
    if (completeBytes < analysisBytes)
        return;

    // Never visualize stale queued audio, and avoid flooding QML with more
    // updates than it can render smoothly.
    if (m_analysisState != AnalysisState::Idle
        || (m_lastAnalysis.isValid() && m_lastAnalysis.elapsed() < 33)) {
        if (m_buffer.size() > analysisBytes * 2)
            m_buffer.remove(0, completeBytes - analysisBytes);
        return;
    }
    const QByteArray newest = m_buffer.sliced(completeBytes - analysisBytes, analysisBytes);
    m_buffer.remove(0, completeBytes);
    m_lastAnalysis.restart();
    const QVariantList previous = m_levels;
    const QVariantList previousPeaks = m_bandPeaks;
    m_analysisState = AnalysisState::Pending;
    m_analysis.setFuture(QtConcurrent::run([newest, previous, previousPeaks] {
        return analyze(newest, previous, previousPeaks);
    }));
}

QPair<QVariantList, QVariantList> AudioAnalyzer::analyze(const QByteArray &pcm,
                                                         const QVariantList &previous,
                                                         const QVariantList &previousPeaks)
{
    QVariantList next;
    next.reserve(bandCount);
    QVariantList peaks;
    peaks.reserve(bandCount);

    static const AnalysisCoefficients coefficients;
    double windowed[framesPerAnalysis];
    double signalEnergy = 0.0;
    for (int frame = 0; frame < framesPerAnalysis; ++frame) {
        const char *samples = pcm.constData() + frame * bytesPerFrame;
        const int left = qFromLittleEndian<qint16>(samples);
        const int right = qFromLittleEndian<qint16>(samples + sizeof(qint16));
        const double mono = (left + right) / 65536.0;
        signalEnergy += mono * mono;
        windowed[frame] = mono * coefficients.window[frame];
    }

    // Process independent bands together so the compiler can vectorize the
    // Goertzel recurrence. Quiet but nonzero samples still affect peak decay.
    std::array<double, bandCount> q1{}, q2{};
    if (signalEnergy > 0.0) {
        for (const double sample : windowed) {
            for (int band = 0; band < bandCount; ++band) {
                const double q0 = coefficients.bands[band] * q1[band] - q2[band] + sample;
                q2[band] = q1[band];
                q1[band] = q0;
            }
        }
    }

    const bool silent = std::sqrt(signalEnergy / framesPerAnalysis) < 0.0006;
    for (int band = 0; band < bandCount; ++band) {
        const double a = q1[band], b = q2[band];
        const double energy = a * a + b * b - coefficients.bands[band] * a * b;
        const double power = std::sqrt(std::max(0.0, energy)) / framesPerAnalysis;
        const double peak = std::max(0.00001, std::max(power, previousPeaks[band].toDouble() * 0.975));
        peaks.append(peak);
        const double normalized = silent ? 0.0
            : std::pow(std::clamp(power / peak, 0.0, 1.0), 0.72);
        next.append(previous[band].toDouble() * 0.45 + normalized * 0.55);
    }
    return {next, peaks};
}

void AudioAnalyzer::setSilent()
{
    // A worker may have completed before its finished signal reaches the UI.
    if (m_analysisState == AnalysisState::Pending)
        m_analysisState = AnalysisState::Discard;
    m_buffer.clear();
    m_lastAnalysis.invalidate();
    m_bandPeaks.fill(0.001);
    m_levels.fill(0.0);
    emit levelsChanged();
}
