#pragma once

#include <QObject>
#include <QString>

#include <atomic>
#include <thread>

namespace FASTSFM_UI
{
    struct PipelineRunConfig;

    class MultiFishWorker : public QObject
    {
        Q_OBJECT

    public:
        explicit MultiFishWorker(QObject *parent = nullptr);
        ~MultiFishWorker() override;

        bool isRunning() const { return running_; }
        void start(const PipelineRunConfig &config);
        void requestStop();

    signals:
        void stageStarted(int stage);
        void stageFinished(int stage, bool ok, const QString &message);
        void logLine(const QString &line);
        void runFinished(bool ok);

    private:
        void run(PipelineRunConfig config);

        std::atomic<bool> running_{false};
        std::atomic<bool> stop_requested_{false};
        std::thread thread_;
    };
}
