#include "MultiFishWorker.h"
#include "PipelineLogCapture.h"
#include "PipelineWorker.h"
#include "pipeline/FeatureConversion.h"

#include "pipeline/MultiFishPipeline.h"
#include "Viewer/ReconstructionViewer.h"

#include <QDir>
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

    void MultiFishWorker::start(const PipelineRunConfig &config)
    {
        if (running_.load())
            return;
        if (thread_.joinable())
            thread_.join();
        stop_requested_.store(false);
        running_.store(true);
        thread_ = std::thread(&MultiFishWorker::run, this, config);
    }

    void MultiFishWorker::requestStop()
    {
        stop_requested_.store(true);
    }

    void MultiFishWorker::run(PipelineRunConfig config)
    {
        FASTSFM_LYJ::MultiFishOptions options;
        options.dataset_dir = config.dataset_dir.toStdString();
        options.output_dir = config.output_dir.toStdString();
        options.max_frames = config.max_images;
        if (config.max_images == 0)
        {
            // Each capture has one prior pose, regardless of the selected cameras.
            const QDir poses(QDir(config.dataset_dir).filePath(QStringLiteral("Tcws")));
            options.max_frames = static_cast<int>(
                poses.entryList({QStringLiteral("tcw_*.txt")}, QDir::Files, QDir::NoSort).size());
        }
        options.sequence_window = config.sequence_window > 0 ? config.sequence_window : 30;
        options.camera = config.multi_fish_camera == 1 ? "cam0" : (config.multi_fish_camera == 2 ? "cam1" : "both");
        options.prior_pose_init = config.multi_fish_prior_pose_init;
        options.texture_mesh_align = config.texture_mesh_align;
        options.optimize_rig_extrinsics = config.multi_fish_optimize_rig;
        options.feature_type = FASTSFM_LYJ::toTexFeature(config.feature_backend);
        options.descriptor_type = FASTSFM_LYJ::toTexDescriptor(config.descriptor_backend);
        options.aliked.max_points = config.aliked_max_points;
        options.aliked.guided = config.aliked_guided;
        options.fast_long_track_triangulation = config.fast_long_track_triangulation;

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
