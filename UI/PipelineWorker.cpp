#include "PipelineWorker.h"
#include "PipelineLogCapture.h"

#include <QString>

#include <cstring>
#include <string>

#include "UiUtils.h"

namespace FASTSFM_UI
{
    namespace
    {
        FASTSFM_LYJ::FeatureBackend toFeatureBackend(int value)
        {
            switch (value)
            {
            case 2:
                return FASTSFM_LYJ::FeatureBackend::Orb;
            case 3:
                return FASTSFM_LYJ::FeatureBackend::AlikedT16;
            case 4:
                return FASTSFM_LYJ::FeatureBackend::AlikedN16;
            case 1:
                return FASTSFM_LYJ::FeatureBackend::SiftGpu;
            default:
                return FASTSFM_LYJ::FeatureBackend::Sift;
            }
        }

        FASTSFM_LYJ::DescriptorBackend toDescriptorBackend(int value)
        {
            switch (value)
            {
            case 1:
                return FASTSFM_LYJ::DescriptorBackend::Sift;
            case 2:
                return FASTSFM_LYJ::DescriptorBackend::Orb;
            default:
                return FASTSFM_LYJ::DescriptorBackend::Auto;
            }
        }

        COMMON_LYJ::CameraType toCameraType(int value)
        {
            switch (value)
            {
            case 1:
                return COMMON_LYJ::PINHOLE;
            case 2:
                return COMMON_LYJ::FISHEYE;
            default:
                return COMMON_LYJ::DEFAULT;
            }
        }

        FASTSFM_LYJ::PipelineOptions toPipelineOptions(const PipelineRunConfig &config)
        {
            FASTSFM_LYJ::PipelineOptions options;
            options.dataset_dir = config.dataset_dir.toStdString();
            options.output_dir = config.output_dir.toStdString();
            options.dbow_vocabulary_path = config.dbow_vocabulary.toStdString();
            options.max_images = config.max_images;
            options.feature_type = toFeatureBackend(config.feature_backend);
            options.descriptor_type = toDescriptorBackend(config.descriptor_backend);
#ifdef SLAM_LYJ_WITH_VULKAN_ALIKED
            options.aliked_max_points = config.aliked_max_points;
            options.aliked_guided = config.aliked_guided;
#endif
            options.camera_type = toCameraType(config.camera_type);
            options.sequence_window = config.sequence_window;
            options.sequence_only = config.sequence_only;
            options.use_mesh = config.use_mesh;
            options.fix_multi_camera_rig = config.fix_multi_camera_rig;
            options.extract_edge_features = config.extract_edge_features;
            options.extract_point_features = true;
            options.fastmap = config.fastmap;
            options.rotation_iterations = config.rotation_iterations;
            options.translation_iterations = config.translation_iterations;
            options.ba_iterations = config.ba_iterations;
            return options;
        }
    }

    PipelineWorker::PipelineWorker(QObject *parent)
        : QObject(parent)
    {
    }

    PipelineWorker::~PipelineWorker()
    {
        requestStop();
        if (thread_.joinable())
            thread_.join();
    }

    void PipelineWorker::start(const PipelineRunConfig &config, const QVector<int> &stages)
    {
        if (running_.load())
            return;
        if (thread_.joinable())
            thread_.join();
        running_.store(true);
        stop_requested_.store(false);
        current_stage_.store(-1);
        thread_ = std::thread(&PipelineWorker::run, this, config, stages);
    }

    void PipelineWorker::requestStop()
    {
        stop_requested_.store(true);
    }

    void PipelineWorker::run(PipelineRunConfig config, QVector<int> stages)
    {
        if (pipeline_ == nullptr)
            pipeline_ = std::make_unique<FASTSFM_LYJ::Pipeline>();

        pipeline_->setOptions(toPipelineOptions(config));
        pipeline_->setLogCallback([this](const std::string &message) {
            emit logLine(QString::fromStdString(message));
        });
        pipeline_->setProgressCallback([this](int percent, const std::string &message) {
            emit stageProgress(current_stage_.load(), percent, QString::fromStdString(message));
        });

        bool all_ok = true;
        QString failure_message;
        int completed = 0;
        {
            PipelineLogCapture capture([this](const std::string& line) {
                emit logLine(QString::fromStdString(line));
            });
            for (int stage_index : stages)
            {
                if (stop_requested_.load())
                {
                    all_ok = false;
                    failure_message = QStringLiteral("已请求停止，进程在当前阶段结束后退出");
                    break;
                }
                if (stage_index < 0 || stage_index >= FASTSFM_LYJ::stageCount())
                    continue;

                current_stage_.store(stage_index);
                emit stageStarted(stage_index);
                FASTSFM_LYJ::PipelineStage stage;
                if (!FASTSFM_LYJ::stageFromIndex(stage_index, stage))
                    continue;
                const FASTSFM_LYJ::StageResult result = pipeline_->runStage(stage);
                emit stageFinished(stage_index,
                                   result.ok,
                                   QString::fromStdString(result.message),
                                   QString::fromStdString(result.metrics.summary()),
                                   result.elapsed_ms);
                ++completed;
                if (!result.ok)
                {
                    all_ok = false;
                    failure_message = QStringLiteral("阶段“%1”失败：%2")
                                          .arg(stageLabel(stage_index))
                                          .arg(QString::fromStdString(result.message));
                    break;
                }
            }
        }
        current_stage_.store(-1);

        running_.store(false);
        if (all_ok)
        {
            emit runFinished(true, QStringLiteral("已完成 %1 个阶段").arg(completed));
        }
        else
        {
            emit runFinished(false, failure_message);
        }
    }
}
