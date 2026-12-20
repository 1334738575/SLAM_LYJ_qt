#include "Viewer/QtViewer.h"

#ifdef SLAM_LYJ_USE_QT_VIEWER

#include <QApplication>
#include <QHBoxLayout>
#include <QImage>
#include <QMainWindow>
#include <QMatrix3x3>
#include <QMatrix4x4>
#include <QMetaObject>
#include <QMouseEvent>
#include <QOpenGLBuffer>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLWidget>
#include <QPainter>
#include <QPushButton>
#include <QReadWriteLock>
#include <QSplitter>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QVector3D>
#include <QWheelEvent>
#include <QWidget>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cmath>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include <Eigen/Geometry>

namespace VIEWER_LYJ
{
    namespace
    {
        struct MapState
        {
            std::vector<QtViewer::MapPoint> points;
            std::vector<QtViewer::CameraPose> cameras;
            std::vector<QtViewer::MapLine> lines;
            QtViewer::CurrentTexture current_texture;
            QString title;
            QString status;
            bool align_debug_clouds = false;
            std::vector<QtViewer::MapPoint> align_source_points;
            std::vector<QtViewer::MapPoint> align_target_points;
            QtViewer::AlignDebugPose align_pose;
        };

        enum class AlignDebugCommand
        {
            None,
            ShowSolved,
            NextIteration,
            RunRemaining,
        };

        std::mutex g_align_debug_mutex;
        std::condition_variable g_align_debug_cv;
        AlignDebugCommand g_align_debug_command = AlignDebugCommand::None;
        bool g_align_debug_enabled = false;
        bool g_align_debug_run_remaining = false;
        QString g_align_debug_title;
        QString g_align_debug_status;

        struct GlPoint
        {
            float x = 0.0f;
            float y = 0.0f;
            float z = 0.0f;
            float r = 1.0f;
            float g = 1.0f;
            float b = 1.0f;
            float transform = 0.0f;
        };

        class AlignDebugGlWidget : public QOpenGLWidget, protected QOpenGLFunctions
        {
        public:
            explicit AlignDebugGlWidget(QWidget *parent = nullptr)
                : QOpenGLWidget(parent), cloud_buffer_(QOpenGLBuffer::VertexBuffer), match_index_buffer_(QOpenGLBuffer::IndexBuffer)
            {
                setMinimumSize(900, 640);
                setAutoFillBackground(false);
            }

            ~AlignDebugGlWidget() override
            {
                if (context() != nullptr)
                {
                    makeCurrent();
                    cloud_buffer_.destroy();
                    match_index_buffer_.destroy();
                    point_program_.removeAllShaders();
                    line_program_.removeAllShaders();
                    doneCurrent();
                }
            }

            void setDebugClouds(std::vector<QtViewer::MapPoint> source_points,
                                std::vector<QtViewer::MapPoint> target_points)
            {
                std::vector<GlPoint> source_gl;
                std::vector<GlPoint> target_gl;
                source_gl.reserve(source_points.size());
                target_gl.reserve(target_points.size());
                for (const auto &point : source_points)
                {
                    if (!point.position.allFinite())
                    {
                        continue;
                    }
                    GlPoint gl_point;
                    gl_point.x = point.position.x();
                    gl_point.y = point.position.y();
                    gl_point.z = point.position.z();
                    gl_point.r = static_cast<float>(point.r) / 255.0f;
                    gl_point.g = static_cast<float>(point.g) / 255.0f;
                    gl_point.b = static_cast<float>(point.b) / 255.0f;
                    gl_point.transform = 1.0f;
                    source_gl.push_back(gl_point);
                }
                for (const auto &point : target_points)
                {
                    if (!point.position.allFinite())
                    {
                        continue;
                    }
                    GlPoint gl_point;
                    gl_point.x = point.position.x();
                    gl_point.y = point.position.y();
                    gl_point.z = point.position.z();
                    gl_point.r = static_cast<float>(point.r) / 255.0f;
                    gl_point.g = static_cast<float>(point.g) / 255.0f;
                    gl_point.b = static_cast<float>(point.b) / 255.0f;
                    gl_point.transform = 0.0f;
                    target_gl.push_back(gl_point);
                }

                QMetaObject::invokeMethod(this, [this, source_gl = std::move(source_gl), target_gl = std::move(target_gl)]() mutable
                                          {
                        source_points_ = std::move(source_gl);
                        target_points_ = std::move(target_gl);
                        uploadCloudsPending();
                        fitView();
                        update(); }, Qt::QueuedConnection);
            }

            void updateDebugIteration(QtViewer::AlignDebugPose pose,
                                      std::vector<QtViewer::MapMatch> matches,
                                      QString title,
                                      QString status)
            {
                QMetaObject::invokeMethod(this, [this, pose, matches = std::move(matches), title = std::move(title), status = std::move(status)]() mutable
                                          {
                        pose_ = pose;
                        matches_ = std::move(matches);
                        title_ = std::move(title);
                        status_ = std::move(status);
                        uploadMatchesPending();
                        update(); }, Qt::QueuedConnection);
            }

        protected:
            void initializeGL() override
            {
                initializeOpenGLFunctions();
                glEnable(GL_PROGRAM_POINT_SIZE);
                glClearColor(0.07f, 0.08f, 0.10f, 1.0f);

                point_program_.addShaderFromSourceCode(QOpenGLShader::Vertex,
                                                       "attribute vec3 a_pos;\n"
                                                       "attribute vec3 a_color;\n"
                                                       "attribute float a_transform;\n"
                                                       "uniform mat4 u_mvp;\n"
                                                       "uniform mat3 u_R;\n"
                                                       "uniform vec3 u_t;\n"
                                                       "uniform float u_scale;\n"
                                                       "varying vec3 v_color;\n"
                                                       "void main() {\n"
                                                       "  vec3 p = a_pos;\n"
                                                       "  if (a_transform > 0.5) { p = u_scale * (u_R * p) + u_t; }\n"
                                                       "  gl_Position = u_mvp * vec4(p, 1.0);\n"
                                                       "  gl_PointSize = 2.0;\n"
                                                       "  v_color = a_color;\n"
                                                       "}\n");
                point_program_.addShaderFromSourceCode(QOpenGLShader::Fragment,
                                                       "varying vec3 v_color;\n"
                                                       "void main() { gl_FragColor = vec4(v_color, 1.0); }\n");
                point_program_.link();

                line_program_.addShaderFromSourceCode(QOpenGLShader::Vertex,
                                                      "attribute vec3 a_pos;\n"
                                                      "attribute float a_transform;\n"
                                                      "uniform mat4 u_mvp;\n"
                                                      "uniform mat3 u_R;\n"
                                                      "uniform vec3 u_t;\n"
                                                      "uniform float u_scale;\n"
                                                      "void main() {\n"
                                                      "  vec3 p = a_pos;\n"
                                                      "  if (a_transform > 0.5) { p = u_scale * (u_R * p) + u_t; }\n"
                                                      "  gl_Position = u_mvp * vec4(p, 1.0);\n"
                                                      "}\n");
                line_program_.addShaderFromSourceCode(QOpenGLShader::Fragment,
                                                      "void main() { gl_FragColor = vec4(1.0, 0.1, 0.05, 0.85); }\n");
                line_program_.link();

                cloud_buffer_.create();
                match_index_buffer_.create();
                uploadCloudsPending();
                uploadMatchesPending();
            }

            void paintGL() override
            {
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                const Eigen::Matrix4f mvp = makeMvp();

                point_program_.bind();
                setPoseUniforms(point_program_, mvp);
                drawCloudPoints();
                point_program_.release();

                line_program_.bind();
                setLinePoseUniforms(line_program_, mvp);
                drawMatchBuffer();
                line_program_.release();

                QPainter painter(this);
                painter.setPen(QColor(220, 225, 232));
                painter.drawText(16, 24, title_.isEmpty() ? QString("PointAlign Debug") : title_);
                painter.drawText(16, 44, QString("source: %1   target: %2   matches: %3").arg(static_cast<int>(source_points_.size())).arg(static_cast<int>(target_points_.size())).arg(static_cast<int>(matches_.size())));
                if (!status_.isEmpty())
                {
                    painter.drawText(16, 64, status_);
                }
            }

            void resizeGL(int, int) override
            {
                if (!user_view_changed_)
                {
                    fitView();
                }
            }

            void mousePressEvent(QMouseEvent *event) override
            {
                last_mouse_pos_ = event->pos();
                if (event->button() == Qt::LeftButton || event->button() == Qt::RightButton)
                {
                    user_view_changed_ = true;
                }
            }

            void mouseMoveEvent(QMouseEvent *event) override
            {
                // Keep interaction GPU-only: mouse changes only the view matrix, never cloud buffers.
                const QPointF delta = event->pos() - last_mouse_pos_;
                last_mouse_pos_ = event->pos();
                if (event->buttons() & Qt::LeftButton)
                {
                    const float yaw = static_cast<float>(delta.x()) * 0.01f;
                    const float pitch = static_cast<float>(delta.y()) * 0.01f;
                    Eigen::AngleAxisf yaw_rot(yaw, Eigen::Vector3f::UnitY());
                    Eigen::AngleAxisf pitch_rot(pitch, Eigen::Vector3f::UnitX());
                    view_rotation_ = yaw_rot.toRotationMatrix() * pitch_rot.toRotationMatrix() * view_rotation_;
                    update();
                }
                else if (event->buttons() & Qt::RightButton)
                {
                    view_center_ -= cameraRight() * (static_cast<float>(delta.x()) / std::max(1e-3f, view_scale_));
                    view_center_ += cameraUp() * (static_cast<float>(delta.y()) / std::max(1e-3f, view_scale_));
                    update();
                }
            }

            void wheelEvent(QWheelEvent *event) override
            {
                // Zoom changes only the view matrix; point clouds stay resident on the GPU.
                user_view_changed_ = true;
                const float zoom = event->angleDelta().y() > 0 ? 1.15f : 1.0f / 1.15f;
                view_scale_ = std::max(1e-3f, std::min(1e6f, view_scale_ * zoom));
                update();
            }

            void mouseDoubleClickEvent(QMouseEvent *) override
            {
                user_view_changed_ = false;
                fitView();
                update();
            }

        private:
            void uploadCloudsPending()
            {
                if (!isValid() || !cloud_buffer_.isCreated())
                {
                    return;
                }
                std::vector<GlPoint> cloud_points;
                cloud_points.reserve(source_points_.size() + target_points_.size());
                cloud_points.insert(cloud_points.end(), source_points_.begin(), source_points_.end());
                cloud_points.insert(cloud_points.end(), target_points_.begin(), target_points_.end());
                makeCurrent();
                cloud_buffer_.bind();
                cloud_buffer_.allocate(cloud_points.data(), static_cast<int>(cloud_points.size() * sizeof(GlPoint)));
                cloud_buffer_.release();
                doneCurrent();
            }

            void uploadMatchesPending()
            {
                if (!isValid() || !match_index_buffer_.isCreated())
                {
                    return;
                }
                std::vector<uint32_t> indices;
                indices.reserve(matches_.size() * 2);
                const uint32_t target_offset = static_cast<uint32_t>(source_points_.size());
                for (const auto &match : matches_)
                {
                    if (match.source_index >= source_points_.size() || match.target_index >= target_points_.size())
                    {
                        continue;
                    }
                    indices.push_back(match.source_index);
                    indices.push_back(target_offset + match.target_index);
                }
                match_index_count_ = static_cast<int>(indices.size());
                makeCurrent();
                match_index_buffer_.bind();
                match_index_buffer_.allocate(indices.data(), static_cast<int>(indices.size() * sizeof(uint32_t)));
                match_index_buffer_.release();
                doneCurrent();
            }

            void drawCloudPoints()
            {
                if (!cloud_buffer_.isCreated() || source_points_.empty() && target_points_.empty())
                {
                    return;
                }
                cloud_buffer_.bind();
                const int pos_loc = point_program_.attributeLocation("a_pos");
                const int color_loc = point_program_.attributeLocation("a_color");
                const int transform_loc = point_program_.attributeLocation("a_transform");
                point_program_.enableAttributeArray(pos_loc);
                point_program_.enableAttributeArray(color_loc);
                point_program_.enableAttributeArray(transform_loc);
                point_program_.setAttributeBuffer(pos_loc, GL_FLOAT, 0, 3, sizeof(GlPoint));
                point_program_.setAttributeBuffer(color_loc, GL_FLOAT, sizeof(float) * 3, 3, sizeof(GlPoint));
                point_program_.setAttributeBuffer(transform_loc, GL_FLOAT, sizeof(float) * 6, 1, sizeof(GlPoint));
                glDrawArrays(GL_POINTS, 0, static_cast<int>(source_points_.size() + target_points_.size()));
                point_program_.disableAttributeArray(pos_loc);
                point_program_.disableAttributeArray(color_loc);
                point_program_.disableAttributeArray(transform_loc);
                cloud_buffer_.release();
            }

            void drawMatchBuffer()
            {
                if (match_index_count_ <= 0 || !cloud_buffer_.isCreated() || !match_index_buffer_.isCreated())
                {
                    return;
                }
                cloud_buffer_.bind();
                match_index_buffer_.bind();
                const int pos_loc = line_program_.attributeLocation("a_pos");
                const int transform_loc = line_program_.attributeLocation("a_transform");
                line_program_.enableAttributeArray(pos_loc);
                line_program_.enableAttributeArray(transform_loc);
                line_program_.setAttributeBuffer(pos_loc, GL_FLOAT, 0, 3, sizeof(GlPoint));
                line_program_.setAttributeBuffer(transform_loc, GL_FLOAT, sizeof(float) * 6, 1, sizeof(GlPoint));
                glDrawElements(GL_LINES, match_index_count_, GL_UNSIGNED_INT, nullptr);
                line_program_.disableAttributeArray(pos_loc);
                line_program_.disableAttributeArray(transform_loc);
                match_index_buffer_.release();
                cloud_buffer_.release();
            }

            Eigen::Matrix4f makeMvp() const
            {
                Eigen::Matrix4f view = Eigen::Matrix4f::Identity();
                view.block<3, 3>(0, 0) = view_rotation_;
                view.block<3, 1>(0, 3) = -view_rotation_ * view_center_;
                const float aspect = std::max(1.0f, static_cast<float>(width())) /
                                     std::max(1.0f, static_cast<float>(height()));
                const float sx = view_scale_ / std::max(1.0f, static_cast<float>(width()) * 0.5f);
                const float sy = view_scale_ / std::max(1.0f, static_cast<float>(height()) * 0.5f);
                Eigen::Matrix4f proj = Eigen::Matrix4f::Identity();
                proj(0, 0) = sx / aspect;
                proj(1, 1) = sy;
                proj(2, 2) = -0.0002f;
                return proj * view;
            }

            void setPoseUniforms(QOpenGLShaderProgram &program, const Eigen::Matrix4f &mvp)
            {
                program.setUniformValue("u_mvp", toQMatrix4x4(mvp));
                program.setUniformValue("u_scale", pose_.scale);
                program.setUniformValue("u_R", toQMatrix3x3(pose_.R));
                program.setUniformValue("u_t", QVector3D(pose_.t.x(), pose_.t.y(), pose_.t.z()));
            }

            void setLinePoseUniforms(QOpenGLShaderProgram &program, const Eigen::Matrix4f &mvp)
            {
                program.setUniformValue("u_mvp", toQMatrix4x4(mvp));
                program.setUniformValue("u_scale", pose_.scale);
                program.setUniformValue("u_R", toQMatrix3x3(pose_.R));
                program.setUniformValue("u_t", QVector3D(pose_.t.x(), pose_.t.y(), pose_.t.z()));
            }

            static QMatrix4x4 toQMatrix4x4(const Eigen::Matrix4f &matrix)
            {
                return QMatrix4x4(
                    matrix(0, 0), matrix(0, 1), matrix(0, 2), matrix(0, 3),
                    matrix(1, 0), matrix(1, 1), matrix(1, 2), matrix(1, 3),
                    matrix(2, 0), matrix(2, 1), matrix(2, 2), matrix(2, 3),
                    matrix(3, 0), matrix(3, 1), matrix(3, 2), matrix(3, 3));
            }

            static QMatrix3x3 toQMatrix3x3(const Eigen::Matrix3f &matrix)
            {
                QMatrix3x3 result;
                result(0, 0) = matrix(0, 0);
                result(0, 1) = matrix(0, 1);
                result(0, 2) = matrix(0, 2);
                result(1, 0) = matrix(1, 0);
                result(1, 1) = matrix(1, 1);
                result(1, 2) = matrix(1, 2);
                result(2, 0) = matrix(2, 0);
                result(2, 1) = matrix(2, 1);
                result(2, 2) = matrix(2, 2);
                return result;
            }

            void fitView()
            {
                Eigen::Vector3f min_pt = Eigen::Vector3f::Constant(std::numeric_limits<float>::infinity());
                Eigen::Vector3f max_pt = Eigen::Vector3f::Constant(-std::numeric_limits<float>::infinity());
                bool any = false;
                const auto expand = [&](const GlPoint &point)
                {
                    Eigen::Vector3f p(point.x, point.y, point.z);
                    min_pt = min_pt.cwiseMin(p);
                    max_pt = max_pt.cwiseMax(p);
                    any = true;
                };
                for (const auto &point : source_points_)
                {
                    expand(point);
                }
                for (const auto &point : target_points_)
                {
                    expand(point);
                }
                if (!any)
                {
                    return;
                }
                view_center_ = 0.5f * (min_pt + max_pt);
                const Eigen::Vector3f span = max_pt - min_pt;
                const float max_span = std::max(1e-3f, std::max(span.x(), span.z()));
                view_scale_ = std::max(1e-3f, std::min(
                                                  (width() - 84.0f) / std::max(1e-3f, span.x()),
                                                  (height() - 84.0f) / std::max(1e-3f, span.z())));
                if (!std::isfinite(view_scale_))
                {
                    view_scale_ = 80.0f / max_span;
                }
            }

            Eigen::Vector3f cameraRight() const { return view_rotation_.row(0).transpose(); }
            Eigen::Vector3f cameraUp() const { return view_rotation_.row(1).transpose(); }

            std::vector<GlPoint> source_points_;
            std::vector<GlPoint> target_points_;
            std::vector<QtViewer::MapMatch> matches_;
            QtViewer::AlignDebugPose pose_;
            QString title_;
            QString status_;
            QOpenGLShaderProgram point_program_;
            QOpenGLShaderProgram line_program_;
            QOpenGLBuffer cloud_buffer_;
            QOpenGLBuffer match_index_buffer_;
            int match_index_count_ = 0;
            QPointF last_mouse_pos_;
            Eigen::Vector3f view_center_ = Eigen::Vector3f::Zero();
            float view_scale_ = 1.0f;
            Eigen::Matrix3f view_rotation_ = Eigen::Matrix3f::Identity();
            bool user_view_changed_ = false;
        };

        class MapWidget : public QWidget
        {
        public:
            explicit MapWidget(QWidget *parent = nullptr)
                : QWidget(parent)
            {
                setMinimumSize(900, 640);
                setAutoFillBackground(true);
            }

            void setMap(MapState state)
            {
                bool shouldFit = false;
                {
                    QWriteLocker locker(&lock_);
                    if (state.align_debug_clouds)
                    {
                        state_.align_debug_clouds = true;
                        if (!state.align_source_points.empty() || !state.align_target_points.empty())
                        {
                            state_.align_source_points = std::move(state.align_source_points);
                            state_.align_target_points = std::move(state.align_target_points);
                        }
                        state_.lines = std::move(state.lines);
                        state_.align_pose = state.align_pose;
                        state_.title = std::move(state.title);
                        state_.status = std::move(state.status);
                    }
                    else
                    {
                        state_ = std::move(state);
                    }
                    shouldFit = !view_initialized_ || !user_view_changed_;
                }
                if (shouldFit)
                {
                    fitViewToMap();
                }
                update();
            }

            void postMap(MapState state)
            {
                QMetaObject::invokeMethod(this, [this, state = std::move(state)]() mutable
                                          { setMap(std::move(state)); }, Qt::QueuedConnection);
            }

        protected:
            void paintEvent(QPaintEvent *) override
            {
                QPainter painter(this);
                painter.fillRect(rect(), QColor(18, 20, 24));

                QReadLocker locker(&lock_);
                painter.setPen(QColor(160, 166, 176));
                const QString title = state_.title.isEmpty() ? QString("Incremental Map") : state_.title;
                const int point_count = state_.align_debug_clouds
                                            ? static_cast<int>(state_.align_source_points.size() + state_.align_target_points.size())
                                            : static_cast<int>(state_.points.size());
                painter.drawText(16, 24, title);
                painter.drawText(16, 44, QString("points: %1   cameras: %2   lines: %3").arg(point_count).arg(static_cast<int>(state_.cameras.size())).arg(static_cast<int>(state_.lines.size())));
                if (!state_.status.isEmpty())
                {
                    painter.setPen(QColor(214, 220, 230));
                    painter.drawText(16, 66, state_.status);
                }

                if (point_count == 0 && state_.cameras.empty())
                {
                    painter.setPen(QColor(120, 126, 136));
                    painter.drawText(rect(), Qt::AlignCenter, "Waiting for incremental map updates");
                    return;
                }

                painter.setPen(QColor(58, 64, 72));
                painter.drawLine(QPointF(42, height() * 0.5), QPointF(width() - 42, height() * 0.5));
                painter.drawLine(QPointF(width() * 0.5, 42), QPointF(width() * 0.5, height() - 42));

                painter.setRenderHint(QPainter::Antialiasing, true);
                for (const auto &line : state_.lines)
                {
                    if (!line.from.allFinite() || !line.to.allFinite())
                    {
                        continue;
                    }
                    Eigen::Vector3f from = line.from;
                    if (state_.align_debug_clouds)
                    {
                        const auto &pose = state_.align_pose;
                        from = pose.scale * (pose.R * from) + pose.t;
                    }
                    painter.setPen(QPen(QColor(line.r, line.g, line.b, 120), 1.0));
                    painter.drawLine(project(from), project(line.to));
                }

                QImage pointLayer(width(), height(), QImage::Format_ARGB32_Premultiplied);
                pointLayer.fill(Qt::transparent);
                const auto drawPoint = [&](const QtViewer::MapPoint &point, const Eigen::Vector3f &position)
                {
                    if (!position.allFinite())
                    {
                        return;
                    }
                    const QPointF p = project(position);
                    const int x = static_cast<int>(std::round(p.x()));
                    const int y = static_cast<int>(std::round(p.y()));
                    if (x < 0 || x >= pointLayer.width() || y < 0 || y >= pointLayer.height())
                    {
                        return;
                    }
                    const QRgb color = point.highlighted ? qRgba(255, 72, 72, 255) : qRgba(point.r, point.g, point.b, 220);
                    pointLayer.setPixel(x, y, color);
                    if (x + 1 < pointLayer.width())
                    {
                        pointLayer.setPixel(x + 1, y, color);
                    }
                    if (y + 1 < pointLayer.height())
                    {
                        pointLayer.setPixel(x, y + 1, color);
                    }
                    if (point.highlighted)
                    {
                        if (x > 0)
                        {
                            pointLayer.setPixel(x - 1, y, color);
                        }
                        if (y > 0)
                        {
                            pointLayer.setPixel(x, y - 1, color);
                        }
                        if (x + 2 < pointLayer.width())
                        {
                            pointLayer.setPixel(x + 2, y, color);
                        }
                        if (y + 2 < pointLayer.height())
                        {
                            pointLayer.setPixel(x, y + 2, color);
                        }
                    }
                };
                if (state_.align_debug_clouds)
                {
                    const auto &pose = state_.align_pose;
                    for (const auto &point : state_.align_source_points)
                    {
                        const Eigen::Vector3f position = pose.scale * (pose.R * point.position) + pose.t;
                        drawPoint(point, position);
                    }
                    for (const auto &point : state_.align_target_points)
                    {
                        drawPoint(point, point.position);
                    }
                }
                else
                {
                    for (const auto &point : state_.points)
                    {
                        drawPoint(point, point.position);
                    }
                }
                painter.drawImage(0, 0, pointLayer);

                for (const auto &camera : state_.cameras)
                {
                    if (!camera.center.allFinite())
                    {
                        continue;
                    }
                    const QPointF c = project(camera.center);
                    const Eigen::Vector3f tip3 = camera.center + camera.forward.normalized() * (18.0f / std::max(1e-3f, view_scale_));
                    const QPointF tip = project(tip3);
                    painter.setPen(QPen(camera.current ? QColor(255, 196, 65) : QColor(74, 156, 255), 2.0));
                    painter.setBrush(camera.current ? QColor(255, 196, 65) : QColor(74, 156, 255));
                    painter.drawEllipse(c, camera.current ? 5.0 : 3.5, camera.current ? 5.0 : 3.5);
                    painter.drawLine(c, tip);
                    painter.drawText(c + QPointF(6, -6), QString::number(camera.id));
                }
            }

            void mousePressEvent(QMouseEvent *event) override
            {
                last_mouse_pos_ = event->pos();
                if (event->button() == Qt::LeftButton || event->button() == Qt::RightButton)
                {
                    user_view_changed_ = true;
                }
            }

            void mouseMoveEvent(QMouseEvent *event) override
            {
                const QPointF delta = event->pos() - last_mouse_pos_;
                last_mouse_pos_ = event->pos();

                if (event->buttons() & Qt::LeftButton)
                {
                    const Eigen::Matrix3f ry = rotationAroundAxis(Eigen::Vector3f::UnitY(), static_cast<float>(delta.x()) * 0.01f);
                    const Eigen::Matrix3f rx = rotationAroundAxis(Eigen::Vector3f::UnitX(), static_cast<float>(delta.y()) * 0.01f);
                    view_rotation_ = rx * ry * view_rotation_;
                    orthonormalizeViewRotation();
                    update();
                    return;
                }
                if (event->buttons() & Qt::RightButton)
                {
                    panByScreenDelta(delta);
                    update();
                    return;
                }
            }

            void wheelEvent(QWheelEvent *event) override
            {
                const QPointF pos = event->pos();
                const Eigen::Vector3f before = unprojectToViewPlane(pos);
                const float steps = static_cast<float>(event->angleDelta().y()) / 120.0f;
                const float zoom = std::pow(1.18f, steps);
                view_scale_ = std::max(1e-3f, std::min(1e6f, view_scale_ * zoom));
                const Eigen::Vector3f after = unprojectToViewPlane(pos);
                view_center_ += before - after;
                user_view_changed_ = true;
                update();
            }

            void mouseDoubleClickEvent(QMouseEvent *event) override
            {
                view_center_ = unprojectToViewPlane(event->pos());
                user_view_changed_ = true;
                update();
            }

        private:
            Eigen::Matrix3f viewRotation() const
            {
                return view_rotation_;
            }

            static Eigen::Matrix3f rotationAroundAxis(const Eigen::Vector3f &axis, float angle)
            {
                const float c = std::cos(angle);
                const float s = std::sin(angle);
                const float oneMinusC = 1.0f - c;
                const Eigen::Vector3f a = axis.normalized();
                Eigen::Matrix3f R;
                R << c + a.x() * a.x() * oneMinusC,
                    a.x() * a.y() * oneMinusC - a.z() * s,
                    a.x() * a.z() * oneMinusC + a.y() * s,
                    a.y() * a.x() * oneMinusC + a.z() * s,
                    c + a.y() * a.y() * oneMinusC,
                    a.y() * a.z() * oneMinusC - a.x() * s,
                    a.z() * a.x() * oneMinusC - a.y() * s,
                    a.z() * a.y() * oneMinusC + a.x() * s,
                    c + a.z() * a.z() * oneMinusC;
                return R;
            }

            void orthonormalizeViewRotation()
            {
                Eigen::Vector3f x = view_rotation_.row(0).transpose().normalized();
                Eigen::Vector3f y = view_rotation_.row(1).transpose();
                y = (y - x * x.dot(y)).normalized();
                Eigen::Vector3f z = x.cross(y).normalized();
                view_rotation_.row(0) = x.transpose();
                view_rotation_.row(1) = y.transpose();
                view_rotation_.row(2) = z.transpose();
            }

            Eigen::Vector3f cameraRight() const
            {
                return viewRotation().transpose() * Eigen::Vector3f::UnitX();
            }

            Eigen::Vector3f cameraUp() const
            {
                return viewRotation().transpose() * Eigen::Vector3f::UnitY();
            }

            QPointF project(const Eigen::Vector3f &p) const
            {
                const Eigen::Vector3f centered = p - view_center_;
                const Eigen::Vector3f camera = viewRotation() * centered;
                const float perspective = perspectiveScale(camera.z());
                const float x = width() * 0.5f + camera.x() * view_scale_ * perspective;
                const float y = height() * 0.5f - camera.y() * view_scale_ * perspective;
                return QPointF(x, y);
            }

            float perspectiveScale(float z) const
            {
                const float denom = view_distance_ - z;
                if (denom <= 1e-3f)
                {
                    return 1.0f;
                }
                return view_distance_ / denom;
            }

            Eigen::Vector3f unprojectToViewPlane(const QPointF &screen) const
            {
                const Eigen::Vector3f camera(
                    static_cast<float>(screen.x() - width() * 0.5f) / std::max(1e-3f, view_scale_),
                    static_cast<float>(height() * 0.5f - screen.y()) / std::max(1e-3f, view_scale_),
                    0.0f);
                return view_center_ + viewRotation().transpose() * camera;
            }

            void panByScreenDelta(const QPointF &delta)
            {
                view_center_ +=
                    cameraRight() * (-static_cast<float>(delta.x()) / std::max(1e-3f, view_scale_)) +
                    cameraUp() * (static_cast<float>(delta.y()) / std::max(1e-3f, view_scale_));
            }

            bool computeBounds(Eigen::Vector3f &minPt, Eigen::Vector3f &maxPt) const
            {
                minPt = Eigen::Vector3f(1e30f, 1e30f, 1e30f);
                maxPt = Eigen::Vector3f(-1e30f, -1e30f, -1e30f);
                bool any = false;
                auto expand = [&](const Eigen::Vector3f &p)
                {
                    if (!p.allFinite())
                    {
                        return;
                    }
                    minPt = minPt.cwiseMin(p);
                    maxPt = maxPt.cwiseMax(p);
                    any = true;
                };
                QReadLocker locker(&lock_);
                if (state_.align_debug_clouds)
                {
                    const auto &pose = state_.align_pose;
                    for (const auto &point : state_.align_source_points)
                    {
                        expand(pose.scale * (pose.R * point.position) + pose.t);
                    }
                    for (const auto &point : state_.align_target_points)
                    {
                        expand(point.position);
                    }
                }
                else
                {
                    for (const auto &point : state_.points)
                    {
                        expand(point.position);
                    }
                }
                for (const auto &camera : state_.cameras)
                {
                    expand(camera.center);
                }
                for (const auto &line : state_.lines)
                {
                    expand(line.from);
                    expand(line.to);
                }
                return any;
            }

            void fitViewToMap()
            {
                Eigen::Vector3f minPt;
                Eigen::Vector3f maxPt;
                if (!computeBounds(minPt, maxPt))
                {
                    return;
                }
                const float spanX = std::max(1e-3f, maxPt.x() - minPt.x());
                const float spanZ = std::max(1e-3f, maxPt.z() - minPt.z());
                const float margin = 42.0f;
                const float sx = (width() - margin * 2.0f) / spanX;
                const float sy = (height() - margin * 2.0f) / spanZ;
                view_scale_ = std::max(1e-3f, std::min(sx, sy));
                const Eigen::Vector3f center = 0.5f * (minPt + maxPt);
                view_center_ = center;
                view_distance_ = std::max(1.0f, std::max(spanX, spanZ) * 2.5f);
                view_initialized_ = true;
            }

            void resizeEvent(QResizeEvent *) override
            {
                if (!user_view_changed_)
                {
                    fitViewToMap();
                }
            }

            mutable QReadWriteLock lock_;
            MapState state_;
            QPointF last_mouse_pos_;
            Eigen::Vector3f view_center_ = Eigen::Vector3f::Zero();
            float view_scale_ = 1.0f;
            Eigen::Matrix3f view_rotation_ = Eigen::Matrix3f::Identity();
            float view_distance_ = 10.0f;
            bool view_initialized_ = false;
            bool user_view_changed_ = false;
        };

        class TextureWidget : public QWidget
        {
        public:
            explicit TextureWidget(QWidget *parent = nullptr)
                : QWidget(parent)
            {
                setMinimumSize(320, 240);
                setAutoFillBackground(true);
            }

            void setMap(MapState state)
            {
                QWriteLocker locker(&lock_);
                state_ = std::move(state);
                texture_image_ = makeImage(state_.current_texture);
                update();
            }

            void postMap(MapState state)
            {
                QMetaObject::invokeMethod(this, [this, state = std::move(state)]() mutable
                                          { setMap(std::move(state)); }, Qt::QueuedConnection);
            }

        protected:
            void paintEvent(QPaintEvent *) override
            {
                QPainter painter(this);
                painter.fillRect(rect(), QColor(14, 15, 18));

                QReadLocker locker(&lock_);
                const auto &texture = state_.current_texture;
                painter.setPen(QColor(160, 166, 176));
                painter.drawText(14, 24, QString("texture frame: %1   features: %2").arg(texture.frame_id).arg(static_cast<int>(texture.features.size())));

                if (texture_image_.isNull())
                {
                    painter.setPen(QColor(120, 126, 136));
                    painter.drawText(rect(), Qt::AlignCenter, "No current texture");
                    return;
                }

                const QRectF image_rect = fitImageRect(texture_image_.size());
                painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
                painter.drawImage(image_rect, texture_image_);
                painter.setRenderHint(QPainter::Antialiasing, true);

                const float sx = static_cast<float>(image_rect.width()) / std::max(1, texture_image_.width());
                const float sy = static_cast<float>(image_rect.height()) / std::max(1, texture_image_.height());

                painter.setPen(QPen(QColor(65, 180, 255, 170), 1.2));
                painter.setBrush(Qt::NoBrush);
                for (const auto &feature : texture.features)
                {
                    if (feature.tracked)
                    {
                        continue;
                    }
                    const QPointF p(image_rect.left() + feature.x * sx, image_rect.top() + feature.y * sy);
                    painter.drawEllipse(p, 2.2, 2.2);
                }

                painter.setPen(QPen(QColor(255, 72, 72), 2.0));
                painter.setBrush(QColor(255, 72, 72, 190));
                for (const auto &feature : texture.features)
                {
                    if (!feature.tracked)
                    {
                        continue;
                    }
                    const QPointF p(image_rect.left() + feature.x * sx, image_rect.top() + feature.y * sy);
                    painter.drawEllipse(p, 4.0, 4.0);
                    painter.drawLine(p + QPointF(-6.0, 0.0), p + QPointF(6.0, 0.0));
                    painter.drawLine(p + QPointF(0.0, -6.0), p + QPointF(0.0, 6.0));
                }
            }

        private:
            static QImage makeImage(const QtViewer::CurrentTexture &texture)
            {
                if (texture.width <= 0 || texture.height <= 0 || texture.pixels.empty())
                {
                    return QImage();
                }
                const int channels = texture.channels;
                const int expected = texture.width * texture.height * channels;
                if ((channels != 1 && channels != 3) ||
                    expected <= 0 ||
                    static_cast<int>(texture.pixels.size()) < expected)
                {
                    return QImage();
                }

                if (channels == 1)
                {
                    QImage image(texture.pixels.data(),
                                 texture.width,
                                 texture.height,
                                 texture.width,
                                 QImage::Format_Grayscale8);
                    return image.copy();
                }

                QImage image(texture.pixels.data(),
                             texture.width,
                             texture.height,
                             texture.width * 3,
                             QImage::Format_RGB888);
                return image.rgbSwapped();
            }

            QRectF fitImageRect(const QSize &image_size) const
            {
                const QRectF available(12.0, 42.0, width() - 24.0, height() - 54.0);
                if (image_size.width() <= 0 || image_size.height() <= 0 ||
                    available.width() <= 0.0 || available.height() <= 0.0)
                {
                    return QRectF();
                }
                const double scale = std::min(
                    available.width() / static_cast<double>(image_size.width()),
                    available.height() / static_cast<double>(image_size.height()));
                const QSizeF size(image_size.width() * scale, image_size.height() * scale);
                return QRectF(
                    available.left() + (available.width() - size.width()) * 0.5,
                    available.top() + (available.height() - size.height()) * 0.5,
                    size.width(),
                    size.height());
            }

            mutable QReadWriteLock lock_;
            MapState state_;
            QImage texture_image_;
        };

        std::mutex g_mutex;
        std::thread g_thread;
        std::atomic<bool> g_running{false};
        QApplication *g_app = nullptr;
        MapWidget *g_widget = nullptr;
        AlignDebugGlWidget *g_align_debug_widget = nullptr;
        QStackedWidget *g_map_stack = nullptr;
        TextureWidget *g_texture_widget = nullptr;

        void signalAlignDebugRunRemaining()
        {
            {
                std::lock_guard<std::mutex> debug_guard(g_align_debug_mutex);
                g_align_debug_run_remaining = true;
                g_align_debug_command = AlignDebugCommand::RunRemaining;
            }
            g_align_debug_cv.notify_all();
        }

        void cleanupFinishedViewerThread()
        {
            if (g_thread.joinable() &&
                !g_running.load() &&
                g_thread.get_id() != std::this_thread::get_id())
            {
                g_thread.join();
            }
        }

        void requestViewerThreadStop()
        {
            QApplication *app = nullptr;
            {
                std::lock_guard<std::mutex> guard(g_mutex);
                app = g_app;
            }
            signalAlignDebugRunRemaining();
            if (app != nullptr)
            {
                QMetaObject::invokeMethod(app, &QApplication::quit, Qt::QueuedConnection);
            }
        }

        struct ViewerThreadGuard
        {
            ~ViewerThreadGuard()
            {
                requestViewerThreadStop();
                if (g_thread.joinable() &&
                    g_thread.get_id() != std::this_thread::get_id())
                {
                    g_thread.join();
                }
            }
        };

        ViewerThreadGuard g_viewer_thread_guard;

        QWidget *createAlignDebugControls(QWidget *parent)
        {
            auto *controls = new QWidget(parent);
            auto *layout = new QHBoxLayout(controls);
            layout->setContentsMargins(8, 6, 8, 6);
            layout->setSpacing(8);

            auto *show_solved = new QPushButton("Show Solved Pose", controls);
            auto *next_iteration = new QPushButton("Next Iteration", controls);
            auto *run_remaining = new QPushButton("Run Remaining", controls);
            show_solved->setMinimumHeight(30);
            next_iteration->setMinimumHeight(30);
            run_remaining->setMinimumHeight(30);
            layout->addWidget(show_solved);
            layout->addWidget(next_iteration);
            layout->addWidget(run_remaining);
            layout->addStretch(1);

            QObject::connect(show_solved, &QPushButton::clicked, []
                             {
                {
                    std::lock_guard<std::mutex> guard(g_align_debug_mutex);
                    g_align_debug_command = AlignDebugCommand::ShowSolved;
                }
                g_align_debug_cv.notify_all(); });
            QObject::connect(next_iteration, &QPushButton::clicked, []
                             {
                {
                    std::lock_guard<std::mutex> guard(g_align_debug_mutex);
                    g_align_debug_command = AlignDebugCommand::NextIteration;
                }
                g_align_debug_cv.notify_all(); });
            QObject::connect(run_remaining, &QPushButton::clicked, []
                             { signalAlignDebugRunRemaining(); });
            return controls;
        }
    }

    bool QtViewer::startAsync()
    {
        cleanupFinishedViewerThread();
        {
            std::lock_guard<std::mutex> guard(g_mutex);
            if (g_running.load())
            {
                return true;
            }

            g_running = true;
            g_thread = std::thread([]
                                   {
            int argc = 1;
            char appName[] = "sparse_reconstruction_viewer";
            char* argv[] = { appName, nullptr };
            QApplication app(argc, argv);

            QMainWindow window;
            auto* central = new QWidget(&window);
            auto* layout = new QVBoxLayout(central);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->setSpacing(0);
            auto* splitter = new QSplitter(central);
            auto* map_stack = new QStackedWidget(splitter);
            auto* widget = new MapWidget(map_stack);
            auto* align_debug_widget = new AlignDebugGlWidget(map_stack);
            map_stack->addWidget(widget);
            map_stack->addWidget(align_debug_widget);
            auto* texture_widget = new TextureWidget(splitter);
            splitter->addWidget(map_stack);
            splitter->addWidget(texture_widget);
            splitter->setStretchFactor(0, 3);
            splitter->setStretchFactor(1, 2);
            layout->addWidget(splitter, 1);
            layout->addWidget(createAlignDebugControls(central), 0);
            window.setWindowTitle("Incremental Map Viewer");
            window.setCentralWidget(central);
            window.resize(1420, 780);

            {
                std::lock_guard<std::mutex> guard(g_mutex);
                g_app = &app;
                g_widget = widget;
                g_align_debug_widget = align_debug_widget;
                g_map_stack = map_stack;
                g_texture_widget = texture_widget;
            }

            window.show();
            app.exec();

            {
                std::lock_guard<std::mutex> guard(g_mutex);
                g_widget = nullptr;
                g_align_debug_widget = nullptr;
                g_map_stack = nullptr;
                g_texture_widget = nullptr;
                g_app = nullptr;
                g_running = false;
            }
            signalAlignDebugRunRemaining(); });
        }
        for (int i = 0; i < 200; ++i)
        {
            {
                std::lock_guard<std::mutex> guard(g_mutex);
                if (g_widget != nullptr && g_align_debug_widget != nullptr && g_texture_widget != nullptr)
                {
                    return true;
                }
                if (!g_running.load())
                {
                    return false;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return true;
    }

    void QtViewer::updateMap(std::vector<MapPoint> points, std::vector<CameraPose> cameras)
    {
        updateMap(std::move(points), std::move(cameras), CurrentTexture());
    }

    void QtViewer::updateMap(std::vector<MapPoint> points,
                             std::vector<CameraPose> cameras,
                             std::vector<MapLine> lines)
    {
        updateMap(std::move(points), std::move(cameras), std::move(lines), CurrentTexture());
    }

    void QtViewer::updateMap(std::vector<MapPoint> points,
                             std::vector<CameraPose> cameras,
                             CurrentTexture current_texture)
    {
        updateMap(std::move(points), std::move(cameras), std::vector<MapLine>(), std::move(current_texture));
    }

    void QtViewer::updateMap(std::vector<MapPoint> points,
                             std::vector<CameraPose> cameras,
                             std::vector<MapLine> lines,
                             CurrentTexture current_texture)
    {
        if (!g_running.load())
        {
            return;
        }

        MapState state;
        state.points = std::move(points);
        state.cameras = std::move(cameras);
        state.lines = std::move(lines);
        state.current_texture = std::move(current_texture);

        {
            std::lock_guard<std::mutex> debug_guard(g_align_debug_mutex);
            if (g_align_debug_enabled)
            {
                state.title = g_align_debug_title.isEmpty()
                                  ? QString::fromLocal8Bit("PointAlign Debug")
                                  : g_align_debug_title;
                state.status = g_align_debug_status;
            }
        }

        std::lock_guard<std::mutex> guard(g_mutex);
        if (g_widget == nullptr || g_texture_widget == nullptr)
        {
            return;
        }

        MapState texture_state = state;
        if (g_map_stack != nullptr)
        {
            QMetaObject::invokeMethod(g_map_stack, [stack = g_map_stack]
                                      { stack->setCurrentIndex(0); }, Qt::QueuedConnection);
        }
        g_widget->postMap(std::move(state));
        g_texture_widget->postMap(std::move(texture_state));
    }

    void QtViewer::setAlignDebugMode(bool enabled, const char *title, const char *status)
    {
        std::lock_guard<std::mutex> guard(g_align_debug_mutex);
        g_align_debug_enabled = enabled;
        g_align_debug_command = AlignDebugCommand::None;
        g_align_debug_title = title != nullptr ? QString::fromLocal8Bit(title) : QString();
        g_align_debug_status = status != nullptr ? QString::fromLocal8Bit(status) : QString();
    }

    void QtViewer::setAlignDebugClouds(std::vector<MapPoint> source_points,
                                       std::vector<MapPoint> target_points)
    {
        if (!g_running.load())
        {
            return;
        }

        MapState state;
        state.align_debug_clouds = true;
        state.align_source_points = std::move(source_points);
        state.align_target_points = std::move(target_points);

        {
            std::lock_guard<std::mutex> debug_guard(g_align_debug_mutex);
            g_align_debug_run_remaining = false;
            g_align_debug_command = AlignDebugCommand::None;
            state.title = g_align_debug_title.isEmpty()
                              ? QString::fromLocal8Bit("PointAlign Debug")
                              : g_align_debug_title;
            state.status = g_align_debug_status;
        }

        std::lock_guard<std::mutex> guard(g_mutex);
        if (g_align_debug_widget == nullptr)
        {
            return;
        }
        if (g_map_stack != nullptr)
        {
            QMetaObject::invokeMethod(g_map_stack, [stack = g_map_stack]
                                      { stack->setCurrentIndex(1); }, Qt::QueuedConnection);
        }
        g_align_debug_widget->setDebugClouds(
            std::move(state.align_source_points),
            std::move(state.align_target_points));
    }

    void QtViewer::updateAlignDebugIteration(AlignDebugPose pose,
                                             std::vector<MapMatch> matches,
                                             const char *title,
                                             const char *status)
    {
        if (!g_running.load())
        {
            return;
        }

        MapState state;
        state.align_debug_clouds = true;
        state.align_pose = pose;

        {
            std::lock_guard<std::mutex> debug_guard(g_align_debug_mutex);
            if (title != nullptr)
            {
                g_align_debug_title = QString::fromLocal8Bit(title);
            }
            if (status != nullptr)
            {
                g_align_debug_status = QString::fromLocal8Bit(status);
            }
            state.title = g_align_debug_title.isEmpty()
                              ? QString::fromLocal8Bit("PointAlign Debug")
                              : g_align_debug_title;
            state.status = g_align_debug_status;
        }

        std::lock_guard<std::mutex> guard(g_mutex);
        if (g_align_debug_widget == nullptr)
        {
            return;
        }
        if (g_map_stack != nullptr)
        {
            QMetaObject::invokeMethod(g_map_stack, [stack = g_map_stack]
                                      { stack->setCurrentIndex(1); }, Qt::QueuedConnection);
        }
        g_align_debug_widget->updateDebugIteration(
            pose,
            std::move(matches),
            state.title,
            state.status);
    }

    void QtViewer::waitForAlignDebugShowSolved()
    {
        std::unique_lock<std::mutex> lock(g_align_debug_mutex);
        g_align_debug_cv.wait(lock, []
                              { return !g_running.load() ||
                                       g_align_debug_command == AlignDebugCommand::ShowSolved ||
                                       g_align_debug_command == AlignDebugCommand::NextIteration ||
                                       g_align_debug_command == AlignDebugCommand::RunRemaining; });
        if (g_align_debug_command == AlignDebugCommand::ShowSolved)
        {
            g_align_debug_command = AlignDebugCommand::None;
        }
    }

    void QtViewer::waitForAlignDebugNextIteration()
    {
        std::unique_lock<std::mutex> lock(g_align_debug_mutex);
        g_align_debug_cv.wait(lock, []
                              { return !g_running.load() ||
                                       g_align_debug_command == AlignDebugCommand::NextIteration ||
                                       g_align_debug_command == AlignDebugCommand::RunRemaining; });
        if (g_align_debug_command == AlignDebugCommand::NextIteration)
        {
            g_align_debug_command = AlignDebugCommand::None;
        }
    }

    bool QtViewer::isAlignDebugRunRemainingRequested()
    {
        std::lock_guard<std::mutex> guard(g_align_debug_mutex);
        return g_align_debug_run_remaining ||
               g_align_debug_command == AlignDebugCommand::RunRemaining ||
               !g_running.load();
    }

    void QtViewer::stop()
    {
        requestViewerThreadStop();
        if (g_thread.joinable())
        {
            g_thread.join();
        }
    }

    void QtViewer::waitUntilClosed()
    {
        if (g_thread.joinable())
        {
            g_thread.join();
        }
    }

    bool QtViewer::isRunning()
    {
        cleanupFinishedViewerThread();
        return g_running.load();
    }

}

#else

#include <iostream>

namespace VIEWER_LYJ
{
    bool QtViewer::startAsync()
    {
        return false;
    }

    void QtViewer::updateMap(std::vector<MapPoint>, std::vector<CameraPose>)
    {
    }

    void QtViewer::updateMap(std::vector<MapPoint>, std::vector<CameraPose>, std::vector<MapLine>)
    {
    }

    void QtViewer::updateMap(std::vector<MapPoint>, std::vector<CameraPose>, CurrentTexture)
    {
    }

    void QtViewer::updateMap(std::vector<MapPoint>, std::vector<CameraPose>, std::vector<MapLine>, CurrentTexture)
    {
    }

    void QtViewer::setAlignDebugMode(bool, const char *, const char *)
    {
    }

    void QtViewer::setAlignDebugClouds(std::vector<MapPoint>, std::vector<MapPoint>)
    {
    }

    void QtViewer::updateAlignDebugIteration(AlignDebugPose, std::vector<MapMatch>, const char *, const char *)
    {
    }

    void QtViewer::waitForAlignDebugShowSolved()
    {
    }

    void QtViewer::waitForAlignDebugNextIteration()
    {
    }

    bool QtViewer::isAlignDebugRunRemainingRequested()
    {
        return true;
    }

    void QtViewer::stop()
    {
    }

    void QtViewer::waitUntilClosed()
    {
    }

    bool QtViewer::isRunning()
    {
        return false;
    }

}

#endif
