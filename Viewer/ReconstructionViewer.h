#pragma once

#include "ImageCommon/dataTex.h"

namespace VIEWER_LYJ
{
    void updateIncrementalViewer(const std::vector<SLAM_LYJ_Tex::FrameDataTex*>& frames,
                                 const std::vector<std::shared_ptr<SLAM_LYJ_Tex::Landmark>>& landmarks,
                                 int current_view_id = -1);
}
