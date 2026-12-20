#pragma once

#include <QObject>
#include <QString>

#include <atomic>
#include <thread>

namespace FASTSFM_UI
{
    class MainWindow;

    class MultiFishWorker : public QObject
    {
        Q_OBJECT

    public:
        explicit MultiFishWorker(QObject *parent = nullptr);
        ~MultiFishWorker() override;

        bool isRunning() const { return running_; }
        void start(const QString &dataset, const QString &output,
                   int maxFrames, int sequenceWindow, int cameraMode = 0,
                   bool optimizeRigExtrinsics = false);
        void requestStop();

    signals:
        void stageStarted(int stage);
        void stageFinished(int stage, bool ok, const QString &message);
        void logLine(const QString &line);
        void runFinished(bool ok);

    private:
        void run();

        std::atomic<bool> running_{false};
        std::atomic<bool> stop_requested_{false};
        QString dataset_;
        QString output_;
        int max_frames_ = 0;
        int sequence_window_ = 30;
        int camera_mode_ = 0;
        bool optimize_rig_ = false;
        std::thread thread_;
    };
}
