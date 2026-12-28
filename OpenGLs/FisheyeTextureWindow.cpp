#include "FisheyeTextureWindow.h"

#include "FisheyeTexture.h"
#include "OpenGLWidgetMesh.h"
#include "ViewerTheme.h"

#if defined(_MSC_VER)
#pragma execution_character_set("utf-8")
#endif

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <vector>

namespace QT_LYJ
{
	namespace
	{
		/// QComboBox 在自定义 QSS 下不显示下拉箭头，这里补一个轻量三角箭头。
		class ArrowComboBox : public QComboBox
		{
		public:
			using QComboBox::QComboBox;

		protected:
			void paintEvent(QPaintEvent* event) override
			{
				QComboBox::paintEvent(event);
				QPainter painter(this);
				painter.setRenderHint(QPainter::Antialiasing, true);
				const qreal centerX = width() - 15.0;
				const qreal centerY = height() * 0.5;
				QPolygonF triangle;
				triangle << QPointF(centerX - 4.0, centerY - 2.0)
					<< QPointF(centerX + 4.0, centerY - 2.0)
					<< QPointF(centerX, centerY + 3.0);
				painter.setPen(Qt::NoPen);
				painter.setBrush(QColor(150, 160, 174));
				painter.drawPolygon(triangle);
			}
		};

		QString fromUtf8(const char* text)
		{
			return QString::fromUtf8(text);
		}

		QWidget* makePathRow(QWidget* parent, QLineEdit* edit, QPushButton* firstButton,
			QPushButton* secondButton = nullptr)
		{
			QWidget* row = new QWidget(parent);
			QHBoxLayout* layout = new QHBoxLayout(row);
			layout->setContentsMargins(0, 0, 0, 0);
			layout->setSpacing(6);
			layout->addWidget(edit, 1);
			if (firstButton)
			{
				firstButton->setCursor(Qt::PointingHandCursor);
				layout->addWidget(firstButton);
			}
			if (secondButton)
			{
				secondButton->setCursor(Qt::PointingHandCursor);
				layout->addWidget(secondButton);
			}
			return row;
		}

		QFrame* makeSeparator()
		{
			QFrame* line = new QFrame;
			line->setFrameShape(QFrame::VLine);
			line->setStyleSheet(QStringLiteral("color: #2e3641; background: #2e3641;"));
			line->setFixedWidth(1);
			return line;
		}

		QString cameraSummary(const ProjectorCamera& camera)
		{
			QString text = QStringLiteral("%1 x %2  |  %3")
				.arg(camera.width).arg(camera.height)
				.arg(camera.model == ProjectorCameraModel::Fisheye
					? fromUtf8(u8"鱼眼 OPENCV_FISHEYE")
					: fromUtf8(u8"针孔 PINHOLE"));
			text += QStringLiteral("\nfx %1  fy %2\ncx %3  cy %4")
				.arg(camera.parameters[0], 0, 'f', 3)
				.arg(camera.parameters[1], 0, 'f', 3)
				.arg(camera.parameters[2], 0, 'f', 3)
				.arg(camera.parameters[3], 0, 'f', 3);
			if (camera.model == ProjectorCameraModel::Fisheye)
			{
				text += QStringLiteral("\nk %1  %2  %3  %4")
					.arg(camera.parameters[4], 0, 'f', 6)
					.arg(camera.parameters[5], 0, 'f', 6)
					.arg(camera.parameters[6], 0, 'f', 6)
					.arg(camera.parameters[7], 0, 'f', 6);
			}
			return text;
		}
	}

	// ------------------------------------------------------------------ 配置对话框
	FisheyeTextureDialog::FisheyeTextureDialog(QWidget* parent) : QDialog(parent)
	{
		setWindowTitle(fromUtf8(u8"贴图预览"));
		setModal(true);
		resize(760, 520);

		QVBoxLayout* layout = new QVBoxLayout(this);
		layout->setContentsMargins(24, 22, 24, 20);
		layout->setSpacing(14);

		QLabel* title = new QLabel(fromUtf8(u8"贴图预览"), this);
		title->setObjectName(QStringLiteral("title"));
		layout->addWidget(title);
		QLabel* subtitle = new QLabel(
			fromUtf8(u8"支持鱼眼双目（Tcws + Tlr）和单目鱼眼或针孔（cam_*.txt + rt_*.txt）数据集。"), this);
		subtitle->setObjectName(QStringLiteral("subtitle"));
		layout->addWidget(subtitle);

		QGroupBox* dataGroup = new QGroupBox(fromUtf8(u8"数据"), this);
		QFormLayout* dataForm = new QFormLayout(dataGroup);
		dataForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
		dataForm->setHorizontalSpacing(14);
		dataForm->setVerticalSpacing(10);

		datasetEdit_ = new QLineEdit(dataGroup);
		datasetEdit_->setPlaceholderText(fromUtf8(u8"鱼眼含 images/cam0、cams、Tcws；单目含 *.jpg、cam_*.txt"));
		QPushButton* datasetBrowse = new QPushButton(fromUtf8(u8"浏览…"), dataGroup);
		QPushButton* datasetAuto = new QPushButton(fromUtf8(u8"自动识别"), dataGroup);
		dataForm->addRow(fromUtf8(u8"数据集目录"), makePathRow(dataGroup, datasetEdit_, datasetBrowse, datasetAuto));

		poseEdit_ = new QLineEdit(dataGroup);
		poseEdit_->setPlaceholderText(fromUtf8(u8"单目 rt_*.txt 所在目录，留空则使用数据集目录"));
		QPushButton* poseBrowse = new QPushButton(fromUtf8(u8"浏览…"), dataGroup);
		dataForm->addRow(fromUtf8(u8"单目位姿目录"), makePathRow(dataGroup, poseEdit_, poseBrowse));
		connect(poseBrowse, &QPushButton::clicked, this, [this]()
			{
				const QString path = QFileDialog::getExistingDirectory(this,
					fromUtf8(u8"选择 rt_*.txt 目录"), poseEdit_->text());
				if (!path.isEmpty())
					poseEdit_->setText(path);
			});

		meshEdit_ = new QLineEdit(dataGroup);
		meshEdit_->setPlaceholderText(fromUtf8(u8"PLY 网格（三角面或四边面，点云会自动寻找同目录的 *_mesh.ply）"));
		QPushButton* meshBrowse = new QPushButton(fromUtf8(u8"浏览…"), dataGroup);
		dataForm->addRow(fromUtf8(u8"网格文件"), makePathRow(dataGroup, meshEdit_, meshBrowse));

		layout->addWidget(dataGroup);

		QGroupBox* previewGroup = new QGroupBox(fromUtf8(u8"预览设置"), this);
		QFormLayout* previewForm = new QFormLayout(previewGroup);
		previewForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
		previewForm->setHorizontalSpacing(14);
		previewForm->setVerticalSpacing(10);

		poseSourceBox_ = new ArrowComboBox(previewGroup);
		poseSourceBox_->addItem(fromUtf8(u8"Tcws + Tlr（自动把网格对齐到 Tcws 坐标系）"));
		poseSourceBox_->addItem(fromUtf8(u8"Tcws + Tlr（网格已经是 Tcws 坐标系）"));
		poseSourceBox_->addItem(fromUtf8(u8"COLMAP 稀疏位姿（与 COLMAP 坐标系网格一致）"));
		previewForm->addRow(fromUtf8(u8"位姿来源"), poseSourceBox_);

		QWidget* rangeRow = new QWidget(previewGroup);
		QHBoxLayout* rangeLayout = new QHBoxLayout(rangeRow);
		rangeLayout->setContentsMargins(0, 0, 0, 0);
		rangeLayout->setSpacing(8);
		startFrameSpin_ = new QSpinBox(rangeRow);
		startFrameSpin_->setButtonSymbols(QAbstractSpinBox::NoButtons);
		startFrameSpin_->setRange(0, 1000000);
		startFrameSpin_->setValue(0);
		startFrameSpin_->setPrefix(fromUtf8(u8"从 "));
		endFrameSpin_ = new QSpinBox(rangeRow);
		endFrameSpin_->setButtonSymbols(QAbstractSpinBox::NoButtons);
		endFrameSpin_->setRange(0, 1000000);
		endFrameSpin_->setValue(0);
		endFrameSpin_->setSpecialValueText(fromUtf8(u8"全部"));
		endFrameSpin_->setPrefix(fromUtf8(u8"到 "));
		rangeLayout->addWidget(startFrameSpin_);
		rangeLayout->addWidget(endFrameSpin_);
		rangeLayout->addStretch(1);
		previewForm->addRow(fromUtf8(u8"帧范围"), rangeRow);

		textureSizeBox_ = new ArrowComboBox(previewGroup);
		textureSizeBox_->addItem(QStringLiteral("768"), 768);
		textureSizeBox_->addItem(QStringLiteral("1024"), 1024);
		textureSizeBox_->addItem(QStringLiteral("1440"), 1440);
		textureSizeBox_->addItem(QStringLiteral("2048"), 2048);
		textureSizeBox_->setCurrentIndex(1);
		previewForm->addRow(fromUtf8(u8"纹理分辨率"), textureSizeBox_);

		pointCloudCheck_ = new QCheckBox(fromUtf8(u8"无面片时按点云贴图（纹理更稳定）"), previewGroup);
		pointCloudCheck_->setChecked(false);
		previewForm->addRow(QString(), pointCloudCheck_);

		millimeterCheck_ = new QCheckBox(fromUtf8(u8"单目 rt_*.txt 为毫米单位（网格/位姿 ×0.001）"), previewGroup);
		millimeterCheck_->setChecked(true);
		previewForm->addRow(QString(), millimeterCheck_);

		layout->addWidget(previewGroup);
		layout->addStretch(1);

		QHBoxLayout* buttons = new QHBoxLayout;
		buttons->addStretch(1);
		QPushButton* cancel = new QPushButton(fromUtf8(u8"取消"), this);
		QPushButton* accept = new QPushButton(fromUtf8(u8"开始预览"), this);
		accept->setObjectName(QStringLiteral("primary"));
		accept->setDefault(true);
		buttons->addWidget(cancel);
		buttons->addWidget(accept);
		layout->addLayout(buttons);

		connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
		connect(accept, &QPushButton::clicked, this, &FisheyeTextureDialog::accept);
		connect(datasetBrowse, &QPushButton::clicked, this, &FisheyeTextureDialog::browseDataset);
		connect(datasetAuto, &QPushButton::clicked, this, &FisheyeTextureDialog::autoFillMesh);
		connect(meshBrowse, &QPushButton::clicked, this, &FisheyeTextureDialog::browseMesh);

		QSettings settings(QStringLiteral("QT_LYJ"), QStringLiteral("FisheyeTexture"));
		datasetEdit_->setText(settings.value(QStringLiteral("datasetRoot")).toString());
		poseEdit_->setText(settings.value(QStringLiteral("poseRoot")).toString());
		meshEdit_->setText(settings.value(QStringLiteral("meshPath")).toString());
		const int poseSource = settings.value(QStringLiteral("poseSource"), 0).toInt();
		poseSourceBox_->setCurrentIndex(std::clamp(poseSource, 0, 2));
		const int textureSize = settings.value(QStringLiteral("textureSize"), 1024).toInt();
		const int textureIndex = textureSizeBox_->findData(textureSize);
		if (textureIndex >= 0)
			textureSizeBox_->setCurrentIndex(textureIndex);
		pointCloudCheck_->setChecked(settings.value(QStringLiteral("pointCloud"), false).toBool());
		millimeterCheck_->setChecked(settings.value(QStringLiteral("millimeter"), true).toBool());
	}

	QString FisheyeTextureDialog::datasetRoot() const
	{
		return datasetEdit_->text().trimmed();
	}

	QString FisheyeTextureDialog::poseRoot() const
	{
		return poseEdit_->text().trimmed();
	}

	QString FisheyeTextureDialog::meshPath() const
	{
		return meshEdit_->text().trimmed();
	}

	FisheyeTextureOptions FisheyeTextureDialog::options() const
	{
		FisheyeTextureOptions options;
		options.datasetRoot = datasetEdit_->text().trimmed().toStdString();
		options.poseRoot = poseEdit_->text().trimmed().toStdString();
		options.meshPath = meshEdit_->text().trimmed().toStdString();
		const int source = poseSourceBox_->currentIndex();
		options.poseSource = source >= 2 ? 1 : 0;
		options.alignMesh = source == 0;
		options.startFrame = startFrameSpin_->value();
		options.endFrame = endFrameSpin_->value() == 0 ? -1 : endFrameSpin_->value();
		options.textureSize = textureSizeBox_->currentData().toInt();
		options.pointCloudWhenNoFaces = pointCloudCheck_->isChecked();
		options.millimeterUnits = millimeterCheck_->isChecked();
		return options;
	}

	void FisheyeTextureDialog::browseDataset()
	{
		const QString path = QFileDialog::getExistingDirectory(this,
			fromUtf8(u8"选择数据集目录"), datasetEdit_->text());
		if (!path.isEmpty())
			datasetEdit_->setText(path);
	}

	void FisheyeTextureDialog::browseMesh()
	{
		const QString path = QFileDialog::getOpenFileName(this,
			fromUtf8(u8"选择网格 PLY"), meshEdit_->text(),
			fromUtf8(u8"PLY 网格 (*.ply);;所有文件 (*.*)"));
		if (!path.isEmpty())
			meshEdit_->setText(path);
	}

	void FisheyeTextureDialog::autoFillMesh()
	{
		const QString root = datasetEdit_->text().trimmed();
		if (root.isEmpty())
		{
			browseDataset();
			return;
		}
		QDir dir(root);
		if (!dir.exists())
		{
			QMessageBox::warning(this, fromUtf8(u8"路径无效"),
				fromUtf8(u8"数据集目录不存在。"));
			return;
		}
		if (!dir.exists(QStringLiteral("Tcws")) && !dir.exists(QStringLiteral("images")) &&
			!dir.exists(QStringLiteral("cam_0.txt")))
		{
			QMessageBox::warning(this, fromUtf8(u8"数据集结构不符"),
				fromUtf8(u8"请选择含 cam_0.txt 的单目目录或含 Tcws/、images/ 的双目目录。"));
			return;
		}

		if (meshEdit_->text().trimmed().isEmpty())
		{
			const QStringList candidates = dir.entryList(
				QStringList() << QStringLiteral("*_mesh.ply") << QStringLiteral("mesh.ply") << QStringLiteral("*.ply"),
				QDir::Files, QDir::Name);
			if (!candidates.isEmpty())
				meshEdit_->setText(dir.filePath(candidates.first()));
		}
		endFrameSpin_->setValue(0);
	}

	void FisheyeTextureDialog::accept()
	{
		const QString dataset = datasetEdit_->text().trimmed();
		const QString mesh = meshEdit_->text().trimmed();
		if (dataset.isEmpty() || !QFileInfo(dataset).isDir())
		{
			QMessageBox::warning(this, fromUtf8(u8"路径无效"),
				fromUtf8(u8"请选择有效的数据集目录。"));
			return;
		}
		if (mesh.isEmpty() || !QFileInfo(mesh).isFile())
		{
			QMessageBox::warning(this, fromUtf8(u8"路径无效"),
				fromUtf8(u8"请选择有效的 PLY 网格文件。"));
			return;
		}
		QSettings settings(QStringLiteral("QT_LYJ"), QStringLiteral("FisheyeTexture"));
		settings.setValue(QStringLiteral("datasetRoot"), dataset);
		settings.setValue(QStringLiteral("poseRoot"), poseEdit_->text().trimmed());
		settings.setValue(QStringLiteral("meshPath"), mesh);
		settings.setValue(QStringLiteral("poseSource"), poseSourceBox_->currentIndex());
		settings.setValue(QStringLiteral("textureSize"), textureSizeBox_->currentData().toInt());
		settings.setValue(QStringLiteral("pointCloud"), pointCloudCheck_->isChecked());
		settings.setValue(QStringLiteral("millimeter"), millimeterCheck_->isChecked());
		QDialog::accept();
	}

	// ------------------------------------------------------------------ 预览窗口
	FisheyeTextureWindow::FisheyeTextureWindow(std::shared_ptr<FisheyeTextureDataset> dataset,
		QWidget* parent) : QDialog(parent), dataset_(std::move(dataset))
	{
		setAttribute(Qt::WA_DeleteOnClose);
		setWindowTitle(fromUtf8(u8"贴图预览") +
			(dataset_ ? QStringLiteral(" | ") + QString::fromStdString(dataset_->datasetName()) : QString()));
		setWindowFlags(windowFlags() | Qt::WindowMinimizeButtonHint | Qt::WindowMaximizeButtonHint);
		resize(1680, 1000);
		buildUi();
	}

	FisheyeTextureWindow::~FisheyeTextureWindow() = default;

	void FisheyeTextureWindow::keyPressEvent(QKeyEvent* event)
	{
		if (viewport_ && viewport_->handleViewControlKey(event))
		{
			event->accept();
			return;
		}
		// 作为独立预览窗口（无父窗口）时，Esc 不关闭窗口，避免误触退出；
		// 从配置对话框打开时仍然允许 Esc 返回。
		if (event->key() == Qt::Key_Escape && !parentWidget())
		{
			event->accept();
			return;
		}
		QDialog::keyPressEvent(event);
	}

	void FisheyeTextureWindow::buildUi()
	{
		QHBoxLayout* content = new QHBoxLayout(this);
		content->setContentsMargins(14, 14, 14, 14);
		content->setSpacing(12);

		QVBoxLayout* left = new QVBoxLayout;
		left->setSpacing(10);

		QFrame* toolbar = new QFrame(this);
		toolbar->setObjectName(QStringLiteral("toolbar"));
		QHBoxLayout* toolbarLayout = new QHBoxLayout(toolbar);
		toolbarLayout->setContentsMargins(12, 8, 12, 8);
		toolbarLayout->setSpacing(8);

		QPushButton* previous = new QPushButton(fromUtf8(u8"上一帧"), toolbar);
		QPushButton* next = new QPushButton(fromUtf8(u8"下一帧"), toolbar);
		previous->setMinimumWidth(64);
		next->setMinimumWidth(64);
		previous->setToolTip(fromUtf8(u8"上一帧（←）"));
		next->setToolTip(fromUtf8(u8"下一帧（→）"));
		previous->setCursor(Qt::PointingHandCursor);
		next->setCursor(Qt::PointingHandCursor);

		frameSlider_ = new QSlider(Qt::Horizontal, toolbar);
		frameSlider_->setRange(0, 0);
		frameLabel_ = new QLabel(QStringLiteral("0 / 0"), toolbar);
		frameLabel_->setObjectName(QStringLiteral("info"));
		frameLabel_->setMinimumWidth(110);
		frameLabel_->setAlignment(Qt::AlignCenter);

		toolbarLayout->addWidget(previous);
		toolbarLayout->addWidget(next);
		toolbarLayout->addWidget(frameSlider_, 1);
		toolbarLayout->addWidget(frameLabel_);
		toolbarLayout->addWidget(makeSeparator());

		QButtonGroup* sideGroup = new QButtonGroup(this);
		sideGroup->setExclusive(true);
		leftButton_ = new QPushButton(fromUtf8(u8"左目"), toolbar);
		rightButton_ = new QPushButton(fromUtf8(u8"右目"), toolbar);
		for (QPushButton* button : { leftButton_, rightButton_ })
		{
			button->setCheckable(true);
			button->setCursor(Qt::PointingHandCursor);
			button->setObjectName(QStringLiteral("segment"));
			button->setStyleSheet(QStringLiteral(
				"QPushButton { padding: 5px 14px; border-radius: 6px; }"
				"QPushButton:checked { background: #4f8cff; color: #ffffff; border-color: #4f8cff; }"));
			sideGroup->addButton(button);
			toolbarLayout->addWidget(button);
		}
		leftButton_->setChecked(true);

		toolbarLayout->addWidget(makeSeparator());
		verticesCheck_ = new QCheckBox(fromUtf8(u8"点云"), toolbar);
		facesCheck_ = new QCheckBox(fromUtf8(u8"网格"), toolbar);
		textureCheck_ = new QCheckBox(fromUtf8(u8"贴图"), toolbar);
		facesCheck_->setChecked(true);
		textureCheck_->setChecked(true);
		toolbarLayout->addWidget(verticesCheck_);
		toolbarLayout->addWidget(facesCheck_);
		toolbarLayout->addWidget(textureCheck_);
		toolbarLayout->addStretch(1);

		followCameraCheck_ = new QCheckBox(fromUtf8(u8"跟随相机"), toolbar);
		followCameraCheck_->setToolTip(fromUtf8(u8"勾选后，切帧或切换左右目时同步调整观察视角"));
		toolbarLayout->addWidget(followCameraCheck_);
		QPushButton* cameraView = new QPushButton(fromUtf8(u8"相机视角"), toolbar);
		cameraView->setCursor(Qt::PointingHandCursor);
		cameraView->setToolTip(fromUtf8(u8"将视角对准当前帧相机一次"));
		QPushButton* reset = new QPushButton(fromUtf8(u8"重置视角"), toolbar);
		reset->setCursor(Qt::PointingHandCursor);
		toolbarLayout->addWidget(cameraView);
		toolbarLayout->addWidget(reset);

		left->addWidget(toolbar);

		viewport_ = new MyOpenGLWidgetTs(1280, 860, this);
		QFrame* viewportFrame = new QFrame(this);
		viewportFrame->setObjectName(QStringLiteral("card"));
		viewportFrame->setStyleSheet(QStringLiteral(
			"QFrame#card { border: 1px solid #2b323d; border-radius: 10px; }"));
		QVBoxLayout* viewportLayout = new QVBoxLayout(viewportFrame);
		viewportLayout->setContentsMargins(1, 1, 1, 1);
		viewportLayout->addWidget(viewport_);
		left->addWidget(viewportFrame, 1);

		QLabel* hint = new QLabel(
			fromUtf8(u8"←/→ 切帧  ·  W/A/S/D 移动  ·  Q/E 缩放  ·  B 切换左右目  ·  T 贴图  ·  F 网格  ·  V 点云  ·  R 重置  ·  "
				u8"左键旋转 / Ctrl+左键·中键·右键平移 / Shift+左键拖动缩放 / 滚轮缩放  ·  悬停面片查看原图"),
			this);
		hint->setObjectName(QStringLiteral("info"));
		left->addWidget(hint);

		content->addLayout(left, 1);

		QFrame* panel = new QFrame(this);
		panel->setObjectName(QStringLiteral("panel"));
		panel->setFixedWidth(330);
		QVBoxLayout* panelLayout = new QVBoxLayout(panel);
		panelLayout->setContentsMargins(16, 16, 16, 16);
		panelLayout->setSpacing(8);

		QLabel* frameTitle = new QLabel(fromUtf8(u8"当前帧"), panel);
		frameTitle->setObjectName(QStringLiteral("sectionTitle"));
		panelLayout->addWidget(frameTitle);
		imageLabel_ = new QLabel(panel);
		imageLabel_->setObjectName(QStringLiteral("info"));
		imageLabel_->setWordWrap(true);
		panelLayout->addWidget(imageLabel_);
		cameraLabel_ = new QLabel(panel);
		cameraLabel_->setObjectName(QStringLiteral("info"));
		panelLayout->addWidget(cameraLabel_);

		QLabel* poseTitle = new QLabel(fromUtf8(u8"位姿目录"), panel);
		poseTitle->setObjectName(QStringLiteral("sectionTitle"));
		panelLayout->addSpacing(6);
		panelLayout->addWidget(poseTitle);
		poseDirLabel_ = new QLabel(panel);
		poseDirLabel_->setObjectName(QStringLiteral("info"));
		poseDirLabel_->setWordWrap(true);
		poseDirLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
		if (dataset_)
			poseDirLabel_->setText(QString::fromStdString(dataset_->poseRoot()));
		panelLayout->addWidget(poseDirLabel_);
		QPushButton* poseDirButton = new QPushButton(fromUtf8(u8"切换位姿目录…"), panel);
		poseDirButton->setCursor(Qt::PointingHandCursor);
		poseDirButton->setToolTip(fromUtf8(u8"选择 rt_*.txt / tcw_*.txt / poses_texture_mesh.bin 所在目录，重新加载所有帧的位姿"));
		panelLayout->addWidget(poseDirButton);
		connect(poseDirButton, &QPushButton::clicked, this, &FisheyeTextureWindow::onChoosePoseDir);

		QLabel* previewTitle = new QLabel(fromUtf8(u8"面片纹理"), panel);
		previewTitle->setObjectName(QStringLiteral("sectionTitle"));
		panelLayout->addSpacing(6);
		panelLayout->addWidget(previewTitle);
		previewLabel_ = new QLabel(panel);
		previewLabel_->setAlignment(Qt::AlignCenter);
		previewLabel_->setMinimumHeight(230);
		previewLabel_->setStyleSheet(QStringLiteral(
			"background: #101318; border: 1px solid #2b323d; border-radius: 8px; color: #6f7886;"));
		previewLabel_->setText(fromUtf8(u8"悬停网格查看对应的鱼眼图像区域"));
		panelLayout->addWidget(previewLabel_, 1);
		previewInfo_ = new QLabel(panel);
		previewInfo_->setObjectName(QStringLiteral("info"));
		previewInfo_->setAlignment(Qt::AlignCenter);
		panelLayout->addWidget(previewInfo_);

		QLabel* datasetTitle = new QLabel(fromUtf8(u8"数据集"), panel);
		datasetTitle->setObjectName(QStringLiteral("sectionTitle"));
		panelLayout->addSpacing(6);
		panelLayout->addWidget(datasetTitle);
		statusLabel_ = new QLabel(panel);
		statusLabel_->setObjectName(QStringLiteral("info"));
		statusLabel_->setWordWrap(true);
		statusLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
		if (dataset_)
			statusLabel_->setText(QString::fromStdString(dataset_->statusText()));
		panelLayout->addWidget(statusLabel_);
		panelLayout->addStretch(1);

		content->addWidget(panel);

		if (dataset_ && dataset_->frameCount() > 0)
		{
			const std::vector<Eigen::Vector3f>& vertices = dataset_->vertices();
			const std::vector<unsigned int>& indices = dataset_->indices();
			std::vector<float> positions;
			positions.reserve(vertices.size() * 3);
			for (const Eigen::Vector3f& vertex : vertices)
			{
				positions.push_back(vertex.x());
				positions.push_back(vertex.y());
				positions.push_back(vertex.z());
			}
			viewport_->setVertices(positions.data(), vertices.size());
			const bool pointCloudMode = indices.empty();
			if (!pointCloudMode)
				viewport_->setIndices(indices.data(), indices.size() / 3);
			viewport_->setLazyFrames(dataset_->frameCount(),
				[dataset = dataset_](size_t frame, int side, QImage& image,
					COMMON_LYJ::Pose3D& pose, ProjectorCamera& camera) -> bool
				{
					if (!dataset->image(frame, side, image, camera))
						return false;
					pose = dataset->pose(frame, side);
					return true;
				});
			viewport_->setDrawVertices(pointCloudMode);
			viewport_->setDrawFaces(!pointCloudMode);
			viewport_->setDrawTexture(true);
			viewport_->setPointSize(pointCloudMode ? 3.0f : 10.0f);
			verticesCheck_->setChecked(pointCloudMode);
			facesCheck_->setChecked(!pointCloudMode);
			if (dataset_->monocular())
			{
				rightButton_->setVisible(false);
				leftButton_->setText(fromUtf8(u8"单目"));
			}
			// 默认从当前帧相机视角开始，便于直接对照鱼眼原图检查贴图。
			viewport_->setInitialPoseView(dataset_->pose(0, 0));
			viewport_->setTexturePreviewCallback(
				[this](const QImage& image, int faceId, const QPointF& uv)
				{
					if (image.isNull() || faceId < 0)
					{
						previewLabel_->setPixmap(QPixmap());
						previewLabel_->setText(fromUtf8(u8"悬停网格查看对应的鱼眼图像区域"));
						previewInfo_->clear();
						return;
					}
					const QSize target = previewLabel_->size() - QSize(8, 8);
					previewLabel_->setPixmap(QPixmap::fromImage(image).scaled(
						target, Qt::KeepAspectRatio, Qt::SmoothTransformation));
					previewInfo_->setText(QStringLiteral("面片 %1   UV (%2, %3)")
						.arg(faceId)
						.arg(uv.x(), 0, 'f', 5)
						.arg(uv.y(), 0, 'f', 5));
				});

			frameSlider_->setRange(0, static_cast<int>(dataset_->frameCount()) - 1);
			frameSlider_->setValue(0);
			updateFrameInfo();
		}

		connect(frameSlider_, &QSlider::valueChanged, this, &FisheyeTextureWindow::onFrameSliderChanged);
		connect(previous, &QPushButton::clicked, this, [this]()
			{
				frameSlider_->setValue(std::max(0, frameSlider_->value() - 1));
			});
		connect(next, &QPushButton::clicked, this, [this]()
			{
				frameSlider_->setValue(std::min(frameSlider_->maximum(), frameSlider_->value() + 1));
			});
		connect(viewport_, &MyOpenGLWidgetTs::frameChanged, frameSlider_, &QSlider::setValue);
		connect(viewport_, &MyOpenGLWidgetTs::sideChanged, this, &FisheyeTextureWindow::onSideChanged);
		connect(leftButton_, &QPushButton::clicked, this, [this]() { onSideChanged(0); });
		connect(rightButton_, &QPushButton::clicked, this, [this]() { onSideChanged(1); });
		connect(verticesCheck_, &QCheckBox::toggled, viewport_, [this](bool checked)
			{
				viewport_->setDrawVertices(checked);
				viewport_->update();
			});
		connect(facesCheck_, &QCheckBox::toggled, viewport_, [this](bool checked)
			{
				viewport_->setDrawFaces(checked);
				viewport_->update();
			});
		connect(textureCheck_, &QCheckBox::toggled, viewport_, [this](bool checked)
			{
				viewport_->setDrawTexture(checked);
				viewport_->update();
			});
		connect(reset, &QPushButton::clicked, this, &FisheyeTextureWindow::onResetView);
		connect(cameraView, &QPushButton::clicked, this, &FisheyeTextureWindow::showCurrentCameraView);
		connect(followCameraCheck_, &QCheckBox::toggled, this, [this](bool checked)
			{
				if (checked)
					showCurrentCameraView();
			});
	}

	void FisheyeTextureWindow::onChoosePoseDir()
	{
		if (!dataset_ || dataset_->frameCount() == 0)
			return;
		const QString start = QString::fromStdString(dataset_->poseRoot());
		const QString dir = QFileDialog::getExistingDirectory(this,
			fromUtf8(u8"选择位姿目录（rt_*.txt / tcw_*.txt / poses_texture_mesh.bin）"), start);
		if (dir.isEmpty())
			return;
		QApplication::setOverrideCursor(Qt::WaitCursor);
		std::string error;
		const bool ok = dataset_->reloadPoses(dir.toStdString(), &error);
		QApplication::restoreOverrideCursor();
		if (!ok)
		{
			QMessageBox::critical(this, fromUtf8(u8"位姿目录加载失败"), QString::fromStdString(error));
			return;
		}
		poseDirLabel_->setText(QString::fromStdString(dataset_->poseRoot()));
		if (viewport_)
		{
			viewport_->makeCurrent();
			viewport_->invalidateLazyTextures();
			viewport_->doneCurrent();
			if (followCameraCheck_ && followCameraCheck_->isChecked())
				showCurrentCameraView();
			viewport_->update();
		}
		updateFrameInfo();
	}

	void FisheyeTextureWindow::showCurrentCameraView()
	{
		if (!dataset_ || dataset_->frameCount() == 0)
			return;
		viewport_->showCameraView(dataset_->pose(
			static_cast<size_t>(viewport_->currentFrame()), viewport_->currentSide()));
	}

	void FisheyeTextureWindow::onFrameSliderChanged(int value)
	{
		viewport_->setCurrentFrame(value);
		if (followCameraCheck_->isChecked())
			showCurrentCameraView();
		updateFrameInfo();
	}

	void FisheyeTextureWindow::onSideChanged(int side)
	{
		if (dataset_ && dataset_->monocular())
			side = 0;
		side = side == 0 ? 0 : 1;
		viewport_->setSide(side);
		leftButton_->setChecked(side == 0);
		rightButton_->setChecked(side == 1);
		if (followCameraCheck_->isChecked())
			showCurrentCameraView();
		updateFrameInfo();
	}

	void FisheyeTextureWindow::onResetView()
	{
		viewport_->resetView();
	}

	void FisheyeTextureWindow::setInitialFrame(int frame, int side)
	{
		if (!dataset_ || dataset_->frameCount() == 0)
			return;
		if (dataset_->monocular())
			side = 0;
		frame = std::clamp(frame, 0, static_cast<int>(dataset_->frameCount()) - 1);
		frameSlider_->setValue(frame);
		onSideChanged(side);
		viewport_->setInitialPoseView(dataset_->pose(static_cast<size_t>(frame), viewport_->currentSide()));
		viewport_->update();
	}

	void FisheyeTextureWindow::updateFrameInfo()
	{
		if (!dataset_ || dataset_->frameCount() == 0)
			return;
		const int frame = std::clamp(viewport_->currentFrame(), 0,
			static_cast<int>(dataset_->frameCount()) - 1);
		const int side = viewport_->currentSide();
		const QString sideText = dataset_->monocular()
			? fromUtf8(u8"单目")
			: (side == 0 ? fromUtf8(u8"左目") : fromUtf8(u8"右目"));
		frameLabel_->setText(QStringLiteral("%1 / %2  |  %3")
			.arg(frame + 1)
			.arg(dataset_->frameCount())
			.arg(sideText));

		const FisheyeFrameInfo& info = dataset_->frame(static_cast<size_t>(frame));
		const std::string& path = side == 0 ? info.leftImagePath : info.rightImagePath;
		const QString pathText = QString::fromStdString(path);
		const int slash = pathText.lastIndexOf('/');
		const QString name = slash >= 0 ? pathText.mid(slash + 1) : pathText;
		imageLabel_->setText(fromUtf8(u8"%1\n源帧 #%2")
			.arg(name).arg(info.sourceFrame));
		cameraLabel_->setText(cameraSummary(dataset_->camera(side)));
	}

	// ------------------------------------------------------------------ 入口
	FisheyeTextureWindow* openFisheyeTextureViewer(const FisheyeTextureOptions& options,
		QWidget* parent, std::string* error)
	{
		auto dataset = std::make_shared<FisheyeTextureDataset>();
		std::string localError;
		if (!dataset->load(options, &localError))
		{
			if (error)
				*error = localError;
			return nullptr;
		}
		FisheyeTextureWindow* window = new FisheyeTextureWindow(dataset, parent);
		window->show();
		return window;
	}

	void showFisheyeTextureViewer(QWidget* parent)
	{
		FisheyeTextureDialog dialog(parent);
		if (dialog.exec() != QDialog::Accepted)
			return;

		QApplication::setOverrideCursor(Qt::WaitCursor);
		QProgressDialog progress(fromUtf8(u8"正在读取网格、相机与位姿…"), QString(), 0, 0, parent);
		progress.setWindowTitle(fromUtf8(u8"贴图预览"));
		progress.setWindowModality(Qt::WindowModal);
		progress.setMinimumDuration(0);
		progress.setCancelButton(nullptr);
		progress.show();
		QApplication::processEvents();

		std::string error;
		FisheyeTextureWindow* window = openFisheyeTextureViewer(dialog.options(), parent, &error);
		progress.close();
		QApplication::restoreOverrideCursor();

		if (!window)
		{
			QMessageBox::critical(parent, fromUtf8(u8"加载失败"),
				QString::fromStdString(error));
			return;
		}
	}
}
