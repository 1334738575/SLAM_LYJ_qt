#pragma once

#include <QColor>
#include <QImage>
#include <QString>
#include <QHash>
#include <QList>

#include <opencv2/core.hpp>

class QApplication;

namespace FASTSFM_UI
{
    // Dark engineering-tool palette shared by all widgets.
    void applyDarkTheme(QApplication &app);

    QString stageLabel(int index);
    QString stageShortDescription(int index);
    QString stageDetailedDescription(int index);
    QString stageOutputFile(int index);

    // Translates the pipeline's ASCII metric keys into the Chinese labels
    // displayed by the stage table.
    QString localizeMetrics(const QString &metrics);

    QString formatDuration(double milliseconds);
    QString formatCount(qint64 value);

    // Multi-fisheye datasets (mainMultiFish.cpp layout) store calibration in
    // cams/, images in images/cam0|cam1 and prior poses in Tcws/. The sparse
    // pipeline consumes a flat frame layout, so the UI converts such a dataset
    // into output/.fisheye_flat (hard links where possible) before running.
    bool isMultiFisheyeDataset(const QString &datasetDir);
    QString effectiveDatasetDir(const QString &datasetDir, const QString &outputDir);
    bool prepareMultiFisheyeDataset(const QString &datasetDir,
                                    const QString &outputDir,
                                    int maxFrames,
                                    QString &flatDir,
                                    QString *error,
                                    int *frameCount = nullptr);

    QImage matToQImage(const cv::Mat &mat);

    // Loads dataset images on demand and keeps a small LRU cache. The pipeline
    // works on half-resolution frames, so the provider resizes to the feature
    // frame size when it is known.
    class ImageProvider
    {
    public:
        void setDatasetDir(const QString &dir);
        void setCameraMode(int mode); // 0 both, 1 cam0 only, 2 cam1 only
        QString datasetDir() const { return dataset_dir_; }
        QImage image(int frameId, int targetWidth = 0, int targetHeight = 0);
        void clear();

    private:
        void evictIfNeeded();

        QString dataset_dir_;
        int camera_mode_ = 0;
        QHash<int, QImage> cache_;
        QList<int> order_;
        int max_entries_ = 8;
    };
}
