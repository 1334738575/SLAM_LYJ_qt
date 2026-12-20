#include "MultiFishWorker.h"
#include "PipelineLogCapture.h"

#include "pipeline/MultiFishPipeline.h"
#include "Viewer/ReconstructionViewer.h"

#include <QMetaObject>
#include <QString>

#include <string>
#include <vector>

namespace FASTSFM_UI
{
    namespace
    {
        int uiStage(FASTSFM_LYJ::MultiFishStage stage)
        {
            switch (stage)
            {
            case FASTSFM_LYJ::MultiFishStage::LoadDataset:
            case FASTSFM_LYJ::MultiFishStage::FeatureExtraction:
                return 0;
            case FASTSFM_LYJ::MultiFishStage::PairGeneration:
                return 1;
            case FASTSFM_LYJ::MultiFishStage::Matching:
                return 2;
            case FASTSFM_LYJ::MultiFishStage::Reconstruction:
            default:
                return 7;
            }
        }
    }

    MultiFishWorker::MultiFishWorker(QObject *parent) : QObject(parent) {}

    MultiFishWorker::~MultiFishWorker()
    {
        requestStop();
        if (thread_.joinable())
            thread_.join();
    }

    void MultiFishWorker::start(const QString &dataset, const QString &output,
                                int maxFrames, int sequenceWindow, int cameraMode,
                                bool optimizeRigExtrinsics)
    {
        if (running_.load())
            return;
        if (thread_.joinable())
            thread_.join();
        dataset_ = dataset;
        output_ = output;
        max_frames_ = maxFrames;
        sequence_window_ = sequenceWindow;
        camera_mode_ = cameraMode;
        optimize_rig_ = optimizeRigExtrinsics;
        stop_requested_.store(false);
        running_.store(true);
        thread_ = std::thread([this]() { run(); });
    }

    void MultiFishWorker::requestStop()
    {
        stop_requested_.store(true);
    }

    void MultiFishWorker::run()
    {
        FASTSFM_LYJ::MultiFishOptions options;
        options.dataset_dir = dataset_.toStdString();
        options.output_dir = output_.toStdString();
        options.max_frames = max_frames_ > 0 ? max_frames_ : 200;
        options.sequence_window = sequence_window_ > 0 ? sequence_window_ : 30;
        options.camera = camera_mode_ == 1 ? "cam0" : (camera_mode_ == 2 ? "cam1" : "both");
        options.prior_pose_init = true;
        options.optimize_rig_extrinsics = optimize_rig_;

        FASTSFM_LYJ::MultiFishCallbacks callbacks;
        int last_substage = -1;
        callbacks.stage_started = [this](FASTSFM_LYJ::MultiFishStage stage, const std::string &name) {
            const int mapped = uiStage(stage);
            emit stageStarted(mapped);
            emit logLine(QStringLiteral("== %1 ==").arg(QString::fromStdString(name)));
        };
        callbacks.stage_finished = [this](FASTSFM_LYJ::MultiFishStage stage, bool ok,
                                          const std::string &message) {
            const int mapped = uiStage(stage);
            emit stageFinished(mapped, ok, QString::fromStdString(message));
        };
        callbacks.reconstruction_stage = [this, &last_substage](int stage, const std::string &name) {
            if (stage == last_substage)
                return;
            if (last_substage >= 0)
                emit stageFinished(last_substage, true, QStringLiteral("完成"));
            emit stageStarted(stage);
            emit logLine(QStringLiteral("== %1 ==").arg(QString::fromStdString(name)));
            last_substage = stage;
        };
        callbacks.reconstruction_stage_finished = [this, &last_substage](int stage) {
            if (stage == last_substage)
            {
                emit stageFinished(stage, true, QStringLiteral("完成"));
                last_substage = -1;
            }
        };
        callbacks.map_updated = [](const auto& frames, const auto& landmarks) {
            VIEWER_LYJ::updateIncrementalViewer(frames, landmarks);
        };
        callbacks.should_stop = [this]() { return stop_requested_.load(); };

        int result = 1;
        try
        {
            PipelineLogCapture capture([this](const std::string& line) {
                emit logLine(QString::fromStdString(line));
            });
            result = FASTSFM_LYJ::runMultiFish(options, callbacks);
        }
        catch (const std::exception& error)
        {
            emit logLine(QString::fromStdString(error.what()));
        }
        if (last_substage >= 0)
            emit stageFinished(last_substage, result == 0,
                               result == 0 ? QStringLiteral("完成") : QStringLiteral("已停止"));
        running_.store(false);
        emit runFinished(result == 0);
    }
}
