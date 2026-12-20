#ifndef VIEWER_QTVIEWER_H
#define VIEWER_QTVIEWER_H

#include <cstdint>
#include <vector>

#include <Eigen/Core>

namespace VIEWER_LYJ
{
    class QtViewer
    {
    public:
        struct MapPoint
        {
            Eigen::Vector3f position = Eigen::Vector3f::Zero();
            uint8_t r = 255;
            uint8_t g = 255;
            uint8_t b = 255;
            bool highlighted = false;
        };

        struct CameraPose
        {
            int id = -1;
            Eigen::Vector3f center = Eigen::Vector3f::Zero();
            Eigen::Vector3f forward = Eigen::Vector3f::UnitZ();
            bool current = false;
        };

        struct MapLine
        {
            Eigen::Vector3f from = Eigen::Vector3f::Zero();
            Eigen::Vector3f to = Eigen::Vector3f::Zero();
            uint8_t r = 110;
            uint8_t g = 180;
            uint8_t b = 255;
        };

        struct AlignDebugPose
        {
            float scale = 1.0f;
            Eigen::Matrix3f R = Eigen::Matrix3f::Identity();
            Eigen::Vector3f t = Eigen::Vector3f::Zero();
        };

        struct MapMatch
        {
            uint32_t source_index = 0;
            uint32_t target_index = 0;
        };

        struct FeaturePoint
        {
            float x = 0.0f;
            float y = 0.0f;
            bool tracked = false;
        };

        struct CurrentTexture
        {
            int frame_id = -1;
            int width = 0;
            int height = 0;
            int channels = 0;
            std::vector<uint8_t> pixels;
            std::vector<FeaturePoint> features;
        };

        static bool startAsync();
        static void updateMap(std::vector<MapPoint> points, std::vector<CameraPose> cameras);
        static void updateMap(std::vector<MapPoint> points,
            std::vector<CameraPose> cameras,
            std::vector<MapLine> lines);
        static void updateMap(std::vector<MapPoint> points,
            std::vector<CameraPose> cameras,
            CurrentTexture current_texture);
        static void updateMap(std::vector<MapPoint> points,
            std::vector<CameraPose> cameras,
            std::vector<MapLine> lines,
            CurrentTexture current_texture);
        static void setAlignDebugMode(bool enabled,
            const char* title = nullptr,
            const char* status = nullptr);
        static void setAlignDebugClouds(std::vector<MapPoint> source_points,
            std::vector<MapPoint> target_points);
        static void updateAlignDebugIteration(AlignDebugPose pose,
            std::vector<MapMatch> matches,
            const char* title = nullptr,
            const char* status = nullptr);
        static void waitForAlignDebugShowSolved();
        static void waitForAlignDebugNextIteration();
        static bool isAlignDebugRunRemainingRequested();
        static void stop();
        static void waitUntilClosed();
        static bool isRunning();
    };
}

#endif
