#include "ReconstructionViewer.h"
#include "QtViewer.h"

#include <cmath>
#include <unordered_set>

namespace VIEWER_LYJ
{
    using SLAM_LYJ_Tex::FrameDataTex;
    using SLAM_LYJ_Tex::Landmark;

    void updateIncrementalViewer(const std::vector<FrameDataTex*>& frameDatas,
        const std::vector<std::shared_ptr<Landmark>>& landmarks,
        int current_view_id)
    {
        if (!VIEWER_LYJ::QtViewer::isRunning())
        {
            return;
        }

        int effective_current_view_id = current_view_id;
        if (effective_current_view_id < 0)
        {
            for (int view_id = static_cast<int>(frameDatas.size()) - 1; view_id >= 0; --view_id)
            {
                if (frameDatas[view_id] != nullptr && frameDatas[view_id]->registered)
                {
                    effective_current_view_id = view_id;
                    break;
                }
            }
        }

        const FrameDataTex* current_frame = nullptr;
        std::unordered_set<int> highlighted_landmark_ids;
        if (effective_current_view_id >= 0 && effective_current_view_id < static_cast<int>(frameDatas.size()))
        {
            current_frame = frameDatas[effective_current_view_id];
            if (current_frame != nullptr)
            {
                for (const int landmark_id : current_frame->keypoint_to_landmark)
                {
                    if (landmark_id >= 0 && landmark_id < static_cast<int>(landmarks.size()))
                    {
                        highlighted_landmark_ids.insert(landmark_id);
                    }
                }
            }
        }

        std::vector<VIEWER_LYJ::QtViewer::MapPoint> points;
        points.reserve(landmarks.size());
        for (int landmark_id = 0; landmark_id < static_cast<int>(landmarks.size()); ++landmark_id)
        {
            const auto& landmark = landmarks[landmark_id];
            if (!landmark || landmark->observations.empty() || !std::isfinite(landmark->position.x) ||
                !std::isfinite(landmark->position.y) || !std::isfinite(landmark->position.z))
            {
                continue;
            }
            VIEWER_LYJ::QtViewer::MapPoint point;
            point.position = Eigen::Vector3f(
                static_cast<float>(landmark->position.x),
                static_cast<float>(landmark->position.y),
                static_cast<float>(landmark->position.z));
            point.r = landmark->color[2];
            point.g = landmark->color[1];
            point.b = landmark->color[0];
            point.highlighted = highlighted_landmark_ids.count(landmark_id) > 0;
            points.push_back(point);
        }

        std::vector<VIEWER_LYJ::QtViewer::CameraPose> cameras;
        cameras.reserve(frameDatas.size());
        for (const FrameDataTex* frame : frameDatas)
        {
            if (frame == nullptr || !frame->registered)
            {
                continue;
            }
            const COMMON_LYJ::Pose3D frame_tcw = frame->getTcw();
            const Eigen::Vector3d center = COMMON_LYJ::Pose3D::center3D(frame_tcw);
            const Eigen::Vector3d forward = frame_tcw.getR().transpose() * Eigen::Vector3d(0.0, 0.0, 1.0);
            VIEWER_LYJ::QtViewer::CameraPose camera;
            camera.id = static_cast<int>(frame->id);
            camera.center = center.cast<float>();
            camera.forward = forward.cast<float>();
            camera.current = static_cast<int>(frame->id) == effective_current_view_id;
            cameras.push_back(camera);
        }

        VIEWER_LYJ::QtViewer::CurrentTexture texture;
        if (current_frame != nullptr && current_frame->comImg != nullptr)
        {
            cv::Mat image;
            try
            {
                current_frame->comImg->decompressCVMat(image);
            }
            catch (const std::exception&)
            {
                image.release();
            }
            if (!image.empty() && (image.type() == CV_8UC1 || image.type() == CV_8UC3))
            {
                if (!image.isContinuous())
                {
                    image = image.clone();
                }
                texture.frame_id = static_cast<int>(current_frame->id);
                texture.width = image.cols;
                texture.height = image.rows;
                texture.channels = image.channels();
                const size_t bytes = image.total() * image.elemSize();
                texture.pixels.assign(image.data, image.data + bytes);
            }

            texture.features.reserve(current_frame->orbKeypoints.size());
            for (int keypoint_id = 0; keypoint_id < static_cast<int>(current_frame->orbKeypoints.size()); ++keypoint_id)
            {
                VIEWER_LYJ::QtViewer::FeaturePoint feature;
                feature.x = current_frame->orbKeypoints[keypoint_id].pt.x;
                feature.y = current_frame->orbKeypoints[keypoint_id].pt.y;
                feature.tracked =
                    keypoint_id < static_cast<int>(current_frame->keypoint_to_landmark.size()) &&
                    current_frame->keypoint_to_landmark[keypoint_id] >= 0;
                texture.features.push_back(feature);
            }
        }

        VIEWER_LYJ::QtViewer::updateMap(std::move(points), std::move(cameras), std::move(texture));
    }
}
