#include "WindowsMatch2D.h"
#include "pipeline/FastSfmPipeline.h"

#include <cstdio>
#include <filesystem>

namespace QT_LYJ
{
	using namespace COMMON_LYJ;
	WindowsMatch2D::WindowsMatch2D(std::function<void(const std::string &)> _printFunc)
		: m_printFunc(_printFunc)
	{
		if (m_printFunc == nullptr)
		{
			m_printFunc = [](const std::string &_info)
			{
				std::cout << _info << std::endl;
			};
		}
	}
	WindowsMatch2D::~WindowsMatch2D()
	{
	}

	void WindowsMatch2D::loadModel(const std::string &_path)
	{
		std::string error;
		std::vector<FASTSFM_LYJ::FeatureFrameRecord> features;
		FASTSFM_LYJ::MatchFileRecord matches;
		const bool have_stage_bins =
			FASTSFM_LYJ::readFeatureBin(_path + "/features.bin", features, &error) &&
			FASTSFM_LYJ::readMatchBin(_path + "/matches.bin", matches, &error);
		if (have_stage_bins)
		{
			m_dt2DP = Data2DPoint{};
			m_dt2DL = Data2DLine{};
			m_dt2DE = Data2DEdge{};
			m_imgSize = static_cast<int>(features.size());
			m_dt2DP.m_allKeyPoints.resize(m_imgSize);
			m_allImageNames.clear();
			for (int i = 0; i < m_imgSize; ++i)
			{
				const FASTSFM_LYJ::FeatureFrameRecord &frame = features[static_cast<size_t>(i)];
				const auto &keypoints = frame.keypoints;
				auto &points = m_dt2DP.m_allKeyPoints[static_cast<size_t>(i)];
				points.reserve(keypoints.size());
				for (const cv::Point2f &keypoint : keypoints)
					points.emplace_back(cvRound(keypoint.x), cvRound(keypoint.y));

				// The artifact no longer embeds compressed images: resolve the
				// dataset-relative image path stored in features.bin.
				std::vector<std::string> candidates;
				if (!frame.image_path.empty())
				{
					candidates.push_back(_path + "/" + frame.image_path);
					candidates.push_back(_path + "/../" + frame.image_path);
					candidates.push_back(_path + "/../../" + frame.image_path);
				}
				std::string image_name;
				for (const std::string &candidate : candidates)
				{
					std::error_code ec;
					if (std::filesystem::exists(candidate, ec))
					{
						image_name = candidate;
						break;
					}
				}
				m_allImageNames.push_back(image_name);
			}
			for (const auto &pair : matches.pairs)
			{
				const int64_t pair_id = COMMON_LYJ::imagePair2Int64(pair.id1, pair.id2);
				auto &target = m_dt2DP.m_allPointMatches[pair_id];
				target.reserve(pair.matches.size());
				for (const auto &match : pair.matches)
					target.emplace_back(match.first, match.second);
				m_dt2DP.m_allKPImgPairs[pair.id1].emplace_back(pair.id2, pair_id);
				if (pair.id1 == pair.id2)
					continue;
				// Allow navigating the same pair from either endpoint (mirrors
				// the legacy Data2DPoint reader which stored both directions).
				const int64_t reverse_id = COMMON_LYJ::imagePair2Int64Inv(pair.id1, pair.id2);
				auto &reversed = m_dt2DP.m_allPointMatches[reverse_id];
				reversed.reserve(pair.matches.size());
				for (const auto &match : pair.matches)
					reversed.emplace_back(match.second, match.first);
				m_dt2DP.m_allKPImgPairs[pair.id2].emplace_back(pair.id1, reverse_id);
			}
			m_useComImg = false;
			if (m_imgSize > 0 && !m_allImageNames[0].empty())
				m_imgTmp1 = cv::imread(m_allImageNames[0]);
		}
		else if (COMMON_LYJ::readBin2DWithComImg(_path, m_comImgs, m_dt2DP, m_dt2DL, m_dt2DE))
		{
			// Legacy combined artifact (features + matches + compressed images).
			m_useComImg = true;
			m_imgSize = m_dt2DP.m_allKeyPoints.size();
			if (m_imgSize > 0)
				m_comImgs[0].decompressCVMat(m_imgTmp1);
		}
		else if (COMMON_LYJ::readBin2D(_path, m_dt2DP, m_dt2DL, m_dt2DE))
		{
			m_useComImg = false;
			m_imgSize = m_dt2DP.m_allKeyPoints.size();
			m_imgTmp1 = cv::imread(_path + "/images/0.png");
			for (int i = 0; i < m_imgSize; ++i)
				m_allImageNames.push_back(_path + "/images/" + std::to_string(i) + ".png");
		}
		else
		{
			if (m_printFunc)
				m_printFunc("failed to read features.bin / matches.bin from " + _path + ": " + error);
			return;
		}
		if (m_imgTmp1.empty())
		{
			if (m_printFunc)
				m_printFunc("failed to load the images for " + _path +
							"; pass the output directory whose parent contains images/cam0 and images/cam1");
			return;
		}
		m_w = m_imgTmp1.cols;
		m_h = m_imgTmp1.rows;
		m_rect1 = cv::Rect(0, 0, m_w, m_h);
		m_rect2 = cv::Rect(m_w, 0, m_w, m_h);
		m_imgTmp2 = cv::Mat(m_h, m_w, CV_8UC3);
		m_m2Show = cv::Mat(m_h, 2 * m_w, CV_8UC3);

		show();
		return;
	}
	void WindowsMatch2D::show()
	{
		cv::namedWindow("Windows Match 2D", cv::WINDOW_NORMAL);
		int imgId1 = 0;
		int ind2 = -1;
		int s = 1;
		int pairSize = 0;
		std::vector<ImgInd> imgInds;

		ImgInd imgId2 = {-1, -1};
		int fSize = 0;
		int mSize = 0;
		int kpSize = 0;
		int kpMSize = 0;
		int klSize = 0;
		int klMSize = 0;
		int egSize = 0;
		int egMSize = 0;

		int key = -1;
		std::string logStr = "Windows Match 2D, status: " + getStatusString() + ", imgId1: " + std::to_string(imgId1) + ", imgId2: " + std::to_string(imgId2.first) + "\n" + ", kp size: " + std::to_string(kpSize) + ", kp match size: " + std::to_string(kpMSize) + ", kl size: " + std::to_string(klSize) + ", kl match size: " + std::to_string(klMSize) + ", eg size: " + std::to_string(egSize) + ", eg match size: " + std::to_string(egMSize) + "\n" + ", step: " + std::to_string(s) + "\n";
		while (key != 27 || m_status != SDEFAULT) // esc
		{
			if (key == 'w')
			{
				if (m_status == SDEFAULT || m_status == SPOINT || m_status == SLINE || m_status == SEDGE)
					imgId1 = (imgId1 + s) >= m_imgSize ? m_imgSize - 1 : (imgId1 + s);
				else if (m_status == SPOINTMATCH || m_status == SLINEMATCH || m_status == SEDGEMATCH)
					ind2 = (ind2 + s) >= pairSize ? pairSize - 1 : (ind2 + s);
			}
			else if (key == 's')
			{
				if (m_status == SDEFAULT || m_status == SPOINT || m_status == SLINE || m_status == SEDGE)
					imgId1 = (imgId1 - s) < 0 ? 0 : (imgId1 - s);
				else if (m_status == SPOINTMATCH || m_status == SLINEMATCH || m_status == SEDGEMATCH)
					ind2 = (ind2 - s) < 0 ? 0 : (ind2 - s);
			}
			else if (key == 13)
			{ // enter
				if (m_status == SPOINT)
				{
					m_status = SPOINTMATCH;
					imgInds = m_dt2DP.m_allKPImgPairs[imgId1];
					ind2 = 0;
				}
				else if (m_status == SLINE)
				{
					m_status = SLINEMATCH;
					imgInds = m_dt2DL.m_allKLImgPairs[imgId1];
					ind2 = 0;
				}
				else if (m_status == SEDGE)
				{
					m_status = SEDGEMATCH;
					imgInds = m_dt2DE.m_allEPImgPairs[imgId1];
					ind2 = 0;
				}
				pairSize = imgInds.size();
			}
			else if (key == 27)
			{ // esc
				ind2 = -1;
				imgId2 = {-1, -1};
				imgInds.clear();
				pairSize = 0;
				if (m_status == SPOINTMATCH)
					m_status = SPOINT;
				else if (m_status == SLINEMATCH)
					m_status = SLINE;
				else if (m_status == SEDGEMATCH)
					m_status = SEDGE;
				else
					m_status = SDEFAULT;
			}
			else if (key == 'd')
			{
				if (m_status == SDEFAULT)
					m_status = SPOINT;
				else if (m_status == SPOINT)
					m_status = SLINE;
				else if (m_status == SLINE)
					m_status = SEDGE;
				else if (m_status == SEDGE)
					m_status = SDEFAULT;
			}
			else if (key == 'a')
			{
				if (m_status == SDEFAULT)
					m_status = SEDGE;
				else if (m_status == SEDGE)
					m_status = SLINE;
				else if (m_status == SLINE)
					m_status = SPOINT;
				else if (m_status == SPOINT)
					m_status = SDEFAULT;
			}
			else if (key == 'e')
			{
				s *= 2;
				if (s >= m_imgSize)
					s = m_imgSize - 1;
			}
			else if (key == 'q')
			{
				s /= 2;
				if (s < 1)
					s = 1;
			}

			// imgid1 imgid2 ind2 to mat
			if (ind2 != -1 && !imgInds.empty())
				imgId2 = imgInds[ind2];
			kpSize = 0;
			kpMSize = 0;
			klSize = 0;
			klMSize = 0;
			egSize = 0;
			egMSize = 0;
			fSize = drawFeatures(m_imgTmp1, imgId1, m_status);
			if (m_status == SPOINT || m_status == SPOINTMATCH)
				kpSize = fSize;
			else if (m_status == SLINE || m_status == SLINEMATCH)
				klSize = fSize;
			else if (m_status == SEDGE || m_status == SEDGEMATCH)
				egSize = fSize;
			drawFeatures(m_imgTmp2, imgId2.first, m_status);
			mSize = drawMatches(m_imgTmp1, m_imgTmp2, imgId1, imgId2, m_status, m_m2Show);
			if (m_status == SPOINT || m_status == SPOINTMATCH)
				kpMSize = mSize;
			else if (m_status == SLINE || m_status == SLINEMATCH)
				klMSize = mSize;
			else if (m_status == SEDGE || m_status == SEDGEMATCH)
				egMSize = mSize;

			logStr = "Windows Match 2D, status: " + getStatusString() + ", imgId1: " + std::to_string(imgId1) + ", imgId2: " + std::to_string(imgId2.first) + "\n" + ", kp size: " + std::to_string(kpSize) + ", kp match size: " + std::to_string(kpMSize) + ", kl size: " + std::to_string(klSize) + ", kl match size: " + std::to_string(klMSize) + ", eg size: " + std::to_string(egSize) + ", eg match size: " + std::to_string(egMSize) + "\n" + ", step: " + std::to_string(s) + "\n";
			if (m_printFunc)
				m_printFunc(logStr);
			cv::imshow("Windows Match 2D", m_m2Show);
			key = cv::waitKey();
		}
		cv::destroyWindow("Windows Match 2D");
	}

	int WindowsMatch2D::drawFeatures(cv::Mat &_img, int _imgId,
									 ShowStatus _status)
	{
		if (_imgId < 0 || _imgId >= m_imgSize)
		{
			_img = cv::Mat::zeros(m_h, m_w, CV_8UC3);
			return 0;
		}
		if (m_useComImg)
		{
			m_comImgs[_imgId].decompressCVMat(_img);
			if (_img.type() == CV_8UC1)
				cv::cvtColor(_img, _img, cv::COLOR_GRAY2BGR);
			else if (_img.type() != CV_8UC3)
				_img = cv::Mat::zeros(m_h, m_w, CV_8UC3);
		}
		else
			_img = cv::imread(m_allImageNames[_imgId]);
		if (_status == SPOINT || _status == SPOINTMATCH)
		{
			drawKeyPoints(_img, m_dt2DP.m_allKeyPoints[_imgId], cv::Scalar(0, 255, 0));
			return m_dt2DP.m_allKeyPoints[_imgId].size();
		}
		else if (_status == SLINE || _status == SLINEMATCH)
		{
			drawKeyLines(_img, m_dt2DL.m_allKeyLines[_imgId], cv::Scalar(0, 0, 255));
			return m_dt2DL.m_allKeyLines[_imgId].size();
		}
		else if (_status == SEDGE || _status == SEDGEMATCH)
		{
			drawKeyPoints(_img, m_dt2DE.m_allEdgePoints[_imgId], cv::Scalar(0, 0, 255));
			return m_dt2DE.m_allEdgePoints[_imgId].size();
		}
		return 0;
	}
	int WindowsMatch2D::drawMatches(const cv::Mat &_img1, const cv::Mat &_img2,
									const int _imgId1, const ImgInd _imgId2,
									ShowStatus _status, cv::Mat &_img2Show)
	{
		int imgId2 = _imgId2.first;
		_img1.copyTo(_img2Show(m_rect1));
		_img2.copyTo(_img2Show(m_rect2));
		if (_imgId1 < 0 || _imgId1 >= m_imgSize || imgId2 < 0 || imgId2 >= m_imgSize)
			return 0;
		if (m_status == SPOINTMATCH)
		{
			const std::vector<Mth> &matches = m_dt2DP.m_allPointMatches[_imgId2.second];
			const std::vector<cv::Point> &keyPoints1 = m_dt2DP.m_allKeyPoints[_imgId1];
			const std::vector<cv::Point> &keyPoints2 = m_dt2DP.m_allKeyPoints[imgId2];
			drawKeyPointMatches(_img1, _img2, keyPoints1, keyPoints2, matches, _img2Show, cv::Scalar(255, 0, 0));
			return matches.size();
		}
		else if (m_status == SLINEMATCH)
		{
			const std::vector<Mth> &matches = m_dt2DL.m_allLineMatches[_imgId2.second];
			const std::vector<cv::Vec4f> &keyLines1 = m_dt2DL.m_allKeyLines[_imgId1];
			const std::vector<cv::Vec4f> &keyLines2 = m_dt2DL.m_allKeyLines[imgId2];
			drawKeyLineMatches(_img1, _img2, keyLines1, keyLines2, matches, _img2Show, cv::Scalar(255, 0, 0));
			return matches.size();
		}
		else if (m_status == SEDGEMATCH)
		{
			const std::vector<Mth> &matches = m_dt2DE.m_allEdgeMatches[_imgId2.second];
			const std::vector<cv::Point> &edgePoints1 = m_dt2DE.m_allEdgePoints[_imgId1];
			const std::vector<cv::Point> &edgePoints2 = m_dt2DE.m_allEdgePoints[imgId2];
			drawKeyPointMatches(_img1, _img2, edgePoints1, edgePoints2, matches, _img2Show, cv::Scalar(255, 0, 0));
			return matches.size();
		}
		return 0;
	}

	void WindowsMatch2D::drawKeyPoints(cv::Mat &_img, const std::vector<cv::Point> &_keyPoints, const cv::Scalar &_color)
	{
		for (const auto &kp : _keyPoints)
			cv::circle(_img, kp, 3, _color);
	}
	void WindowsMatch2D::drawKeyLines(cv::Mat &_img, const std::vector<cv::Vec4f> &_keyLines, const cv::Scalar &_color)
	{
		for (const auto &kl : _keyLines)
			cv::line(_img, cv::Point(kl[0], kl[1]), cv::Point(kl[2], kl[3]), _color, 2);
	}
	void WindowsMatch2D::drawKeyPointMatches(const cv::Mat &_img1, const cv::Mat &_img2,
											 const std::vector<cv::Point> &_keyPoints1, const std::vector<cv::Point> &_keyPoints2,
											 const std::vector<Mth> &_matches, cv::Mat &_img2Show, const cv::Scalar &_color)
	{
		//_img2Show = cv::Mat::zeros(_img1.rows, _img1.cols + _img2.cols, CV_8UC3);
		//_img1.copyTo(_img2Show(cv::Rect(0, 0, _img1.cols, _img1.rows)));
		//_img2.copyTo(_img2Show(cv::Rect(_img1.cols, 0, _img2.cols, _img2.rows)));
		cv::Point pt2;
		for (const auto &m : _matches)
		{
			if (m.first < 0 || m.first >= static_cast<int>(_keyPoints1.size()) || m.second < 0 || m.second >= static_cast<int>(_keyPoints2.size()))
				continue;
			const cv::Point &pt1 = _keyPoints1[m.first];
			pt2 = _keyPoints2[m.second] + cv::Point(_img1.cols, 0);
			cv::line(_img2Show, pt1, pt2, _color, 2);
			// cv::circle(_img2Show, pt1, 3, _color);
			// cv::circle(_img2Show, pt2, 3, _color);
		}
	}
	void WindowsMatch2D::drawKeyLineMatches(const cv::Mat &_img1, const cv::Mat &_img2,
											const std::vector<cv::Vec4f> &_keyLines1, const std::vector<cv::Vec4f> &_keyLines2,
											const std::vector<Mth> &_matches, cv::Mat &_img2Show, const cv::Scalar &_color)
	{
		//_img2Show = cv::Mat::zeros(_img1.rows, _img1.cols + _img2.cols, CV_8UC3);
		//_img1.copyTo(_img2Show(cv::Rect(0, 0, _img1.cols, _img1.rows)));
		//_img2.copyTo(_img2Show(cv::Rect(_img1.cols, 0, _img2.cols, _img2.rows)));
		cv::Vec4f kl2;
		for (const auto &m : _matches)
		{
			if (m.first < 0 || m.first >= static_cast<int>(_keyLines1.size()) || m.second < 0 || m.second >= static_cast<int>(_keyLines2.size()))
				continue;
			const cv::Vec4f &kl1 = _keyLines1[m.first];
			kl2 = _keyLines2[m.second] + cv::Vec4f(_img1.cols, 0, _img1.cols, 0);
			cv::line(_img2Show, cv::Point(kl1[0] + kl1[2], kl1[1] + kl1[3]) / 2, cv::Point(kl2[0] + kl2[2], kl2[1] + kl2[3]) / 2, _color);
			// cv::circle(_img2Show, cv::Point(kl1[0], kl1[1]), 3, _color);
			// cv::circle(_img2Show, cv::Point(kl2[0], kl2[1]), 3, _color);
		}
	}

}