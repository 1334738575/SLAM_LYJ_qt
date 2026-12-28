#pragma once

#include <QImage>
#include <QString>
#include <QWidget>

#include <vector>

#include "pipeline/FastSfmPipeline.h"
#include "UiUtils.h"

class QComboBox;
class QLabel;
class QSpinBox;

namespace FASTSFM_UI
{
    class MatchCanvas : public QWidget
    {
    public:
        explicit MatchCanvas(QWidget *parent = nullptr);

        void setPair(const FASTSFM_LYJ::FeatureFrameRecord *frame1,
                     const FASTSFM_LYJ::FeatureFrameRecord *frame2,
                     const QImage &image1,
                     const QImage &image2,
                     const FASTSFM_LYJ::MatchPairRecord &pair,
                     const QString &source_label,
                     int max_lines);
        void setHint(const QString &hint);
        void clear();

        QSize sizeHint() const override { return QSize(1040, 640); }

    protected:
        void paintEvent(QPaintEvent *event) override;

    private:
        QRectF fitRect(const QRectF &area, const QSize &size) const;

        bool has_pair_ = false;
        FASTSFM_LYJ::FeatureFrameRecord frame1_;
        FASTSFM_LYJ::FeatureFrameRecord frame2_;
        QImage image1_;
        QImage image2_;
        FASTSFM_LYJ::MatchPairRecord pair_;
        QString source_label_;
        QString hint_ = QStringLiteral("特征匹配完成后，在这里查看匹配示意图");
        int max_lines_ = 300;
    };

    class MatchView : public QWidget
    {
        Q_OBJECT

    public:
        explicit MatchView(ImageProvider *provider, QWidget *parent = nullptr);

        void setDatasetDir(const QString &dir);
        void setFeatures(std::vector<FASTSFM_LYJ::FeatureFrameRecord> features);
        void setEpipolar(const FASTSFM_LYJ::EpipolarFileRecord &record);
        void setRawMatches(const FASTSFM_LYJ::MatchFileRecord &record);
        void clear();

    private slots:
        void onSourceChanged(int index);
        void onFrameSpinChanged(int value);
        void onMaxLinesChanged(int value);

    private:
        void rebuildSourceCombo();
        void rebuildPairCombo();
        void updatePair();
        const FASTSFM_LYJ::FeatureFrameRecord *findFrame(int id) const;
        const std::vector<FASTSFM_LYJ::MatchPairRecord> &currentPairs() const;

        ImageProvider *provider_ = nullptr;
        std::vector<FASTSFM_LYJ::FeatureFrameRecord> features_;
        FASTSFM_LYJ::EpipolarFileRecord epipolar_;
        FASTSFM_LYJ::MatchFileRecord raw_matches_;
        QComboBox *source_combo_ = nullptr;
        QSpinBox *frame1_spin_ = nullptr;
        QSpinBox *frame2_spin_ = nullptr;
        QSpinBox *max_lines_ = nullptr;
        QLabel *info_label_ = nullptr;
        MatchCanvas *canvas_ = nullptr;
        int current_source_ = 0;
    };
}
