#include "MapView.h"

#include <QCheckBox>
#include <unordered_map>
#include <QColor>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

#include <Eigen/SVD>

#include "base/Pose.h"
#include "IO/SimpleIO.h"
#include "pipeline/FastSfmPipeline.h"
#include "UiUtils.h"

namespace FASTSFM_UI
{
    namespace
    {
        const char *kPoseSourceLabels[] = {
            u8"先验轨迹（rt_*.txt）",
            u8"全局位姿初始化",
            u8"全局旋转优化",
            u8"全局位移优化",
            u8"地图点位姿全局优化",
            u8"纹理网格联合优化（poses_texture_mesh.bin）",
        };
        const char *kPoseSourceFiles[] = {
            "",
            "poses_init.bin",
            "poses_rotation.bin",
            "poses_translation.bin",
            "poses_optimized.bin",
            "poses_texture_mesh.bin",
        };
        const char *kPoseSourceFilesLegacy[] = {
            "",
            "globalPoses_init.txt",
            "globalPoses_rotation.txt",
            "globalPoses.txt",
            "globalPoses_triangle_optimized.txt",
            "",
        };

        QColor poseSourceColor(int group)
        {
            switch (group)
            {
            case 0: return QColor(96, 210, 130, 210);
            case 1: return QColor(86, 200, 232, 210);
            case 2: return QColor(110, 160, 245, 210);
            case 3: return QColor(255, 174, 66, 220);
            case 4: return QColor(235, 110, 120, 230);
            case 5: return QColor(220, 130, 235, 235);
            default: return QColor(200, 200, 200, 200);
            }
        }
        const char *kPointSourceLabels[] = {
            u8"不显示",
            u8"BA 优化点",
        };
        const char *kPointSourceFiles[] = {
            "",
            "points_optimized.bin",
        };
        const char *kPointSourceFilesLegacy[] = {
            "",
            "pointsAfterOptimize.txt",
        };

        Eigen::Vector3d cameraCenter(const MapCameraPose &camera)
        {
            return -camera.R.transpose() * camera.t;
        }

        // Align a reconstructed trajectory to the prior trajectory with a
        // similarity transform, so both can be compared in the same frame.
        bool alignToTrajectory(const std::vector<MapCameraPose> &reference,
                               std::vector<MapCameraPose> &target)
        {
            std::unordered_map<int, Eigen::Vector3d> reference_centers;
            for (const auto &camera : reference)
                reference_centers[camera.id] = cameraCenter(camera);

            std::vector<Eigen::Vector3d> source;
            std::vector<Eigen::Vector3d> destination;
            for (const auto &camera : target)
            {
                const auto found = reference_centers.find(camera.id);
                if (found == reference_centers.end())
                    continue;
                source.push_back(cameraCenter(camera));
                destination.push_back(found->second);
            }
            if (source.size() < 3)
                return false;

            Eigen::Vector3d source_mean = Eigen::Vector3d::Zero();
            Eigen::Vector3d destination_mean = Eigen::Vector3d::Zero();
            for (size_t i = 0; i < source.size(); ++i)
            {
                source_mean += source[i];
                destination_mean += destination[i];
            }
            source_mean /= static_cast<double>(source.size());
            destination_mean /= static_cast<double>(destination.size());

            Eigen::Matrix3d covariance = Eigen::Matrix3d::Zero();
            double source_variance = 0.0;
            for (size_t i = 0; i < source.size(); ++i)
            {
                const Eigen::Vector3d a = source[i] - source_mean;
                const Eigen::Vector3d b = destination[i] - destination_mean;
                covariance += a * b.transpose();
                source_variance += a.squaredNorm();
            }
            if (source_variance < 1e-12)
                return false;

            Eigen::JacobiSVD<Eigen::Matrix3d> svd(
                covariance, Eigen::ComputeFullU | Eigen::ComputeFullV);
            Eigen::Matrix3d correction = Eigen::Matrix3d::Identity();
            if ((svd.matrixV() * svd.matrixU().transpose()).determinant() < 0.0)
                correction(2, 2) = -1.0;
            const Eigen::Matrix3d rotation = svd.matrixV() * correction * svd.matrixU().transpose();
            const double scale = (svd.singularValues().array() * correction.diagonal().array()).sum() /
                                 source_variance;
            if (!std::isfinite(scale) || scale <= 0.0)
                return false;
            const Eigen::Vector3d translation = destination_mean - scale * rotation * source_mean;

            for (auto &camera : target)
            {
                const Eigen::Vector3d center = cameraCenter(camera);
                const Eigen::Vector3d aligned_center = scale * rotation * center + translation;
                camera.R = rotation * camera.R;
                camera.t = -camera.R * aligned_center;
            }
            return true;
        }

        QColor depthColor(double t)
        {
            t = std::clamp(t, 0.0, 1.0);
            const QColor cold(70, 132, 196);
            const QColor mid(96, 206, 226);
            const QColor warm(246, 206, 112);
            if (t < 0.5)
            {
                const double u = t / 0.5;
                return QColor(static_cast<int>(cold.red() + (mid.red() - cold.red()) * u),
                              static_cast<int>(cold.green() + (mid.green() - cold.green()) * u),
                              static_cast<int>(cold.blue() + (mid.blue() - cold.blue()) * u));
            }
            const double u = (t - 0.5) / 0.5;
            return QColor(static_cast<int>(mid.red() + (warm.red() - mid.red()) * u),
                          static_cast<int>(mid.green() + (warm.green() - mid.green()) * u),
                          static_cast<int>(mid.blue() + (warm.blue() - mid.blue()) * u));
        }
    }

    MapCanvas::MapCanvas(QWidget *parent)
        : QWidget(parent)
    {
        setMinimumSize(560, 380);
        setMouseTracking(false);
        setFocusPolicy(Qt::StrongFocus);
    }

    void MapCanvas::setScene(std::vector<MapCameraPose> cameras,
                             std::vector<Eigen::Vector3f> points,
                             std::vector<Eigen::Vector3f> prior_centers,
                             bool show_cameras,
                             bool show_trajectory,
                             bool show_prior,
                             bool show_points,
                             int point_size,
                             const QString &caption,
                             bool auto_fit)
    {
        cameras_ = std::move(cameras);
        points_ = std::move(points);
        prior_centers_ = std::move(prior_centers);
        show_cameras_ = show_cameras;
        show_trajectory_ = show_trajectory;
        show_prior_ = show_prior;
        show_points_ = show_points;
        point_size_ = std::max(1, point_size);
        caption_ = caption;
        if (auto_fit)
            fitView();
        else
            update();
    }

    void MapCanvas::setDisplayOptions(bool show_cameras,
                                      bool show_trajectory,
                                      bool show_prior,
                                      bool show_points,
                                      int point_size)
    {
        show_cameras_ = show_cameras;
        show_trajectory_ = show_trajectory;
        show_prior_ = show_prior;
        show_points_ = show_points;
        point_size_ = std::max(1, point_size);
        update();
    }

    void MapCanvas::setPairLinks(std::vector<std::pair<int, int>> links, bool show)
    {
        pair_links_ = std::move(links);
        show_pair_links_ = show;
        update();
    }

    void MapCanvas::clear()
    {
        cameras_.clear();
        points_.clear();
        prior_centers_.clear();
        caption_.clear();
        update();
    }

    void MapCanvas::computeBasis(Eigen::Vector3d &right,
                                 Eigen::Vector3d &up,
                                 Eigen::Vector3d &forward) const
    {
        const Eigen::Vector3d offset_dir(
            std::cos(pitch_) * std::sin(yaw_),
            std::sin(pitch_),
            std::cos(pitch_) * std::cos(yaw_));
        forward = -offset_dir.normalized();
        const Eigen::Vector3d world_up(0.0, -1.0, 0.0);
        right = world_up.cross(forward);
        if (right.norm() < 1e-6)
            right = Eigen::Vector3d(1.0, 0.0, 0.0);
        right.normalize();
        up = forward.cross(right).normalized();
    }

    QPointF MapCanvas::project(const Eigen::Vector3d &point,
                               const Eigen::Vector3d &eye,
                               const Eigen::Vector3d &right,
                               const Eigen::Vector3d &up,
                               const Eigen::Vector3d &forward,
                               double focal) const
    {
        const Eigen::Vector3d relative = point - eye;
        const double z = relative.dot(forward);
        if (z <= 1e-6)
            return QPointF(std::numeric_limits<double>::quiet_NaN(),
                           std::numeric_limits<double>::quiet_NaN());
        const double x = relative.dot(right);
        const double y = relative.dot(up);
        return QPointF(width() * 0.5 + focal * x / z,
                       height() * 0.5 - focal * y / z);
    }

    void MapCanvas::fitView()
    {
        std::vector<Eigen::Vector3d> samples;
        samples.reserve(cameras_.size() + 20000);
        for (const auto &camera : cameras_)
            samples.push_back(cameraCenter(camera));
        const size_t stride = points_.size() > 20000 ? points_.size() / 20000 : 1;
        for (size_t i = 0; i < points_.size(); i += stride)
            samples.push_back(points_[i].cast<double>());
        // The dataset trajectory can be much larger than the reconstructed
        // map; only use it when there is nothing else to frame.
        if (samples.empty())
        {
            for (const auto &center : prior_centers_)
                samples.push_back(center.cast<double>());
        }

        if (samples.empty())
        {
            target_ = Eigen::Vector3d::Zero();
            scene_radius_ = 1.0;
            update();
            return;
        }

        Eigen::Vector3d centroid = Eigen::Vector3d::Zero();
        for (const auto &sample : samples)
            centroid += sample;
        centroid /= static_cast<double>(samples.size());

        std::vector<double> distances;
        distances.reserve(samples.size());
        for (const auto &sample : samples)
            distances.push_back((sample - centroid).norm());
        std::sort(distances.begin(), distances.end());
        const size_t index = std::min(distances.size() - 1,
                                      static_cast<size_t>(distances.size() * 0.9));
        const double radius = distances[index];
        target_ = centroid;
        scene_radius_ = std::max(radius * 1.25, 1e-3);
        zoom_ = 1.0;
        update();
    }

    void MapCanvas::paintEvent(QPaintEvent *event)
    {
        (void)event;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        QLinearGradient background(0.0, 0.0, 0.0, height());
        background.setColorAt(0.0, QColor(24, 29, 38));
        background.setColorAt(1.0, QColor(15, 18, 24));
        painter.fillRect(rect(), background);

        if (cameras_.empty() && points_.empty() && prior_centers_.empty())
        {
            painter.setPen(QColor(140, 155, 176));
            painter.drawText(rect(), Qt::AlignCenter,
                             QStringLiteral("运行全局位姿相关阶段后，在这里查看三维地图\n"
                                            "左键旋转 · 右键平移 · 滚轮缩放 · 双击适应视图"));
            return;
        }

        Eigen::Vector3d right;
        Eigen::Vector3d up;
        Eigen::Vector3d forward;
        computeBasis(right, up, forward);
        const double distance = scene_radius_ * 2.6 / std::max(0.05, zoom_);
        const Eigen::Vector3d eye = target_ - forward * distance;
        const double fov = 45.0 * 3.14159265358979323846 / 180.0;
        const double focal = 0.5 * static_cast<double>(height()) / std::tan(fov * 0.5);
        const double near_distance = scene_radius_ * 0.03;

        // Ground reference grid.
        if (!points_.empty() || !cameras_.empty())
        {
            painter.setRenderHint(QPainter::Antialiasing, false);
            QPen grid_pen(QColor(255, 255, 255, 12));
            grid_pen.setWidthF(1.0);
            painter.setPen(grid_pen);
            const double extent = scene_radius_ * 2.0;
            const double step = extent / 10.0;
            const double level = target_.y();
            for (int i = -5; i <= 5; ++i)
            {
                const double value = i * step;
                const QPointF a = project(Eigen::Vector3d(value, level, target_.z() - extent),
                                          eye, right, up, forward, focal);
                const QPointF b = project(Eigen::Vector3d(value, level, target_.z() + extent),
                                          eye, right, up, forward, focal);
                const QPointF c = project(Eigen::Vector3d(target_.x() - extent, level, value),
                                          eye, right, up, forward, focal);
                const QPointF d = project(Eigen::Vector3d(target_.x() + extent, level, value),
                                          eye, right, up, forward, focal);
                if (std::isfinite(a.x()) && std::isfinite(b.x()))
                    painter.drawLine(a, b);
                if (std::isfinite(c.x()) && std::isfinite(d.x()))
                    painter.drawLine(c, d);
            }
            painter.setRenderHint(QPainter::Antialiasing, true);
        }

        // Map points, decimated for interactive frame rates.
        if (show_points_ && !points_.empty())
        {
            const size_t max_draw = 90000;
            const size_t stride = points_.empty() ? 1 : std::max<size_t>(1, points_.size() / max_draw);
            QPolygonF projected;
            projected.reserve(static_cast<int>(std::min(points_.size(), max_draw) + 1));
            for (size_t i = 0; i < points_.size(); i += stride)
            {
                const Eigen::Vector3d point = points_[i].cast<double>();
                if ((point - eye).dot(forward) <= near_distance)
                    continue;
                const QPointF screen = project(point, eye, right, up, forward, focal);
                if (std::isfinite(screen.x()) && std::isfinite(screen.y()))
                    projected.append(screen);
            }
            QPen point_pen(QColor(122, 176, 224, 185));
            point_pen.setWidthF(static_cast<double>(point_size_));
            painter.setPen(point_pen);
            painter.drawPoints(projected);
        }

        // Prior trajectory (dataset rt_*.txt).
        if (show_prior_ && prior_centers_.size() > 1)
        {
            QPolygonF polyline;
            polyline.reserve(static_cast<int>(prior_centers_.size()));
            for (const auto &center : prior_centers_)
            {
                const Eigen::Vector3d point = center.cast<double>();
                const QPointF screen = project(point, eye, right, up, forward, focal);
                if (std::isfinite(screen.x()))
                    polyline.append(screen);
            }
            QPen pen(QColor(110, 208, 142, 170));
            pen.setWidthF(1.3);
            pen.setStyle(Qt::DashLine);
            painter.setPen(pen);
            painter.setBrush(Qt::NoBrush);
            if (polyline.size() > 1)
                painter.drawPolyline(polyline);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(110, 208, 142, 180));
            for (const auto &point : polyline)
                painter.drawEllipse(point, 1.3, 1.3);
        }

        // Match-pair connections over the current (or prior) trajectory.
        if (show_pair_links_ && !pair_links_.empty())
        {
            std::unordered_map<int, Eigen::Vector3d> centers;
            for (const auto &camera : cameras_)
                centers[camera.id] = cameraCenter(camera);
            if (centers.empty())
            {
                for (int id = 0; id < static_cast<int>(prior_centers_.size()); ++id)
                    centers[id] = prior_centers_[static_cast<size_t>(id)].cast<double>();
            }
            QPen link_pen(QColor(255, 168, 84, 30));
            link_pen.setWidthF(1.0);
            painter.setPen(link_pen);
            for (const auto &link : pair_links_)
            {
                const auto from = centers.find(link.first);
                const auto to = centers.find(link.second);
                if (from == centers.end() || to == centers.end())
                    continue;
                const QPointF a = project(from->second, eye, right, up, forward, focal);
                const QPointF b = project(to->second, eye, right, up, forward, focal);
                if (std::isfinite(a.x()) && std::isfinite(b.x()))
                    painter.drawLine(a, b);
            }
        }

        // Camera frusta and trajectory.
        if (show_cameras_ && !cameras_.empty())
        {
            const size_t camera_stride = cameras_.size() > 600 ? cameras_.size() / 600 : 1;
            const int latest_id = cameras_.size() > 1
                                      ? std::max_element(cameras_.begin(), cameras_.end(),
                                                         [](const MapCameraPose &a, const MapCameraPose &b) {
                                                             return a.id < b.id;
                                                         })
                                            ->id
                                      : (cameras_.empty() ? -1 : cameras_.front().id);
            for (size_t i = 0; i < cameras_.size(); i += camera_stride)
            {
                const MapCameraPose &camera = cameras_[i];
                const Eigen::Matrix3d Rt = camera.R.transpose();
                const Eigen::Vector3d center = -Rt * camera.t;
                const Eigen::Vector3d cam_right = Rt.col(0);
                const Eigen::Vector3d cam_down = Rt.col(1);
                const Eigen::Vector3d cam_forward = Rt.col(2);
                // Keep the frustum roughly constant on screen so camera
                // poses stay legible even when the point cloud is far away.
                const double center_distance = std::max(1.0, (center - eye).norm());
                const double frustum_depth =
                    std::max(scene_radius_ * 0.015, center_distance * 0.03);
                const double frustum_half = frustum_depth * 0.38;
                const Eigen::Vector3d far_center = center + cam_forward * frustum_depth;
                const Eigen::Vector3d corners[4] = {
                    far_center + cam_right * frustum_half + cam_down * frustum_half,
                    far_center - cam_right * frustum_half + cam_down * frustum_half,
                    far_center - cam_right * frustum_half - cam_down * frustum_half,
                    far_center + cam_right * frustum_half - cam_down * frustum_half,
                };
                const QPointF center_screen = project(center, eye, right, up, forward, focal);
                QPointF corner_screen[4];
                bool valid = std::isfinite(center_screen.x());
                for (int corner = 0; corner < 4 && valid; ++corner)
                {
                    corner_screen[corner] = project(corners[corner], eye, right, up, forward, focal);
                    valid = std::isfinite(corner_screen[corner].x());
                }
                if (!valid)
                    continue;
                const bool is_latest = camera.id == latest_id;
                QColor color = poseSourceColor(camera.group);
                if (is_latest)
                    color.setAlpha(255);
                QPen camera_pen(color);
                camera_pen.setWidthF(is_latest ? 1.6 : 1.1);
                painter.setPen(camera_pen);
                painter.setBrush(Qt::NoBrush);
                for (int corner = 0; corner < 4; ++corner)
                    painter.drawLine(center_screen, corner_screen[corner]);
                for (int corner = 0; corner < 4; ++corner)
                    painter.drawLine(corner_screen[corner], corner_screen[(corner + 1) % 4]);
                painter.setPen(Qt::NoPen);
                painter.setBrush(color);
                painter.drawEllipse(center_screen, is_latest ? 2.6 : 1.8, is_latest ? 2.6 : 1.8);

                // Explicit RGB axes on the latest camera; drawing them for
                // every camera turns a long sequence into a coloured haze.
                if (is_latest)
                {
                    const double axis_len = frustum_depth * 1.6;
                    const QPointF axis_x = project(center + cam_right * axis_len, eye, right, up, forward, focal);
                    const QPointF axis_y = project(center + cam_down * axis_len, eye, right, up, forward, focal);
                    const QPointF axis_z = project(center + cam_forward * axis_len, eye, right, up, forward, focal);
                    if (std::isfinite(axis_x.x()))
                    {
                        painter.setPen(QPen(QColor(235, 92, 92, 245), 2.0));
                        painter.drawLine(center_screen, axis_x);
                    }
                    if (std::isfinite(axis_y.x()))
                    {
                        painter.setPen(QPen(QColor(120, 208, 120, 245), 2.0));
                        painter.drawLine(center_screen, axis_y);
                    }
                    if (std::isfinite(axis_z.x()))
                    {
                        painter.setPen(QPen(QColor(104, 156, 236, 245), 2.0));
                        painter.drawLine(center_screen, axis_z);
                    }
                }
            }
        }

        if (show_trajectory_ && cameras_.size() > 1)
        {
            for (int group = 0; group < 6; ++group)
            {
                std::vector<MapCameraPose> sorted;
                for (const auto &camera : cameras_)
                {
                    if (camera.group == group)
                        sorted.push_back(camera);
                }
                if (sorted.size() < 2)
                    continue;
                std::sort(sorted.begin(), sorted.end(),
                          [](const MapCameraPose &a, const MapCameraPose &b) { return a.id < b.id; });
                QPolygonF polyline;
                polyline.reserve(static_cast<int>(sorted.size()));
                for (const auto &camera : sorted)
                {
                    const Eigen::Vector3d center = cameraCenter(camera);
                    const QPointF screen = project(center, eye, right, up, forward, focal);
                    if (std::isfinite(screen.x()))
                        polyline.append(screen);
                }
                if (polyline.size() > 1)
                {
                    QColor color = poseSourceColor(group);
                    color.setAlpha(190);
                    QPen trajectory_pen(color);
                    trajectory_pen.setWidthF(1.4);
                    painter.setPen(trajectory_pen);
                    painter.setBrush(Qt::NoBrush);
                    painter.drawPolyline(polyline);
                }
            }
        }

        // Axis gizmo.
        {
            const QPointF origin(52.0, height() - 52.0);
            const double length = 28.0;
            const struct
            {
                Eigen::Vector3d axis;
                QColor color;
                const char *label;
            } axes[3] = {
                {Eigen::Vector3d::UnitX(), QColor(232, 92, 92), "X"},
                {Eigen::Vector3d::UnitY(), QColor(120, 208, 120), "Y"},
                {Eigen::Vector3d::UnitZ(), QColor(104, 156, 236), "Z"},
            };
            QFont font = painter.font();
            font.setPointSizeF(7.5);
            painter.setFont(font);
            for (const auto &axis : axes)
            {
                const QPointF direction(axis.axis.dot(right) * length,
                                        -axis.axis.dot(up) * length);
                painter.setPen(QPen(axis.color, 1.6));
                painter.drawLine(origin, origin + direction);
                painter.setPen(axis.color);
                painter.drawText(origin + direction * 1.18 - QPointF(4.0, -3.0), axis.label);
            }
            painter.setPen(QPen(QColor(90, 104, 124), 1.0));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(origin, 2.0, 2.0);
        }

        // Caption and controls hint.
        QFont font = painter.font();
        font.setPointSizeF(8.8);
        painter.setFont(font);
        const QRectF caption_rect(14.0, 12.0, std::min(width() - 28.0, 620.0), 24.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(12, 16, 22, 190));
        painter.drawRoundedRect(caption_rect, 5.0, 5.0);
        painter.setPen(QColor(214, 226, 244));
        painter.drawText(caption_rect.adjusted(10.0, 0.0, -10.0, 0.0),
                         Qt::AlignVCenter | Qt::AlignLeft, caption_);

        painter.setPen(QColor(118, 132, 152, 200));
        painter.drawText(QRectF(0.0, height() - 24.0, width() - 12.0, 18.0),
                         Qt::AlignRight | Qt::AlignVCenter,
                         QStringLiteral("左键旋转 · 右键平移 · 滚轮缩放 · 双击适应视图"));
    }

    void MapCanvas::mousePressEvent(QMouseEvent *event)
    {
        if (event->button() == Qt::LeftButton)
        {
            dragging_ = true;
            last_drag_ = event->pos();
        }
        else if (event->button() == Qt::RightButton || event->button() == Qt::MiddleButton)
        {
            panning_ = true;
            last_drag_ = event->pos();
        }
        QWidget::mousePressEvent(event);
    }

    void MapCanvas::mouseMoveEvent(QMouseEvent *event)
    {
        const QPoint delta = event->pos() - last_drag_;
        if (dragging_)
        {
            yaw_ -= delta.x() * 0.008;
            pitch_ = std::clamp(pitch_ - delta.y() * 0.008, -1.5, 1.5);
            last_drag_ = event->pos();
            update();
        }
        else if (panning_)
        {
            Eigen::Vector3d right;
            Eigen::Vector3d up;
            Eigen::Vector3d forward;
            computeBasis(right, up, forward);
            const double scale = scene_radius_ / (420.0 * std::max(0.05, zoom_));
            target_ += right * (-delta.x() * scale) + up * (delta.y() * scale);
            last_drag_ = event->pos();
            update();
        }
        QWidget::mouseMoveEvent(event);
    }

    void MapCanvas::mouseReleaseEvent(QMouseEvent *event)
    {
        if (event->button() == Qt::LeftButton)
            dragging_ = false;
        if (event->button() == Qt::RightButton || event->button() == Qt::MiddleButton)
            panning_ = false;
        QWidget::mouseReleaseEvent(event);
    }

    void MapCanvas::wheelEvent(QWheelEvent *event)
    {
        const double steps = event->angleDelta().y() / 600.0;
        zoom_ = std::clamp(zoom_ * std::exp(steps), 0.05, 60.0);
        update();
        event->accept();
    }

    void MapCanvas::mouseDoubleClickEvent(QMouseEvent *event)
    {
        (void)event;
        fitView();
    }

    MapView::MapView(QWidget *parent)
        : QWidget(parent)
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(8, 8, 8, 8);
        layout->setSpacing(6);

        auto *toolbar = new QHBoxLayout();
        toolbar->setSpacing(8);
        setMinimumHeight(300);
        auto *point_label = new QLabel(QStringLiteral("地图点"), this);
        point_combo_ = new QComboBox(this);
        point_combo_->setMinimumWidth(120);
        for (const char *label : kPointSourceLabels)
            point_combo_->addItem(QString::fromUtf8(label));
        show_cameras_ = new QCheckBox(QStringLiteral("相机"), this);
        show_cameras_->setChecked(true);
        show_trajectory_ = new QCheckBox(QStringLiteral("轨迹"), this);
        show_trajectory_->setChecked(true);
        show_prior_ = new QCheckBox(QStringLiteral("先验"), this);
        show_prior_->setChecked(true);
        show_points_ = new QCheckBox(QStringLiteral("点云"), this);
        show_points_->setChecked(true);
        show_pairs_ = new QCheckBox(QStringLiteral("帧对"), this);
        show_pairs_->setChecked(true);
        auto *size_label = new QLabel(QStringLiteral("点大小"), this);
        point_size_ = new QSpinBox(this);
        point_size_->setRange(1, 6);
        point_size_->setValue(2);
        point_size_->setFixedWidth(52);
        auto *fit_button = new QPushButton(QStringLiteral("适应视图"), this);
        info_label_ = new QLabel(this);
        info_label_->setObjectName(QStringLiteral("hintLabel"));

        toolbar->addWidget(point_label);
        toolbar->addWidget(point_combo_);
        toolbar->addSpacing(4);
        toolbar->addWidget(show_cameras_);
        toolbar->addWidget(show_trajectory_);
        toolbar->addWidget(show_prior_);
        toolbar->addWidget(show_points_);
        toolbar->addWidget(show_pairs_);
        toolbar->addSpacing(4);
        toolbar->addWidget(size_label);
        toolbar->addWidget(point_size_);
        toolbar->addWidget(fit_button);
        toolbar->addStretch(1);
        toolbar->addWidget(info_label_);
        layout->addLayout(toolbar);

        auto *pose_row = new QHBoxLayout();
        pose_row->setSpacing(6);
        pose_row->addWidget(new QLabel(QStringLiteral("同时显示位姿："), this));
        const char *short_labels[6] = {u8"先验", u8"初始化", u8"旋转", u8"位移", "BA", u8"纹理"};
        for (int index = 0; index < 6; ++index)
        {
            pose_checks_[index] = new QCheckBox(QString::fromUtf8(short_labels[index]), this);
            pose_checks_[index]->setToolTip(QString::fromUtf8(kPoseSourceLabels[index]));
            pose_row->addWidget(pose_checks_[index]);
            connect(pose_checks_[index], &QCheckBox::toggled,
                    this, &MapView::onPoseSelectionChanged);
        }
        {
            const QSignalBlocker blocker(pose_checks_[3]);
            pose_checks_[3]->setChecked(true);
        }
        pose_row->addStretch(1);
        layout->addLayout(pose_row);

        canvas_ = new MapCanvas(this);
        layout->addWidget(canvas_, 1);

        connect(point_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, &MapView::onPointSourceChanged);
        connect(show_cameras_, &QCheckBox::toggled, this, &MapView::onDisplayOptionChanged);
        connect(show_trajectory_, &QCheckBox::toggled, this, &MapView::onDisplayOptionChanged);
        connect(show_prior_, &QCheckBox::toggled, this, &MapView::onDisplayOptionChanged);
        connect(show_points_, &QCheckBox::toggled, this, &MapView::onDisplayOptionChanged);
        connect(show_pairs_, &QCheckBox::toggled, this, &MapView::onDisplayOptionChanged);
        connect(point_size_, QOverload<int>::of(&QSpinBox::valueChanged),
                this, &MapView::onDisplayOptionChanged);
        connect(fit_button, &QPushButton::clicked, canvas_, &MapCanvas::fitView);
    }

    void MapView::setContext(const QString &dataset_dir, const QString &output_dir)
    {
        dataset_dir_ = dataset_dir;
        output_dir_ = output_dir;
        reloadScene();
    }

    void MapView::setPreferredStage(int stage)
    {
        int pose_index = 0;
        int point_index = 0;
        switch (stage)
        {
        case 3:
            pose_index = 1;
            break;
        case 4:
            pose_index = 2;
            break;
        case 5:
            pose_index = 3;
            point_index = 0;
            break;
        case 6:
            // Triangulation has no visualization artifact of its own.
            pose_index = 3;
            point_index = 0;
            break;
        case 7:
            pose_index = 4;
            point_index = 1;
            break;
        case 0:
        case 1:
        case 2:
        default:
            pose_index = 0;
            break;
        }
        // A texture-mesh joint run writes its poses only to
        // poses_texture_mesh.bin; poses_optimized.bin / points_optimized.bin
        // belong to an earlier BA run.  Prefer the texture-mesh poses when they
        // are the newest pose artifact so the map does not show stale BA poses.
        if ((stage >= 3 && stage <= 7) && pose_index >= 1 && pose_index <= 4)
        {
            const QFileInfo tex_mesh_info(QDir(output_dir_).filePath(
                QStringLiteral("poses_texture_mesh.bin")));
            const QFileInfo selected_info(QDir(output_dir_).filePath(
                QString::fromUtf8(kPoseSourceFiles[pose_index])));
            if (tex_mesh_info.exists() &&
                (!selected_info.exists() || tex_mesh_info.lastModified() >= selected_info.lastModified()))
            {
                pose_index = 5;
                point_index = 0;
            }
        }
        {
            for (int index = 0; index < 6; ++index)
            {
                const QSignalBlocker blocker(pose_checks_[index]);
                pose_checks_[index]->setChecked(
                    index == pose_index ||
                    (pose_index >= 3 && (index == 0 || (pose_index <= 4 && index == 1))));
            }
        }
        {
            const QSignalBlocker point_blocker(point_combo_);
            point_combo_->setCurrentIndex(point_index);
        }
        reloadScene();
    }

    void MapView::refresh()
    {
        reloadScene();
    }

    void MapView::clear()
    {
        canvas_->clear();
        info_label_->clear();
    }

    void MapView::onDisplayOptionChanged()
    {
        canvas_->setDisplayOptions(show_cameras_->isChecked(),
                                   show_trajectory_->isChecked(),
                                   show_prior_->isChecked(),
                                   show_points_->isChecked(),
                                   point_size_->value());
        canvas_->setPairLinks(pair_links_, show_pairs_->isChecked());
    }

    void MapView::onPoseSelectionChanged()
    {
        reloadScene();
    }

    void MapView::onPointSourceChanged(int index)
    {
        (void)index;
        reloadScene();
    }

    void MapView::reloadScene()
    {
        std::vector<MapCameraPose> cameras;
        std::vector<Eigen::Vector3f> points;
        std::vector<Eigen::Vector3f> prior_centers;
        std::vector<Eigen::Vector3f> all_prior_centers;
        QString source_text;
        QString error_text;

        std::vector<COMMON_LYJ::Pose3D> prior_poses;
        std::string ignored_error;
        if (!dataset_dir_.isEmpty() &&
            FASTSFM_LYJ::readPriorTrajectory(dataset_dir_.toStdString(), 0, prior_poses, &ignored_error))
        {
            all_prior_centers.reserve(prior_poses.size());
            for (const auto &pose : prior_poses)
                all_prior_centers.push_back(COMMON_LYJ::Pose3D::center3D(pose).cast<float>());
        }
        if (prior_poses.empty())
        {
            // mainMultiFish datasets keep the prior camera poses in Tcws/.
            const QDir tcw_dir(QDir(dataset_dir_).filePath(QStringLiteral("Tcws")));
            for (int index = 0; index < 100000; ++index)
            {
                COMMON_LYJ::Pose3D pose;
                const QString path = tcw_dir.filePath(
                    QStringLiteral("tcw_%1.txt").arg(index));
                if (!QFileInfo::exists(path) || !COMMON_LYJ::readT34(path.toStdString(), pose))
                    break;
                prior_poses.push_back(pose);
                all_prior_centers.push_back(COMMON_LYJ::Pose3D::center3D(pose).cast<float>());
            }
        }

        QStringList selected_names;
        for (int pose_index = 0; pose_index < 6; ++pose_index)
        {
            if (pose_checks_[pose_index] == nullptr || !pose_checks_[pose_index]->isChecked())
                continue;
            selected_names.append(QString::fromUtf8(kPoseSourceLabels[pose_index]));
            if (pose_index == 0)
            {
                for (int i = 0; i < static_cast<int>(prior_poses.size()); ++i)
                {
                    MapCameraPose camera;
                    camera.id = i;
                    camera.group = 0;
                    camera.R = prior_poses[static_cast<size_t>(i)].getR();
                    camera.t = prior_poses[static_cast<size_t>(i)].gett();
                    cameras.push_back(camera);
                }
                continue;
            }
            const QString file_name = QString::fromUtf8(kPoseSourceFiles[pose_index]);
            const QString path = QDir(output_dir_).filePath(file_name);
            std::vector<FASTSFM_LYJ::PoseRecord> records;
            std::string error;
            bool loaded = QFileInfo::exists(path) &&
                FASTSFM_LYJ::readPoseBin(path.toStdString(), records, &error);
            if (!loaded)
            {
                const QString legacy_path = QDir(output_dir_).filePath(
                    QString::fromUtf8(kPoseSourceFilesLegacy[pose_index]));
                loaded = QFileInfo::exists(legacy_path) &&
                    FASTSFM_LYJ::readPoseFile(legacy_path.toStdString(), records, &error);
            }
            if (!loaded)
            {
                error_text = QStringLiteral("未找到 %1").arg(file_name);
                continue;
            }
            std::sort(records.begin(), records.end(),
                      [](const FASTSFM_LYJ::PoseRecord &a, const FASTSFM_LYJ::PoseRecord &b) {
                          return a.id < b.id;
                      });
            for (const auto &record : records)
            {
                MapCameraPose camera;
                camera.id = record.id;
                camera.group = pose_index;
                camera.R = record.R;
                camera.t = record.t;
                cameras.push_back(camera);
            }
        }
        source_text = selected_names.join(QStringLiteral(" + "));

        const bool prior_selected = pose_checks_[0] != nullptr && pose_checks_[0]->isChecked();
        if (prior_selected)
        {
            // Show the prior only for frames that actually exist in the
            // selected reconstruction result; otherwise the full prior
            // sequence dwarfs the reconstructed subset.
            std::unordered_set<int> result_ids;
            for (const auto &camera : cameras)
            {
                if (camera.group != 0)
                    result_ids.insert(camera.id);
            }
            if (!result_ids.empty())
            {
                cameras.erase(std::remove_if(cameras.begin(), cameras.end(),
                                             [&](const MapCameraPose &camera) {
                                                 return camera.group == 0 &&
                                                        result_ids.count(camera.id) == 0;
                                             }),
                              cameras.end());
            }
        }

        // Poses are written in the prior trajectory gauge by the reconstruction
        // backend, so no extra display-time alignment is applied here.
        if (!prior_selected)
        {
            prior_centers.clear();
            if (!cameras.empty())
            {
                for (const auto &camera : cameras)
                {
                    if (camera.id >= 0 &&
                        camera.id < static_cast<int>(all_prior_centers.size()))
                        prior_centers.push_back(all_prior_centers[static_cast<size_t>(camera.id)]);
                }
            }
            else
            {
                prior_centers = all_prior_centers;
            }
        }

        const int point_index = point_combo_->currentIndex();
        if (point_index > 0 && point_index < 2)
        {
            const QString file_name = QString::fromUtf8(kPointSourceFiles[point_index]);
            const QString path = QDir(output_dir_).filePath(file_name);
            std::string error;
            bool loaded = QFileInfo::exists(path) &&
                FASTSFM_LYJ::readPointBin(path.toStdString(), points, 300000, &error);
            if (!loaded)
            {
                const QString legacy_path = QDir(output_dir_).filePath(
                    QString::fromUtf8(kPointSourceFilesLegacy[point_index]));
                loaded = QFileInfo::exists(legacy_path) &&
                    FASTSFM_LYJ::readPointFile(legacy_path.toStdString(), points, 300000, &error);
            }
            if (!loaded)
                points.clear();
        }

        const int camera_count = static_cast<int>(cameras.size());
        const int point_count = static_cast<int>(points.size());
        const int prior_count = static_cast<int>(prior_centers.size());
        const QString caption = QStringLiteral("%1   ·   相机 %2   ·   地图点 %3   ·   先验 %4")
                                    .arg(source_text)
                                    .arg(FASTSFM_UI::formatCount(camera_count))
                                    .arg(FASTSFM_UI::formatCount(point_count))
                                    .arg(FASTSFM_UI::formatCount(prior_count));

        pair_links_.clear();
        {
            FASTSFM_LYJ::PairFileRecord pair_file;
            const QString pair_bin = QDir(output_dir_).filePath(QStringLiteral("pairs.bin"));
            const bool loaded_pairs = (QFileInfo::exists(pair_bin) &&
                FASTSFM_LYJ::readPairBin(pair_bin.toStdString(), pair_file, nullptr)) ||
                FASTSFM_LYJ::readPairFile(
                    QDir(output_dir_).filePath(QStringLiteral("pairs.txt")).toStdString(),
                    pair_file, nullptr);
            if (loaded_pairs)
            {
                pair_links_.reserve(pair_file.pairs.size());
                for (const auto &pair : pair_file.pairs)
                    pair_links_.emplace_back(pair.id1, pair.id2);
            }
        }
        canvas_->setPairLinks(pair_links_, show_pairs_->isChecked());

        canvas_->setScene(std::move(cameras), std::move(points), std::move(prior_centers),
                          show_cameras_->isChecked(),
                          show_trajectory_->isChecked(),
                          show_prior_->isChecked(),
                          show_points_->isChecked(),
                          point_size_->value(),
                          caption,
                          true);

        if (!error_text.isEmpty())
        {
            info_label_->setText(error_text);
        }
        else
        {
            info_label_->setText(QStringLiteral("相机 %1 · 地图点 %2")
                                     .arg(FASTSFM_UI::formatCount(camera_count))
                                     .arg(FASTSFM_UI::formatCount(point_count)));
        }
    }
}
