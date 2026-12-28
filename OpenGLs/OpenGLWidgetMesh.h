// myopenglwidget.h
#include <QOpenGLWidget>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLBuffer>
#include <QMatrix4x4>
#include <QTimer>
#include <QOpenGLVertexArrayObject>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QSizePolicy>
#include <QVector4D>
#include <QOpenGLFramebufferObject>

#include <base/CameraModule.h>
#include <base/Pose.h>
#include <common/CompressedImage.h>
#include <common/CommonAlgorithm.h>

#include <opencv2/opencv.hpp>
#include <QOpenGLFunctions_3_3_Core>
#include <QVector2D>
#include <functional>
#include <map>
#include <memory>
#include "QT_LYJ.h"
class OpenGLWidgetMeshAbr : public QOpenGLWidget, protected QOpenGLFunctions_3_3_Core
{
    Q_OBJECT
public:
    explicit OpenGLWidgetMeshAbr(int _w, int _h, QWidget* parent = nullptr);
    ~OpenGLWidgetMeshAbr();

    /// <summary>
    /// 设置顶点
    /// </summary>
    /// <param name="_vtcs"指针></param>
    /// <param name="_sz"顶点数></param>
    virtual void setVertices(const float* const _vtcs, unsigned long long _sz) = 0;
    /// <summary>
    /// 设置顶点及纹理
    /// </summary>
    /// <param name="_vtcs"></param>
    /// <param name="_uvs"></param>
    /// <param name="_img"></param>
    /// <param name="_sz"></param>
    virtual void setVerticesTexture(const float* const _vtcs, const float* const _uvs, const QImage& _img, unsigned long long _sz) = 0;
    /// <summary>
    /// 设置面片
    /// </summary>
    /// <param name="_inds"指针></param>
    /// <param name="_sz"面片数></param>
    virtual void setIndices(const unsigned int* _inds, unsigned long long _sz) = 0;

    void setDrawFaces(bool enabled) { m_bDrawFaces = enabled; }
    void setDrawTexture(bool enabled) { m_bDrawTexture = enabled; }
    void setDrawVertices(bool enabled) { m_bDrawVertices = enabled; }
    void setPointSize(float size) { m_pointSize = size > 0.0f ? size : 1.0f; }
    void requestPick() { m_pickRequested = true; }
    bool handleViewControlKey(QKeyEvent* event);

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeGL(int w, int h) override;

    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

protected:
    void initProgram(const std::string& _vertPath, const std::string& _fragPath);
    void initFBO();
    void initVAO();
    void initMatrix();
    virtual void cleanupGL();
    virtual void setAttribute() = 0;
    virtual void initTexture() = 0;
    void updateViewInit();
    void fitViewToBounds();
    void setViewFromPose(const COMMON_LYJ::Pose3D& pose);
    virtual void updateMatrixAndUBO() = 0;
    void renderFBO();
    virtual void drawFBO() = 0;
    void renderWindows();
    QPoint framebufferPointFor(const QPoint& pos) const;


    void genTexture2D(QImage& _qImg, GLuint& _texId);
    void cvMat3CToQImageRGB32(const cv::Mat& mat, QImage& qimg);
private:
    void initJustRenderProgram();
    void updateRotationCenter(const QPoint& pos);
    void applyZoom(float steps, const QPointF& cursor);
    float sceneUnitsPerPixel() const;


protected:
    int m_w = 0;
    int m_h = 0;
    int m_fbWidth = 1;
    int m_fbHeight = 1;
    std::string m_vPath;
    std::string m_fPath;

    std::unique_ptr<QOpenGLShaderProgram> m_program;
    bool m_programReady = false;
    QOpenGLBuffer m_vbo{ QOpenGLBuffer::VertexBuffer };
    QOpenGLBuffer m_ebo{ QOpenGLBuffer::IndexBuffer };
    QOpenGLVertexArrayObject m_vao;
    QOpenGLFramebufferObject* m_fbo = nullptr;       // 自定义帧缓冲
    GLuint m_outColorId = 0;                            // 颜色纹理ID（GL_COLOR_ATTACHMENT0）
    GLuint m_outFaceId = 0;                             // 面片ID纹理ID（GL_COLOR_ATTACHMENT1）
    GLuint m_outDepthId = 0;                            // 深度纹理ID

    //just render to show
    std::unique_ptr<QOpenGLShaderProgram> m_screenShader; // 全屏绘制着色器
    bool m_screenProgramReady = false;
    QOpenGLVertexArrayObject m_screenVAO;            // 全屏四边形VAO
    QOpenGLBuffer m_screenVBO{ QOpenGLBuffer::VertexBuffer };                       // 全屏四边形VBO
    QOpenGLBuffer m_screenEBO{ QOpenGLBuffer::IndexBuffer };

    QMatrix4x4 m_projection;
    QMatrix4x4 m_viewInit;
    QMatrix4x4 m_view;
    QMatrix4x4 m_model;
    QMatrix4x4 m_viewRotation;
    QVector3D m_rotationCenter;
    QVector3D m_boundsCenter;
    QVector3D m_boundsExtent{ 1.0f, 1.0f, 1.0f };
    float m_boundsRadius = 0.5f;
    bool m_hasBounds = false;
    bool m_pickRequested = true;
    bool m_viewInitialized = false;
    //float m_angle = 0.0f;
    //QTimer m_timer;
    QImage m_texture;
    GLuint m_textureID = 0;
    QImage m_textureDefault;
    GLuint m_textureIDDefault = 0;
    // 立方体顶点数据 (位置)
    std::vector<float> m_verticesDefault;
    std::vector<unsigned int> m_indicesDefault;
    std::vector<uchar> attch1;//减少内存碎片
    std::vector<unsigned int> fids;
    QMetaObject::Connection m_contextAboutToBeDestroyed;

    bool m_bDrawVertices = true;
    bool m_bDrawFaces = false;
    bool m_bDrawTexture = false;
    float m_pointSize = 10.0f;

    int m_vtxStep = 3;
    int m_pointStep = 3;
    int m_uvStep = 0;
    float* m_vertices = nullptr;
    int m_vSize = 0;
    const unsigned int* m_indices = nullptr;
    int m_iSize = 0;


    // 屏幕空间平移量（场景位移）：X 向右为正，Y 向上为正
    float m_detX = 0;
    float m_detY = 0;
    float m_zoom = 1.0f;
    float m_detZ = 0;             // Z移动，绑定鼠标滚轴
    bool m_isPressLeft = false;          // 左键拖动：旋转
    bool m_isPressRight = false;         // 右键 / 中键 / Ctrl+左键拖动：平移
    bool m_isPressZoom = false;          // Shift+左键拖动：缩放
    QPoint m_lastPos;          // 上一个鼠标位置
};


class OpenGLWidgetPly : public OpenGLWidgetMeshAbr
{
public:
    explicit OpenGLWidgetPly(int _w, int _h, QWidget* parent = nullptr);
    ~OpenGLWidgetPly();

    void setVertices(const float* const _vtcs, unsigned long long _sz) override;
    void setVerticesTexture(const float* const _vtcs, const float* const _uvs, const QImage& _img, unsigned long long _sz) override;
    void setIndices(const unsigned int* _inds, unsigned long long _sz) override;

protected:

    virtual void setAttribute();
    virtual void initTexture();
    virtual void updateMatrixAndUBO();
    virtual void drawFBO();



};

class OpenGLWidgetObj : public OpenGLWidgetPly
{
public:
	using HoverTexturePreviewCallback = std::function<void(const QImage&, int, const QPointF&)>;

    explicit OpenGLWidgetObj(int _w, int _h, QWidget* parent = nullptr);
    ~OpenGLWidgetObj();

    void setVerticesTexture(const float* const _vtcs, const float* const _uvs, const QImage& _img, unsigned long long _sz) override;
	void setHoverTexturePreviewCallback(HoverTexturePreviewCallback callback);

protected:
	void mouseMoveEvent(QMouseEvent* event) override;
	void leaveEvent(QEvent* event) override;
    virtual void setAttribute();
    virtual void initTexture();
    virtual void drawFBO();
	void updateHoverTexturePreview();
	QTimer hoverPreviewTimer_;
	QPoint hoverPreviewPos_;
	HoverTexturePreviewCallback hoverTexturePreviewCallback_;

};

class MyOpenGLWidgetTs :public OpenGLWidgetObj
{
	Q_OBJECT
public:
	using TexturePreviewCallback = std::function<void(const QImage&, int, const QPointF&)>;
	using LazyFrameLoader = std::function<bool(size_t, int, QImage&, COMMON_LYJ::Pose3D&, QT_LYJ::ProjectorCamera&)>;

    explicit MyOpenGLWidgetTs(int _w, int _h, QWidget* parent = nullptr);
    ~MyOpenGLWidgetTs();

    void setData(const std::vector<COMMON_LYJ::Pose3D>& _Tcws,
        const std::vector<QT_LYJ::ProjectorCamera>& _cams,
        const std::vector<COMMON_LYJ::CompressedImage>& _comImgs,
        const std::vector<COMMON_LYJ::BitFlagVec>& _pValids);

	/// <summary>
	/// 按帧懒加载纹理（鱼眼数据集可能上千帧，不能一次性解码）。
	/// loader(frame, side, image, Tcw, camera) 在渲染线程中调用。
	/// </summary>
	void setLazyFrames(size_t frameCount, LazyFrameLoader loader);
	void setCurrentFrame(int frame);
	void setSide(int side);
	int currentFrame() const { return static_cast<int>(curId_); }
	int currentSide() const { return lazySide_; }
	bool lazyMode() const { return lazyFrames_; }
	void resetView() { initMatrix(); update(); }
	void showCameraView(const COMMON_LYJ::Pose3D& pose) { setViewFromPose(pose); update(); }
	void setInitialPoseView(const COMMON_LYJ::Pose3D& pose)
	{
		pendingPoseView_ = pose;
		hasPendingPoseView_ = true;
	}

	void setTexturePreviewCallback(TexturePreviewCallback callback);

	/// 位姿改变后清空懒加载纹理缓存，下一次绘制按新位姿重新生成贴图。
	void invalidateLazyTextures()
	{
		clearLazyTextures();
		lazyCurrentKey_ = static_cast<size_t>(-1);
		lazyCurrentTexture_ = 0;
		lazyCurrentDepthTexture_ = 0;
		update();
	}

signals:
	void frameChanged(int frame);
	void sideChanged(int side);

protected:
    void keyPressEvent(QKeyEvent* event) override;
	void mouseMoveEvent(QMouseEvent* event) override;
	void leaveEvent(QEvent* event) override;
	void paintGL() override;


    void setAttribute() override;
    void initTexture() override;
    void updateMatrixAndUBO() override;
    void drawFBO()override;
    void cleanupGL() override;

private:
	struct LazyCacheEntry
	{
		QImage image;
		COMMON_LYJ::Pose3D pose;
		QT_LYJ::ProjectorCamera camera;
		GLuint texture = 0;
		GLuint depthTexture = 0;
		size_t use = 0;
	};

	bool ensureLazyTexture();
	GLuint renderDepthMap(const COMMON_LYJ::Pose3D& pose,
		const QT_LYJ::ProjectorCamera& camera, int width, int height);
	void clearLazyTextures();
	void updateLazyPreview();
	void showFacePreview(const QImage& image, const COMMON_LYJ::Pose3D& pose,
		const QT_LYJ::ProjectorCamera& camera);
	void updateTexturePreview();

protected:
    std::vector<COMMON_LYJ::Pose3D> Tcws_;
    std::vector<QT_LYJ::ProjectorCamera> cams_;
    std::vector<COMMON_LYJ::CompressedImage> comImgs_;
    std::vector<COMMON_LYJ::BitFlagVec> pValids_;
    int curId_ = 0;
    std::vector<uint> pValidTmp_;
    std::vector<GLuint> textures_;
    GLuint uboId; // UBO缓冲区ID
	std::vector<QImage> previewImages_;
	TexturePreviewCallback texturePreviewCallback_;
	QTimer previewTimer_;
	QPoint previewPos_;
	int previewDelayMs_ = 180;
	bool lazyFrames_ = false;
	size_t lazyFrameCount_ = 0;
	int lazySide_ = 0;
	LazyFrameLoader lazyLoader_;
	std::map<size_t, LazyCacheEntry> lazyCache_;
	size_t lazyCurrentKey_ = static_cast<size_t>(-1);
	size_t lazyUseCounter_ = 0;
	GLuint lazyCurrentTexture_ = 0;
	GLuint lazyCurrentDepthTexture_ = 0;
	bool depthProgramReady_ = false;
	std::unique_ptr<QOpenGLShaderProgram> depthProgram_;
	bool hasPendingPoseView_ = false;
	COMMON_LYJ::Pose3D pendingPoseView_;
};

