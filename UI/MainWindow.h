#pragma once

#include <QMainWindow>
#include <QElapsedTimer>
#include <QString>
#include <QVector>

#include <vector>

#include "pipeline/FastSfmPipeline.h"
#include "UiUtils.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTabWidget;

namespace FASTSFM_UI
{
    class FeatureView;
    class MapView;
    class MatchView;
    class PairMatrixView;
    class PipelineWorker;
    struct PipelineRunConfig;

    class MainWindow : public QMainWindow
    {
        Q_OBJECT

    public:
        explicit MainWindow(QWidget *parent = nullptr);
        ~MainWindow() override;

        void setDatasetDir(const QString &dir);
        void setOutputDir(const QString &dir);
        QString datasetDir() const;
        QString outputDir() const;

        // Loads every artifact available in the output directory without
        // running the pipeline. Returns true when at least one artifact exists.
        bool openArtifacts(const QString &outputDir, const QString &datasetDir = QString());

        void setActiveTab(int index);
        int tabCount() const;
        bool saveScreenshot(const QString &path, int tabIndex);

        // Headless helpers used by smoke tests and scripted runs.
        void setMaxImages(int value);
        void setUseMesh(bool enabled);
        void startAllStagesForTest();

    signals:
        void runCompleted(bool ok);
        void closeRequested();

    protected:
        void closeEvent(QCloseEvent *event) override;

    private slots:
        void browseDatasetDir();
        void browseOutputDir();
        void browseVocabulary();

        void runSelectedStage();
        void runFromSelectedStage();
        void runAllStages();
        void stopRun();
        void resetStages();

        void refreshArtifacts();
        void clearLog();
        void saveLogToFile();

        void onStageStarted(int index);
        void onStageProgress(int index, int percent, const QString &message);
        void onStageFinished(int index,
                             bool ok,
                             const QString &message,
                             const QString &metrics,
                             double elapsedMs);
        void onRunFinished(bool allOk, const QString &message);
        void onMultiFishFinished(bool ok);
        void onLogLine(const QString &line);

    private:
        void buildUi();
        QWidget *buildLeftPanel();
        QWidget *buildLogPanel();
        void buildTabs();
        PipelineRunConfig collectConfig() const;
        void startRun(const QVector<int> &stages);
        void setUiRunning(bool running);
        void setStageStatus(int index,
                            const QString &status,
                            const QColor &color,
                            const QString &duration = QString(),
                            const QString &metrics = QString(),
                            const QString &tooltip = QString());
        void resetStageTable();
        int selectedStage() const;
        void appendLog(const QString &line);
        void refreshAfterStage(int stage, bool ok);
        void refreshFeatures();
        void refreshPairs();
        void refreshMatches();
        void refreshMap(int stage_hint);
        void updateArtifactStageStatuses();
        void updateMultiCameraOption();
        void updateFeatureOptions();
        void startMultiFishRun(const PipelineRunConfig &config);
        class MultiFishWorker *multi_fish_worker_ = nullptr;
        void loadSettings();
        void saveSettings();
        void updateStatusText(const QString &message);

        PipelineWorker *worker_ = nullptr;
        ImageProvider image_provider_;

        QLineEdit *dataset_edit_ = nullptr;
        QLineEdit *output_edit_ = nullptr;
        QLineEdit *vocabulary_edit_ = nullptr;
        QComboBox *feature_combo_ = nullptr;
        QComboBox *descriptor_combo_ = nullptr;
        QComboBox *camera_combo_ = nullptr;
        QComboBox *camera_mode_combo_ = nullptr;
        QSpinBox *reconstruction_frames_ = nullptr;
        QSpinBox *sequence_window_ = nullptr;
        QCheckBox *sequence_only_ = nullptr;
        QCheckBox *use_mesh_ = nullptr;
        QCheckBox *fix_rig_ = nullptr;
        QCheckBox *optimize_rig_ = nullptr;
        QCheckBox *edge_features_ = nullptr;
        QCheckBox *fastmap_ = nullptr;
        QSpinBox *rotation_iterations_ = nullptr;
        QSpinBox *translation_iterations_ = nullptr;
        QSpinBox *ba_iterations_ = nullptr;
        QSpinBox *ai_max_points_ = nullptr;
        QCheckBox *ai_guided_ = nullptr;
        QCheckBox *fast_long_tracks_ = nullptr;
        QCheckBox *prior_pose_init_ = nullptr;
        QCheckBox *texture_mesh_align_ = nullptr;
        QCheckBox *reuse_stage_cache_ = nullptr;

        QTableWidget *stage_table_ = nullptr;
        QProgressBar *progress_bar_ = nullptr;
        QPushButton *run_selected_ = nullptr;
        QPushButton *run_from_selected_ = nullptr;
        QPushButton *run_all_ = nullptr;
        QPushButton *stop_button_ = nullptr;
        QPushButton *reset_button_ = nullptr;
        QPushButton *texture_preview_ = nullptr;

        QTabWidget *tabs_ = nullptr;
        MapView *map_view_ = nullptr;
        FeatureView *feature_view_ = nullptr;
        MatchView *match_view_ = nullptr;
        PairMatrixView *pair_matrix_view_ = nullptr;

        QPlainTextEdit *log_view_ = nullptr;
        QLabel *status_label_ = nullptr;
        QLabel *output_status_label_ = nullptr;

        QString current_dataset_dir_;
        QString current_output_dir_;
        std::vector<QString> stage_metrics_;
        QVector<bool> stage_completed_;
        QElapsedTimer stage_timers_[8];
        int last_completed_stage_ = -1;
        bool running_ = false;
    };
}
