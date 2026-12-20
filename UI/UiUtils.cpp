#include "UiUtils.h"

#include <QApplication>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QLocale>
#include <QPalette>
#include <QRegularExpression>
#include <QStringList>
#include <QTextStream>
#include <QVector>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <filesystem>

namespace FASTSFM_UI
{
    namespace
    {
        const char *kStageLabels[] = {
            u8"特征提取",
            u8"匹配帧对生成",
            u8"特征匹配",
            u8"全局位姿初始化",
            u8"相对旋转优化全局旋转",
            u8"相对位移优化全局位移",
            u8"地图点三角化",
            u8"地图点位姿全局优化",
        };

        const char *kStageDescriptions[] = {
            u8"从数据集中提取点特征（SIFT / SIFT GPU / ORB），并写出 features.txt。",
            u8"根据序列窗口与可选网格投影生成候选匹配帧对，并写出 pairs.txt。",
            u8"对候选帧对执行描述子匹配、几何校验与相对位姿估计，写出 rawmatches.txt、relPose.txt 和 epipolar.txt。",
            u8"读取相对位姿，构建全局位姿图并完成 BFS 初始化，写出 globalPoses_init.txt。",
            u8"以相对旋转约束优化全局旋转，写出 globalPoses_rotation.txt。",
            u8"以相对位移方向与先验尺度约束优化全局位移，写出 globalPoses.txt。",
            u8"结合极线匹配与全局位姿三角化地图点，写出 pointsBeforeOptimize.txt 与 triangle_landmarks_shared.txt。",
            u8"对地图点与相机位姿执行联合优化并剔除重投影粗差，写出 pointsAfterOptimize.txt 与 globalPoses_triangle_optimized.txt。",
        };

        const char *kStageOutputs[] = {
            "features.txt",
            "pairs.txt",
            "features.txt / rawmatches.txt / relPose.txt / epipolar.txt",
            "globalPoses_init.txt",
            "globalPoses_rotation.txt",
            "globalPoses.txt",
            "pointsBeforeOptimize.txt / triangle_landmarks_shared.txt",
            "pointsAfterOptimize.txt / globalPoses_triangle_optimized.txt",
        };

        const char *kSelectedStyle =
            "QLineEdit, QComboBox, QSpinBox { border: 1px solid #4f7fae; }";

        void setAppFont(QApplication &app)
        {
            const QStringList families = QFontDatabase().families();
            QString family = app.font().family();
            for (const QString &candidate : {QStringLiteral("Microsoft YaHei UI"),
                                             QStringLiteral("Microsoft YaHei"),
                                             QStringLiteral("Segoe UI")})
            {
                if (families.contains(candidate))
                {
                    family = candidate;
                    break;
                }
            }
            QFont font(family);
            font.setPointSize(9);
            app.setFont(font);
        }
    }

    void applyDarkTheme(QApplication &app)
    {
        app.setStyle(QStringLiteral("Fusion"));
        setAppFont(app);

        QPalette palette;
        palette.setColor(QPalette::Window, QColor(27, 31, 39));
        palette.setColor(QPalette::WindowText, QColor(215, 221, 232));
        palette.setColor(QPalette::Base, QColor(22, 26, 33));
        palette.setColor(QPalette::AlternateBase, QColor(31, 36, 45));
        palette.setColor(QPalette::ToolTipBase, QColor(43, 51, 64));
        palette.setColor(QPalette::ToolTipText, QColor(215, 221, 232));
        palette.setColor(QPalette::Text, QColor(215, 221, 232));
        palette.setColor(QPalette::Button, QColor(43, 51, 64));
        palette.setColor(QPalette::ButtonText, QColor(215, 221, 232));
        palette.setColor(QPalette::BrightText, QColor(232, 90, 90));
        palette.setColor(QPalette::Highlight, QColor(61, 126, 184));
        palette.setColor(QPalette::HighlightedText, QColor(255, 255, 255));
        palette.setColor(QPalette::Disabled, QPalette::Text, QColor(110, 120, 134));
        palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(110, 120, 134));
        app.setPalette(palette);

        const QString style = QStringLiteral(R"(
QWidget { background: #1b1f27; color: #d7dde8; }
QMainWindow::separator { background: #232a33; width: 1px; height: 1px; }
QGroupBox {
    background: #20252e;
    border: 1px solid #333a46;
    border-radius: 7px;
    margin-top: 14px;
    padding: 12px 10px 10px 10px;
    font-weight: 600;
}
QGroupBox::title {
    subcontrol-origin: margin;
    left: 10px;
    padding: 0 5px;
    color: #9fb2cc;
}
QLabel#hintLabel { color: #8c9bb0; font-weight: 400; }
QLineEdit, QSpinBox, QComboBox {
    background: #242a34;
    border: 1px solid #39414f;
    border-radius: 4px;
    padding: 4px 6px;
    selection-background-color: #3d6ea8;
}
QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border: 1px solid #4f7fae; }
QComboBox::drop-down { border: 0; width: 18px; }
QComboBox QAbstractItemView {
    background: #242a34;
    border: 1px solid #39414f;
    selection-background-color: #2f5f8e;
}
QPushButton {
    background: #2b3340;
    border: 1px solid #3a4557;
    border-radius: 4px;
    padding: 5px 10px;
}
QPushButton:hover { background: #354052; }
QPushButton:pressed { background: #27303d; }
QPushButton:disabled { color: #6b7686; background: #22272f; border-color: #2b323d; }
QPushButton#primaryButton {
    background: #2f6ea8;
    border: 1px solid #3b81c4;
    color: #ffffff;
    font-weight: 600;
}
QPushButton#primaryButton:hover { background: #3a7fbd; }
QPushButton#primaryButton:disabled { background: #2a3a4a; border-color: #33465a; color: #8fa3b8; }
QTabWidget::pane { border: 1px solid #333a46; top: -1px; }
QTabBar::tab {
    background: #222833;
    color: #a9b6c9;
    padding: 7px 16px;
    border: 1px solid #333a46;
    border-bottom: 0;
    border-top-left-radius: 5px;
    border-top-right-radius: 5px;
    margin-right: 2px;
}
QTabBar::tab:selected { background: #2d3542; color: #e8eef8; }
QTabBar::tab:hover { background: #2a313d; }
QTableWidget {
    background: #1f242d;
    gridline-color: #2c333e;
    border: 1px solid #333a46;
    border-radius: 5px;
    selection-background-color: #2c4763;
    selection-color: #ffffff;
}
QHeaderView::section {
    background: #252b35;
    color: #9fb2cc;
    border: 0;
    border-right: 1px solid #333a46;
    border-bottom: 1px solid #333a46;
    padding: 5px;
    font-weight: 600;
}
QPlainTextEdit {
    background: #161a21;
    color: #b9c6d8;
    border: 1px solid #2c333e;
    font-family: "Cascadia Mono", Consolas, "Courier New", monospace;
    font-size: 8.5pt;
}
QScrollBar:vertical { background: #1b1f27; width: 11px; margin: 0; }
QScrollBar::handle:vertical { background: #39424f; min-height: 24px; border-radius: 5px; }
QScrollBar::handle:vertical:hover { background: #475364; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }
QScrollBar:horizontal { background: #1b1f27; height: 11px; margin: 0; }
QScrollBar::handle:horizontal { background: #39424f; min-width: 24px; border-radius: 5px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: none; }
QProgressBar {
    background: #242a34;
    border: 1px solid #39414f;
    border-radius: 4px;
    text-align: center;
    color: #b9c6d8;
    min-height: 14px;
}
QProgressBar::chunk { background: #3d7eb8; border-radius: 3px; }
QCheckBox { spacing: 6px; }
QCheckBox::indicator {
    width: 14px; height: 14px;
    border: 1px solid #4a5668; border-radius: 3px; background: #222833;
}
QCheckBox::indicator:checked { background: #3d7eb8; border-color: #5e9bd4; }
QDockWidget { titlebar-close-icon: none; titlebar-normal-icon: none; }
QDockWidget::title { background: #20252e; padding: 5px 8px; }
QToolTip {
    background: #2b3340;
    color: #d7dde8;
    border: 1px solid #3a4557;
    padding: 4px;
}
QStatusBar { background: #1b1f27; color: #93a3b8; }
QStatusBar::item { border: none; }
QSplitter::handle { background: #232a33; }
QMenu { background: #242a34; border: 1px solid #39414f; }
QMenu::item:selected { background: #2f5f8e; }
)");
        app.setStyleSheet(style);
    }

    QString stageLabel(int index)
    {
        if (index < 0 || index >= 8)
            return QStringLiteral("未知阶段");
        return QString::fromUtf8(kStageLabels[index]);
    }

    QString stageShortDescription(int index)
    {
        if (index < 0 || index >= 8)
            return QString();
        return QString::fromUtf8(kStageDescriptions[index]);
    }

    QString stageDetailedDescription(int index)
    {
        if (index < 0 || index >= 8)
            return QString();
        return QStringLiteral("输出：") + QString::fromUtf8(kStageOutputs[index]);
    }

    QString stageOutputFile(int index)
    {
        if (index < 0 || index >= 8)
            return QString();
        return QString::fromUtf8(kStageOutputs[index]);
    }

    QString localizeMetrics(const QString &metrics)
    {
        static const QHash<QString, QString> labels = {
            {QStringLiteral("frames"), QStringLiteral("帧数")},
            {QStringLiteral("features"), QStringLiteral("特征数")},
            {QStringLiteral("per_frame_min"), QStringLiteral("单帧最少")},
            {QStringLiteral("per_frame_max"), QStringLiteral("单帧最多")},
            {QStringLiteral("per_frame_avg"), QStringLiteral("单帧均值")},
            {QStringLiteral("pairs"), QStringLiteral("帧对数")},
            {QStringLiteral("pairs_per_frame"), QStringLiteral("每帧帧对")},
            {QStringLiteral("matched_pairs"), QStringLiteral("匹配帧对")},
            {QStringLiteral("raw_matches"), QStringLiteral("原始匹配")},
            {QStringLiteral("inlier_matches"), QStringLiteral("内点匹配")},
            {QStringLiteral("relative_pose_edges"), QStringLiteral("相对位姿边")},
            {QStringLiteral("relative_edges"), QStringLiteral("相对边")},
            {QStringLiteral("registered"), QStringLiteral("已注册")},
            {QStringLiteral("components"), QStringLiteral("连通分量")},
            {QStringLiteral("iterations"), QStringLiteral("迭代")},
            {QStringLiteral("translation_factors"), QStringLiteral("位移因子")},
            {QStringLiteral("prior_factors"), QStringLiteral("先验因子")},
            {QStringLiteral("trajectory_length"), QStringLiteral("轨迹长度")},
            {QStringLiteral("match_pairs"), QStringLiteral("极线匹配对")},
            {QStringLiteral("landmarks"), QStringLiteral("地图点")},
            {QStringLiteral("observations_avg"), QStringLiteral("平均观测")},
            {QStringLiteral("poses"), QStringLiteral("优化位姿")},
            {QStringLiteral("points"), QStringLiteral("优化点")},
            {QStringLiteral("observations"), QStringLiteral("观测数")},
            {QStringLiteral("removed_observations"), QStringLiteral("剔除观测")},
            {QStringLiteral("final_error"), QStringLiteral("最终误差")},
        };

        QStringList parts;
        const QStringList tokens = metrics.split(QStringLiteral("  "), Qt::SkipEmptyParts);
        for (const QString &token : tokens)
        {
            const int separator = token.indexOf(QLatin1Char('='));
            if (separator <= 0)
            {
                parts.append(token);
                continue;
            }
            const QString key = token.left(separator);
            const QString value = token.mid(separator + 1);
            const auto iter = labels.constFind(key);
            parts.append((iter != labels.constEnd() ? iter.value() : key) +
                         QStringLiteral(" ") + value);
        }
        return parts.join(QStringLiteral(" · "));
    }

    QString formatDuration(double milliseconds)
    {
        if (milliseconds < 1000.0)
            return QStringLiteral("%1 ms").arg(qRound(milliseconds));
        if (milliseconds < 60000.0)
            return QStringLiteral("%1 s").arg(milliseconds / 1000.0, 0, 'f', 2);
        const int minutes = static_cast<int>(milliseconds / 60000.0);
        const double seconds = (milliseconds - minutes * 60000.0) / 1000.0;
        return QStringLiteral("%1 min %2 s").arg(minutes).arg(seconds, 0, 'f', 0);
    }

    QString formatCount(qint64 value)
    {
        return QLocale::system().toString(value);
    }

    namespace
    {
        struct Pose34
        {
            double r[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
            double t[3] = {0, 0, 0};
        };

        bool readNumbers(const QString &path, QVector<double> &values)
        {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
                return false;
            QString text = QString::fromUtf8(file.readAll());
            text.replace(QLatin1Char('='), QLatin1Char(' '));
            text.replace(QLatin1Char(','), QLatin1Char(' '));
            values.clear();
            for (const QString &token : text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts))
            {
                bool ok = false;
                const double value = token.toDouble(&ok);
                if (ok)
                    values.append(value);
            }
            return !values.isEmpty();
        }

        bool readPose34(const QString &path, Pose34 &pose)
        {
            QVector<double> values;
            if (!readNumbers(path, values) || values.size() < 12)
                return false;
            for (int i = 0; i < 9; ++i)
                pose.r[i] = values[i];
            for (int i = 0; i < 3; ++i)
                pose.t[i] = values[9 + i];
            return true;
        }

        bool writePose34(const QString &path, const Pose34 &pose)
        {
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
                return false;
            QTextStream out(&file);
            out.setRealNumberPrecision(17);
            for (int row = 0; row < 3; ++row)
            {
                out << pose.r[row * 3] << ' ' << pose.r[row * 3 + 1] << ' '
                    << pose.r[row * 3 + 2] << ' ' << pose.t[row] << '\n';
            }
            return true;
        }

        bool writeFisheyeCamera(const QString &path, const QVector<double> &params)
        {
            if (params.size() != 8)
                return false;
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
                return false;
            QTextStream out(&file);
            out.setRealNumberPrecision(17);
            out << "fisheye\nparams =";
            for (double value : params)
                out << ' ' << value;
            out << '\n';
            return true;
        }

        // Returns a^-1 * b for two Tcw-style 3x4 poses.
        Pose34 inverseMultiply(const Pose34 &a, const Pose34 &b)
        {
            Pose34 result;
            for (int row = 0; row < 3; ++row)
            {
                for (int col = 0; col < 3; ++col)
                {
                    double sum = 0.0;
                    for (int k = 0; k < 3; ++k)
                        sum += a.r[k * 3 + row] * b.r[k * 3 + col];
                    result.r[row * 3 + col] = sum;
                }
                double sum = 0.0;
                for (int k = 0; k < 3; ++k)
                    sum += a.r[k * 3 + row] * (b.t[k] - a.t[k]);
                result.t[row] = sum;
            }
            return result;
        }

        bool linkOrCopy(const QString &source, const QString &destination)
        {
            std::error_code error;
            std::filesystem::create_hard_link(
                std::filesystem::path(source.toStdWString()),
                std::filesystem::path(destination.toStdWString()), error);
            if (!error)
                return true;
            return QFile::copy(source, destination);
        }

        QString frameName(int frameId)
        {
            return QStringLiteral("frame_%1.jpg").arg(frameId + 1, 4, 10, QLatin1Char('0'));
        }
    }

    bool isMultiFisheyeDataset(const QString &datasetDir)
    {
        const QDir dir(datasetDir);
        return dir.exists(QStringLiteral("cams/cam_0.txt")) &&
               dir.exists(QStringLiteral("cams/cam_1.txt")) &&
               dir.exists(QStringLiteral("images/cam0")) &&
               dir.exists(QStringLiteral("images/cam1")) &&
               dir.exists(QStringLiteral("Tcws")) &&
               QFileInfo::exists(dir.filePath(QStringLiteral("Tlr.txt")));
    }

    QString effectiveDatasetDir(const QString &datasetDir, const QString &outputDir)
    {
        if (!isMultiFisheyeDataset(datasetDir))
            return datasetDir;
        const QString flat = QDir(outputDir).filePath(QStringLiteral(".fisheye_flat"));
        if (QFileInfo::exists(QDir(flat).filePath(QStringLiteral("rt_0.txt"))))
            return flat;
        return datasetDir;
    }

    bool prepareMultiFisheyeDataset(const QString &datasetDir,
                                    const QString &outputDir,
                                    int maxFrames,
                                    QString &flatDir,
                                    QString *error,
                                    int *frameCount)
    {
        if (!isMultiFisheyeDataset(datasetDir))
        {
            if (error != nullptr)
                *error = QStringLiteral("不是 mainMultiFish 鱼眼数据集布局");
            return false;
        }
        if (outputDir.trimmed().isEmpty())
        {
            if (error != nullptr)
                *error = QStringLiteral("输出目录为空");
            return false;
        }
        QVector<double> leftParams;
        QVector<double> rightParams;
        QVector<double> tlrValues;
        const QDir source(datasetDir);
        if (!readNumbers(source.filePath(QStringLiteral("cams/cam_0.txt")), leftParams) ||
            leftParams.size() != 8 ||
            !readNumbers(source.filePath(QStringLiteral("cams/cam_1.txt")), rightParams) ||
            rightParams.size() != 8 ||
            !readNumbers(source.filePath(QStringLiteral("Tlr.txt")), tlrValues) ||
            tlrValues.size() < 12)
        {
            if (error != nullptr)
                *error = QStringLiteral("鱼眼标定或 Tlr.txt 读取失败（需要 8 参数相机和 3x4 外参）");
            return false;
        }
        Pose34 tlr;
        for (int i = 0; i < 9; ++i)
            tlr.r[i] = tlrValues[i];
        for (int i = 0; i < 3; ++i)
            tlr.t[i] = tlrValues[9 + i];

        const QString flat = QDir(outputDir).filePath(QStringLiteral(".fisheye_flat"));
        QDir flatDirObject(flat);
        if (flatDirObject.exists() && !flatDirObject.removeRecursively())
        {
            if (error != nullptr)
                *error = QStringLiteral("无法清理旧的转换目录：%1").arg(flat);
            return false;
        }
        if (!QDir().mkpath(flat))
        {
            if (error != nullptr)
                *error = QStringLiteral("无法创建转换目录：%1").arg(flat);
            return false;
        }
        if (!writePose34(QDir(flat).filePath(QStringLiteral("T_main_sub.txt")), tlr))
        {
            if (error != nullptr)
                *error = QStringLiteral("无法写入 T_main_sub.txt");
            return false;
        }
        {
            QFile rigFile(QDir(flat).filePath(QStringLiteral("multi_camera_rig.txt")));
            if (!rigFile.open(QIODevice::WriteOnly | QIODevice::Text))
            {
                if (error != nullptr)
                    *error = QStringLiteral("无法写入 multi_camera_rig.txt");
                return false;
            }
            QTextStream rig(&rigFile);
            rig << "main_camera_id 0\nsub_camera_id 1\nframe_stride 2\n";
        }

        int loaded = 0;
        for (int frameId = 0; ; ++frameId)
        {
            const QString name = frameName(frameId);
            const QString leftSource = source.filePath(QStringLiteral("images/cam0/") + name);
            const QString rightSource = source.filePath(QStringLiteral("images/cam1/") + name);
            if (!QFileInfo::exists(leftSource) || !QFileInfo::exists(rightSource))
                break;
            Pose34 leftPose;
            const QString posePath = source.filePath(
                QStringLiteral("Tcws/tcw_%1.txt").arg(frameId));
            if (!readPose34(posePath, leftPose))
            {
                if (error != nullptr)
                    *error = QStringLiteral("读取先验位姿失败：%1").arg(posePath);
                return false;
            }
            const Pose34 rightPose = inverseMultiply(tlr, leftPose);
            const int leftId = 2 * loaded;
            const int rightId = leftId + 1;
            if (!linkOrCopy(leftSource, QDir(flat).filePath(QString::number(leftId) + QStringLiteral(".jpg"))) ||
                !linkOrCopy(rightSource, QDir(flat).filePath(QString::number(rightId) + QStringLiteral(".jpg"))))
            {
                if (error != nullptr)
                    *error = QStringLiteral("复制鱼眼图像失败（帧 %1）").arg(frameId);
                return false;
            }
            if (!writeFisheyeCamera(QDir(flat).filePath(QStringLiteral("cam_%1.txt").arg(leftId)), leftParams) ||
                !writeFisheyeCamera(QDir(flat).filePath(QStringLiteral("cam_%1.txt").arg(rightId)), rightParams) ||
                !writePose34(QDir(flat).filePath(QStringLiteral("rt_%1.txt").arg(leftId)), leftPose) ||
                !writePose34(QDir(flat).filePath(QStringLiteral("rt_%1.txt").arg(rightId)), rightPose))
            {
                if (error != nullptr)
                    *error = QStringLiteral("写入转换后的相机/位姿失败（帧 %1）").arg(frameId);
                return false;
            }
            ++loaded;
            if (maxFrames > 0 && loaded >= maxFrames)
                break;
        }
        if (loaded < 1)
        {
            if (error != nullptr)
                *error = QStringLiteral("images/cam0 与 images/cam1 中没有同名帧");
            return false;
        }
        flatDir = flat;
        if (frameCount != nullptr)
            *frameCount = loaded;
        return true;
    }

    QImage matToQImage(const cv::Mat &mat)
    {
        if (mat.empty())
            return QImage();
        if (mat.channels() == 3)
        {
            cv::Mat rgb;
            cv::cvtColor(mat, rgb, cv::COLOR_BGR2RGB);
            return QImage(rgb.data, rgb.cols, rgb.rows,
                          static_cast<int>(rgb.step), QImage::Format_RGB888)
                .copy();
        }
        if (mat.channels() == 1)
        {
            return QImage(mat.data, mat.cols, mat.rows,
                          static_cast<int>(mat.step), QImage::Format_Grayscale8)
                .copy();
        }
        if (mat.channels() == 4)
        {
            cv::Mat rgba;
            cv::cvtColor(mat, rgba, cv::COLOR_BGRA2RGBA);
            return QImage(rgba.data, rgba.cols, rgba.rows,
                          static_cast<int>(rgba.step), QImage::Format_RGBA8888)
                .copy();
        }
        return QImage();
    }

    void ImageProvider::setDatasetDir(const QString &dir)
    {
        if (dataset_dir_ == dir)
            return;
        dataset_dir_ = dir;
        cache_.clear();
        order_.clear();
    }

    void ImageProvider::setCameraMode(int mode)
    {
        camera_mode_ = std::clamp(mode, 0, 2);
        cache_.clear();
        order_.clear();
    }

    QImage ImageProvider::image(int frameId, int targetWidth, int targetHeight)
    {
        const auto cached = cache_.constFind(frameId);
        if (cached != cache_.constEnd())
        {
            const QImage &value = cached.value();
            if (targetWidth <= 0 || targetHeight <= 0 ||
                (value.width() == targetWidth && value.height() == targetHeight))
            {
                return value;
            }
        }

        QImage image;
        if (!dataset_dir_.isEmpty() && frameId >= 0)
        {
            const QString base = dataset_dir_ + QLatin1Char('/') + QString::number(frameId);
            QString path = base + QStringLiteral(".jpg");
            if (!QFileInfo::exists(path))
                path = base + QStringLiteral(".png");
            if (!QFileInfo::exists(path) &&
                QFileInfo::exists(dataset_dir_ + QStringLiteral("/images/cam0")))
            {
                int source_frame = 0;
                QString camera;
                if (camera_mode_ == 1)
                {
                    source_frame = frameId + 1;
                    camera = QStringLiteral("cam0");
                }
                else if (camera_mode_ == 2)
                {
                    source_frame = frameId + 1;
                    camera = QStringLiteral("cam1");
                }
                else
                {
                    source_frame = frameId / 2 + 1;
                    camera = (frameId % 2 == 0) ? QStringLiteral("cam0")
                                                : QStringLiteral("cam1");
                }
                path = dataset_dir_ + QStringLiteral("/images/") + camera +
                       QStringLiteral("/frame_%1.jpg").arg(source_frame, 4, 10, QLatin1Char('0'));
            }
            cv::Mat mat = cv::imread(path.toStdString(), cv::IMREAD_COLOR);
            if (!mat.empty())
            {
                int width = targetWidth;
                int height = targetHeight;
                if (width <= 0 || height <= 0)
                {
                    // The pipeline process works on half resolution frames.
                    width = std::max(1, mat.cols / 2);
                    height = std::max(1, mat.rows / 2);
                }
                if (mat.cols != width || mat.rows != height)
                    cv::resize(mat, mat, cv::Size(width, height), 0.0, 0.0, cv::INTER_AREA);
                image = matToQImage(mat);
            }
        }

        cache_.insert(frameId, image);
        order_.append(frameId);
        evictIfNeeded();
        return image;
    }

    void ImageProvider::evictIfNeeded()
    {
        while (order_.size() > max_entries_)
        {
            const int oldest = order_.takeFirst();
            if (!order_.contains(oldest))
                cache_.remove(oldest);
        }
    }

    void ImageProvider::clear()
    {
        cache_.clear();
        order_.clear();
    }
}
