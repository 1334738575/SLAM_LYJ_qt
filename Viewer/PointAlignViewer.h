#pragma once

#include "common/PointAlign.h"

namespace VIEWER_LYJ
{
    class PointAlignViewer : public COMMON_LYJ::PointAlignObserver
    {
    public:
        void begin(const std::vector<Eigen::Vector3f>& source,
                   const std::vector<Eigen::Vector3f>& target) override;
        bool iteration(const std::vector<COMMON_LYJ::PointCorrespondence>& matches,
                       const COMMON_LYJ::PointAlignResult& transform, int iteration,
                       bool solved, double rmse, int used) override;
    };
}
