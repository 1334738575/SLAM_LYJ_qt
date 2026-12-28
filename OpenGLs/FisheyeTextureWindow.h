#ifndef QT_LYJ_FISHEYE_TEXTURE_WINDOW_H
#define QT_LYJ_FISHEYE_TEXTURE_WINDOW_H

#include "FisheyeTexture.h"

#include <QDialog>

#include <memory>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QSpinBox;
class QWidget;
class MyOpenGLWidgetTs;

namespace QT_LYJ
{
	/// <summary>
	/// 鱼眼贴图预览的配置对话框：数据集目录 + 网格 + 位姿来源 + 帧范围。
	/// </summary>
	class FisheyeTextureDialog : public QDialog
	{
		Q_OBJECT
	public:
		explicit FisheyeTextureDialog(QWidget* parent = nullptr);

		FisheyeTextureOptions options() const;
		QString datasetRoot() const;
		QString poseRoot() const;
		QString meshPath() const;
	private slots:
		void browseDataset();
		void browseMesh();
		void autoFillMesh();
		void accept() override;

	private:
		QLineEdit* datasetEdit_ = nullptr;
		QLineEdit* poseEdit_ = nullptr;
		QLineEdit* meshEdit_ = nullptr;
		QComboBox* poseSourceBox_ = nullptr;
		QSpinBox* startFrameSpin_ = nullptr;
		QSpinBox* endFrameSpin_ = nullptr;
		QComboBox* textureSizeBox_ = nullptr;
		QCheckBox* pointCloudCheck_ = nullptr;
		QCheckBox* millimeterCheck_ = nullptr;
	};

	/// <summary>
	/// 鱼眼贴图预览窗口：左侧 OpenGL 视图，右侧帧信息与悬停纹理预览。
	/// </summary>
	class FisheyeTextureWindow : public QDialog
	{
		Q_OBJECT
	public:
		FisheyeTextureWindow(std::shared_ptr<FisheyeTextureDataset> dataset, QWidget* parent = nullptr);
		~FisheyeTextureWindow() override;

		void setInitialFrame(int frame, int side);
		MyOpenGLWidgetTs* viewport() const { return viewport_; }

	protected:
		void keyPressEvent(QKeyEvent* event) override;

	private slots:
		void onFrameSliderChanged(int value);
		void onSideChanged(int side);
		void onResetView();
		void onChoosePoseDir();

	private:
		void buildUi();
		void showCurrentCameraView();
		void updateFrameInfo();

		std::shared_ptr<FisheyeTextureDataset> dataset_;
		MyOpenGLWidgetTs* viewport_ = nullptr;
		QSlider* frameSlider_ = nullptr;
		QLabel* frameLabel_ = nullptr;
		QLabel* imageLabel_ = nullptr;
		QLabel* cameraLabel_ = nullptr;
		QLabel* poseDirLabel_ = nullptr;
		QLabel* previewLabel_ = nullptr;
		QLabel* previewInfo_ = nullptr;
		QLabel* statusLabel_ = nullptr;
		QPushButton* leftButton_ = nullptr;
		QPushButton* rightButton_ = nullptr;
		QCheckBox* verticesCheck_ = nullptr;
		QCheckBox* facesCheck_ = nullptr;
		QCheckBox* textureCheck_ = nullptr;
		QCheckBox* followCameraCheck_ = nullptr;
	};

	/// 打开配置对话框，加载数据集并显示预览窗口。
	void showFisheyeTextureViewer(QWidget* parent = nullptr);

	/// 直接使用给定参数打开预览窗口（供命令行/自动化使用）。
	FisheyeTextureWindow* openFisheyeTextureViewer(const FisheyeTextureOptions& options,
		QWidget* parent, std::string* error);
}

#endif // QT_LYJ_FISHEYE_TEXTURE_WINDOW_H
