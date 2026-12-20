#pragma once

#include <QImage>
#include <QWidget>

#include <vector>

#include "pipeline/FastSfmPipeline.h"
#include "UiUtils.h"

class QComboBox;
class QLabel;
class QSpinBox;

namespace FASTSFM_UI
{
    class FeatureCanvas : public QWidget
    {
    public:
        explicit FeatureCanvas(QWidget *parent = nullptr);

        void setFrame(const FASTSFM_LYJ::FeatureFrameRecord *frame, const QImage &image, int pointSize);
        void clear();

        QSize sizeHint() const override { return QSize(960, 620); }

    protected:
        void paintEvent(QPaintEvent *event) override;

    private:
        FASTSFM_LYJ::FeatureFrameRecord frame_;
        bool has_frame_ = false;
        QImage image_;
        int point_size_ = 2;
    };

    class FeatureView : public QWidget
    {
        Q_OBJECT

    public:
        explicit FeatureView(ImageProvider *provider, QWidget *parent = nullptr);

        void setDatasetDir(const QString &dir);
        void setFrames(std::vector<FASTSFM_LYJ::FeatureFrameRecord> frames);
        void clear();
        bool hasFrames() const { return !frames_.empty(); }

    signals:
        void frameActivated(int frameId);

    private slots:
        void onFrameIndexChanged(int index);
        void onPointSizeChanged(int value);

    private:
        void updateFrame();
        void rebuildFrameCombo();

        ImageProvider *provider_ = nullptr;
        std::vector<FASTSFM_LYJ::FeatureFrameRecord> frames_;
        QComboBox *frame_combo_ = nullptr;
        QSpinBox *point_size_ = nullptr;
        QLabel *info_label_ = nullptr;
        FeatureCanvas *canvas_ = nullptr;
        int current_frame_ = 0;
    };
}
