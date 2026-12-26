#include "FisheyeTexture.h"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>

#include <Eigen/SVD>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#if defined(_MSC_VER)
#pragma execution_character_set("utf-8")
#endif

namespace QT_LYJ
{
	namespace
	{
		constexpr double kPi = 3.14159265358979323846;

		std::string trim(std::string text)
		{
			const auto first = text.find_first_not_of(" \t\r\n");
			if (first == std::string::npos)
				return std::string();
			const auto last = text.find_last_not_of(" \t\r\n");
			return text.substr(first, last - first + 1);
		}

		std::string replaceBackslashes(std::string text)
		{
			std::replace(text.begin(), text.end(), '\\', '/');
			return text;
		}

		std::string baseName(const std::string& path)
		{
			const size_t pos = path.find_last_of("/\\");
			return pos == std::string::npos ? path : path.substr(pos + 1);
		}

		std::string joinPath(const std::string& left, const std::string& right)
		{
			if (left.empty())
				return right;
			if (right.empty())
				return left;
			const char last = left.back();
			if (last == '/' || last == '\\')
				return left + right;
			return left + "/" + right;
		}

		bool fileExists(const std::string& path)
		{
			return QFileInfo(QString::fromStdString(path)).isFile();
		}

		cv::Mat readColorImage(const std::string& path)
		{
			// 由 Qt 打开 Unicode 路径，OpenCV 只解码内存里的图像数据。
			QFile file(QString::fromStdString(path));
			if (!file.open(QIODevice::ReadOnly))
				return {};
			QByteArray bytes = file.readAll();
			if (bytes.isEmpty() || file.error() != QFile::NoError)
				return {};
			const cv::Mat encoded(1, bytes.size(), CV_8UC1, bytes.data());
			return cv::imdecode(encoded, cv::IMREAD_COLOR);
		}

		bool isAbsolutePath(const std::string& path)
		{
			return path.size() > 1 && (path[0] == '/' || path[0] == '\\' ||
				(path.size() > 2 && path[1] == ':'));
		}

		// 读入含数字的文本，兼容 "fx = 1.0" 这类键值格式。
		std::vector<double> parseNumbers(const std::string& text)
		{
			std::vector<double> values;
			std::istringstream stream(text);
			std::string token;
			while (stream >> token)
			{
				if (token == "=" || token == ":" || token == ",")
					continue;
				try
				{
					size_t consumed = 0;
					const double value = std::stod(token, &consumed);
					if (consumed == token.size())
						values.push_back(value);
				}
				catch (const std::exception&)
				{
				}
			}
			return values;
		}

		std::vector<std::string> readNonEmptyLines(const std::string& path)
		{
			std::vector<std::string> lines;
			std::ifstream input(std::filesystem::u8path(path));
			if (!input.is_open())
				return lines;
			std::string line;
			while (std::getline(input, line))
			{
				line = trim(line);
				if (line.empty() || line[0] == '#')
					continue;
				lines.push_back(line);
			}
			return lines;
		}

		Eigen::Matrix3d quaternionToRotation(double w, double x, double y, double z)
		{
			const double norm = std::sqrt(w * w + x * x + y * y + z * z);
			if (!(norm > 1.0e-12))
				return Eigen::Matrix3d::Identity();
			w /= norm;
			x /= norm;
			y /= norm;
			z /= norm;
			Eigen::Matrix3d rotation;
			rotation << 1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - z * w), 2.0 * (x * z + y * w),
				2.0 * (x * y + z * w), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - x * w),
				2.0 * (x * z - y * w), 2.0 * (y * z + x * w), 1.0 - 2.0 * (x * x + y * y);
			return rotation;
		}

		Eigen::Matrix4d poseToMatrix(const COMMON_LYJ::Pose3D& pose)
		{
			Eigen::Matrix4d matrix = Eigen::Matrix4d::Identity();
			matrix.block<3, 3>(0, 0) = pose.getR();
			matrix.block<3, 1>(0, 3) = pose.gett();
			return matrix;
		}

		COMMON_LYJ::Pose3D matrixToPose(const Eigen::Matrix4d& matrix)
		{
			COMMON_LYJ::Pose3D pose;
			pose.setR(matrix.block<3, 3>(0, 0));
			pose.sett(matrix.block<3, 1>(0, 3));
			return pose;
		}

		// 支持两种文本布局：
		//   1) 三行 3x4（行主序）：R00 R01 R02 t0 / R10 ... / ...
		//   2) 九个数 R + 三个数 t（FastSFM 的 tcw_*.txt / Tlr.txt）
		bool readPoseFile(const std::string& path, COMMON_LYJ::Pose3D& pose, std::string* error)
		{
			std::vector<std::string> lines = readNonEmptyLines(path);
			if (lines.empty())
			{
				if (error)
					*error = "无法读取位姿文件: " + path;
				return false;
			}
			std::vector<double> values;
			for (const std::string& line : lines)
			{
				const std::vector<double> lineValues = parseNumbers(line);
				values.insert(values.end(), lineValues.begin(), lineValues.end());
			}
			if (values.size() < 12)
			{
				if (error)
					*error = "位姿文件数值不足 12 个: " + path;
				return false;
			}

			const auto lineCount = [&lines](size_t index) {
				return index < lines.size() ? parseNumbers(lines[index]).size() : 0;
			};
			// 单行 12 个数也按 3x4 行主序处理（部分 rt_*.txt 是这么写的）。
			const bool singleLineT34 = lines.size() == 1 && values.size() >= 12;
			const bool rowMajor = singleLineT34 ||
				(lineCount(0) == 4 && lineCount(1) == 4 && lineCount(2) == 4);

			Eigen::Matrix3d rotation;
			Eigen::Vector3d translation;
			if (rowMajor)
			{
				for (int row = 0; row < 3; ++row)
				{
					for (int column = 0; column < 3; ++column)
						rotation(row, column) = values[static_cast<size_t>(row) * 4 + column];
					translation(row) = values[static_cast<size_t>(row) * 4 + 3];
				}
			}
			else
			{
				for (int row = 0; row < 3; ++row)
					for (int column = 0; column < 3; ++column)
						rotation(row, column) = values[static_cast<size_t>(row) * 3 + column];
				for (int row = 0; row < 3; ++row)
					translation(row) = values[9 + row];
			}
			if (!rotation.allFinite() || !translation.allFinite())
			{
				if (error)
					*error = "位姿文件包含非法数值: " + path;
				return false;
			}
			pose.setR(rotation);
			pose.sett(translation);
			return true;
		}

		bool parseCameraFile(const std::string& path, ProjectorCamera& camera, std::string* error)
		{
			std::vector<std::string> lines = readNonEmptyLines(path);
			if (lines.empty())
			{
				if (error)
					*error = "无法读取相机参数: " + path;
				return false;
			}

			std::vector<std::vector<double>> lineValues;
			bool keyValueStyle = false;
			std::map<std::string, double> keyValues;
			for (const std::string& line : lines)
			{
				if (line.find('=') != std::string::npos)
					keyValueStyle = true;
				lineValues.push_back(parseNumbers(line));
				if (!keyValueStyle)
					continue;
				const size_t equal = line.find('=');
				if (equal == std::string::npos)
					continue;
				const std::string name = trim(line.substr(0, equal));
				const std::string value = trim(line.substr(equal + 1));
				if (name.empty() || value.empty())
					continue;
				try
				{
					keyValues[name] = std::stod(value);
				}
				catch (const std::exception&)
				{
				}
			}

			ProjectorCamera result;
			const auto getValue = [&keyValues](const std::string& key, double fallback) {
				const auto found = keyValues.find(key);
				return found == keyValues.end() ? fallback : found->second;
			};

			if (keyValueStyle)
			{
				result.parameters[0] = static_cast<float>(getValue("fx", 0.0));
				result.parameters[1] = static_cast<float>(getValue("fy", 0.0));
				result.parameters[2] = static_cast<float>(getValue("cx", 0.0));
				result.parameters[3] = static_cast<float>(getValue("cy", 0.0));
				result.parameters[4] = static_cast<float>(getValue("k1", 0.0));
				result.parameters[5] = static_cast<float>(getValue("k2", 0.0));
				result.parameters[6] = static_cast<float>(getValue("k3", 0.0));
				result.parameters[7] = static_cast<float>(getValue("k4", 0.0));
				result.width = static_cast<int>(getValue("width", getValue("w", 0.0)));
				result.height = static_cast<int>(getValue("height", getValue("h", 0.0)));
				const bool fisheye = keyValues.count("k1") || keyValues.count("k2");
				result.model = fisheye ? ProjectorCameraModel::Fisheye : ProjectorCameraModel::Pinhole;
			}
			else if (lineValues.size() >= 3 && lineValues[0].size() == 2 && lineValues[1].size() == 2)
			{
				// cam_0.txt: fx fy / cx cy / k1 k2 k3 k4
				// 第 2 行的两个数与 COLMAP OPENCV_FISHEYE 的 cx,cy 一致（不是图像宽高）；
				// 图像宽高在加载第一帧时由实际文件补齐。
				result.parameters[0] = static_cast<float>(lineValues[0][0]);
				result.parameters[1] = static_cast<float>(lineValues[0][1]);
				result.parameters[2] = static_cast<float>(lineValues[1][0]);
				result.parameters[3] = static_cast<float>(lineValues[1][1]);
				result.width = 0;
				result.height = 0;
				const std::vector<double>& distortion = lineValues[2];
				for (int index = 0; index < 4 && index < static_cast<int>(distortion.size()); ++index)
					result.parameters[4 + index] = static_cast<float>(distortion[static_cast<size_t>(index)]);
				result.model = ProjectorCameraModel::Fisheye;
			}
			else
			{
				std::vector<double> values;
				for (const std::vector<double>& line : lineValues)
					values.insert(values.end(), line.begin(), line.end());
				if (values.size() >= 8)
				{
					result.parameters[0] = static_cast<float>(values[0]);
					result.parameters[1] = static_cast<float>(values[1]);
					result.parameters[2] = static_cast<float>(values[2]);
					result.parameters[3] = static_cast<float>(values[3]);
					for (int index = 0; index < 4; ++index)
						result.parameters[4 + index] = static_cast<float>(values[4 + index]);
					result.model = ProjectorCameraModel::Fisheye;
				}
				else if (values.size() >= 4)
				{
					result.parameters[0] = static_cast<float>(values[0]);
					result.parameters[1] = static_cast<float>(values[1]);
					result.parameters[2] = static_cast<float>(values[2]);
					result.parameters[3] = static_cast<float>(values[3]);
					result.model = ProjectorCameraModel::Pinhole;
				}
				else
				{
					if (error)
						*error = "相机参数格式无法识别: " + path;
					return false;
				}
			}

			if (result.width > 0 && !(result.parameters[2] > 0.0f))
				result.parameters[2] = result.width * 0.5f;
			if (result.height > 0 && !(result.parameters[3] > 0.0f))
				result.parameters[3] = result.height * 0.5f;
			if (!(result.parameters[0] > 0.0f) || !(result.parameters[1] > 0.0f))
			{
				if (error)
					*error = "相机焦距非法: " + path;
				return false;
			}
			camera = result;
			return true;
		}

		// ---------- PLY 读取：支持三角面与四边面（四边面拆成两个三角形） ----------
		struct PlyProperty
		{
			std::string name;
			std::string type;
			bool isList = false;
			std::string countType;
			std::string itemType;
		};

		struct PlyElement
		{
			std::string name;
			size_t count = 0;
			std::vector<PlyProperty> properties;
		};

		size_t plyTypeSize(const std::string& type)
		{
			if (type == "char" || type == "uchar" || type == "int8" || type == "uint8")
				return 1;
			if (type == "short" || type == "ushort" || type == "int16" || type == "uint16")
				return 2;
			if (type == "int" || type == "uint" || type == "int32" || type == "uint32" ||
				type == "float" || type == "float32")
				return 4;
			if (type == "double" || type == "float64" || type == "int64" || type == "uint64")
				return 8;
			return 0;
		}

		template <typename T>
		T readUnaligned(const char* data)
		{
			T value;
			std::memcpy(&value, data, sizeof(T));
			return value;
		}

		double readPlyScalar(const char* data, const std::string& type)
		{
			if (type == "char" || type == "int8")
				return static_cast<double>(readUnaligned<int8_t>(data));
			if (type == "uchar" || type == "uint8")
				return static_cast<double>(readUnaligned<uint8_t>(data));
			if (type == "short" || type == "int16")
				return static_cast<double>(readUnaligned<int16_t>(data));
			if (type == "ushort" || type == "uint16")
				return static_cast<double>(readUnaligned<uint16_t>(data));
			if (type == "int" || type == "int32")
				return static_cast<double>(readUnaligned<int32_t>(data));
			if (type == "uint" || type == "uint32")
				return static_cast<double>(readUnaligned<uint32_t>(data));
			if (type == "float" || type == "float32")
				return static_cast<double>(readUnaligned<float>(data));
			if (type == "double" || type == "float64")
				return readUnaligned<double>(data);
			return 0.0;
		}

		std::vector<char> readStreamBlock(std::istream& input, size_t size)
		{
			std::vector<char> block(size);
			if (size > 0)
				input.read(block.data(), static_cast<std::streamsize>(size));
			return block;
		}

		bool readPlyFile(const std::string& path, std::vector<Eigen::Vector3f>& vertices,
			std::vector<unsigned int>& triangles, std::string* error)
		{
			vertices.clear();
			triangles.clear();

			std::ifstream input(std::filesystem::u8path(path), std::ios::binary);
			if (!input.is_open())
			{
				if (error)
					*error = "无法打开 PLY 文件: " + path;
				return false;
			}

			bool ascii = false;
			bool littleEndian = true;
			std::vector<PlyElement> elements;
			std::string line;
			bool headerDone = false;
			while (std::getline(input, line))
			{
				line = trim(line);
				if (line == "end_header")
				{
					headerDone = true;
					break;
				}
				std::istringstream stream(line);
				std::string keyword;
				stream >> keyword;
				if (keyword == "format")
				{
					std::string format;
					stream >> format;
					ascii = format == "ascii";
					littleEndian = format != "binary_big_endian";
				}
				else if (keyword == "element")
				{
					PlyElement element;
					stream >> element.name >> element.count;
					elements.push_back(element);
				}
				else if (keyword == "property")
				{
					if (elements.empty())
						continue;
					PlyProperty property;
					stream >> property.type;
					if (property.type == "list")
					{
						property.isList = true;
						stream >> property.countType >> property.itemType >> property.name;
					}
					else
					{
						stream >> property.name;
					}
					elements.back().properties.push_back(property);
				}
			}
			if (!headerDone)
			{
				if (error)
					*error = "PLY 文件头不完整: " + path;
				return false;
			}
			if (!littleEndian)
			{
				if (error)
					*error = "暂不支持 big-endian PLY: " + path;
				return false;
			}

			for (const PlyElement& element : elements)
			{
				if (element.name == "vertex")
				{
					size_t recordSize = 0;
					size_t xOffset = std::numeric_limits<size_t>::max();
					size_t yOffset = std::numeric_limits<size_t>::max();
					size_t zOffset = std::numeric_limits<size_t>::max();
					std::string xType, yType, zType;
					size_t offset = 0;
					for (const PlyProperty& property : element.properties)
					{
						if (property.isList)
						{
							if (error)
								*error = "PLY 顶点属性不支持 list: " + path;
							return false;
						}
						const size_t size = plyTypeSize(property.type);
						if (size == 0)
						{
							if (error)
								*error = "PLY 顶点属性类型未知: " + property.type;
							return false;
						}
						if (property.name == "x") { xOffset = offset; xType = property.type; }
						else if (property.name == "y") { yOffset = offset; yType = property.type; }
						else if (property.name == "z") { zOffset = offset; zType = property.type; }
						offset += size;
					}
					recordSize = offset;
					if (xOffset == std::numeric_limits<size_t>::max() ||
						yOffset == std::numeric_limits<size_t>::max() ||
						zOffset == std::numeric_limits<size_t>::max() || recordSize == 0)
					{
						if (error)
							*error = "PLY 缺少 x/y/z 顶点属性: " + path;
						return false;
					}

					vertices.resize(element.count);
					if (ascii)
					{
						std::string vertexLine;
						for (size_t index = 0; index < element.count; ++index)
						{
							if (!std::getline(input, vertexLine))
								break;
							const std::vector<double> values = parseNumbers(vertexLine);
							if (values.size() < 3)
							{
								vertices.resize(index);
								break;
							}
							vertices[index] = Eigen::Vector3f(static_cast<float>(values[0]),
								static_cast<float>(values[1]), static_cast<float>(values[2]));
						}
					}
					else
					{
						const std::vector<char> block = readStreamBlock(input, recordSize * element.count);
						if (block.size() < recordSize * element.count)
						{
							if (error)
								*error = "PLY 顶点数据被截断: " + path;
							return false;
						}
						for (size_t index = 0; index < element.count; ++index)
						{
							const char* record = block.data() + recordSize * index;
							vertices[index] = Eigen::Vector3f(
								static_cast<float>(readPlyScalar(record + xOffset, xType)),
								static_cast<float>(readPlyScalar(record + yOffset, yType)),
								static_cast<float>(readPlyScalar(record + zOffset, zType)));
						}
					}
				}
				else if (element.name == "face")
				{
					const PlyProperty* listProperty = nullptr;
					for (const PlyProperty& property : element.properties)
					{
						if (property.isList)
						{
							listProperty = &property;
							break;
						}
					}
					if (!listProperty)
					{
						if (error)
							*error = "PLY 面片缺少索引列表: " + path;
						return false;
					}
					const size_t countSize = plyTypeSize(listProperty->countType);
					const size_t itemSize = plyTypeSize(listProperty->itemType);
					if (countSize == 0 || itemSize == 0)
					{
						if (error)
							*error = "PLY 面片索引类型未知: " + path;
						return false;
					}

					if (ascii)
					{
						std::string faceLine;
						for (size_t index = 0; index < element.count; ++index)
						{
							if (!std::getline(input, faceLine))
								break;
							const std::vector<double> values = parseNumbers(faceLine);
							if (values.size() < 4)
								continue;
							const size_t count = static_cast<size_t>(values[0]);
							const size_t available = std::min(count, values.size() > 1 ? values.size() - 1 : 0);
							for (size_t corner = 1; corner + 1 < available; ++corner)
							{
								triangles.push_back(static_cast<unsigned int>(values[1]));
								triangles.push_back(static_cast<unsigned int>(values[corner + 1]));
								triangles.push_back(static_cast<unsigned int>(values[corner + 2]));
							}
						}
					}
					else
					{
						std::streampos begin = input.tellg();
						input.seekg(0, std::ios::end);
						const std::streampos end = input.tellg();
						input.seekg(begin);
						const size_t remaining = end > begin ? static_cast<size_t>(end - begin) : 0;
						std::vector<char> block = readStreamBlock(input, remaining);
						size_t offset = 0;
						for (size_t index = 0; index < element.count && offset + countSize <= block.size(); ++index)
						{
							const size_t count = static_cast<size_t>(
								readPlyScalar(block.data() + offset, listProperty->countType));
							offset += countSize;
							if (count < 3 || offset + count * itemSize > block.size())
								break;
							std::vector<unsigned int> indices(count);
							for (size_t corner = 0; corner < count; ++corner)
								indices[corner] = static_cast<unsigned int>(readPlyScalar(
									block.data() + offset + corner * itemSize, listProperty->itemType));
							offset += count * itemSize;
							// 扇形三角化：三角形原样保留，四边形拆成两个三角形。
							for (size_t corner = 1; corner + 1 < count; ++corner)
							{
								triangles.push_back(indices[0]);
								triangles.push_back(indices[corner]);
								triangles.push_back(indices[corner + 1]);
							}
						}
					}
				}
				else if (!ascii)
				{
					if (error)
						*error = "暂不支持 PLY 元素: " + element.name;
					return false;
				}
			}

			if (vertices.empty())
			{
				if (error)
					*error = "PLY 没有顶点数据: " + path;
				return false;
			}
			return true;
		}

		std::string siblingMeshPath(const std::string& path)
		{
			const size_t dot = path.find_last_of('.');
			const std::string stem = dot == std::string::npos ? path : path.substr(0, dot);
			const std::string extension = dot == std::string::npos ? std::string(".ply") : path.substr(dot);
			const std::string marker = "normals";
			const size_t found = stem.find(marker);
			if (found != std::string::npos)
				return stem.substr(0, found) + "mesh" + stem.substr(found + marker.size()) + extension;
			return stem + "_mesh" + extension;
		}

		std::string makeStatusCamera(const ProjectorCamera& camera)
		{
			std::ostringstream stream;
			stream << camera.width << "x" << camera.height << " "
				<< (camera.model == ProjectorCameraModel::Fisheye ? "fisheye" : "pinhole");
			return stream.str();
		}
	}

	bool FisheyeTextureDataset::loadCameras(const std::string& camsRoot, std::string* error)
	{
		const std::vector<std::string> names{ "cam_0.txt", "cam_1.txt" };
		for (int side = 0; side < 2; ++side)
		{
			const std::string path = joinPath(camsRoot, names[static_cast<size_t>(side)]);
			if (!fileExists(path))
			{
				if (side == 0)
				{
					if (error)
						*error = "未找到相机参数文件: " + path;
					return false;
				}
				// 单目数据集允许没有第二个相机。
				cameras_[1] = cameras_[0];
				continue;
			}
			if (!parseCameraFile(path, cameras_[static_cast<size_t>(side)], error))
				return false;
		}
		return true;
	}

	bool FisheyeTextureDataset::loadMonocularFrames(const std::string& root, const std::string& poseRoot,
		const FisheyeTextureOptions& options, std::string* error)
	{
		QDir directory(QString::fromStdString(root));
		const QStringList cameraFiles = directory.entryList(
			QStringList() << "cam_*.txt", QDir::Files, QDir::Name);
		std::vector<int> frameIds;
		for (const QString& name : cameraFiles)
		{
			if (name.size() < 9)
				continue;
			bool ok = false;
			const int id = name.mid(4, name.size() - 8).toInt(&ok);
			if (ok)
				frameIds.push_back(id);
		}
		std::sort(frameIds.begin(), frameIds.end());
		frameIds.erase(std::unique(frameIds.begin(), frameIds.end()), frameIds.end());
		if (frameIds.empty())
		{
			if (error)
				*error = "单目数据集中没有 cam_*.txt";
			return false;
		}

		const QStringList extensions{ ".jpg", ".jpeg", ".png", ".bmp" };
		for (int id : frameIds)
		{
			QString imagePath;
			for (const QString& extension : extensions)
			{
				const QString candidate = directory.filePath(QString::number(id) + extension);
				if (QFileInfo(candidate).isFile())
				{
					imagePath = candidate;
					break;
				}
			}
			if (imagePath.isEmpty())
				continue;
			const std::string rtPath = joinPath(poseRoot, "rt_" + std::to_string(id) + ".txt");
			if (!fileExists(rtPath))
				continue;

			COMMON_LYJ::Pose3D pose;
			if (!readPoseFile(rtPath, pose, error))
				return false;
			// 单目 rt_*.txt 的平移与 PLY 网格通常都是毫米。
			pose.sett(pose.gett() * sceneScale_);

			FisheyeFrameInfo frame;
			frame.sourceFrame = id;
			frame.leftImagePath = imagePath.toStdString();
			frame.leftPose = pose;
			frame.rightPose = pose;
			frames_.push_back(frame);
			frameTcwPaths_.push_back(rtPath);
		}
		if (frames_.empty())
		{
			if (error)
				*error = "单目数据集中没有同时包含图像/cam_/rt_ 的帧";
			return false;
		}

		const int begin = std::max(0, options.startFrame);
		const int end = options.endFrame >= 0
			? std::min(options.endFrame, static_cast<int>(frames_.size()) - 1)
			: static_cast<int>(frames_.size()) - 1;
		if (begin > 0 || end < static_cast<int>(frames_.size()) - 1)
		{
			if (begin > end)
			{
				if (error)
					*error = "单目帧范围无效";
				return false;
			}
			frames_ = std::vector<FisheyeFrameInfo>(frames_.begin() + begin, frames_.begin() + end + 1);
			frameTcwPaths_ = std::vector<std::string>(frameTcwPaths_.begin() + begin, frameTcwPaths_.begin() + end + 1);
		}

		cameras_[1] = cameras_[0];
		return true;
	}

	bool FisheyeTextureDataset::loadFrames(const std::string& root, const FisheyeTextureOptions& options,
		std::string* error)
	{
		struct RawFrame
		{
			int id = 0;
			std::string left;
			std::string right;
			std::string tcw;
		};
		std::vector<RawFrame> rawFrames;
		const std::string framesPath = joinPath(root, "frames.txt");
		const auto resolveImagePath = [&root](const std::string& path) -> std::string {
			if (path.empty() || isAbsolutePath(path))
				return path;
			const std::string direct = joinPath(root, path);
			if (fileExists(direct))
				return direct;
			// frames.txt 中的相对路径通常相对于 images/ 目录。
			const std::string underImages = joinPath(joinPath(root, "images"), path);
			if (fileExists(underImages))
				return underImages;
			return direct;
		};

		if (fileExists(framesPath))
		{
			std::ifstream input(std::filesystem::u8path(framesPath));
			std::string line;
			while (std::getline(input, line))
			{
				line = trim(line);
				if (line.empty() || line[0] == '#')
					continue;
				std::istringstream stream(line);
				std::string firstToken;
				stream >> firstToken;
				if (firstToken == "frame_id" || firstToken == "frame" || firstToken == "id")
					continue;
				int id = 0;
				try
				{
					id = std::stoi(firstToken);
				}
				catch (const std::exception&)
				{
					continue;
				}
				RawFrame frame;
				frame.id = id;
				stream >> frame.left >> frame.right;
				std::string colmapFrameId;
				stream >> colmapFrameId;
				stream >> frame.tcw;
				if (frame.left.empty())
					continue;
				frame.left = resolveImagePath(frame.left);
				frame.right = resolveImagePath(frame.right);
				if (!frame.tcw.empty() && !isAbsolutePath(frame.tcw))
					frame.tcw = joinPath(root, frame.tcw);
				rawFrames.push_back(frame);
			}
		}

		if (rawFrames.empty())
		{
			// 没有 frames.txt 时，用 Tcws 下的位姿文件推断帧序列，图像按目录排序后配对。
			QDir tcwDir(QString::fromStdString(joinPath(root, "Tcws")));
			const QStringList tcwFiles = tcwDir.entryList(QStringList() << "tcw_*.txt", QDir::Files, QDir::Name);
			const QStringList leftFiles = QDir(QString::fromStdString(joinPath(root, "images/cam0")))
				.entryList(QStringList() << "*.jpg" << "*.jpeg" << "*.png" << "*.bmp", QDir::Files, QDir::Name);
			const QStringList rightFiles = QDir(QString::fromStdString(joinPath(root, "images/cam1")))
				.entryList(QStringList() << "*.jpg" << "*.jpeg" << "*.png" << "*.bmp", QDir::Files, QDir::Name);
			std::vector<int> frameIds;
			for (const QString& name : tcwFiles)
			{
				if (name.size() < 9)
					continue;
				bool ok = false;
				const int id = name.mid(4, name.size() - 8).toInt(&ok);
				if (ok)
					frameIds.push_back(id);
			}
			std::sort(frameIds.begin(), frameIds.end());
			for (int id : frameIds)
			{
				RawFrame frame;
				frame.id = id;
				frame.tcw = joinPath(joinPath(root, "Tcws"), "tcw_" + std::to_string(id) + ".txt");
				if (id >= 0 && id < leftFiles.size())
					frame.left = joinPath(joinPath(root, "images/cam0"), leftFiles[id].toStdString());
				if (id >= 0 && id < rightFiles.size())
					frame.right = joinPath(joinPath(root, "images/cam1"), rightFiles[id].toStdString());
				rawFrames.push_back(frame);
			}
		}

		if (rawFrames.empty())
		{
			if (error)
				*error = "数据集中没有找到帧序列（frames.txt 或 Tcws/tcw_*.txt）";
			return false;
		}

		// 根据 images/cam0、images/cam1 的实际文件名补齐图像路径。
		const QStringList leftFiles = QDir(QString::fromStdString(joinPath(root, "images/cam0")))
			.entryList(QStringList() << "*.jpg" << "*.jpeg" << "*.png" << "*.bmp", QDir::Files, QDir::Name);
		const QStringList rightFiles = QDir(QString::fromStdString(joinPath(root, "images/cam1")))
			.entryList(QStringList() << "*.jpg" << "*.jpeg" << "*.png" << "*.bmp", QDir::Files, QDir::Name);
		const auto imageByIndex = [&root](const QStringList& files, int side, int index) -> std::string {
			if (index < 0 || index >= files.size())
				return std::string();
			return joinPath(joinPath(root, side == 0 ? "images/cam0" : "images/cam1"),
				files[index].toStdString());
		};

		for (size_t index = 0; index < rawFrames.size(); ++index)
		{
			RawFrame& frame = rawFrames[index];
			if (frame.left.empty())
				frame.left = imageByIndex(leftFiles, 0, static_cast<int>(index));
			if (frame.right.empty())
				frame.right = imageByIndex(rightFiles, 1, static_cast<int>(index));
			if (frame.tcw.empty())
				frame.tcw = joinPath(joinPath(root, "Tcws"), "tcw_" + std::to_string(frame.id) + ".txt");
		}

		const int start = std::max(0, options.startFrame);
		const int end = options.endFrame < 0 ? std::numeric_limits<int>::max() : options.endFrame;
		for (const RawFrame& frame : rawFrames)
		{
			if (frame.id < start || frame.id > end)
				continue;
			FisheyeFrameInfo info;
			info.sourceFrame = frame.id;
			info.leftImagePath = replaceBackslashes(frame.left);
			info.rightImagePath = replaceBackslashes(frame.right);
			frames_.push_back(info);
			frameTcwPaths_.push_back(replaceBackslashes(frame.tcw));
		}
		if (frames_.empty())
		{
			if (error)
				*error = "指定的帧范围内没有图像";
			return false;
		}
		return true;
	}

	bool FisheyeTextureDataset::loadTcwPoses(const std::string& root, const FisheyeTextureOptions& options,
		std::string* error)
	{
		const std::string tlrPath = joinPath(root, "Tlr.txt");
		if (fileExists(tlrPath))
		{
			COMMON_LYJ::Pose3D tlr;
			std::string tlrError;
			if (!readPoseFile(tlrPath, tlr, &tlrError))
			{
				if (error)
					*error = tlrError;
				return false;
			}
			Tlr_ = poseToMatrix(tlr);
			hasTlr_ = true;
		}
		else if (options.poseSource == 0)
		{
			if (error)
				*error = "未找到 Tlr.txt，无法由左目位姿推算右目位姿";
			return false;
		}

		Eigen::Matrix4d rightFromLeft = Eigen::Matrix4d::Identity();
		if (hasTlr_)
			rightFromLeft = Tlr_.inverse();
		for (size_t index = 0; index < frames_.size(); ++index)
		{
			const std::string& path = frameTcwPaths_[index];
			COMMON_LYJ::Pose3D pose;
			std::string poseError;
			if (!readPoseFile(path, pose, &poseError))
			{
				if (options.poseSource == 1)
					continue;
				if (error)
					*error = poseError;
				return false;
			}
			frames_[index].leftPose = pose;
			frames_[index].rightPose = matrixToPose(rightFromLeft * poseToMatrix(pose));
		}
		return true;
	}

	bool FisheyeTextureDataset::reloadPoses(const std::string& poseRoot, std::string* error)
	{
		if (frames_.empty())
		{
			if (error)
				*error = "没有已加载的帧";
			return false;
		}
		if (!QDir(QString::fromStdString(poseRoot)).exists())
		{
			if (error)
				*error = "位姿目录不存在: " + poseRoot;
			return false;
		}
		std::vector<COMMON_LYJ::Pose3D> leftPoses(frames_.size());
		std::vector<COMMON_LYJ::Pose3D> rightPoses(frames_.size());
		auto loadPoseBinRecords = [](const std::string& path, std::map<int, COMMON_LYJ::Pose3D>& records) -> bool
		{
			records.clear();
			std::ifstream input(std::filesystem::u8path(path), std::ios::binary);
			char magic[8] = {};
			unsigned int version = 0;
			int count = 0;
			if (!input || !input.read(magic, 8) || !input.read(reinterpret_cast<char*>(&version), 4) ||
				!input.read(reinterpret_cast<char*>(&count), 4) || count <= 0 ||
				std::string(magic, 8) != "FSPOSE01")
				return false;
			for (int k = 0; k < count; ++k)
			{
				int id = 0;
				double values[12] = {};
				if (!input.read(reinterpret_cast<char*>(&id), 4) ||
					!input.read(reinterpret_cast<char*>(values), sizeof(values)))
					return false;
				COMMON_LYJ::Pose3D pose;
				Eigen::Matrix3d rotation;
				for (int r = 0; r < 3; ++r)
					for (int c = 0; c < 3; ++c)
						rotation(r, c) = values[r * 3 + c];
				pose.setR(rotation);
				pose.sett(Eigen::Vector3d(values[9], values[10], values[11]));
				records[id] = pose;
			}
			return true;
		};
		auto newestPoseBinIn = [](const std::string& dir) -> std::string
		{
			std::string best;
			QDateTime bestTime;
			for (const char* name : { "poses_texture_mesh.bin", "poses_optimized.bin", "poses_init.bin",
				"poses_translation.bin", "poses_rotation.bin" })
			{
				const std::string candidate = joinPath(dir, name);
				if (!fileExists(candidate))
					continue;
				const QDateTime modified = QFileInfo(QString::fromStdString(candidate)).lastModified();
				if (best.empty() || modified > bestTime)
				{
					best = candidate;
					bestTime = modified;
				}
			}
			return best;
		};
		if (monocular_)
		{
			// 单目数据集也可以直接选包含 poses_*.bin 的输出目录（纹理网格联合优化 / BA 输出）。
			bool loadedBinary = false;
			const std::string monoBin = newestPoseBinIn(poseRoot);
			if (!monoBin.empty())
			{
				std::map<int, COMMON_LYJ::Pose3D> records;
				if (loadPoseBinRecords(monoBin, records) && !records.empty())
				{
					bool allFound = true;
					for (size_t index = 0; index < frames_.size(); ++index)
					{
						const int id = frames_[index].sourceFrame >= 0
							? frames_[index].sourceFrame : static_cast<int>(index);
						auto found = records.find(id);
						if (found == records.end())
							found = records.find(static_cast<int>(index));
						if (found == records.end())
						{
							allFound = false;
							break;
						}
						leftPoses[index] = found->second;
						leftPoses[index].sett(leftPoses[index].gett() * sceneScale_);
						rightPoses[index] = leftPoses[index];
					}
					loadedBinary = allFound;
				}
			}
			if (!loadedBinary)
			{
				for (size_t index = 0; index < frames_.size(); ++index)
				{
					const std::string path = joinPath(poseRoot, "rt_" + std::to_string(frames_[index].sourceFrame) + ".txt");
					if (!fileExists(path))
					{
						if (error)
							*error = "位姿目录缺少文件: " + path;
						return false;
					}
					std::string poseError;
					if (!readPoseFile(path, leftPoses[index], &poseError))
					{
						if (error)
							*error = poseError;
						return false;
					}
					leftPoses[index].sett(leftPoses[index].gett() * sceneScale_);
					rightPoses[index] = leftPoses[index];
				}
			}
		}
		else
		{
			Eigen::Matrix4d rightFromLeft = Eigen::Matrix4d::Identity();
			if (hasTlr_)
				rightFromLeft = Tlr_.inverse();
			bool loaded = false;
			// 输出目录里的位姿 bin（每个视图一条记录，偶数 cam0 / 奇数 cam1）：
			// 取最近修改的一个（纹理网格联合优化 / BA 优化后的位姿）。
			std::string binaryPoses;
			QDateTime binaryPosesTime;
			for (const char* name : { "poses_texture_mesh.bin", "poses_optimized.bin", "poses_init.bin",
				"poses_translation.bin", "poses_rotation.bin" })
			{
				const std::string candidate = joinPath(poseRoot, name);
				if (!fileExists(candidate))
					continue;
				const QDateTime modified = QFileInfo(QString::fromStdString(candidate)).lastModified();
				if (binaryPoses.empty() || modified > binaryPosesTime)
				{
					binaryPoses = candidate;
					binaryPosesTime = modified;
				}
			}
			if (!binaryPoses.empty())
			{
				std::ifstream input(std::filesystem::u8path(binaryPoses), std::ios::binary);
				char magic[8] = {};
				unsigned int version = 0;
				int count = 0;
				if (input && input.read(magic, 8) && input.read(reinterpret_cast<char*>(&version), 4) &&
					input.read(reinterpret_cast<char*>(&count), 4) && count > 0 &&
					std::string(magic, 8) == "FSPOSE01")
				{
					std::map<int, COMMON_LYJ::Pose3D> records;
					for (int k = 0; k < count; ++k)
					{
						int id = 0;
						double values[12] = {};
						if (!input.read(reinterpret_cast<char*>(&id), 4) ||
							!input.read(reinterpret_cast<char*>(values), sizeof(values)))
							break;
						COMMON_LYJ::Pose3D pose;
						Eigen::Matrix3d rotation;
						for (int r = 0; r < 3; ++r)
							for (int c = 0; c < 3; ++c)
								rotation(r, c) = values[r * 3 + c];
						pose.setR(rotation);
						pose.sett(Eigen::Vector3d(values[9], values[10], values[11]));
						records[id] = pose;
					}
					if (static_cast<int>(records.size()) == count)
					{
						const bool perView = count >= static_cast<int>(frames_.size()) * 2;
						bool allFound = true;
						for (size_t index = 0; index < frames_.size(); ++index)
						{
							const int baseId = frames_[index].sourceFrame >= 0
								? frames_[index].sourceFrame : static_cast<int>(index);
							if (perView)
							{
								const auto left = records.find(baseId * 2);
								const auto right = records.find(baseId * 2 + 1);
								if (left == records.end() || right == records.end())
								{
									allFound = false;
									break;
								}
								leftPoses[index] = left->second;
								rightPoses[index] = right->second;
							}
							else
							{
								const auto left = records.find(baseId);
								if (left == records.end())
								{
									allFound = false;
									break;
								}
								leftPoses[index] = left->second;
								rightPoses[index] = matrixToPose(rightFromLeft * poseToMatrix(leftPoses[index]));
							}
						}
						loaded = allFound;
					}
				}
			}
			if (!loaded)
			{
				const int frameCount = static_cast<int>(frames_.size());
				int rtCount = 0;
				for (int k = 0; k < frameCount * 2; ++k)
					if (fileExists(joinPath(poseRoot, "rt_" + std::to_string(k) + ".txt")))
						++rtCount;
				const bool perViewRt = rtCount >= frameCount * 2;
				for (size_t index = 0; index < frames_.size(); ++index)
				{
					const int id = frames_[index].sourceFrame >= 0
						? frames_[index].sourceFrame : static_cast<int>(index);
					std::string poseError;
					if (perViewRt)
					{
						const std::string leftPath = joinPath(poseRoot, "rt_" + std::to_string(id * 2) + ".txt");
						const std::string rightPath = joinPath(poseRoot, "rt_" + std::to_string(id * 2 + 1) + ".txt");
						if (!readPoseFile(leftPath, leftPoses[index], &poseError) ||
							!readPoseFile(rightPath, rightPoses[index], &poseError))
						{
							if (error)
								*error = "位姿目录缺少位姿文件: " + leftPath;
							return false;
						}
						continue;
					}
					std::string path = joinPath(poseRoot, "tcw_" + std::to_string(id) + ".txt");
					if (!fileExists(path))
						path = joinPath(poseRoot, "rt_" + std::to_string(id) + ".txt");
					if (!fileExists(path))
						path = joinPath(poseRoot, "rt_" + std::to_string(index) + ".txt");
					if (!fileExists(path))
					{
						if (error)
							*error = "位姿目录缺少帧 " + std::to_string(id) + " 的位姿文件 (tcw_*.txt / rt_*.txt)";
						return false;
					}
					if (!readPoseFile(path, leftPoses[index], &poseError))
					{
						if (error)
							*error = poseError;
						return false;
					}
					rightPoses[index] = matrixToPose(rightFromLeft * poseToMatrix(leftPoses[index]));
				}
			}
		}
		for (size_t index = 0; index < frames_.size(); ++index)
		{
			frames_[index].leftPose = leftPoses[index];
			frames_[index].rightPose = rightPoses[index];
		}
		poseRoot_ = poseRoot;
		return true;
	}

	bool FisheyeTextureDataset::loadColmapPoses(const std::string& root, std::string* error)
	{
		colmapPoses_.clear();
		colmapReady_ = false;
		colmapImageCount_ = 0;

		std::vector<std::string> candidates;
		candidates.push_back(joinPath(root, "sparse/0/images.bin"));
		candidates.push_back(joinPath(root, "sparse/0/images.txt"));
		candidates.push_back(joinPath(root, "colmap_200_workspace/sparse_txt/images.txt"));

		std::string usedPath;
		for (const std::string& candidate : candidates)
		{
			if (fileExists(candidate))
			{
				usedPath = candidate;
				break;
			}
		}
		if (usedPath.empty())
			return true; // 没有 COLMAP 模型时按“网格已对齐”处理

		const bool binary = usedPath.size() >= 4 &&
			usedPath.substr(usedPath.size() - 4) == ".bin";
		if (binary)
		{
			std::ifstream input(std::filesystem::u8path(usedPath), std::ios::binary);
			uint64_t imageCount = 0;
			input.read(reinterpret_cast<char*>(&imageCount), sizeof(imageCount));
			if (!input.good() || imageCount == 0 || imageCount > 10000000)
			{
				if (error)
					*error = "COLMAP images.bin 文件头非法: " + usedPath;
				return false;
			}
			for (uint64_t index = 0; index < imageCount; ++index)
			{
				int32_t imageId = 0;
				int32_t cameraId = 0;
				double q[4] = { 1.0, 0.0, 0.0, 0.0 };
				double t[3] = { 0.0, 0.0, 0.0 };
				uint64_t pointCount = 0;
				input.read(reinterpret_cast<char*>(&imageId), sizeof(imageId));
				input.read(reinterpret_cast<char*>(q), sizeof(q));
				input.read(reinterpret_cast<char*>(t), sizeof(t));
				input.read(reinterpret_cast<char*>(&cameraId), sizeof(cameraId));
				std::string name;
				char character = 0;
				while (input.get(character) && character != '\0')
					name.push_back(character);
				input.read(reinterpret_cast<char*>(&pointCount), sizeof(pointCount));
				if (!input.good())
					break;
				// 跳过 2D 观测点。
				input.seekg(static_cast<std::streamoff>(pointCount) * 24, std::ios::cur);
				if (name.empty())
					continue;
				COMMON_LYJ::Pose3D pose;
				pose.setR(quaternionToRotation(q[0], q[1], q[2], q[3]));
				pose.sett(Eigen::Vector3d(t[0], t[1], t[2]));
				const std::string normalized = replaceBackslashes(name);
				colmapPoses_[normalized] = pose;
				colmapPoses_[baseName(normalized)] = pose;
				++colmapImageCount_;
			}
		}
		else
		{
			std::ifstream input(std::filesystem::u8path(usedPath));
			std::string line;
			bool expectPose = true;
			while (std::getline(input, line))
			{
				line = trim(line);
				if (line.empty() || line[0] == '#')
					continue;
				if (!expectPose)
				{
					expectPose = true; // 跳过 2D 点行
					continue;
				}
				std::istringstream stream(line);
				int imageId = 0;
				double q[4] = { 1.0, 0.0, 0.0, 0.0 };
				double t[3] = { 0.0, 0.0, 0.0 };
				int cameraId = 0;
				std::string name;
				stream >> imageId >> q[0] >> q[1] >> q[2] >> q[3] >> t[0] >> t[1] >> t[2] >> cameraId >> name;
				if (name.empty())
					continue;
				COMMON_LYJ::Pose3D pose;
				pose.setR(quaternionToRotation(q[0], q[1], q[2], q[3]));
				pose.sett(Eigen::Vector3d(t[0], t[1], t[2]));
				const std::string normalized = replaceBackslashes(name);
				colmapPoses_[normalized] = pose;
				colmapPoses_[baseName(normalized)] = pose;
				++colmapImageCount_;
				expectPose = false;
			}
		}
		colmapReady_ = !colmapPoses_.empty();
		return true;
	}

	bool FisheyeTextureDataset::applyMeshAlignment(const FisheyeTextureOptions& options, std::string* error)
	{
		(void)error;
		if (options.poseSource != 0 || !options.alignMesh || !colmapReady_)
		{
			if (options.poseSource == 0 && options.alignMesh && !colmapReady_)
				status_ += "；未找到 COLMAP 稀疏模型，网格按原坐标系使用";
			return true;
		}

		Eigen::Matrix3d rotationSum = Eigen::Matrix3d::Zero();
		Eigen::Vector3d translationSum = Eigen::Vector3d::Zero();
		int pairCount = 0;
		for (size_t index = 0; index < frames_.size() && pairCount < 240; ++index)
		{
			const FisheyeFrameInfo& frame = frames_[index];
			const std::string name = replaceBackslashes(frame.leftImagePath);
			std::string relative = name;
			// 去掉数据集根目录，保留 cam0/frame_xxxx.jpg 这样的相对键。
			const size_t camPos = relative.find("cam0/");
			if (camPos != std::string::npos)
				relative = relative.substr(camPos);
			auto found = colmapPoses_.find(relative);
			if (found == colmapPoses_.end())
				found = colmapPoses_.find(baseName(relative));
			if (found == colmapPoses_.end())
				continue;
			const Eigen::Matrix4d tcwMatrix = poseToMatrix(frame.leftPose);
			const Eigen::Matrix4d colmapMatrix = poseToMatrix(found->second);
			// Tcws = COLMAP * G，因此网格（COLMAP 坐标系）需要左乘 G^-1。
			const Eigen::Matrix4d worldTransform = colmapMatrix.inverse() * tcwMatrix;
			rotationSum += worldTransform.block<3, 3>(0, 0);
			translationSum += worldTransform.block<3, 1>(0, 3);
			++pairCount;
		}
		if (pairCount < 3)
		{
			status_ += "；未找到足够的 Tcws/COLMAP 公共帧，网格按原坐标系使用";
			return true;
		}

		Eigen::JacobiSVD<Eigen::Matrix3d> svd(rotationSum, Eigen::ComputeFullU | Eigen::ComputeFullV);
		Eigen::Matrix3d rotation = svd.matrixU() * svd.matrixV().transpose();
		if (rotation.determinant() < 0.0)
			rotation.col(2) *= -1.0;
		const Eigen::Vector3d translation = translationSum / static_cast<double>(pairCount);
		Eigen::Matrix4d worldTransform = Eigen::Matrix4d::Identity();
		worldTransform.block<3, 3>(0, 0) = rotation;
		worldTransform.block<3, 1>(0, 3) = translation;
		const Eigen::Matrix4d meshTransform = worldTransform.inverse();

		for (Eigen::Vector3f& vertex : vertices_)
		{
			const Eigen::Vector4d point(vertex.x(), vertex.y(), vertex.z(), 1.0);
			const Eigen::Vector4d aligned = meshTransform * point;
			vertex = Eigen::Vector3f(static_cast<float>(aligned.x()),
				static_cast<float>(aligned.y()), static_cast<float>(aligned.z()));
		}
		const double trace = (rotation.trace() > 3.0 ? 3.0 : (rotation.trace() < -1.0 ? -1.0 : rotation.trace()));
		const double angle = std::acos((trace - 1.0) * 0.5) * 180.0 / kPi;
		if (angle < 0.5 && translation.norm() < 0.02)
		{
			status_ += "；网格与位姿坐标系一致";
		}
		else
		{
			std::ostringstream stream;
			stream.setf(std::ios::fixed);
			stream.precision(1);
			stream << "；网格已自动对齐到 Tcws 坐标系（旋转 " << angle
				<< "°，平移 " << translation.norm() << "）";
			status_ += stream.str();
		}
		meshAligned_ = true;
		return true;
	}

	bool FisheyeTextureDataset::loadMesh(const std::string& path, bool pointCloudWhenNoFaces, std::string* error)
	{
		std::vector<Eigen::Vector3f> vertices;
		std::vector<unsigned int> triangles;
		std::string meshError;
		if (!readPlyFile(path, vertices, triangles, &meshError))
		{
			if (error)
				*error = meshError;
			return false;
		}
		std::string usedPath = path;
		if (triangles.empty() && pointCloudWhenNoFaces)
		{
			// 点云没有拓扑，直接保留顶点；纹理在片元着色器里逐点采样。
			vertices_ = std::move(vertices);
			indices_.clear();
			meshPath_ = usedPath;
			status_ += "；所选 PLY 没有面片，按点云贴图显示（纹理稳定，无三角面插值）";
			return true;
		}
		if (triangles.empty())
		{
			const std::string fallback = siblingMeshPath(path);
			if (fileExists(fallback))
			{
				std::vector<Eigen::Vector3f> fallbackVertices;
				std::vector<unsigned int> fallbackTriangles;
				if (readPlyFile(fallback, fallbackVertices, fallbackTriangles, &meshError) &&
					!fallbackTriangles.empty())
				{
					vertices.swap(fallbackVertices);
					triangles.swap(fallbackTriangles);
					usedPath = fallback;
					status_ += "；所选 PLY 没有面片，已自动改用 " + baseName(fallback);
				}
			}
		}
		if (vertices.empty() || triangles.empty())
		{
			if (error)
				*error = "网格没有可渲染的三角面片。所选文件看起来是点云，请同时选择带面片的 PLY（如 points3D_colmap_mesh.ply）。";
			return false;
		}
		for (size_t index = 0; index < triangles.size(); ++index)
		{
			if (triangles[index] >= vertices.size())
			{
				if (error)
					*error = "网格面片索引越界: " + usedPath;
				return false;
			}
		}
		vertices_ = std::move(vertices);
		indices_ = std::move(triangles);
		meshPath_ = usedPath;
		return true;
	}

	bool FisheyeTextureDataset::load(const FisheyeTextureOptions& options, std::string* error)
	{
		cameras_ = { ProjectorCamera(), ProjectorCamera() };
		frames_.clear();
		frameTcwPaths_.clear();
		vertices_.clear();
		indices_.clear();
		colmapPoses_.clear();
		hasTlr_ = false;
		monocular_ = false;
		sceneScale_ = 1.0f;
		meshAligned_ = false;
		colmapReady_ = false;
		status_.clear();
		textureSize_ = std::max(256, options.textureSize);

		QFileInfo rootInfo(QString::fromStdString(options.datasetRoot));
		if (!rootInfo.exists() || !rootInfo.isDir())
		{
			if (error)
				*error = "数据集目录不存在: " + options.datasetRoot;
			return false;
		}
		QDir rootDir(rootInfo.absoluteFilePath());
		datasetName_ = rootInfo.fileName().toStdString();
		if (datasetName_.empty())
			datasetName_ = "fisheye";

		const std::string root = rootInfo.absoluteFilePath().toStdString();

		// 布局自动识别：
		//   - Tcws/tcw_*.txt + images/cam0|cam1：鱼眼双目
		//   - cam_*.txt 和 rt_*.txt：单目数据集，投影模型由相机参数决定
		const bool hasTcw = QDir(QString::fromStdString(joinPath(root, "Tcws")))
			.entryList(QStringList() << "tcw_*.txt", QDir::Files).size() > 0;
		const bool hasMonocularCamera = rootDir.entryList(
			QStringList() << "cam_*.txt", QDir::Files).size() > 0;
		QDir requestedPoseDir(QString::fromStdString(options.poseRoot));
		const bool poseRootHasRt = !options.poseRoot.empty() && requestedPoseDir.exists() &&
			requestedPoseDir.entryList(QStringList() << "rt_*.txt", QDir::Files).size() > 0;
		const std::string resolvedPoseRoot =
			(hasMonocularCamera && !hasTcw && poseRootHasRt) ? options.poseRoot : root;
		QDir poseDir(QString::fromStdString(resolvedPoseRoot));
		if (!poseDir.exists())
		{
			if (error)
				*error = "位姿目录不存在: " + resolvedPoseRoot;
			return false;
		}
		const bool hasMonocularPose = poseDir.entryList(
			QStringList() << "rt_*.txt", QDir::Files).size() > 0;
		monocular_ = hasMonocularCamera && hasMonocularPose && !hasTcw;
		sceneScale_ = (monocular_ && options.millimeterUnits) ? 0.001f : 1.0f;
		poseRoot_ = monocular_ ? resolvedPoseRoot : root;

		std::string camerasRoot = joinPath(root, "cams");
		if (monocular_ || !fileExists(joinPath(camerasRoot, "cam_0.txt")))
			camerasRoot = root;

		if (!loadCameras(camerasRoot, error))
			return false;
		if (monocular_)
		{
			if (!loadMonocularFrames(root, resolvedPoseRoot, options, error))
				return false;
		}
		else if (!loadFrames(root, options, error))
			return false;

		// 参数文件没带图像尺寸时，用第一帧图像补齐。
		if (!fileExists(frames_.front().leftImagePath))
		{
			if (error)
				*error = "第一帧图像不存在: " + frames_.front().leftImagePath;
			return false;
		}
		if (cameras_[0].width <= 0 || cameras_[0].height <= 0)
		{
			cv::Mat probe = readColorImage(frames_.front().leftImagePath);
			if (!probe.empty())
			{
				for (int side = 0; side < 2; ++side)
				{
					if (cameras_[static_cast<size_t>(side)].width <= 0)
						cameras_[static_cast<size_t>(side)].width = probe.cols;
					if (cameras_[static_cast<size_t>(side)].height <= 0)
						cameras_[static_cast<size_t>(side)].height = probe.rows;
					if (!(cameras_[static_cast<size_t>(side)].parameters[2] > 0.0f))
						cameras_[static_cast<size_t>(side)].parameters[2] = probe.cols * 0.5f;
					if (!(cameras_[static_cast<size_t>(side)].parameters[3] > 0.0f))
						cameras_[static_cast<size_t>(side)].parameters[3] = probe.rows * 0.5f;
				}
			}
		}

		if (!monocular_)
		{
			if (!loadTcwPoses(root, options, error))
				return false;

			if (options.poseSource == 1 || options.alignMesh)
			{
				std::string colmapError;
				if (!loadColmapPoses(root, &colmapError) && options.poseSource == 1)
				{
					if (error)
						*error = colmapError;
					return false;
				}
			}
			if (options.poseSource == 1 && !colmapReady_)
			{
				if (error)
					*error = "未找到 COLMAP 稀疏模型（sparse/0/images.bin 或 images.txt）";
				return false;
			}

			if (options.poseSource == 1)
			{
				for (FisheyeFrameInfo& frame : frames_)
				{
					const auto lookup = [this](const std::string& path) -> const COMMON_LYJ::Pose3D* {
						const std::string normalized = replaceBackslashes(path);
						const size_t camPos = normalized.find("cam0/");
						const std::string relative = camPos == std::string::npos ? baseName(normalized) : normalized.substr(camPos);
						auto found = colmapPoses_.find(relative);
						if (found == colmapPoses_.end())
							found = colmapPoses_.find(baseName(relative));
						return found == colmapPoses_.end() ? nullptr : &found->second;
					};
					const COMMON_LYJ::Pose3D* left = lookup(frame.leftImagePath);
					const COMMON_LYJ::Pose3D* right = frame.rightImagePath.empty()
						? left : lookup(frame.rightImagePath);
					if (!left || !right)
					{
						if (error)
							*error = "COLMAP 位姿中缺少图像: " + baseName(left ? frame.rightImagePath : frame.leftImagePath);
						return false;
					}
					frame.leftPose = *left;
					frame.rightPose = *right;
				}
			}
		}

		if (!options.poseRoot.empty() && (!monocular_ || options.poseRoot != resolvedPoseRoot))
		{
			std::string poseError;
			if (!reloadPoses(options.poseRoot, &poseError))
			{
				if (error)
					*error = "位姿目录加载失败: " + poseError;
				return false;
			}
		}

		if (monocular_)
		{
			status_ = "数据源: " + datasetName_ + "，布局: 单目，位姿: rt_*.txt" +
				std::string(sceneScale_ < 1.0f ? "（毫米→米）" : "") +
				"，帧数: " + std::to_string(frames_.size()) +
				"，相机: " + makeStatusCamera(cameras_[0]);
		}
		else
		{
			status_ = "数据源: " + datasetName_ + "，位姿: " +
				(options.poseSource == 1 ? "COLMAP" : "Tcws+Tlr") +
				"，帧数: " + std::to_string(frames_.size()) +
				"，相机: " + makeStatusCamera(cameras_[0]);
			if (colmapReady_)
				status_ += "，COLMAP 位姿 " + std::to_string(colmapImageCount_) + " 张";
		}

		if (!loadMesh(options.meshPath, options.pointCloudWhenNoFaces, error))
			return false;

		if (monocular_ && sceneScale_ < 1.0f)
		{
			for (Eigen::Vector3f& vertex : vertices_)
				vertex *= sceneScale_;
		}

		if (!monocular_ && !applyMeshAlignment(options, error))
			return false;

		status_ += "，网格: " + baseName(meshPath_) + "（" +
			std::to_string(vertices_.size()) + " 顶点 / " +
			(indices_.empty() ? std::string("点云模式") : std::to_string(indices_.size() / 3) + " 三角面") + "）";
		return true;
	}

	bool FisheyeTextureDataset::image(size_t index, int side, QImage& image,
		ProjectorCamera& camera) const
	{
		if (index >= frames_.size() || side < 0 || side > 1)
			return false;
		const int actualSide = monocular_ ? 0 : side;
		const FisheyeFrameInfo& frame = frames_[index];
		const std::string& path = actualSide == 0 ? frame.leftImagePath : frame.rightImagePath;
		if (path.empty())
			return false;

		const ProjectorCamera& base = cameras_[static_cast<size_t>(actualSide)];
		const int maxSide = std::max(base.width, base.height);
		if (maxSide <= 0)
			return false;
		double scale = textureSize_ > 0 ? static_cast<double>(textureSize_) / maxSide : 1.0;
		scale = std::min(1.0, scale);
		const int targetWidth = std::max(1, static_cast<int>(std::lround(base.width * scale)));
		const int targetHeight = std::max(1, static_cast<int>(std::lround(base.height * scale)));

		cv::Mat bgr = readColorImage(path);
		if (bgr.empty())
			return false;
		if (bgr.cols != targetWidth || bgr.rows != targetHeight)
			cv::resize(bgr, bgr, cv::Size(targetWidth, targetHeight), 0.0, 0.0, cv::INTER_AREA);

		cv::Mat bgra;
		cv::cvtColor(bgr, bgra, cv::COLOR_BGR2BGRA);
		image = QImage(bgra.data, bgra.cols, bgra.rows, static_cast<int>(bgra.step),
			QImage::Format_RGB32).copy();

		camera = base;
		const double scaleX = static_cast<double>(targetWidth) / std::max(1, base.width);
		const double scaleY = static_cast<double>(targetHeight) / std::max(1, base.height);
		camera.width = targetWidth;
		camera.height = targetHeight;
		camera.parameters[0] *= static_cast<float>(scaleX);
		camera.parameters[1] *= static_cast<float>(scaleY);
		camera.parameters[2] *= static_cast<float>(scaleX);
		camera.parameters[3] *= static_cast<float>(scaleY);
		return true;
	}

	const COMMON_LYJ::Pose3D& FisheyeTextureDataset::pose(size_t index, int side) const
	{
		if (monocular_ || side == 0)
			return frames_[index].leftPose;
		return frames_[index].rightPose;
	}
}
