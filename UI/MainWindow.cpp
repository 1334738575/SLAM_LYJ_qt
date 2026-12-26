#include "MainWindow.h"
#include "OpenGLs/FisheyeTextureWindow.h"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColor>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHash>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QTableWidget>
#include <QTabWidget>
#include <QtEndian>
#include <QTextCursor>
#include <QTextStream>
#include <QTime>
#include <QToolBar>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdio>

#include "FeatureView.h"
#include "MapView.h"
#include "MatchView.h"
#include "PairMatrixView.h"
#include "PipelineWorker.h"
#include "MultiFishWorker.h"

namespace FASTSFM_UI
{
    namespace
    {
        const QColor kIdleColor(122, 133, 154);
        const QColor kRunningColor(78, 161, 255);
        const QColor kOkColor(98, 201, 138);
        const QColor kFailColor(239, 118, 118);
        const QColor kWaitingColor(206, 168, 84);

        QString normalizedDir(QString dir)
        {
            dir = dir.trimmed();
            if (!dir.isEmpty() && !dir.endsWith(QLatin1Char('/')) && !dir.endsWith(QLatin1Char('\\')))
                dir += QLatin1Char('/');
            return dir;
        }

        QHash<QString, QString> splitMetrics(const QString &metrics)
        {
            QHash<QString, QString> values;
            const QStringList tokens = metrics.split(QStringLiteral("  "), Qt::SkipEmptyParts);
            for (const QString &token : tokens)
            {
                const int separator = token.indexOf(QLatin1Char('='));
                if (separator > 0)
                    values.insert(token.left(separator), token.mid(separator + 1));
            }
            return values;
        }

        QString compactStageMetrics(int stage, const QString &metrics)
        {
            const QHash<QString, QString> values = splitMetrics(metrics);
            auto raw = [&values](const char *key) {
                return values.value(QString::fromLatin1(key), QStringLiteral("-"));
            };
            auto count = [&raw](const char *key) {
                bool ok = false;
                const qlonglong value = raw(key).toLongLong(&ok);
                return ok ? QLocale().toString(value) : raw(key);
            };
            switch (stage)
            {
            case 0:
                return QStringLiteral("特征 %1").arg(count("features"));
            case 1:
                return QStringLiteral("帧对 %1").arg(count("pairs"));
            case 2:
                return QStringLiteral("匹配 %1").arg(count("inlier_matches"));
            case 3:
            case 4:
                return QStringLiteral("注册 %1").arg(count("registered"));
            case 5:
                return QStringLiteral("因子 %1").arg(count("translation_factors"));
            case 6:
                return QStringLiteral("地图点 %1").arg(count("landmarks"));
            case 7:
                return QStringLiteral("地图点 %1").arg(count("points"));
            default:
                return localizeMetrics(metrics);
            }
        }
    }

    MainWindow::MainWindow(QWidget *parent)
        : QMainWindow(parent)
    {
        setWindowTitle(QStringLiteral("FastSFM Studio  ·  稀疏重建流程"));
        resize(1600, 1000);
        setMinimumSize(1180, 760);

        worker_ = new PipelineWorker(this);
        connect(worker_, &PipelineWorker::stageStarted,
                this, &MainWindow::onStageStarted, Qt::QueuedConnection);
        connect(worker_, &PipelineWorker::stageProgress,
                this, &MainWindow::onStageProgress, Qt::QueuedConnection);
        connect(worker_, &PipelineWorker::stageFinished,
                this, &MainWindow::onStageFinished, Qt::QueuedConnection);
        connect(worker_, &PipelineWorker::logLine,
                this, &MainWindow::onLogLine, Qt::QueuedConnection);
        connect(worker_, &PipelineWorker::runFinished,
                this, &MainWindow::onRunFinished, Qt::QueuedConnection);

        multi_fish_worker_ = new MultiFishWorker(this);
        connect(multi_fish_worker_, &MultiFishWorker::stageStarted,
                this, &MainWindow::onStageStarted, Qt::QueuedConnection);
        connect(multi_fish_worker_, &MultiFishWorker::stageFinished,
                this, [this](int index, bool ok, const QString &message) {
                    onStageFinished(index, ok, message, QString(), 0.0);
                }, Qt::QueuedConnection);
        connect(multi_fish_worker_, &MultiFishWorker::logLine,
                this, &MainWindow::onLogLine, Qt::QueuedConnection);
        connect(multi_fish_worker_, &MultiFishWorker::runFinished,
                this, &MainWindow::onMultiFishFinished, Qt::QueuedConnection);

        buildUi();
        loadSettings();
        connect(feature_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, &MainWindow::updateFeatureOptions);
        updateFeatureOptions();
        resetStageTable();
        current_dataset_dir_ = dataset_edit_->text().trimmed();
        current_output_dir_ = output_edit_->text().trimmed();
        image_provider_.setDatasetDir(current_dataset_dir_);
        feature_view_->setDatasetDir(dataset_edit_->text().trimmed());
        match_view_->setDatasetDir(dataset_edit_->text().trimmed());
        updateStatusText(QStringLiteral("就绪"));
        appendLog(QStringLiteral("FastSFM Studio 已启动。选择数据目录与输出目录后，可逐阶段运行重建流程。"));
    }

    MainWindow::~MainWindow() = default;

    void MainWindow::buildUi()
    {
        auto *toolbar = addToolBar(QStringLiteral("主工具栏"));
        toolbar->setObjectName(QStringLiteral("mainToolBar"));
        toolbar->setMovable(false);
        QAction *open_dataset = toolbar->addAction(QStringLiteral("打开数据目录"));
        QAction *open_output = toolbar->addAction(QStringLiteral("打开输出目录"));
        toolbar->addSeparator();
        QAction *refresh = toolbar->addAction(QStringLiteral("刷新结果"));
        toolbar->addSeparator();
        QAction *run_all = toolbar->addAction(QStringLiteral("运行全部阶段"));
        QAction *stop = toolbar->addAction(QStringLiteral("停止"));
        connect(open_dataset, &QAction::triggered, this, &MainWindow::browseDatasetDir);
        connect(open_output, &QAction::triggered, this, &MainWindow::browseOutputDir);
        connect(refresh, &QAction::triggered, this, &MainWindow::refreshArtifacts);
        connect(run_all, &QAction::triggered, this, &MainWindow::runAllStages);
        connect(stop, &QAction::triggered, this, &MainWindow::stopRun);

        auto *splitter = new QSplitter(Qt::Horizontal, this);
        splitter->setChildrenCollapsible(false);
        splitter->addWidget(buildLeftPanel());

        auto *right = new QWidget(splitter);
        auto *right_layout = new QVBoxLayout(right);
        right_layout->setContentsMargins(0, 0, 0, 0);
        right_layout->setSpacing(0);
        tabs_ = new QTabWidget(right);
        buildTabs();
        right_layout->addWidget(tabs_, 1);
        splitter->addWidget(right);
        splitter->setStretchFactor(0, 0);
        splitter->setStretchFactor(1, 1);
        splitter->setSizes({450, 1150});
        setCentralWidget(splitter);

        auto *dock = new QDockWidget(QStringLiteral("运行日志"), this);
        dock->setObjectName(QStringLiteral("logDock"));
        dock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetClosable);
        dock->setWidget(buildLogPanel());
        addDockWidget(Qt::BottomDockWidgetArea, dock);

        status_label_ = new QLabel(QStringLiteral("就绪"), this);
        output_status_label_ = new QLabel(QStringLiteral("输出：-"), this);
        output_status_label_->setObjectName(QStringLiteral("hintLabel"));
        statusBar()->addWidget(status_label_, 1);
        statusBar()->addPermanentWidget(output_status_label_);
        resizeDocks({dock}, {210}, Qt::Vertical);
    }

    QWidget *MainWindow::buildLeftPanel()
    {
        auto *scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setMinimumWidth(430);
        scroll->setMaximumWidth(580);

        auto *container = new QWidget(scroll);
        auto *layout = new QVBoxLayout(container);
        layout->setContentsMargins(8, 8, 8, 8);
        layout->setSpacing(10);

        // Dataset -----------------------------------------------------------------
        auto *dataset_group = new QGroupBox(QStringLiteral("数据集"), container);
        auto *dataset_layout = new QGridLayout(dataset_group);
        dataset_layout->setHorizontalSpacing(6);
        dataset_layout->setVerticalSpacing(6);
        dataset_layout->setColumnStretch(1, 1);

        dataset_edit_ = new QLineEdit(dataset_group);
        dataset_edit_->setPlaceholderText(QStringLiteral("包含 rt_*.txt / cam_*.txt / 0.jpg 的数据目录"));
        output_edit_ = new QLineEdit(dataset_group);
        output_edit_->setPlaceholderText(QStringLiteral("重建产物输出目录"));
        vocabulary_edit_ = new QLineEdit(dataset_group);
        vocabulary_edit_->setPlaceholderText(QStringLiteral("可选：DBoW3 词典文件"));

        auto *browse_dataset = new QPushButton(QStringLiteral("浏览…"), dataset_group);
        auto *browse_output = new QPushButton(QStringLiteral("浏览…"), dataset_group);
        auto *browse_vocabulary = new QPushButton(QStringLiteral("浏览…"), dataset_group);
        for (QPushButton *button : {browse_dataset, browse_output, browse_vocabulary})
            button->setFixedWidth(64);

        dataset_layout->addWidget(new QLabel(QStringLiteral("数据目录"), dataset_group), 0, 0);
        dataset_layout->addWidget(dataset_edit_, 0, 1);
        dataset_layout->addWidget(browse_dataset, 0, 2);
        dataset_layout->addWidget(new QLabel(QStringLiteral("输出目录"), dataset_group), 1, 0);
        dataset_layout->addWidget(output_edit_, 1, 1);
        dataset_layout->addWidget(browse_output, 1, 2);
        dataset_layout->addWidget(new QLabel(QStringLiteral("DBoW 词典"), dataset_group), 2, 0);
        dataset_layout->addWidget(vocabulary_edit_, 2, 1);
        dataset_layout->addWidget(browse_vocabulary, 2, 2);
        dataset_layout->addWidget(new QLabel(QStringLiteral("重建帧数"), dataset_group), 3, 0);
        reconstruction_frames_ = new QSpinBox(dataset_group);
        reconstruction_frames_->setRange(0, 100000);
        reconstruction_frames_->setSuffix(QStringLiteral(" 帧"));
        reconstruction_frames_->setValue(0);
        reconstruction_frames_->setToolTip(
            QStringLiteral("输入参与重建的帧数；多相机数据集由后台按相机数量自动换算，0 表示全部"));
        dataset_layout->addWidget(reconstruction_frames_, 3, 1, 1, 2);
        dataset_layout->addWidget(new QLabel(QStringLiteral("相机模式"), dataset_group), 4, 0);
        camera_mode_combo_ = new QComboBox(dataset_group);
        camera_mode_combo_->addItems({QStringLiteral("双目（cam0 + cam1）"),
                                      QStringLiteral("仅左相机（cam0）"),
                                      QStringLiteral("仅右相机（cam1）")});
        camera_mode_combo_->setEnabled(false);
        camera_mode_combo_->setToolTip(QStringLiteral("仅多鱼眼数据集可用"));
        dataset_layout->addWidget(camera_mode_combo_, 4, 1, 1, 2);
        layout->addWidget(dataset_group);

        connect(browse_dataset, &QPushButton::clicked, this, &MainWindow::browseDatasetDir);
        connect(browse_output, &QPushButton::clicked, this, &MainWindow::browseOutputDir);
        connect(browse_vocabulary, &QPushButton::clicked, this, &MainWindow::browseVocabulary);
        connect(camera_mode_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, [this](int index) {
                    image_provider_.setCameraMode(index);
                    feature_view_->setDatasetDir(current_dataset_dir_);
                    match_view_->setDatasetDir(current_dataset_dir_);
                });

        // Features ----------------------------------------------------------------
        auto *feature_group = new QGroupBox(QStringLiteral("特征与匹配"), container);
        auto *feature_form = new QFormLayout(feature_group);
        feature_form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
        feature_form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
        feature_form->setVerticalSpacing(6);

        feature_combo_ = new QComboBox(feature_group);
        feature_combo_->addItems({QStringLiteral("SIFT (OpenCV)"),
                                  QStringLiteral("SIFT GPU"),
                                  QStringLiteral("ORB")});
#ifdef SLAM_LYJ_WITH_VULKAN_ALIKED
        feature_combo_->addItems({QStringLiteral("ALIKED T16 (Vulkan)"),
                                  QStringLiteral("ALIKED N16 (Vulkan)")});
#endif
#ifdef SLAM_LYJ_WITH_SIFTGPU
        feature_combo_->setCurrentIndex(1);
#endif
        descriptor_combo_ = new QComboBox(feature_group);
        descriptor_combo_->addItems({QStringLiteral("自动"), QStringLiteral("SIFT"), QStringLiteral("ORB")});
        camera_combo_ = new QComboBox(feature_group);
        camera_combo_->addItems({QStringLiteral("自动（按文件）"),
                                 QStringLiteral("针孔"),
                                 QStringLiteral("鱼眼")});
        sequence_window_ = new QSpinBox(feature_group);
        sequence_window_->setRange(1, 500);
        sequence_window_->setValue(30);
        sequence_only_ = new QCheckBox(QStringLiteral("仅按序列生成匹配帧对"), feature_group);
        use_mesh_ = new QCheckBox(QStringLiteral("使用网格投影/可见面配对"), feature_group);
        use_mesh_->setChecked(true);
        fix_rig_ = new QCheckBox(QStringLiteral("固定多相机位姿变换"), feature_group);
        fix_rig_->setChecked(true);
        fix_rig_->setEnabled(false);
        fix_rig_->setToolTip(QStringLiteral("检测到多相机数据集时启用；开启后子相机位姿始终由主相机和固定外参推导"));
        optimize_rig_ = new QCheckBox(QStringLiteral("优化多相机相对位姿"), feature_group);
        optimize_rig_->setEnabled(false);
        optimize_rig_->setToolTip(QStringLiteral("开启后多相机之间的相对位姿参与优化，不再强制固定"));
        connect(optimize_rig_, &QCheckBox::toggled, this, [this](bool enabled) {
            if (enabled)
                fix_rig_->setChecked(false);
            updateMultiCameraOption();
        });
        edge_features_ = new QCheckBox(QStringLiteral("同时提取 Canny 边缘特征"), feature_group);
#ifdef SLAM_LYJ_WITH_VULKAN_ALIKED
        ai_max_points_ = new QSpinBox(feature_group);
        ai_max_points_->setRange(128, 32768);
        ai_max_points_->setSingleStep(256);
        ai_max_points_->setValue(4096);
        ai_max_points_->setToolTip(QStringLiteral("ALIKED 每帧最多提取的特征点数（默认 4096）。"));
        ai_guided_ = new QCheckBox(QStringLiteral("位姿引导匹配"), feature_group);
        ai_guided_->setChecked(true);
        ai_guided_->setToolTip(QStringLiteral("使用先验位姿限制 ALIKED 匹配范围；关闭后执行全局双向最近邻匹配。"));
#endif
        fast_long_tracks_ = new QCheckBox(QStringLiteral("长轨迹三角化加速（近似）"), feature_group);
        fast_long_tracks_->setChecked(false);
        fast_long_tracks_->setToolTip(
            QStringLiteral("多鱼眼流程：轨迹观测数超过 32 时，只从按视图顺序均匀抽样的 32 个锚点中挑选三角化点对，"
                           "由 O(n^3) 全穷举改为最多 496 个点对；短轨迹仍完整枚举。速度更快，但结果可能与完整枚举略有差异。"));
        prior_pose_init_ = new QCheckBox(QStringLiteral("先验位姿初始化"), feature_group);
        prior_pose_init_->setChecked(false);
        prior_pose_init_->setToolTip(
            QStringLiteral("多鱼眼流程：开启后直接把 Tcws 先验位姿当作初始全局位姿，跳过相对旋转/相对平移优化。"
                           "关闭（默认）时从匹配得到的相对位姿估计全局位姿。"));
        texture_mesh_align_ = new QCheckBox(QStringLiteral("在网格上对齐纹理"), feature_group);
        texture_mesh_align_->setChecked(false);
        texture_mesh_align_->setToolTip(
            QStringLiteral("开启后走纹理网格联合优化：直接用 Tcws 初始位姿和网格对齐纹理来优化位姿，"
                           "不进行匹配过滤、相对位姿估计和相对位姿优化全局位姿。"
                           "需要数据目录里有网格（1.stl / 1.obj）和初始位姿（Tcws）。支持针孔和鱼眼。"));

        feature_form->addRow(QStringLiteral("特征后端"), feature_combo_);
        feature_form->addRow(QStringLiteral("描述子"), descriptor_combo_);
#ifdef SLAM_LYJ_WITH_VULKAN_ALIKED
        feature_form->addRow(QStringLiteral("ALIKED 点数"), ai_max_points_);
        feature_form->addRow(QStringLiteral("ALIKED 匹配"), ai_guided_);
#endif
        feature_form->addRow(QStringLiteral("相机模型"), camera_combo_);
        feature_form->addRow(QStringLiteral("序列窗口"), sequence_window_);
        feature_form->addRow(sequence_only_);
        feature_form->addRow(use_mesh_);
        feature_form->addRow(fix_rig_);
        feature_form->addRow(optimize_rig_);
        feature_form->addRow(edge_features_);
        feature_form->addRow(fast_long_tracks_);
        feature_form->addRow(prior_pose_init_);
        feature_form->addRow(texture_mesh_align_);

        // Optimisation ------------------------------------------------------------
        auto *optimization_group = new QGroupBox(QStringLiteral("优化参数"), container);
        auto *optimization_form = new QFormLayout(optimization_group);
        optimization_form->setVerticalSpacing(6);
        fastmap_ = new QCheckBox(QStringLiteral("FastMap 全局位姿优化"), optimization_group);
        fastmap_->setToolTip(QStringLiteral("谱旋转初始化、轨迹补全、平移方向重估和极线迭代重加权。多鱼眼先验位姿模式会跳过这些步骤。"));
        optimization_form->addRow(fastmap_);
        rotation_iterations_ = new QSpinBox(optimization_group);
        rotation_iterations_->setRange(1, 500);
        rotation_iterations_->setValue(30);
        translation_iterations_ = new QSpinBox(optimization_group);
        translation_iterations_->setRange(1, 500);
        translation_iterations_->setValue(30);
        ba_iterations_ = new QSpinBox(optimization_group);
        ba_iterations_->setRange(1, 200);
        ba_iterations_->setValue(10);
        optimization_form->addRow(QStringLiteral("旋转优化迭代"), rotation_iterations_);
        optimization_form->addRow(QStringLiteral("位移优化迭代"), translation_iterations_);
        optimization_form->addRow(QStringLiteral("全局 BA 迭代"), ba_iterations_);

        // Stages ------------------------------------------------------------------
        auto *stage_group = new QGroupBox(QStringLiteral("重建流程"), container);
        auto *stage_layout = new QVBoxLayout(stage_group);
        stage_layout->setSpacing(8);

        stage_table_ = new QTableWidget(8, 3, stage_group);
        stage_table_->setHorizontalHeaderLabels({QStringLiteral("阶段"),
                                                 QStringLiteral("状态"),
                                                 QStringLiteral("关键指标")});
        stage_table_->verticalHeader()->setVisible(false);
        stage_table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        stage_table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
        stage_table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
        stage_table_->horizontalHeader()->setStretchLastSection(true);
        stage_table_->setColumnWidth(1, 116);
        stage_table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        stage_table_->setSelectionMode(QAbstractItemView::SingleSelection);
        stage_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        stage_table_->setShowGrid(false);
        stage_table_->setWordWrap(false);
        stage_table_->setFocusPolicy(Qt::NoFocus);
        stage_table_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        stage_table_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        stage_table_->setFixedHeight(8 * 26 + 34);
        stage_table_->setAlternatingRowColors(false);
        for (int row = 0; row < 8; ++row)
            stage_table_->setRowHeight(row, 26);
        stage_layout->addWidget(stage_table_);

        auto *button_grid = new QGridLayout();
        button_grid->setSpacing(6);
        run_selected_ = new QPushButton(QStringLiteral("运行选中阶段"), stage_group);
        run_from_selected_ = new QPushButton(QStringLiteral("从选中运行到结束"), stage_group);
        run_all_ = new QPushButton(QStringLiteral("运行全部阶段"), stage_group);
        run_all_->setObjectName(QStringLiteral("primaryButton"));
        stop_button_ = new QPushButton(QStringLiteral("停止"), stage_group);
        stop_button_->setEnabled(false);
        reset_button_ = new QPushButton(QStringLiteral("重置阶段状态"), stage_group);
        texture_preview_ = new QPushButton(QStringLiteral("单张贴图显示"), stage_group);
        texture_preview_->setToolTip(QStringLiteral("打开 QT_LYJ 贴图预览窗口：用当前数据集、网格、位姿把单帧图像贴到网格上显示"));
        button_grid->addWidget(run_selected_, 0, 0);
        button_grid->addWidget(run_from_selected_, 0, 1);
        button_grid->addWidget(run_all_, 1, 0);
        button_grid->addWidget(stop_button_, 1, 1);
        button_grid->addWidget(reset_button_, 2, 0, 1, 2);
        button_grid->addWidget(texture_preview_, 3, 0, 1, 2);
        stage_layout->addLayout(button_grid);

        progress_bar_ = new QProgressBar(stage_group);
        progress_bar_->setRange(0, 100);
        progress_bar_->setValue(0);
        progress_bar_->setTextVisible(true);
        progress_bar_->setFormat(QStringLiteral("未运行"));
        stage_layout->addWidget(progress_bar_);

        auto *hint = new QLabel(QStringLiteral("提示：可以逐阶段运行并查看中间结果；"
                                               "已有产物可直接点击工具栏“刷新结果”显示。"),
                                stage_group);
        hint->setObjectName(QStringLiteral("hintLabel"));
        hint->setWordWrap(true);
        stage_layout->addWidget(hint);
        layout->addWidget(stage_group);
        layout->addWidget(feature_group);
        layout->addWidget(optimization_group);
        layout->addStretch(1);

        connect(run_selected_, &QPushButton::clicked, this, &MainWindow::runSelectedStage);
        connect(run_from_selected_, &QPushButton::clicked, this, &MainWindow::runFromSelectedStage);
        connect(run_all_, &QPushButton::clicked, this, &MainWindow::runAllStages);
        connect(stop_button_, &QPushButton::clicked, this, &MainWindow::stopRun);
        connect(reset_button_, &QPushButton::clicked, this, &MainWindow::resetStages);
        connect(texture_preview_, &QPushButton::clicked, this, [this]() {
            const QString dataset = datasetDir().trimmed();
            appendLog(QStringLiteral("[贴图预览] 数据集: %1").arg(dataset));
            if (dataset.isEmpty()) {
                QMessageBox::warning(this, QStringLiteral("单张贴图显示"), QStringLiteral("请先选择数据目录"));
                return;
            }
            const QDir dir(dataset);
            // QT_LYJ 的贴图预览读取 PLY 网格：优先 1.ply，其次 *_mesh.ply / 其他 *.ply。
            QString mesh = dir.filePath(QStringLiteral("1.ply"));
            if (!QFileInfo::exists(mesh)) mesh = dir.filePath(QStringLiteral("points3D_colmap_mesh.ply"));
            if (!QFileInfo::exists(mesh)) {
                const QFileInfoList meshFiles = dir.entryInfoList(QStringList() << QStringLiteral("*_mesh.ply"), QDir::Files, QDir::Name);
                if (!meshFiles.isEmpty()) mesh = meshFiles.first().absoluteFilePath();
            }
            if (!QFileInfo::exists(mesh)) {
                const QFileInfoList plyFiles = dir.entryInfoList(QStringList() << QStringLiteral("*.ply"), QDir::Files, QDir::Name);
                if (!plyFiles.isEmpty()) mesh = plyFiles.first().absoluteFilePath();
            }
            if (mesh.isEmpty() || !QFileInfo::exists(mesh)) {
                QMessageBox::warning(this, QStringLiteral("单张贴图显示"),
                                     QStringLiteral("数据目录里没有 PLY 网格文件（1.ply / *_mesh.ply）"));
                return;
            }
            appendLog(QStringLiteral("[贴图预览] 网格: %1").arg(mesh));
            QT_LYJ::FisheyeTextureOptions options;
            options.datasetRoot = QDir::fromNativeSeparators(dataset).toStdString();
            options.meshPath = QDir::fromNativeSeparators(mesh).toStdString();
            options.poseSource = 0;
            // 优先使用输出目录里最新一次优化/重建的位姿：
            //  1) 位姿 bin（poses_texture_mesh / poses_optimized / ...），取最近修改的一个
            //  2) 位姿目录（textureMeshJointOptimization_rt / Tcws 下的 rt_*.txt / tcw_*.txt）
            //  3) 都没有时用数据集自带的 Tcws / rt_*.txt
            // 输出可能只覆盖部分帧（重建时限制过帧数），这里按位姿记录数限制预览帧范围。
            QString poseRoot;
            int poseEndFrame = -1;
            const QString outPath = outputDir().trimmed();
            const QDir outDir(outPath);
            const QDir dsDirCheck(dataset);
            const bool monocularDataset = dsDirCheck.entryList(QStringList() << QStringLiteral("cam_*.txt"), QDir::Files).size() > 0 &&
                !QDir(dsDirCheck.filePath(QStringLiteral("Tcws"))).exists();
            if (!outPath.isEmpty() && outDir.exists()) {
                const QStringList binaryNames = {QStringLiteral("poses_texture_mesh.bin"),
                                                 QStringLiteral("poses_optimized.bin"),
                                                 QStringLiteral("poses_init.bin"),
                                                 QStringLiteral("poses_translation.bin"),
                                                 QStringLiteral("poses_rotation.bin")};
                QString bestBinary;
                QDateTime bestTime;
                for (const QString& name : binaryNames) {
                    const QFileInfo fi(outDir.filePath(name));
                    if (fi.exists() && (bestBinary.isEmpty() || fi.lastModified() > bestTime)) {
                        bestBinary = fi.absoluteFilePath();
                        bestTime = fi.lastModified();
                    }
                }
                if (!bestBinary.isEmpty()) {
                    poseRoot = outDir.absolutePath();
                    QFile f(bestBinary);
                    if (f.open(QIODevice::ReadOnly) && f.size() >= 16) {
                        f.seek(12);
                        const QByteArray raw = f.read(4);
                        if (raw.size() == 4) {
                            const int count = qFromLittleEndian<qint32>(reinterpret_cast<const uchar*>(raw.constData()));
                            if (count > 0)
                                poseEndFrame = monocularDataset ? count - 1 : count / 2 - 1; // 双目每个视图一条记录（偶数 cam0 / 奇数 cam1）
                        }
                        f.close();
                    }
                } else {
                    // 数据集总帧数（用于判断 rt_*.txt 是逐帧还是逐视图）
                    const QDir dsDir(dataset);
                    int totalFrames = 0;
                    const QDir cam0Dir(dsDir.filePath(QStringLiteral("images/cam0")));
                    if (cam0Dir.exists())
                        totalFrames = cam0Dir.entryList(QStringList() << QStringLiteral("*.jpg") << QStringLiteral("*.jpeg")
                                                            << QStringLiteral("*.png") << QStringLiteral("*.bmp"), QDir::Files).size();
                    if (totalFrames == 0)
                        totalFrames = dsDir.entryList(QStringList() << QStringLiteral("cam_*.txt"), QDir::Files).size();
                    if (totalFrames == 0)
                        totalFrames = dsDir.entryList(QStringList() << QStringLiteral("*.jpg") << QStringLiteral("*.jpeg")
                                                            << QStringLiteral("*.png") << QStringLiteral("*.bmp"), QDir::Files).size();
                    for (const QString& sub : {QStringLiteral("textureMeshJointOptimization_rt"), QStringLiteral("Tcws")}) {
                        const QDir poseDir(outDir.filePath(sub));
                        if (!poseDir.exists())
                            continue;
                        const int poseCount = poseDir.entryList(QStringList() << QStringLiteral("rt_*.txt") << QStringLiteral("tcw_*.txt"), QDir::Files).size();
                        if (poseCount == 0)
                            continue;
                        poseRoot = poseDir.absolutePath();
                        int frames = poseCount;
                        if (totalFrames > 0 && poseCount >= totalFrames * 2)
                            frames = totalFrames;
                        else if (totalFrames > 0 && poseCount > totalFrames)
                            frames = totalFrames;
                        poseEndFrame = frames - 1;
                        break;
                    }
                }
            }
            if (!poseRoot.isEmpty()) {
                options.poseRoot = QDir::fromNativeSeparators(poseRoot).toStdString();
                appendLog(QStringLiteral("[贴图预览] 使用最新位姿目录: %1").arg(poseRoot));
            } else {
                appendLog(QStringLiteral("[贴图预览] 输出目录没有位姿产物，使用数据集自带位姿"));
            }
            if (poseEndFrame >= 0)
                options.endFrame = poseEndFrame;
            std::string error;
            QT_LYJ::FisheyeTextureWindow* window =
                QT_LYJ::openFisheyeTextureViewer(options, this, &error);
            if (window == nullptr) {
                appendLog(QStringLiteral("[贴图预览] 加载失败: %1").arg(QString::fromStdString(error)));
                QMessageBox::critical(this, QStringLiteral("单张贴图显示"), QString::fromStdString(error));
                return;
            }
            appendLog(QStringLiteral("[贴图预览] 已打开贴图预览窗口"));
            window->setAttribute(Qt::WA_DeleteOnClose);
            window->show();
        });
        connect(dataset_edit_, &QLineEdit::editingFinished, this, [this]() {
            const QString dir = dataset_edit_->text().trimmed();
            current_dataset_dir_ = dir;
            image_provider_.setDatasetDir(dir);
            feature_view_->setDatasetDir(dir);
            match_view_->setDatasetDir(dir);
        });

        scroll->setWidget(container);
        return scroll;
    }

    QWidget *MainWindow::buildLogPanel()
    {
        auto *panel = new QWidget(this);
        auto *layout = new QVBoxLayout(panel);
        layout->setContentsMargins(6, 4, 6, 6);
        layout->setSpacing(4);
        auto *toolbar = new QHBoxLayout();
        auto *clear = new QPushButton(QStringLiteral("清空日志"), panel);
        auto *save = new QPushButton(QStringLiteral("保存日志…"), panel);
        clear->setFixedWidth(88);
        save->setFixedWidth(96);
        toolbar->addWidget(clear);
        toolbar->addWidget(save);
        toolbar->addStretch(1);
        layout->addLayout(toolbar);

        log_view_ = new QPlainTextEdit(panel);
        log_view_->setReadOnly(true);
        log_view_->setUndoRedoEnabled(false);
        log_view_->setMaximumBlockCount(12000);
        log_view_->setLineWrapMode(QPlainTextEdit::NoWrap);
        layout->addWidget(log_view_, 1);

        connect(clear, &QPushButton::clicked, this, &MainWindow::clearLog);
        connect(save, &QPushButton::clicked, this, &MainWindow::saveLogToFile);
        return panel;
    }

    void MainWindow::buildTabs()
    {
        map_view_ = new MapView(tabs_);
        feature_view_ = new FeatureView(&image_provider_, tabs_);
        match_view_ = new MatchView(&image_provider_, tabs_);
        pair_matrix_view_ = new PairMatrixView(tabs_);

        tabs_->addTab(map_view_, QStringLiteral("三维地图"));
        tabs_->addTab(feature_view_, QStringLiteral("特征点"));
        tabs_->addTab(match_view_, QStringLiteral("特征匹配"));
        tabs_->addTab(pair_matrix_view_, QStringLiteral("帧对矩阵"));
        tabs_->setDocumentMode(true);
    }

    PipelineRunConfig MainWindow::collectConfig() const
    {
        PipelineRunConfig config;
        config.dataset_dir = QDir::fromNativeSeparators(dataset_edit_->text().trimmed());
        config.output_dir = QDir::fromNativeSeparators(output_edit_->text().trimmed());
        if (config.output_dir.isEmpty())
            config.output_dir = QDir::fromNativeSeparators(QDir::current().filePath(QStringLiteral("tmp")));
        config.dbow_vocabulary = vocabulary_edit_->text().trimmed();
        config.max_images = reconstruction_frames_->value();
        config.feature_backend = static_cast<FASTSFM_LYJ::FeatureBackend>(feature_combo_->currentIndex());
        config.descriptor_backend = static_cast<FASTSFM_LYJ::DescriptorBackend>(descriptor_combo_->currentIndex());
#ifdef SLAM_LYJ_WITH_VULKAN_ALIKED
        config.aliked_max_points = ai_max_points_->value();
        config.aliked_guided = ai_guided_->isChecked();
#endif
        config.fast_long_track_triangulation = fast_long_tracks_->isChecked();
        config.multi_fish_prior_pose_init = prior_pose_init_->isChecked();
        config.texture_mesh_align = texture_mesh_align_->isChecked();
        config.camera_type = camera_combo_->currentIndex();
        config.sequence_window = sequence_window_->value();
        config.multi_fish_camera = camera_mode_combo_->currentIndex();
        config.sequence_only = sequence_only_->isChecked();
        config.use_mesh = use_mesh_->isChecked();
        config.fix_multi_camera_rig = fix_rig_->isEnabled() && fix_rig_->isChecked();
        config.multi_fish_optimize_rig = optimize_rig_->isEnabled() && optimize_rig_->isChecked();
        config.extract_edge_features = edge_features_->isChecked();
        config.fastmap = fastmap_->isEnabled() && fastmap_->isChecked();
        config.rotation_iterations = rotation_iterations_->value();
        config.translation_iterations = translation_iterations_->value();
        config.ba_iterations = ba_iterations_->value();
        return config;
    }

    void MainWindow::setDatasetDir(const QString &dir)
    {
        dataset_edit_->setText(QDir::toNativeSeparators(dir));
        current_dataset_dir_ = dir;
        image_provider_.setDatasetDir(dir);
        feature_view_->setDatasetDir(dir);
        match_view_->setDatasetDir(dir);
        updateMultiCameraOption();
    }

    void MainWindow::updateMultiCameraOption()
    {
        if (fix_rig_ == nullptr)
            return;
        const QString dataset = datasetDir().trimmed();
        const bool multi_fisheye = !dataset.isEmpty() &&
            FASTSFM_UI::isMultiFisheyeDataset(dataset);
        const bool fixed_rig = !dataset.isEmpty() &&
            QFileInfo::exists(QDir(dataset).filePath(QStringLiteral("multi_camera_rig.txt")));
        if (fastmap_)
            fastmap_->setEnabled(!multi_fisheye);
        const bool multi_camera = multi_fisheye || fixed_rig;
        if (multi_camera && !optimize_rig_->isChecked() && !fix_rig_->isEnabled())
            fix_rig_->setChecked(true);
        fix_rig_->setEnabled(multi_camera && !optimize_rig_->isChecked());
        optimize_rig_->setEnabled(multi_camera);
        if (!multi_camera)
        {
            fix_rig_->setChecked(false);
            optimize_rig_->setChecked(false);
        }
        if (camera_mode_combo_ != nullptr)
        {
            // “相机模式”只服务于多鱼眼数据集的 cam0 / cam1 取景选择。
            // 单目数据由数据目录自动识别，不应继续显示成“双目”。
            camera_mode_combo_->setItemText(0, multi_fisheye
                ? QStringLiteral("双目（cam0 + cam1）")
                : (fixed_rig ? QStringLiteral("多相机固定 rig（自动）")
                             : QStringLiteral("单目 / 自动（按数据目录识别）")));
            camera_mode_combo_->setEnabled(multi_fisheye);
            camera_mode_combo_->setToolTip(multi_fisheye
                ? QStringLiteral("多鱼眼数据集可选双目、仅左相机或仅右相机")
                : QStringLiteral("普通数据集按数据目录自动识别，单目数据无需选择相机模式"));
            if (!multi_fisheye)
                camera_mode_combo_->setCurrentIndex(0);
            image_provider_.setCameraMode(camera_mode_combo_->currentIndex());
        }
        if (fast_long_tracks_ != nullptr)
            fast_long_tracks_->setEnabled(!running_ && multi_fisheye);
        if (prior_pose_init_ != nullptr)
            prior_pose_init_->setEnabled(!running_ && multi_fisheye);
        if (texture_mesh_align_ != nullptr)
            texture_mesh_align_->setEnabled(!running_);
    }

    void MainWindow::setOutputDir(const QString &dir)
    {
        output_edit_->setText(QDir::toNativeSeparators(dir));
        if (output_status_label_ != nullptr)
            output_status_label_->setText(QStringLiteral("输出：%1")
                                              .arg(dir.isEmpty() ? QStringLiteral("-") : dir));
    }

    QString MainWindow::datasetDir() const
    {
        return dataset_edit_->text().trimmed();
    }

    QString MainWindow::outputDir() const
    {
        return output_edit_->text().trimmed();
    }

    void MainWindow::browseDatasetDir()
    {
        const QString dir = QFileDialog::getExistingDirectory(
            this, QStringLiteral("选择数据目录"), dataset_edit_->text().trimmed());
        if (dir.isEmpty())
            return;
        setDatasetDir(dir);
        if (output_edit_->text().trimmed().isEmpty())
            setOutputDir(QDir::fromNativeSeparators(QDir(dir).filePath(QStringLiteral("output"))));
    }

    void MainWindow::browseOutputDir()
    {
        const QString dir = QFileDialog::getExistingDirectory(
            this, QStringLiteral("选择输出目录"), output_edit_->text().trimmed());
        if (!dir.isEmpty())
            setOutputDir(dir);
    }

    void MainWindow::browseVocabulary()
    {
        const QString path = QFileDialog::getOpenFileName(
            this, QStringLiteral("选择 DBoW3 词典文件"), vocabulary_edit_->text().trimmed(),
            QStringLiteral("词典 (*.txt *.bin);;所有文件 (*.*)"));
        if (!path.isEmpty())
            vocabulary_edit_->setText(path);
    }

    void MainWindow::resetStageTable()
    {
        stage_metrics_.assign(8, QString());
        stage_completed_ = QVector<bool>(8, false);
        last_completed_stage_ = -1;
        for (int row = 0; row < 8; ++row)
        {
            auto *name_item = new QTableWidgetItem(stageLabel(row));
            name_item->setToolTip(stageShortDescription(row) + QStringLiteral("\n") +
                                  stageDetailedDescription(row));
            QFont name_font = name_item->font();
            name_font.setBold(row == 0);
            name_item->setFont(name_font);
            stage_table_->setItem(row, 0, name_item);
            stage_table_->setItem(row, 1, new QTableWidgetItem());
            stage_table_->setItem(row, 2, new QTableWidgetItem());
            setStageStatus(row, QStringLiteral("● 未运行"), kIdleColor);
        }
        progress_bar_->setRange(0, 100);
        progress_bar_->setValue(0);
        progress_bar_->setFormat(QStringLiteral("未运行"));
    }

    void MainWindow::setStageStatus(int index,
                                    const QString &status,
                                    const QColor &color,
                                    const QString &duration,
                                    const QString &metrics,
                                    const QString &tooltip)
    {
        if (index < 0 || index >= 8 || stage_table_ == nullptr)
            return;
        QTableWidgetItem *status_item = stage_table_->item(index, 1);
        QTableWidgetItem *metrics_item = stage_table_->item(index, 2);
        if (status_item != nullptr)
        {
            QString status_text = status;
            if (!duration.isEmpty() && duration != QStringLiteral("-"))
                status_text += QStringLiteral(" · ") + duration;
            status_item->setText(status_text);
            status_item->setForeground(color);
            QFont font = status_item->font();
            font.setBold(status.contains(QStringLiteral("运行中")));
            status_item->setFont(font);
        }
        if (metrics_item != nullptr)
        {
            metrics_item->setText(metrics);
            metrics_item->setForeground(QColor(160, 178, 200));
            metrics_item->setToolTip(tooltip.isEmpty() ? metrics : tooltip);
        }
    }

    int MainWindow::selectedStage() const
    {
        const int row = stage_table_->currentRow();
        if (row < 0 || row >= 8)
            return 0;
        return row;
    }

    void MainWindow::runSelectedStage()
    {
        const int stage = selectedStage();
        startRun(QVector<int>{stage});
    }

    void MainWindow::runFromSelectedStage()
    {
        const int stage = selectedStage();
        QVector<int> stages;
        for (int index = stage; index < 8; ++index)
            stages.append(index);
        startRun(stages);
    }

    void MainWindow::runAllStages()
    {
        QVector<int> stages;
        for (int index = 0; index < 8; ++index)
            stages.append(index);
        startRun(stages);
    }

    void MainWindow::startRun(const QVector<int> &stages)
    {
        if (running_ || worker_->isRunning())
            return;
        PipelineRunConfig config = collectConfig();
        if (config.dataset_dir.isEmpty())
        {
            QMessageBox::warning(this, QStringLiteral("缺少数据目录"),
                                 QStringLiteral("请先选择包含 rt_*.txt / cam_*.txt / 图像的目录。"));
            return;
        }
        if (!QFileInfo::exists(config.dataset_dir))
        {
            QMessageBox::warning(this, QStringLiteral("数据目录不存在"),
                                 config.dataset_dir);
            return;
        }
        const QString original_dataset = config.dataset_dir;
        if (FASTSFM_UI::isMultiFisheyeDataset(original_dataset))
        {
            startMultiFishRun(config);
            return;
        }
        QString converted_error;
        QString flat_dataset;
        int fisheye_frames = 0;
        if (FASTSFM_UI::isMultiFisheyeDataset(original_dataset))
        {
            QDir().mkpath(config.output_dir);
            if (!FASTSFM_UI::prepareMultiFisheyeDataset(
                    original_dataset, config.output_dir, config.max_images,
                    flat_dataset, &converted_error, &fisheye_frames))
            {
                QMessageBox::warning(this, QStringLiteral("鱼眼数据集转换失败"),
                                     converted_error);
                return;
            }
            config.dataset_dir = flat_dataset;
            // The flat dataset interleaves cam0/cam1 as two views per frame.
            // Keep the same temporal reach in frames as the UI setting, and
            // double the frame budget because max_images addresses views.
            config.sequence_window = std::max(1, config.sequence_window * 2);
            if (config.max_images > 0)
                config.max_images *= 2;
            appendLog(QStringLiteral("鱼眼双相机数据集：%1 帧，已转换为平面视图 %2")
                          .arg(fisheye_frames)
                          .arg(flat_dataset));
        }
        output_edit_->setText(QDir::toNativeSeparators(config.output_dir));
        if (current_output_dir_ != config.output_dir)
            last_completed_stage_ = -1;
        current_dataset_dir_ = config.dataset_dir;
        current_output_dir_ = config.output_dir;
        if (output_status_label_ != nullptr)
            output_status_label_->setText(QStringLiteral("输出：%1").arg(current_output_dir_));
        image_provider_.setDatasetDir(current_dataset_dir_);
        feature_view_->setDatasetDir(current_dataset_dir_);
        match_view_->setDatasetDir(current_dataset_dir_);

        for (int index : stages)
        {
            if (index < 0 || index >= 8)
                continue;
            setStageStatus(index, QStringLiteral("● 等待"), kWaitingColor);
            stage_completed_[index] = false;
            stage_metrics_[index].clear();
        }
        if (!stages.isEmpty())
            stage_table_->selectRow(stages.front());

        progress_bar_->setRange(0, 0);
        progress_bar_->setFormat(QStringLiteral("准备中…"));
        appendLog(QStringLiteral("========== 开始运行 %1 个阶段 ==========").arg(stages.size()));
        if (config.dataset_dir != original_dataset)
            appendLog(QStringLiteral("原始数据目录：%1").arg(original_dataset));
        appendLog(QStringLiteral("数据目录：%1").arg(current_dataset_dir_));
        appendLog(QStringLiteral("输出目录：%1").arg(current_output_dir_));
        setUiRunning(true);
        updateStatusText(QStringLiteral("准备运行…"));
        worker_->start(config, stages);
    }

    void MainWindow::startMultiFishRun(const PipelineRunConfig &config)
    {
        current_dataset_dir_ = config.dataset_dir;
        current_output_dir_ = config.output_dir;
        image_provider_.setDatasetDir(current_dataset_dir_);
        image_provider_.setCameraMode(config.multi_fish_camera);
        feature_view_->setDatasetDir(current_dataset_dir_);
        match_view_->setDatasetDir(current_dataset_dir_);
        if (output_status_label_ != nullptr)
            output_status_label_->setText(QStringLiteral("输出：%1").arg(current_output_dir_));
        resetStageTable();
        for (int index = 0; index < 8; ++index)
            setStageStatus(index, QStringLiteral("● 等待"), kWaitingColor);
        appendLog(QStringLiteral("========== 多鱼眼原生流程 =========="));
        appendLog(QStringLiteral("数据目录：%1").arg(current_dataset_dir_));
        appendLog(QStringLiteral("输出目录：%1").arg(current_output_dir_));
        setUiRunning(true);
        progress_bar_->setRange(0, 0);
        progress_bar_->setFormat(QStringLiteral("多鱼眼重建中…"));
        updateStatusText(QStringLiteral("多鱼眼重建中…"));
        multi_fish_worker_->start(config);
    }

    void MainWindow::onMultiFishFinished(bool ok)
    {
        setUiRunning(false);
        if (ok)
        {
            openArtifacts(current_output_dir_, current_dataset_dir_);
            for (int index = 3; index <= 7; ++index)
            {
                setStageStatus(index, QStringLiteral("● 完成"), kOkColor,
                               QStringLiteral("多鱼眼原生流程"));
                stage_metrics_[index] = QStringLiteral("多鱼眼原生流程");
            }
            onRunFinished(true, QStringLiteral("多鱼眼重建完成"));
        }
        else
        {
            onRunFinished(false, QStringLiteral("多鱼眼重建失败，查看日志"));
        }
    }

    void MainWindow::stopRun()
    {
        if (multi_fish_worker_ != nullptr && multi_fish_worker_->isRunning())
        {
            multi_fish_worker_->requestStop();
            stop_button_->setEnabled(false);
            appendLog(QStringLiteral("已请求停止：多鱼眼流程将在当前子阶段结束后退出。"));
            updateStatusText(QStringLiteral("正在停止（等待当前子阶段完成）…"));
            return;
        }
        if (!worker_->isRunning())
            return;
        worker_->requestStop();
        stop_button_->setEnabled(false);
        appendLog(QStringLiteral("已请求停止：当前阶段结束后退出。"));
        updateStatusText(QStringLiteral("正在停止（等待当前阶段完成）…"));
    }

    void MainWindow::resetStages()
    {
        if (worker_->isRunning())
            return;
        resetStageTable();
        updateStatusText(QStringLiteral("阶段状态已重置"));
        appendLog(QStringLiteral("阶段状态已重置（产物文件不会被删除）。"));
    }

    void MainWindow::updateFeatureOptions()
    {
        using FASTSFM_LYJ::FeatureBackend;
        const auto backend = static_cast<FeatureBackend>(feature_combo_->currentIndex());
        const bool sift = backend == FeatureBackend::Sift || backend == FeatureBackend::SiftGpu;
        if (!sift)
            descriptor_combo_->setCurrentIndex(0);
        descriptor_combo_->setEnabled(!running_ && sift);
#ifdef SLAM_LYJ_WITH_VULKAN_ALIKED
        const bool aliked = backend == FeatureBackend::AlikedT16 || backend == FeatureBackend::AlikedN16;
        ai_max_points_->setEnabled(!running_ && aliked);
        ai_guided_->setEnabled(!running_ && aliked);
#endif
    }

    void MainWindow::setUiRunning(bool running)
    {
        running_ = running;
        dataset_edit_->setEnabled(!running);
        output_edit_->setEnabled(!running);
        vocabulary_edit_->setEnabled(!running);
        feature_combo_->setEnabled(!running);
        updateFeatureOptions();
        camera_combo_->setEnabled(!running);
        reconstruction_frames_->setEnabled(!running);
        sequence_window_->setEnabled(!running);
        sequence_only_->setEnabled(!running);
        use_mesh_->setEnabled(!running);
        edge_features_->setEnabled(!running);
        if (fast_long_tracks_ != nullptr)
            fast_long_tracks_->setEnabled(!running && FASTSFM_UI::isMultiFisheyeDataset(datasetDir()));
        if (prior_pose_init_ != nullptr)
            prior_pose_init_->setEnabled(!running && FASTSFM_UI::isMultiFisheyeDataset(datasetDir()));
        if (texture_mesh_align_ != nullptr)
            texture_mesh_align_->setEnabled(!running);
        fastmap_->setEnabled(!running && !FASTSFM_UI::isMultiFisheyeDataset(datasetDir()));
        rotation_iterations_->setEnabled(!running);
        translation_iterations_->setEnabled(!running);
        ba_iterations_->setEnabled(!running);
        run_selected_->setEnabled(!running);
        run_from_selected_->setEnabled(!running);
        run_all_->setEnabled(!running);
        reset_button_->setEnabled(!running);
        texture_preview_->setEnabled(!running);
        stop_button_->setEnabled(running);
    }

    void MainWindow::onStageStarted(int index)
    {
        if (index >= 0 && index < 8)
            stage_timers_[index].start();
        setStageStatus(index, QStringLiteral("● 运行中"), kRunningColor, QStringLiteral("-"));
        stage_table_->selectRow(index);
        progress_bar_->setRange(0, 0);
        progress_bar_->setFormat(QStringLiteral("运行中…"));
        updateStatusText(QStringLiteral("正在运行：%1").arg(stageLabel(index)));
        appendLog(QStringLiteral(">> [%1] %2").arg(index + 1).arg(stageLabel(index)));
    }

    void MainWindow::onStageProgress(int index, int percent, const QString &message)
    {
        (void)index;
        if (percent <= 0)
            return;
        progress_bar_->setRange(0, 100);
        progress_bar_->setValue(std::clamp(percent, 0, 100));
        progress_bar_->setFormat(message.isEmpty() ? QStringLiteral("%1%").arg(percent)
                                                   : message);
    }

    void MainWindow::onStageFinished(int index,
                                     bool ok,
                                     const QString &message,
                                     const QString &metrics,
                                     double elapsedMs)
    {
        if (elapsedMs <= 0.0 && index >= 0 && index < 8 && stage_timers_[index].isValid())
            elapsedMs = static_cast<double>(stage_timers_[index].elapsed());
        const QString localized = localizeMetrics(metrics);
        const QString compact = compactStageMetrics(index, metrics);
        setStageStatus(index,
                       ok ? QStringLiteral("● 完成") : QStringLiteral("● 失败"),
                       ok ? kOkColor : kFailColor,
                       formatDuration(elapsedMs),
                       ok ? compact : message,
                       localized);
        stage_completed_[index] = ok;
        stage_metrics_[index] = metrics;
        if (ok)
            last_completed_stage_ = index;
        appendLog(QStringLiteral("%1 [%2] %3  (%4)")
                      .arg(ok ? QStringLiteral("[完成]") : QStringLiteral("[失败]"))
                      .arg(index + 1)
                      .arg(stageLabel(index))
                      .arg(formatDuration(elapsedMs)));
        if (!metrics.isEmpty())
            appendLog(QStringLiteral("        ") + localized);
        if (!ok && !message.isEmpty())
            appendLog(QStringLiteral("        错误：") + message);

        refreshAfterStage(index, ok);
        if (ok)
        {
            progress_bar_->setRange(0, 100);
            progress_bar_->setValue(100);
            progress_bar_->setFormat(QStringLiteral("%1 完成").arg(stageLabel(index)));
        }
    }

    void MainWindow::onRunFinished(bool allOk, const QString &message)
    {
        setUiRunning(false);
        if (allOk)
        {
            progress_bar_->setRange(0, 100);
            progress_bar_->setValue(100);
            progress_bar_->setFormat(QStringLiteral("全部完成"));
            updateStatusText(QStringLiteral("运行完成：") + message);
            appendLog(QStringLiteral("========== %1 ==========").arg(message));
        }
        else
        {
            progress_bar_->setRange(0, 100);
            progress_bar_->setValue(0);
            progress_bar_->setFormat(QStringLiteral("已停止"));
            updateStatusText(QStringLiteral("运行中断：") + message);
            appendLog(QStringLiteral("========== 运行中断：%1 ==========").arg(message));
        }
        emit runCompleted(allOk);
    }

    void MainWindow::onLogLine(const QString &line)
    {
        appendLog(line);
    }

    void MainWindow::appendLog(const QString &line)
    {
        if (line.isEmpty() || log_view_ == nullptr)
            return;
        if (qEnvironmentVariableIsSet("FASTSFM_UI_VERBOSE"))
        {
            std::printf("%s\n", line.toUtf8().constData());
            std::fflush(stdout);
        }
        const QString stamp = QTime::currentTime().toString(QStringLiteral("HH:mm:ss"));
        log_view_->appendPlainText(QStringLiteral("[%1] %2").arg(stamp, line));
        if (log_view_->document()->blockCount() > 9000)
        {
            QTextCursor cursor(log_view_->document());
            cursor.movePosition(QTextCursor::Start);
            cursor.movePosition(QTextCursor::Down, QTextCursor::KeepAnchor, 2000);
            cursor.removeSelectedText();
        }
    }

    void MainWindow::clearLog()
    {
        if (log_view_ != nullptr)
            log_view_->clear();
    }

    void MainWindow::saveLogToFile()
    {
        if (log_view_ == nullptr)
            return;
        const QString path = QFileDialog::getSaveFileName(
            this, QStringLiteral("保存运行日志"), QString(), QStringLiteral("日志 (*.log *.txt);;所有文件 (*.*)"));
        if (path.isEmpty())
            return;
        QFile file(path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            QTextStream stream(&file);
            stream << log_view_->toPlainText();
        }
    }

    void MainWindow::refreshAfterStage(int stage, bool ok)
    {
        if (!ok)
            return;
        switch (stage)
        {
        case 0:
            refreshFeatures();
            break;
        case 1:
            refreshPairs();
            refreshMap(1);
            break;
        case 2:
            refreshFeatures();
            refreshPairs();
            refreshMatches();
            refreshMap(2);
            break;
        case 3:
        case 4:
        case 5:
        case 6:
        case 7:
            refreshMap(stage);
            break;
        default:
            break;
        }
    }

    void MainWindow::refreshFeatures()
    {
        if (current_output_dir_.isEmpty())
            return;
        const QDir dir(current_output_dir_);
        const QString bin_path = dir.filePath(QStringLiteral("features.bin"));
        std::vector<FASTSFM_LYJ::FeatureFrameRecord> frames;
        std::string error;
        if (FASTSFM_LYJ::readFeatureBin(bin_path.toStdString(), frames, &error))
        {
            feature_view_->setFrames(frames);
            match_view_->setFeatures(frames);
            return;
        }
        // Legacy text artifacts (older outputs / other pipelines).
        const QString features_path = dir.filePath(QStringLiteral("features.txt"));
        if (FASTSFM_LYJ::readFeatureFile(features_path.toStdString(), frames, &error))
        {
            feature_view_->setFrames(frames);
            match_view_->setFeatures(frames);
            return;
        }
        const QString epipolar_path = dir.filePath(QStringLiteral("epipolar.txt"));
        FASTSFM_LYJ::EpipolarFileRecord epipolar;
        if (FASTSFM_LYJ::readEpipolarFile(epipolar_path.toStdString(), epipolar, &error) &&
            !epipolar.frames.empty())
        {
            feature_view_->setFrames(epipolar.frames);
            match_view_->setFeatures(epipolar.frames);
            return;
        }
        if (!QFileInfo::exists(bin_path) && !QFileInfo::exists(features_path))
        {
            feature_view_->clear();
            match_view_->setFeatures({});
        }
    }

    void MainWindow::refreshPairs()
    {
        if (current_output_dir_.isEmpty())
            return;
        const QDir dir(current_output_dir_);
        FASTSFM_LYJ::PairFileRecord pairs;
        std::string error;
        if (FASTSFM_LYJ::readPairBin(dir.filePath(QStringLiteral("pairs.bin")).toStdString(), pairs, &error))
            pair_matrix_view_->setPairs(pairs);
        else if (FASTSFM_LYJ::readPairFile(dir.filePath(QStringLiteral("pairs.txt")).toStdString(), pairs, &error))
            pair_matrix_view_->setPairs(pairs);
        else
            pair_matrix_view_->clear();
    }

    void MainWindow::refreshMatches()
    {
        if (current_output_dir_.isEmpty())
            return;
        std::string error;
        const QDir dir(current_output_dir_);
        FASTSFM_LYJ::EpipolarFileRecord epipolar;
        const QString matches_path = dir.filePath(QStringLiteral("matches.bin"));
        FASTSFM_LYJ::MatchFileRecord matches;
        if (FASTSFM_LYJ::readMatchBin(matches_path.toStdString(), matches, &error))
        {
            epipolar.frame_count = matches.frame_count;
            epipolar.pairs = matches.pairs;
            FASTSFM_LYJ::readFeatureBin(dir.filePath(QStringLiteral("features.bin")).toStdString(),
                                        epipolar.frames, &error);
            match_view_->setEpipolar(epipolar);
            match_view_->setFeatures(epipolar.frames);
        }
        else
        {
            const QString epipolar_path = dir.filePath(QStringLiteral("epipolar.txt"));
            if (FASTSFM_LYJ::readEpipolarFile(epipolar_path.toStdString(), epipolar, &error))
            {
                match_view_->setEpipolar(epipolar);
                match_view_->setFeatures(epipolar.frames);
            }
            else
            {
                match_view_->setEpipolar(FASTSFM_LYJ::EpipolarFileRecord{});
            }
        }

        const QString raw_path = dir.filePath(QStringLiteral("rawmatches.txt"));
        FASTSFM_LYJ::MatchFileRecord raw;
        if (FASTSFM_LYJ::readRawMatchFile(raw_path.toStdString(), raw, &error))
            match_view_->setRawMatches(raw);
        else
            match_view_->setRawMatches(FASTSFM_LYJ::MatchFileRecord{});

        if (!QFileInfo::exists(matches_path) &&
            !QFileInfo::exists(dir.filePath(QStringLiteral("epipolar.txt"))) &&
            !QFileInfo::exists(raw_path))
            match_view_->clear();
    }

    void MainWindow::refreshMap(int stage_hint)
    {
        if (map_view_ == nullptr)
            return;
        map_view_->setContext(current_dataset_dir_, current_output_dir_);
        map_view_->setPreferredStage(stage_hint);
        last_completed_stage_ = std::max(last_completed_stage_, stage_hint);
    }

    void MainWindow::updateArtifactStageStatuses()
    {
        const QDir dir(current_output_dir_);
        const struct
        {
            int stage;
            const char *file;
        } artifacts[] = {
            {0, "features.bin"},
            {1, "pairs.bin"},
            {2, "matches.bin"},
            {3, "poses_init.bin"},
            {4, "poses_rotation.bin"},
            {5, "poses_translation.bin"},
            {7, "points_optimized.bin"},
        };
        for (const auto &artifact : artifacts)
        {
            if (!QFileInfo::exists(dir.filePath(QString::fromLatin1(artifact.file))))
                continue;
            setStageStatus(artifact.stage,
                           QStringLiteral("● 已加载"),
                           kOkColor,
                           QString(),
                           QStringLiteral("已加载"),
                           QStringLiteral("已存在产物：") + QString::fromLatin1(artifact.file));
            stage_completed_[artifact.stage] = true;
        }
        // Stage 6 (triangulation) has no visualization artifact of its own;
        // a finished global optimization implies that triangulation finished.
        if (stage_completed_[7] && !stage_completed_[6])
        {
            setStageStatus(6,
                           QStringLiteral("● 已加载"),
                           kOkColor,
                           QString(),
                           QStringLiteral("已加载"),
                           QStringLiteral("由全局优化产物推断"));
            stage_completed_[6] = true;
        }
    }

    void MainWindow::refreshArtifacts()
    {
        if (worker_->isRunning())
            return;
        current_dataset_dir_ = dataset_edit_->text().trimmed();
        current_output_dir_ = output_edit_->text().trimmed();
        image_provider_.setDatasetDir(current_dataset_dir_);
        feature_view_->setDatasetDir(current_dataset_dir_);
        match_view_->setDatasetDir(current_dataset_dir_);
        output_status_label_->setText(QStringLiteral("输出：%1")
                                          .arg(current_output_dir_.isEmpty() ? QStringLiteral("-")
                                                                            : current_output_dir_));

        QApplication::setOverrideCursor(Qt::WaitCursor);
        refreshFeatures();
        refreshPairs();
        refreshMatches();
        refreshMap(last_completed_stage_ >= 0 ? last_completed_stage_ : 0);
        updateArtifactStageStatuses();
        QApplication::restoreOverrideCursor();
        updateStatusText(QStringLiteral("已刷新结果"));
    }

    bool MainWindow::openArtifacts(const QString &outputDir, const QString &datasetDir)
    {
        if (!outputDir.isEmpty())
            setOutputDir(outputDir);
        if (!datasetDir.isEmpty())
            setDatasetDir(datasetDir);
        current_output_dir_ = this->outputDir();
        current_dataset_dir_ = FASTSFM_UI::effectiveDatasetDir(this->datasetDir(), current_output_dir_);
        if (current_dataset_dir_ != this->datasetDir())
        {
            image_provider_.setDatasetDir(current_dataset_dir_);
            feature_view_->setDatasetDir(current_dataset_dir_);
            match_view_->setDatasetDir(current_dataset_dir_);
        }
        const QDir dir(current_output_dir_);
        int inferred_stage = -1;
        if (QFileInfo::exists(dir.filePath(QStringLiteral("points_optimized.bin"))) ||
            QFileInfo::exists(dir.filePath(QStringLiteral("poses_optimized.bin"))) ||
            QFileInfo::exists(dir.filePath(QStringLiteral("pointsAfterOptimize.txt"))) ||
            QFileInfo::exists(dir.filePath(QStringLiteral("globalPoses_triangle_optimized.txt"))))
            inferred_stage = 7;
        else if (QFileInfo::exists(dir.filePath(QStringLiteral("pointsBeforeOptimize.txt"))))
            inferred_stage = 6;
        else if (QFileInfo::exists(dir.filePath(QStringLiteral("poses_translation.bin"))) ||
                 QFileInfo::exists(dir.filePath(QStringLiteral("globalPoses.txt"))))
            inferred_stage = 5;
        else if (QFileInfo::exists(dir.filePath(QStringLiteral("poses_rotation.bin"))) ||
                 QFileInfo::exists(dir.filePath(QStringLiteral("globalPoses_rotation.txt"))))
            inferred_stage = 4;
        else if (QFileInfo::exists(dir.filePath(QStringLiteral("poses_init.bin"))) ||
                 QFileInfo::exists(dir.filePath(QStringLiteral("globalPoses_init.txt"))))
            inferred_stage = 3;
        last_completed_stage_ = inferred_stage;
        refreshArtifacts();
        const QStringList names = {QStringLiteral("features.bin"),
                                   QStringLiteral("pairs.bin"),
                                   QStringLiteral("matches.bin"),
                                   QStringLiteral("poses_translation.bin"),
                                   QStringLiteral("poses_optimized.bin"),
                                   QStringLiteral("points_optimized.bin"),
                                   QStringLiteral("features.txt"),
                                   QStringLiteral("epipolar.txt"),
                                   QStringLiteral("globalPoses.txt"),
                                   QStringLiteral("pointsAfterOptimize.txt")};
        for (const QString &name : names)
        {
            if (QFileInfo::exists(dir.filePath(name)))
                return true;
        }
        return false;
    }

    void MainWindow::setActiveTab(int index)
    {
        if (tabs_ != nullptr)
            tabs_->setCurrentIndex(std::clamp(index, 0, tabs_->count() - 1));
    }

    int MainWindow::tabCount() const
    {
        return tabs_ != nullptr ? tabs_->count() : 0;
    }

    bool MainWindow::saveScreenshot(const QString &path, int tabIndex)
    {
        setActiveTab(tabIndex);
        QApplication::processEvents(QEventLoop::AllEvents, 120);
        const QPixmap pixmap = grab();
        return pixmap.save(path);
    }

    void MainWindow::setMaxImages(int value)
    {
        reconstruction_frames_->setValue(std::max(0, value));
    }

    void MainWindow::setUseMesh(bool enabled)
    {
        use_mesh_->setChecked(enabled);
    }

    void MainWindow::startAllStagesForTest()
    {
        runAllStages();
    }

    void MainWindow::updateStatusText(const QString &message)
    {
        if (status_label_ != nullptr)
            status_label_->setText(message);
    }

    void MainWindow::loadSettings()
    {
        QSettings settings(QStringLiteral("FastSFM"), QStringLiteral("FastSFMStudio"));
        const QByteArray geometry = settings.value(QStringLiteral("geometry")).toByteArray();
        if (!geometry.isEmpty())
            restoreGeometry(geometry);
        dataset_edit_->setText(settings.value(QStringLiteral("dataset_dir")).toString());
        output_edit_->setText(settings.value(QStringLiteral("output_dir")).toString());
        vocabulary_edit_->setText(settings.value(QStringLiteral("vocabulary")).toString());
        feature_combo_->setCurrentIndex(qBound(0,
            settings.value(QStringLiteral("feature_backend_v2"), feature_combo_->currentIndex()).toInt(),
            feature_combo_->count() - 1));
        descriptor_combo_->setCurrentIndex(settings.value(QStringLiteral("descriptor_backend"), 0).toInt());
#ifdef SLAM_LYJ_WITH_VULKAN_ALIKED
        ai_max_points_->setValue(settings.value(QStringLiteral("aliked_max_points"), 4096).toInt());
        ai_guided_->setChecked(settings.value(QStringLiteral("aliked_guided"), true).toBool());
#endif
        fast_long_tracks_->setChecked(settings.value(QStringLiteral("fast_long_track_triangulation"), false).toBool());
        prior_pose_init_->setChecked(settings.value(QStringLiteral("multi_fish_prior_pose_init"), false).toBool());
        texture_mesh_align_->setChecked(settings.value(QStringLiteral("texture_mesh_align"), false).toBool());
        camera_combo_->setCurrentIndex(settings.value(QStringLiteral("camera_type"), 0).toInt());
        reconstruction_frames_->setValue(
            settings.value(QStringLiteral("reconstruction_frames"),
                           settings.value(QStringLiteral("max_images"), 0)).toInt());
        sequence_window_->setValue(settings.value(QStringLiteral("sequence_window"), 30).toInt());
        sequence_only_->setChecked(settings.value(QStringLiteral("sequence_only"), false).toBool());
        use_mesh_->setChecked(settings.value(QStringLiteral("use_mesh"), true).toBool());
        fix_rig_->setChecked(settings.value(QStringLiteral("fix_multi_camera_rig"), true).toBool());
        optimize_rig_->setChecked(settings.value(QStringLiteral("multi_fish_optimize_rig"), false).toBool());
        camera_mode_combo_->setCurrentIndex(
            settings.value(QStringLiteral("multi_fish_camera"), 0).toInt());
        edge_features_->setChecked(settings.value(QStringLiteral("edge_features"), false).toBool());
        fastmap_->setChecked(settings.value(QStringLiteral("fastmap"), false).toBool());
        rotation_iterations_->setValue(settings.value(QStringLiteral("rotation_iterations"), 30).toInt());
        translation_iterations_->setValue(settings.value(QStringLiteral("translation_iterations"), 30).toInt());
        ba_iterations_->setValue(settings.value(QStringLiteral("ba_iterations"), 10).toInt());
        const int tab = settings.value(QStringLiteral("active_tab"), 0).toInt();
        if (tab >= 0 && tab < tabCount())
            setActiveTab(tab);
        updateMultiCameraOption();
    }

    void MainWindow::saveSettings()
    {
        QSettings settings(QStringLiteral("FastSFM"), QStringLiteral("FastSFMStudio"));
        settings.setValue(QStringLiteral("geometry"), saveGeometry());
        settings.setValue(QStringLiteral("dataset_dir"), dataset_edit_->text());
        settings.setValue(QStringLiteral("output_dir"), output_edit_->text());
        settings.setValue(QStringLiteral("vocabulary"), vocabulary_edit_->text());
        settings.setValue(QStringLiteral("feature_backend_v2"), feature_combo_->currentIndex());
        settings.setValue(QStringLiteral("descriptor_backend"), descriptor_combo_->currentIndex());
#ifdef SLAM_LYJ_WITH_VULKAN_ALIKED
        settings.setValue(QStringLiteral("aliked_max_points"), ai_max_points_->value());
        settings.setValue(QStringLiteral("aliked_guided"), ai_guided_->isChecked());
#endif
        settings.setValue(QStringLiteral("fast_long_track_triangulation"), fast_long_tracks_->isChecked());
        settings.setValue(QStringLiteral("multi_fish_prior_pose_init"), prior_pose_init_->isChecked());
        settings.setValue(QStringLiteral("texture_mesh_align"), texture_mesh_align_->isChecked());
        settings.setValue(QStringLiteral("camera_type"), camera_combo_->currentIndex());
        settings.setValue(QStringLiteral("reconstruction_frames"), reconstruction_frames_->value());
        settings.setValue(QStringLiteral("sequence_window"), sequence_window_->value());
        settings.setValue(QStringLiteral("sequence_only"), sequence_only_->isChecked());
        settings.setValue(QStringLiteral("use_mesh"), use_mesh_->isChecked());
        settings.setValue(QStringLiteral("fix_multi_camera_rig"), fix_rig_->isChecked());
        settings.setValue(QStringLiteral("multi_fish_optimize_rig"), optimize_rig_->isChecked());
        settings.setValue(QStringLiteral("multi_fish_camera"), camera_mode_combo_->currentIndex());
        settings.setValue(QStringLiteral("edge_features"), edge_features_->isChecked());
        settings.setValue(QStringLiteral("fastmap"), fastmap_->isChecked());
        settings.setValue(QStringLiteral("rotation_iterations"), rotation_iterations_->value());
        settings.setValue(QStringLiteral("translation_iterations"), translation_iterations_->value());
        settings.setValue(QStringLiteral("ba_iterations"), ba_iterations_->value());
        settings.setValue(QStringLiteral("active_tab"), tabs_ != nullptr ? tabs_->currentIndex() : 0);
    }

    void MainWindow::closeEvent(QCloseEvent *event)
    {
        if (worker_ != nullptr && worker_->isRunning())
        {
            QMessageBox::information(this, QStringLiteral("正在运行"),
                                     QStringLiteral("重建流程正在运行。请先点击“停止”，等待当前阶段结束后再退出。"));
            event->ignore();
            return;
        }
        saveSettings();
        event->accept();
    }
}
