#include "QT_LYJ.h"
#include <IO/MeshIO.h>

#include <Eigen/Core>

#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace
{
COMMON_LYJ::BaseTriMesh makeMesh()
{
	COMMON_LYJ::BaseTriMesh mesh;
	mesh.setVertexs({
		Eigen::Vector3f(-0.8f, -0.6f, 2.0f),
		Eigen::Vector3f(0.8f, -0.6f, 2.0f),
		Eigen::Vector3f(0.0f, 0.8f, 2.0f),
		Eigen::Vector3f(0.0f, 0.0f, 3.0f),
	});
	std::vector<COMMON_LYJ::BaseTriFace> faces(4);
	const unsigned int indices[4][3] = {
		{ 0, 2, 1 }, { 0, 1, 3 }, { 1, 2, 3 }, { 2, 0, 3 }
	};
	for (size_t i = 0; i < faces.size(); ++i)
		for (int j = 0; j < 3; ++j)
			faces[i].vId_[j] = indices[i][j];
	mesh.setFaces(faces);
	return mesh;
}

bool runModel(QT_LYJ::ProjectorBackend backend, QT_LYJ::ProjectorCameraModel model)
{
	const std::vector<double> parameters = model == QT_LYJ::ProjectorCameraModel::Fisheye
		? std::vector<double>{ 160.0, 160.0, 128.0, 128.0, 0.01, -0.005, 0.001, 0.0 }
		: std::vector<double>{ 160.0, 160.0, 128.0, 128.0 };
	QT_LYJ::ProjectorCamera camera(model, 256, 256, parameters);
	COMMON_LYJ::Pose3D pose;
	std::vector<COMMON_LYJ::BitFlagVec> visibility;
	QT_LYJ::ProjectionOptions options;
	options.backend = backend;
	options.minDepth = 0.1f;
	options.maxDepth = 10.0f;
	options.normalCosineThreshold = 1.1f;
	std::string error;
	if (!QT_LYJ::projectMeshVisibility(makeMesh(), { pose }, { camera }, visibility, options, &error))
	{
		std::cerr << error << std::endl;
		return false;
	}
	int visibleCount = 0;
	for (int i = 0; i < visibility[0].size(); ++i)
		visibleCount += visibility[0][i] ? 1 : 0;
	std::cout << (model == QT_LYJ::ProjectorCameraModel::Fisheye ? "fisheye" : "pinhole")
		<< " visible points=" << visibleCount << std::endl;
	return visibleCount > 0;
}
}

int main(int argc, char** argv)
{
	if (argc == 5 && (std::string(argv[1]) == "vulkan-real" || std::string(argv[1]) == "vulkan-real-small" ||
		std::string(argv[1]) == "vulkan-real-id" || std::string(argv[1]) == "cuda-real"))
	{
		const bool identityPose = std::string(argv[1]) == "vulkan-real-id";
		const bool smallImage = std::string(argv[1]) != "cuda-real" &&
			std::string(argv[1]) != "vulkan-real";
		const int imageWidth = identityPose ? 256 : (smallImage ? 648 : 2592);
		const int imageHeight = identityPose ? 256 : (smallImage ? 486 : 1944);
		const double imageScale = static_cast<double>(imageWidth) / 2592.0;
		COMMON_LYJ::BaseTriMesh mesh;
		COMMON_LYJ::readPLYMesh(argv[2], mesh);
		if (mesh.getVn() == 0 || mesh.getFn() == 0)
		{
			std::cerr << "mesh load failed" << std::endl;
			return 1;
		}
		for (Eigen::Vector3f& point : mesh.getVertexs())
			point *= 0.001f;
		std::ifstream cameraFile2(argv[3]);
		std::string line;
		std::vector<double> cameraValues;
		while (std::getline(cameraFile2, line))
		{
			const size_t equalPos = line.find('=');
			if (equalPos == std::string::npos)
				continue;
			cameraValues.push_back(std::stod(line.substr(equalPos + 1)));
		}
		if (cameraValues.size() < 4)
		{
			std::cerr << "camera load failed" << std::endl;
			return 1;
		}
		std::ifstream poseFile(argv[4]);
		std::vector<double> poseValues;
		double value = 0.0;
		while (poseFile >> value)
			poseValues.push_back(value);
		if (poseValues.size() < 12)
		{
			std::cerr << "pose load failed" << std::endl;
			return 1;
		}
		COMMON_LYJ::Pose3D pose;
		Eigen::Matrix3d rotation;
		Eigen::Vector3d translation;
		for (int row = 0; row < 3; ++row)
		{
			for (int column = 0; column < 3; ++column)
				rotation(row, column) = poseValues[static_cast<size_t>(row) * 4 + column];
			translation(row) = poseValues[static_cast<size_t>(row) * 4 + 3] * 0.001;
		}
		pose.setR(rotation);
		pose.sett(translation);
		if (identityPose)
		{
			pose.setR(Eigen::Matrix3d::Identity());
			pose.sett(Eigen::Vector3d::Zero());
		}
		QT_LYJ::ProjectorCamera camera(QT_LYJ::ProjectorCameraModel::Pinhole,
			imageWidth, imageHeight, std::vector<double>{ cameraValues[0] * imageScale,
				cameraValues[1] * imageScale, cameraValues[2] * imageScale,
				cameraValues[3] * imageScale });
		std::vector<COMMON_LYJ::BitFlagVec> visibility;
		QT_LYJ::ProjectionOptions options;
		options.backend = std::string(argv[1]) == "cuda-real"
			? QT_LYJ::ProjectorBackend::CUDA : QT_LYJ::ProjectorBackend::Vulkan;
		options.minDepth = 0.1f;
		options.maxDepth = 100.0f;
		options.normalCosineThreshold = 1.1f;
		std::string error;
		if (!QT_LYJ::projectMeshVisibility(mesh, { pose }, { camera }, visibility, options, &error))
		{
			std::cerr << error << std::endl;
			return 1;
		}
		int visible = 0;
		for (int i = 0; i < visibility[0].size(); ++i)
			visible += visibility[0][i] ? 1 : 0;
		std::cout << "vulkan real mesh visible points=" << visible << std::endl;
		return visible > 0 ? 0 : 1;
	}

	if (argc != 2)
		return 2;
	const std::string backendName = argv[1];
	QT_LYJ::ProjectorBackend backend;
	if (backendName == "cuda")
		backend = QT_LYJ::ProjectorBackend::CUDA;
	else if (backendName == "vulkan")
		backend = QT_LYJ::ProjectorBackend::Vulkan;
	else
		return 2;
	return runModel(backend, QT_LYJ::ProjectorCameraModel::Pinhole) &&
		runModel(backend, QT_LYJ::ProjectorCameraModel::Fisheye) ? 0 : 1;
}
