#pragma once

#include <Eigen/Core>
#include <Eigen/Geometry>

#include <QPoint>
#include <QPointF>
#include <QString>
#include <QWidget>

#include <vector>
#include <utility>

class QCheckBox;
class QComboBox;
class QLabel;
class QSpinBox;

namespace FASTSFM_UI
{
    struct MapCameraPose
    {
        int id = 0;
        int group = 0;
        Eigen::Matrix3d R = Eigen::Matrix3d::Identity();
        Eigen::Vector3d t = Eigen::Vector3d::Zero();
    };

    class MapCanvas : public QWidget
    {
    public:
        explicit MapCanvas(QWidget *parent = nullptr);

        void setScene(std::vector<MapCameraPose> cameras,
                      std::vector<Eigen::Vector3f> points,
                      std::vector<Eigen::Vector3f> prior_centers,
                      bool show_cameras,
                      bool show_trajectory,
                      bool show_prior,
                      bool show_points,
                      int point_size,
                      const QString &caption,
                      bool auto_fit = true);
        void clear();
        void fitView();
        void setDisplayOptions(bool show_cameras,
                               bool show_trajectory,
                               bool show_prior,
                               bool show_points,
                               int point_size);
        void setPairLinks(std::vector<std::pair<int, int>> links, bool show);

        QSize sizeHint() const override { return QSize(960, 640); }

    protected:
        void paintEvent(QPaintEvent *event) override;
        void mousePressEvent(QMouseEvent *event) override;
        void mouseMoveEvent(QMouseEvent *event) override;
        void mouseReleaseEvent(QMouseEvent *event) override;
        void wheelEvent(QWheelEvent *event) override;
        void mouseDoubleClickEvent(QMouseEvent *event) override;

    private:
        void computeBasis(Eigen::Vector3d &right,
                          Eigen::Vector3d &up,
                          Eigen::Vector3d &forward) const;
        QPointF project(const Eigen::Vector3d &point,
                        const Eigen::Vector3d &eye,
                        const Eigen::Vector3d &right,
                        const Eigen::Vector3d &up,
                        const Eigen::Vector3d &forward,
                        double focal) const;

        std::vector<MapCameraPose> cameras_;
        std::vector<Eigen::Vector3f> points_;
        std::vector<Eigen::Vector3f> prior_centers_;
        bool show_cameras_ = true;
        bool show_trajectory_ = true;
        bool show_prior_ = true;
        bool show_points_ = true;
        bool show_pair_links_ = true;
        std::vector<std::pair<int, int>> pair_links_;
        int point_size_ = 1;
        QString caption_;

        Eigen::Vector3d target_ = Eigen::Vector3d::Zero();
        double scene_radius_ = 1.0;
        double yaw_ = 0.65;
        double pitch_ = -0.38;
        double zoom_ = 1.0;
        bool dragging_ = false;
        bool panning_ = false;
        QPoint last_drag_;
    };

    class MapView : public QWidget
    {
        Q_OBJECT

    public:
        explicit MapView(QWidget *parent = nullptr);

        void setContext(const QString &dataset_dir, const QString &output_dir);
        void setPreferredStage(int stage);
        void refresh();
        void clear();

    private slots:
        void onDisplayOptionChanged();
        void onPoseSelectionChanged();
        void onPointSourceChanged(int index);

    private:
        void reloadScene();

        QString dataset_dir_;
        QString output_dir_;
        QCheckBox *pose_checks_[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
        QComboBox *point_combo_ = nullptr;
        QCheckBox *show_cameras_ = nullptr;
        QCheckBox *show_trajectory_ = nullptr;
        QCheckBox *show_prior_ = nullptr;
        QCheckBox *show_points_ = nullptr;
        QCheckBox *show_pairs_ = nullptr;
        std::vector<std::pair<int, int>> pair_links_;
        QSpinBox *point_size_ = nullptr;
        QLabel *info_label_ = nullptr;
        MapCanvas *canvas_ = nullptr;
    };
}
