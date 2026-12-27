#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include <atomic>
#include <memory>
#include <thread>

#include "pipeline/FastSfmPipeline.h"

namespace FASTSFM_UI
{
    struct PipelineRunConfig
    {
        QString dataset_dir;
        QString output_dir;
        QString dbow_vocabulary;

        int max_images = 0;
        FASTSFM_LYJ::FeatureBackend feature_backend = FASTSFM_LYJ::FeatureBackend::SiftGpu;
        FASTSFM_LYJ::DescriptorBackend descriptor_backend = FASTSFM_LYJ::DescriptorBackend::Auto;
        int camera_type = 0;        // 0: auto, 1: pinhole, 2: fisheye
        int aliked_max_points = 4096; // ALIKED per-frame feature cap
        bool aliked_guided = true;    // use prior poses for ALIKED guided matching
        bool fast_long_track_triangulation = false; // approximate long-track triangulation candidates
        bool multi_fish_prior_pose_init = false;   // use Tcws priors directly as global poses (skip relative pose optimisation)
        bool texture_mesh_align = false;            // texture-mesh joint alignment (needs mesh + initial poses)
        bool reuse_stage_cache = false;             // load features/pairs/matches from output dir instead of re-running

        int sequence_window = 30;
        int multi_fish_camera = 0; // 0 both, 1 cam0 only, 2 cam1 only
        bool sequence_only = false;
        bool use_mesh = true;
        bool fix_multi_camera_rig = true;
        bool multi_fish_optimize_rig = false;
        bool extract_edge_features = false;

        bool fastmap = false;
        int rotation_iterations = 30;
        int translation_iterations = 30;
        int ba_iterations = 10;
    };

    class PipelineWorker : public QObject
    {
        Q_OBJECT

    public:
        explicit PipelineWorker(QObject *parent = nullptr);
        ~PipelineWorker() override;

        bool isRunning() const { return running_.load(); }

        // Starts a background run. The worker object itself stays in the GUI
        // thread; Qt's queued connections deliver the signals safely.
        void start(const PipelineRunConfig &config, const QVector<int> &stages);
        void requestStop();

    signals:
        void stageStarted(int index);
        void stageProgress(int index, int percent, const QString &message);
        void stageFinished(int index,
                           bool ok,
                           const QString &message,
                           const QString &metrics,
                           double elapsedMs);
        void logLine(const QString &line);
        void runFinished(bool allOk, const QString &message);

    private:
        void run(PipelineRunConfig config, QVector<int> stages);

        std::unique_ptr<FASTSFM_LYJ::Pipeline> pipeline_;
        std::thread thread_;
        std::atomic<bool> running_{false};
        std::atomic<bool> stop_requested_{false};
        std::atomic<int> current_stage_{-1};
    };
}
