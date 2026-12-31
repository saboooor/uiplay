#pragma once

#include <QObject>
#include <QProcess>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QPair>
#include <QVariantList>

class AudioAnalyzer final : public QObject
{
    Q_OBJECT
public:
    explicit AudioAnalyzer(QObject *parent = nullptr);
    ~AudioAnalyzer() override;
    void setActive(bool active);
    QVariantList levels() const { return m_levels; }

signals:
    void levelsChanged();

private:
    void startCapture();
    void captureFinished();
    void consumeAudio();
    static QPair<QVariantList, QVariantList> analyze(const QByteArray &pcm,
                                                       const QVariantList &previous,
                                                       const QVariantList &previousPeaks);
    void setSilent();

    QProcess m_capture;
    bool m_active = false;
    bool m_stopping = false;
    QByteArray m_buffer;
    QVariantList m_levels;
    QVariantList m_bandPeaks;
    QElapsedTimer m_lastAnalysis;
    enum class AnalysisState { Idle, Pending, Discard };
    AnalysisState m_analysisState = AnalysisState::Idle;
    QFutureWatcher<QPair<QVariantList, QVariantList>> m_analysis;
};
