#ifndef QT_LYJ_FISHEYE_TEXTURE_H
#define QT_LYJ_FISHEYE_TEXTURE_H

#include "QT_LYJ.h"

#include <Eigen/Core>
#include <Eigen/Geometry>

#include <QImage>

#include <string>
#include <vector>

namespace QT_LYJ
{
	/// <summary>
	/// 鱼眼多目数据集的加载选项。
	/// 目录约定：datasetRoot/images/cam0|cam1、datasetRoot/cams/cam_0.txt|cam_1.txt、
	/// datasetRoot/Tcws/tcw_%d.txt、datasetRoot/Tlr.txt、datasetRoot/frames.txt（可选）。
	/// 若存在 datasetRoot/sparse/0/images.bin，会额外读取 COLMAP 位姿用于网格对齐。
	/// </summary>
	struct FisheyeTextureOptions
	{
		std::string datasetRoot;
		// 单目针孔数据集的 rt_*.txt 目录；为空时使用 datasetRoot。
		std::string poseRoot;
		std::string meshPath;
		// 0: Tcws + Tlr（相机 0 位姿 + 左右目关系）
		// 1: COLMAP 稀疏重建位姿（与 COLMAP 坐标系下的网格一致）
		int poseSource = 0;
		// Tcws 位姿源下，若网格位于 COLMAP 坐标系，自动估计刚体变换把网格对齐到 Tcws 坐标系。
		bool alignMesh = true;
		// 所选 PLY 没有面片时，是否按点云做纹理采样（点位置精确，切换帧不会滑动）；
		// 关闭时自动寻找同目录的 *_mesh.ply。
		bool pointCloudWhenNoFaces = false;
		// 单目针孔（rt_*.txt）数据集通常以毫米为单位：网格顶点和位姿平移都乘 0.001。
		bool millimeterUnits = true;
		int startFrame = 0;
		int endFrame = -1;
		int textureSize = 1024;
	};

	struct FisheyeFrameInfo
	{
		std::string leftImagePath;
		std::string rightImagePath;
		COMMON_LYJ::Pose3D leftPose;
		COMMON_LYJ::Pose3D rightPose;
		int sourceFrame = -1;
	};

	/// <summary>
	/// 读取“网格 + 鱼眼图像 + 相机内外参”的数据集，供 MyOpenGLWidgetTs 做贴图预览。
	/// </summary>
	class FisheyeTextureDataset
	{
	public:
		bool load(const FisheyeTextureOptions& options, std::string* error);

		bool valid() const { return !frames_.empty() && !vertices_.empty(); }
		size_t frameCount() const { return frames_.size(); }
		const FisheyeFrameInfo& frame(size_t index) const { return frames_[index]; }
		bool monocular() const { return monocular_; }
		int cameraCount() const { return monocular_ ? 1 : 2; }

		const ProjectorCamera& camera(int side) const { return cameras_[monocular_ ? 0 : side]; }
		int baseWidth(int side) const { return cameras_[monocular_ ? 0 : side].width; }
		int baseHeight(int side) const { return cameras_[monocular_ ? 0 : side].height; }

		bool image(size_t index, int side, QImage& image, ProjectorCamera& camera) const;
		const COMMON_LYJ::Pose3D& pose(size_t index, int side) const;

		const std::vector<Eigen::Vector3f>& vertices() const { return vertices_; }
		const std::vector<unsigned int>& indices() const { return indices_; }
		size_t triangleCount() const { return indices_.size() / 3; }

		const std::string& meshPath() const { return meshPath_; }
		const std::string& statusText() const { return status_; }
		/// 切换位姿目录（rt_*.txt / tcw_*.txt / poses_texture_mesh.bin）并重新读取已加载帧的位姿。
		bool reloadPoses(const std::string& poseRoot, std::string* error);
		/// 当前位姿目录。
		const std::string& poseRoot() const { return poseRoot_; }
		const std::string& datasetName() const { return datasetName_; }
		bool meshAligned() const { return meshAligned_; }

	private:
		bool loadCameras(const std::string& camsRoot, std::string* error);
		bool loadFrames(const std::string& datasetRoot, const FisheyeTextureOptions& options, std::string* error);
		bool loadMonocularFrames(const std::string& root, const std::string& poseRoot,
			const FisheyeTextureOptions& options, std::string* error);
		bool loadTcwPoses(const std::string& root, const FisheyeTextureOptions& options, std::string* error);
		bool loadColmapPoses(const std::string& root, std::string* error);
		bool applyMeshAlignment(const FisheyeTextureOptions& options, std::string* error);
		bool loadMesh(const std::string& path, bool pointCloudWhenNoFaces, std::string* error);

		std::vector<ProjectorCamera> cameras_{ 2 };
		std::vector<FisheyeFrameInfo> frames_;
		std::vector<std::string> frameTcwPaths_;
		std::vector<Eigen::Vector3f> vertices_;
		std::vector<unsigned int> indices_;
		std::map<std::string, COMMON_LYJ::Pose3D> colmapPoses_;
		Eigen::Matrix4d Tlr_ = Eigen::Matrix4d::Identity();
		bool hasTlr_ = false;
		bool monocular_ = false;
		float sceneScale_ = 1.0f;
		bool meshAligned_ = false;
		bool colmapReady_ = false;
		size_t colmapImageCount_ = 0;
		int textureSize_ = 1024;
		std::string meshPath_;
		std::string poseRoot_;
		std::string datasetName_;
		std::string status_;
	};
}

#endif // QT_LYJ_FISHEYE_TEXTURE_H
