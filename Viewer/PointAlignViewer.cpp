#include "PointAlignViewer.h"
#include "QtViewer.h"

namespace VIEWER_LYJ
{
    void PointAlignViewer::begin(const std::vector<Eigen::Vector3f>& source,
                                 const std::vector<Eigen::Vector3f>& target)
    {
        if (!QtViewer::isRunning()) {
            QtViewer::startAsync();
        }

        std::vector<QtViewer::MapPoint> source_points;
        std::vector<QtViewer::MapPoint> target_points;
        source_points.reserve(source.size());
        target_points.reserve(target.size());
        for (const Eigen::Vector3f& point : source) {
            QtViewer::MapPoint map_point;
            map_point.position = point.allFinite() ? point : Eigen::Vector3f::Zero();
            map_point.r = point.allFinite() ? 72 : 0;
            map_point.g = point.allFinite() ? 220 : 0;
            map_point.b = point.allFinite() ? 92 : 0;
            source_points.push_back(map_point);
        }
        for (const Eigen::Vector3f& point : target) {
            QtViewer::MapPoint map_point;
            map_point.position = point.allFinite() ? point : Eigen::Vector3f::Zero();
            map_point.r = point.allFinite() ? 245 : 0;
            map_point.g = point.allFinite() ? 245 : 0;
            map_point.b = point.allFinite() ? 245 : 0;
            target_points.push_back(map_point);
        }
        QtViewer::setAlignDebugMode(
            true,
            "PointAlign alignWithScale Debug",
            "static clouds loaded");
        QtViewer::setAlignDebugClouds(
            std::move(source_points),
            std::move(target_points));
    }

    bool PointAlignViewer::iteration(const std::vector<COMMON_LYJ::PointCorrespondence>& correspondences,
                                    const COMMON_LYJ::PointAlignResult& transform, int iteration,
                                    bool solved, double rmse, int matched_count)
    {
        if (QtViewer::isAlignDebugRunRemainingRequested())
            return false;
        const char* phase = solved ? "after-solve" : "matches-before-solve";
        std::vector<QtViewer::MapMatch> matches;
        matches.reserve(correspondences.size());
        for (const auto& correspondence : correspondences) {
            if (correspondence.source_index < 0 || correspondence.target_index < 0) {
                continue;
            }
            QtViewer::MapMatch match;
            match.source_index = static_cast<uint32_t>(correspondence.source_index);
            match.target_index = static_cast<uint32_t>(correspondence.target_index);
            matches.push_back(match);
        }

        const std::string title = "PointAlign alignWithScale Debug";
        std::string status = "iter=" + std::to_string(iteration) +
            " phase=" + phase +
            " matches=" + std::to_string(static_cast<int>(correspondences.size())) +
            " used=" + std::to_string(matched_count);
        if (std::isfinite(rmse)) {
            status += " rmse=" + std::to_string(rmse);
        }
        QtViewer::setAlignDebugMode(true, title.c_str(), status.c_str());

        QtViewer::AlignDebugPose pose;
        pose.scale = static_cast<float>(transform.scale);
        pose.R = transform.R.cast<float>();
        pose.t = transform.t.cast<float>();
        QtViewer::updateAlignDebugIteration(
            pose,
            std::move(matches),
            title.c_str(),
            status.c_str());
        if (solved)
            QtViewer::waitForAlignDebugNextIteration();
        else
            QtViewer::waitForAlignDebugShowSolved();
        return !QtViewer::isAlignDebugRunRemainingRequested();
    }
}
