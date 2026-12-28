// myopenglwidget.cpp
#include "OpenGLWidgetMesh.h"
#include <QOpenGLFunctions_3_3_Core>
#include <common/BaseTriMesh.h>
#include <IO/MeshIO.h>
#include <QImage>
#include <QPainter>
#include <QRect>
#include <QOpenGLContext>
#include <QSurfaceFormat>
#include <algorithm>
#include <cmath>
#include <utility>

/********************************************OpenGLWidgetMeshAbr***************************************************/
OpenGLWidgetMeshAbr::OpenGLWidgetMeshAbr(int _w, int _h, QWidget* parent)
    : m_w(_w), m_h(_h), QOpenGLWidget(parent)
{
    QSurfaceFormat format = QSurfaceFormat::defaultFormat();
    format.setRenderableType(QSurfaceFormat::OpenGL);
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    setFormat(format);
    // 设置焦点策略：可通过鼠标/键盘获取焦点
    setFocusPolicy(Qt::StrongFocus);
    // 右键用于平移，避免触发上下文菜单打断拖动
    setContextMenuPolicy(Qt::NoContextMenu);
    // 可选：强制获取焦点（窗口显示时自动聚焦）
    setFocus();
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    //// 设置自动更新
    //connect(&m_timer, &QTimer::timeout, this, [this]()
    //        { update(); });
    //m_timer.start(16); // ~60FPS
    // 创建 100×100 的 RGBA 格式灰色图像（灰度值可自定义，0=黑，255=白）
    int grayValue = 128; // 中等灰度（0-255 可调）
    m_textureDefault = QImage(100, 100, QImage::Format_RGBA8888); // OpenGL 兼容格式
    // 填充灰色（R=G=B=grayValue，A=255 不透明）
    m_textureDefault.fill(QColor(grayValue, grayValue, grayValue, 255));
    m_texture = m_textureDefault;
    attch1.resize(m_w * m_h * 4, 0);
    fids.resize(m_w * m_h, UINT_MAX);
}
OpenGLWidgetMeshAbr::~OpenGLWidgetMeshAbr()
{
    if (m_contextAboutToBeDestroyed)
        QObject::disconnect(m_contextAboutToBeDestroyed);
    if (context() && context()->isValid())
    {
        makeCurrent();
        cleanupGL();
        doneCurrent();
    }
    else
    {
        cleanupGL();
    }
}


void OpenGLWidgetMeshAbr::initializeGL()
{
    m_programReady = false;
    m_screenProgramReady = false;
    QOpenGLContext* currentContext = QOpenGLContext::currentContext();
    if (!currentContext)
    {
        std::cerr << "[QT_LYJ] initializeGL called without a current OpenGL context" << std::endl;
        return;
    }
    const QSurfaceFormat contextFormat = currentContext->format();
    if (m_contextAboutToBeDestroyed)
        QObject::disconnect(m_contextAboutToBeDestroyed);
    m_contextAboutToBeDestroyed = QObject::connect(currentContext, &QOpenGLContext::aboutToBeDestroyed,
        this, [this]()
        {
            if (context() && context()->isValid())
            {
                makeCurrent();
                cleanupGL();
                doneCurrent();
            }
            else
            {
                cleanupGL();
            }
        }, Qt::DirectConnection);
    if (!initializeOpenGLFunctions())
    {
        std::cerr << "[QT_LYJ] OpenGL 3.3 core functions are unavailable (context "
            << contextFormat.majorVersion() << "." << contextFormat.minorVersion() << ")" << std::endl;
        return;
    }
    glEnable(GL_DEPTH_TEST); // 开启深度测试

    initProgram(m_vPath, m_fPath);
    initTexture();
    glGenTextures(1, &m_textureIDDefault);
    genTexture2D(m_textureDefault, m_textureIDDefault);

    // 初始化视图矩阵
    initMatrix();
}

void OpenGLWidgetMeshAbr::cleanupGL()
{
    m_programReady = false;
    m_screenProgramReady = false;
    m_program.reset();
    m_screenShader.reset();

    m_vao.destroy();
    m_vbo.destroy();
    m_ebo.destroy();
    m_screenVAO.destroy();
    m_screenVBO.destroy();
    m_screenEBO.destroy();

    delete m_fbo;
    m_fbo = nullptr;

    if (QOpenGLContext::currentContext())
    {
        if (m_outColorId)
            glDeleteTextures(1, &m_outColorId);
        if (m_outFaceId)
            glDeleteTextures(1, &m_outFaceId);
        if (m_outDepthId)
            glDeleteTextures(1, &m_outDepthId);
        if (m_textureID)
            glDeleteTextures(1, &m_textureID);
        if (m_textureIDDefault)
            glDeleteTextures(1, &m_textureIDDefault);
    }
    m_outColorId = 0;
    m_outFaceId = 0;
    m_outDepthId = 0;
    m_textureID = 0;
    m_textureIDDefault = 0;
    m_pickRequested = true;
}
void OpenGLWidgetMeshAbr::paintGL()
{
    renderFBO();
    renderWindows();
    glBindTexture(GL_TEXTURE_2D, 0);
}
void OpenGLWidgetMeshAbr::resizeGL(int w, int h)
{
    m_w = w > 0 ? w : 1;
    m_h = h > 0 ? h : 1;
    const qreal dpr = devicePixelRatioF();
    m_fbWidth = std::max(1, qRound(m_w * dpr));
    m_fbHeight = std::max(1, qRound(m_h * dpr));
    m_projection.setToIdentity();
    const float radius = std::max(m_boundsRadius, 1.0e-3f);
    m_projection.perspective(60.0f, m_w / static_cast<float>(m_h),
        std::max(1.0e-4f, radius * 1.0e-3f), std::max(100.0f, radius * 8.0f));
    initFBO();
    if (!m_viewInitialized)
        fitViewToBounds();
    update();
}

QPoint OpenGLWidgetMeshAbr::framebufferPointFor(const QPoint& pos) const
{
    const int logicalWidth = std::max(1, m_w);
    const int logicalHeight = std::max(1, m_h);
    const int x = std::clamp(pos.x(), 0, logicalWidth - 1);
    const int y = std::clamp(pos.y(), 0, logicalHeight - 1);
    const int fbX = std::clamp(
        static_cast<int>(std::floor((x + 0.5) * m_fbWidth / logicalWidth)),
        0, m_fbWidth - 1);
    const int fbTopY = std::clamp(
        static_cast<int>(std::floor((y + 0.5) * m_fbHeight / logicalHeight)),
        0, m_fbHeight - 1);
    return QPoint(fbX, m_fbHeight - fbTopY - 1);
}


void OpenGLWidgetMeshAbr::mousePressEvent(QMouseEvent* event)
{
    const bool shift = (event->modifiers() & Qt::ShiftModifier) != 0;
    const bool ctrl = (event->modifiers() & Qt::ControlModifier) != 0;
    m_isPressLeft = false;
    m_isPressRight = false;
    m_isPressZoom = false;
    if (event->button() == Qt::LeftButton && !shift && !ctrl)
    {
        // 左键拖动：旋转
        m_isPressLeft = true;
        m_lastPos = event->pos();
    }
    else if (event->button() == Qt::RightButton || event->button() == Qt::MiddleButton ||
        (event->button() == Qt::LeftButton && ctrl))
    {
        // 右键 / 中键 / Ctrl+左键 平移（与 MeshLab 一致）
        m_isPressRight = true;
        m_lastPos = event->pos();
    }
    else if (event->button() == Qt::LeftButton && shift)
    {
        // Shift+左键拖动：缩放（与 MeshLab 一致）
        m_isPressZoom = true;
        m_lastPos = event->pos();
    }
}
void OpenGLWidgetMeshAbr::mouseMoveEvent(QMouseEvent* event)
{
    m_pickRequested = true;
    const float dx = static_cast<float>(event->x() - m_lastPos.x());
    const float dy = static_cast<float>(event->y() - m_lastPos.y());
    if (m_isPressLeft)
    {
        const int maxSide = std::max(m_w, m_h);
        const float rotateSpeed = maxSide > 0 ? 180.0f / static_cast<float>(maxSide) : 0.2f;
        // MeshLab 风格 trackball：拖动方向决定屏幕空间旋转轴，模型跟随鼠标转动。
        // 以 viewInit 的相机基为准，避免使用固定世界轴时视角变化后旋转方向发飘。
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len > 1.0e-6f)
        {
            const QMatrix4x4 invViewInit = m_viewInit.inverted();
            const QVector3D axisWorld = invViewInit.mapVector(QVector3D(dy, dx, 0.0f) / len);
            QMatrix4x4 delta;
            delta.rotate(len * rotateSpeed, axisWorld);
            m_viewRotation = delta * m_viewRotation;
        }
        m_lastPos = event->pos();
        update();
    }
    else if (m_isPressRight)
    {
        // 平移量按当前视距换算，模型在屏幕上与鼠标 1:1 跟随。
        const float unitsPerPixel = sceneUnitsPerPixel();
        m_detX += dx * unitsPerPixel;
        m_detY -= dy * unitsPerPixel;
        m_lastPos = event->pos();
        update();
    }
    else if (m_isPressZoom)
    {
        // 上移放大、下移缩小，行为与 MeshLab 的 Shift+左键拖动缩放一致。
        applyZoom(std::clamp(-dy * 0.05f, -4.0f, 4.0f), QPointF(event->pos()));
        m_lastPos = event->pos();
        update();
    }
}
void OpenGLWidgetMeshAbr::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton)
    {
        m_pickRequested = true;
        // 双击时先重绘一次并做面片 ID 回读，保证旋转中心取自当前视角。
        makeCurrent();
        renderFBO();
        doneCurrent();
        updateRotationCenter(event->pos());
        update();
    }
}
void OpenGLWidgetMeshAbr::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton)
    {
        m_isPressLeft = false;
        m_isPressRight = false;
        m_isPressZoom = false;
    }
    else if (event->button() == Qt::RightButton || event->button() == Qt::MiddleButton)
    {
        m_isPressRight = false;
    }
}
void OpenGLWidgetMeshAbr::keyPressEvent(QKeyEvent* event)
{
    if (handleViewControlKey(event))
        return;
    switch (event->key())
    {
    case Qt::Key_V:
        m_bDrawVertices = !m_bDrawVertices;
        break;
    case Qt::Key_F:
        m_bDrawFaces = !m_bDrawFaces;
        break;
    case Qt::Key_T:
        m_bDrawTexture = !m_bDrawTexture;
        break;
        //case Qt::Key_Right:
        //	m_detX += 0.1f;
        //	break;
    case Qt::Key_R:
        initMatrix();
        break;
    default:
        QOpenGLWidget::keyPressEvent(event);
        return;
    }
    event->accept();
    update();
}

bool OpenGLWidgetMeshAbr::handleViewControlKey(QKeyEvent* event)
{
    const float panStep = 24.0f * sceneUnitsPerPixel();
    switch (event->key())
    {
    case Qt::Key_W:
        m_detY += panStep;
        break;
    case Qt::Key_S:
        m_detY -= panStep;
        break;
    case Qt::Key_A:
        m_detX -= panStep;
        break;
    case Qt::Key_D:
        m_detX += panStep;
        break;
    case Qt::Key_Q:
        m_zoom = std::clamp(m_zoom / 1.15f, 0.03f, 30.0f);
        break;
    case Qt::Key_E:
        m_zoom = std::clamp(m_zoom * 1.15f, 0.03f, 30.0f);
        break;
    default:
        return false;
    }
    event->accept();
    update();
    return true;
}
void OpenGLWidgetMeshAbr::keyReleaseEvent(QKeyEvent* event)
{
    QOpenGLWidget::keyReleaseEvent(event);
}
float OpenGLWidgetMeshAbr::sceneUnitsPerPixel() const
{
    bool invertible = false;
    const QMatrix4x4 inverseView = m_view.inverted(&invertible);
    if (invertible)
    {
        const QVector3D cameraPosition = inverseView.map(QVector3D(0.0f, 0.0f, 0.0f));
        const QVector3D forward = inverseView.mapVector(QVector3D(0.0f, 0.0f, -1.0f)).normalized();
        const float depth = QVector3D::dotProduct(m_rotationCenter - cameraPosition, forward);
        if (depth > 1.0e-4f)
            return 0.57735f * depth * 2.0f / static_cast<float>(std::max(1, m_h));
    }
    return 2.0f / static_cast<float>(std::max(1, std::min(m_w, m_h)));
}

void OpenGLWidgetMeshAbr::applyZoom(float steps, const QPointF& cursor)
{
    if (!std::isfinite(steps) || steps == 0.0f)
        return;
    const float oldZoom = m_zoom;
    const float newZoom = std::clamp(oldZoom * std::pow(1.15f, steps), 0.03f, 30.0f);
    const float ratio = newZoom / std::max(1.0e-6f, oldZoom);

    // 以光标位置为锚点缩放，避免缩放时目标从鼠标下跑掉。
    bool invertible = false;
    const QMatrix4x4 inverseView = m_view.inverted(&invertible);
    if (invertible)
    {
        const QVector3D cameraPosition = inverseView.map(QVector3D(0.0f, 0.0f, 0.0f));
        const QVector3D forward = inverseView.mapVector(QVector3D(0.0f, 0.0f, -1.0f)).normalized();
        const float depth = QVector3D::dotProduct(m_rotationCenter - cameraPosition, forward);
        if (depth > 1.0e-4f)
        {
            const float pixelsPerUnit = (m_h * 0.5f) / (0.57735f * depth);
            const float dx = static_cast<float>(cursor.x()) - m_w * 0.5f;
            const float dy = static_cast<float>(cursor.y()) - m_h * 0.5f;
            // m_detX/m_detY 为场景在屏幕上的位移（右/上为正）
            m_detX -= (ratio - 1.0f) * dx / pixelsPerUnit;
            m_detY += (ratio - 1.0f) * dy / pixelsPerUnit;
        }
    }

    m_zoom = newZoom;
    update();
}

void OpenGLWidgetMeshAbr::wheelEvent(QWheelEvent* event)
{
    const float steps = event->angleDelta().y() / 120.0f;
    applyZoom(steps, event->position());
}


void OpenGLWidgetMeshAbr::initProgram(const std::string& _vertPath, const std::string& _fragPath)
{
    QString qvpath = QString::fromStdString(_vertPath);
    QString qfpath = QString::fromStdString(_fragPath);
    m_programReady = false;
    m_program = std::make_unique<QOpenGLShaderProgram>();
    // 初始化Shader
    if (!m_program->addShaderFromSourceFile(QOpenGLShader::Vertex, qvpath))
    {
        std::cerr << "[QT_LYJ] vertex shader compile failed: " << _vertPath
            << "\n" << m_program->log().toStdString() << std::endl;
        m_program.reset();
        return;
    }
    if (!m_program->addShaderFromSourceFile(QOpenGLShader::Fragment, qfpath))
    {
        std::cerr << "[QT_LYJ] fragment shader compile failed: " << _fragPath
            << "\n" << m_program->log().toStdString() << std::endl;
        m_program.reset();
        return;
    }
    if (!m_program->link())
    {
        std::cerr << "[QT_LYJ] shader link failed: " << _vertPath << " / " << _fragPath
            << "\n" << m_program->log().toStdString() << std::endl;
        m_program.reset();
        return;
    }
    m_programReady = true;
    m_program->bind();

    initVAO();
    initFBO();

    m_program->release();

    initJustRenderProgram();
}
void OpenGLWidgetMeshAbr::initFBO()
{
    //std::cout << devicePixelRatio() << std::endl;
    const int width = std::max(1, m_fbWidth);
    const int height = std::max(1, m_fbHeight);
    // 销毁旧FBO和纹理
    if (m_fbo) {
        delete m_fbo;
        m_fbo = nullptr;
    }
    if (m_outColorId) glDeleteTextures(1, &m_outColorId);
    if (m_outFaceId) glDeleteTextures(1, &m_outFaceId);
    if (m_outDepthId) glDeleteTextures(1, &m_outDepthId);

    // 1. 创建FBO
    m_fbo = new QOpenGLFramebufferObject(width, height, QOpenGLFramebufferObject::NoAttachment);
    if (!m_fbo->isValid()) {
        std::cout << "frame buffer invalid" << std::endl;
        return;
    }
    GLuint fboId = m_fbo->handle();
    glBindFramebuffer(GL_FRAMEBUFFER, fboId);

    // 2. 创建颜色附着0纹理：存储最终颜色（RGBA8，默认纹理格式）
    glGenTextures(1, &m_outColorId);
    glBindTexture(GL_TEXTURE_2D, m_outColorId);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_outColorId, 0);

    // 3. 创建颜色附着1纹理：存储面片ID（GL_RGBA8UI）
    glGenTextures(1, &m_outFaceId);
    glBindTexture(GL_TEXTURE_2D, m_outFaceId);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8UI, width, height, 0, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, m_outFaceId, 0);

    // 4. 创建深度附着纹理：存储深度值（DEPTH_COMPONENT32F，高精度深度），必须有不然无法进行深度测试
    glGenTextures(1, &m_outDepthId);
    glBindTexture(GL_TEXTURE_2D, m_outDepthId);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, width, height, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_outDepthId, 0);

    // 5. 关键：指定FBO的颜色输出附着点（与片段着色器out变量对应）
    //GLenum drawBuffers[] = { GL_COLOR_ATTACHMENT0 };
    //glDrawBuffers(1, drawBuffers);
    GLenum drawBuffers[] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
    glDrawBuffers(2, drawBuffers);

    // 6. 检查FBO完整性（必须！确保所有附着有效）
    GLenum fboStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (fboStatus != GL_FRAMEBUFFER_COMPLETE) {
        std::cout << "frame buffer fail" << std::endl;
        return;
    }

    // 解绑纹理和FBO
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    fids.assign(static_cast<size_t>(width) * static_cast<size_t>(height), UINT_MAX);
    attch1.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0);
}
void OpenGLWidgetMeshAbr::initVAO()
{
    m_vao.create();
    m_vao.bind();

    // 初始化顶点缓冲
    m_vbo.create();
    m_vbo.bind();
    m_vbo.allocate(m_vertices, m_vSize * sizeof(float));

    setAttribute();

    //indexs
    m_ebo.create();
    m_ebo.bind();
    m_ebo.allocate(m_indices, m_iSize * sizeof(unsigned int));

    m_ebo.release();
    m_vbo.release();
    m_vao.release();
}
void OpenGLWidgetMeshAbr::updateViewInit()
{
    const QPoint fbPos = framebufferPointFor(m_lastPos);
    const size_t index = static_cast<size_t>(fbPos.y()) * static_cast<size_t>(m_fbWidth)
        + static_cast<size_t>(fbPos.x());
    if (index >= fids.size())
        return;
    uint fId = fids[index];
    if (fId == UINT_MAX)
        return;
    float fx = 0, fy = 0, fz = 0;
    for (int i = 0; i < 3; ++i)
    {
        fx += m_vertices[m_indices[fId * 3 + i] + 0];
        fy += m_vertices[m_indices[fId * 3 + i] + 1];
        fz += m_vertices[m_indices[fId * 3 + i] + 2];
    }
    fx /= 3;
    fy /= 3;
    fz /= 3;
    m_viewInit.lookAt(QVector3D(fx, fy, fz - 3), QVector3D(fx, fy, fz), QVector3D(0, 1, 0));

    return;
}
void OpenGLWidgetMeshAbr::updateRotationCenter(const QPoint& pos)
{
    if (pos.x() < 0 || pos.x() >= m_w || pos.y() < 0 || pos.y() >= m_h || !m_vertices)
        return;

    if (fids.size() == static_cast<size_t>(m_fbWidth) * static_cast<size_t>(m_fbHeight) && m_indices)
    {
        const QPoint fbPos = framebufferPointFor(pos);
        const uint fId = fids[static_cast<size_t>(fbPos.y()) * static_cast<size_t>(m_fbWidth)
            + static_cast<size_t>(fbPos.x())];
        if (fId != UINT_MAX && fId * 3 + 2 < static_cast<uint>(m_iSize))
        {
            QVector3D center(0.f, 0.f, 0.f);
            for (int i = 0; i < 3; ++i)
            {
                const uint pId = m_indices[fId * 3 + i];
                if (pId * m_vtxStep + 2 >= static_cast<uint>(m_vSize))
                    return;
                center += QVector3D(m_vertices[pId * m_vtxStep], m_vertices[pId * m_vtxStep + 1], m_vertices[pId * m_vtxStep + 2]);
            }
            m_rotationCenter = center / 3.0f;
            return;
        }
    }

    const float selectRadius2 = 30.0f * 30.0f;
    float bestDist2 = selectRadius2;
    int bestIndex = -1;
    const QMatrix4x4 mvp = m_projection * m_view * m_model;
    for (int i = 0; i + 2 < m_vSize; i += m_vtxStep)
    {
        const QVector4D clip = mvp * QVector4D(m_vertices[i], m_vertices[i + 1], m_vertices[i + 2], 1.0f);
        if (clip.w() == 0.0f)
            continue;
        const QVector3D ndc = clip.toVector3DAffine();
        const float sx = (ndc.x() + 1.0f) * 0.5f * m_w;
        const float sy = (1.0f - ndc.y()) * 0.5f * m_h;
        const float dx = sx - static_cast<float>(pos.x());
        const float dy = sy - static_cast<float>(pos.y());
        const float dist2 = dx * dx + dy * dy;
        if (dist2 < bestDist2)
        {
            bestDist2 = dist2;
            bestIndex = i;
        }
    }

    if (bestIndex >= 0)
        m_rotationCenter = QVector3D(m_vertices[bestIndex], m_vertices[bestIndex + 1], m_vertices[bestIndex + 2]);
}
void OpenGLWidgetMeshAbr::initMatrix()
{
    m_model.setToIdentity();
    m_zoom = 1.0f;
    m_viewInit.lookAt(QVector3D(0, 0, -3), QVector3D(0, 0, 0), QVector3D(0, 1, 0));
    m_viewRotation.setToIdentity();
    m_rotationCenter = QVector3D(0.f, 0.f, 0.f);
    if (m_hasBounds)
        fitViewToBounds();
    //QMatrix4x4 QMatrix4x4::lookAt(
    //    const QVector3D & eye,    // 摄像机位置
    //    const QVector3D & center, // 观察目标点
    //    const QVector3D & up     // 定义"上"方向的向量（通常为世界坐标系Y轴）
    //);
}
void OpenGLWidgetMeshAbr::renderFBO()
{
    if (!m_fbo || !m_programReady || !m_program)
        return;
    m_fbo->bind();
    glViewport(0, 0, m_fbWidth, m_fbHeight);
    glDisable(GL_BLEND); //输出8UI时，必须禁用
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    m_program->bind();
    m_vao.bind();
    m_vbo.bind();
    m_ebo.bind();

    updateMatrixAndUBO();

    drawFBO();

    //读取颜色附件: 使用 glReadBuffer 指定颜色附件，然后通过 glReadPixels 读取。
    //读取深度附件 : 直接调用 glReadPixels 并指定 GL_DEPTH_COMPONENT 作为格式，从而读取深度数据。
    //保存颜色
    int SCR_WIDTH = m_fbWidth;
    int SCR_HEIGHT = m_fbHeight;

    if (false) {
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        std::vector<float> colors(SCR_WIDTH * SCR_HEIGHT * 4);
        glReadPixels(0, 0, SCR_WIDTH, SCR_HEIGHT, GL_RGBA, GL_FLOAT, colors.data());
        cv::Mat mm = cv::Mat::zeros(SCR_HEIGHT, SCR_WIDTH, CV_8UC3);
        for (uint32_t i = 0; i < SCR_WIDTH * SCR_HEIGHT; ++i) {
            uint32_t id = i * 4;
            int r = colors[id + 0] * 255;
            int g = colors[id + 1] * 255;
            int b = colors[id + 2] * 255;
            int a = colors[id + 3] * 255;
            int x = i % SCR_WIDTH;
            int y = i / SCR_WIDTH;
            cv::Vec3b& vvv = mm.at<cv::Vec3b>(m_h - y - 1, x);
            vvv[0] = uchar(b);
            vvv[1] = uchar(g);
            vvv[2] = uchar(r);
        }
        cv::imshow("clr", mm);
    }
    if (m_pickRequested)
    {
        glReadBuffer(GL_COLOR_ATTACHMENT1);
        attch1.resize(SCR_WIDTH * SCR_HEIGHT * 4);
        glReadPixels(0, 0, SCR_WIDTH, SCR_HEIGHT, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, attch1.data());
        fids.resize(SCR_WIDTH * SCR_HEIGHT, UINT_MAX);
        for (uint32_t i = 0; i < SCR_WIDTH * SCR_HEIGHT; ++i) {
            uint32_t id = i * 4;
            if (((int)attch1[id + 0] + (int)attch1[id + 1] + (int)attch1[id + 2] + (int)attch1[id + 3]) == 0)
                continue;
            uint32_t ret = ((attch1[id + 0] - 1) << 24) | (attch1[id + 1] << 16) | (attch1[id + 2] << 8) | attch1[id + 3];
            fids[i] = ret;
        }
        m_pickRequested = false;
    }
    if (false) {
        cv::Mat mm = cv::Mat::zeros(SCR_HEIGHT, SCR_WIDTH, CV_8UC1);
        for (uint32_t i = 0; i < SCR_WIDTH * SCR_HEIGHT; ++i) {
            uint32_t id = i * 4;
            if (((int)attch1[id + 0] + (int)attch1[id + 1] + (int)attch1[id + 2] + (int)attch1[id + 3]) == 0)
                continue;
            uchar r = attch1[id + 0];
            uchar g = attch1[id + 1];
            uchar b = attch1[id + 2];
            uchar a = attch1[id + 3];
            int x = i % SCR_WIDTH;
            int y = i / SCR_WIDTH;
            mm.at<uchar>(y, x) = 255;
        }
        cv::imshow("fid", mm);
        std::vector<Eigen::Vector3f> ps;
        for (int i = 0; i < fids.size(); ++i)
        {
            if (fids[i] == UINT_MAX)
                continue;
            for (int j = 0; j < 3; ++j)
            {
                Eigen::Vector3f p;
                uint pId = m_indices[3 * fids[i] + j];
                p(0) = m_verticesDefault[5 * pId];
                p(1) = m_verticesDefault[5 * pId + 1];
                p(2) = m_verticesDefault[5 * pId + 2];
                ps.push_back(p);
            }
        }
        COMMON_LYJ::BaseTriMesh btm;
        btm.setVertexs(ps);
        COMMON_LYJ::writePLYMesh("D:/tmp/fid.ply", btm);
    }

    //{
    //    std::vector<float> depthData(SCR_WIDTH * SCR_HEIGHT);
    //    glBindTexture(GL_TEXTURE_2D, m_outDepthId);
    //    // 正常应为 GL_DEPTH_COMPONENT32F (0x8CAC) 或 GL_DEPTH_COMPONENT24 (0x81A6)
    //    glGetTexImage(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_FLOAT, depthData.data());
    //    cv::Mat m(SCR_HEIGHT, SCR_WIDTH, CV_8UC1);
    //    for (int i = 0; i < SCR_WIDTH * SCR_HEIGHT; ++i) {
    //        //if (depthData[i] != 1.0)
    //            //std::cout << "111111" << std::endl;
    //        int x = i % SCR_WIDTH;
    //        int y = i / SCR_WIDTH;
    //        float d = (depthData[i] - 0.5f) * 2;
    //        m.at<uchar>(y, x) = static_cast<unsigned char>(d * 255);
    //    }
    //    cv::imshow("ddd", m);
    //}

    m_vbo.release();
    m_ebo.release();
    m_vao.release();
    m_program->release();
    m_fbo->release();
}
void OpenGLWidgetMeshAbr::renderWindows()
{
    if (!m_screenProgramReady || !m_screenShader)
        return;
    //glBindTexture(GL_TEXTURE_2D, 0);
    // ========== 第二步：将FBO的颜色纹理绘制到窗口（新增核心逻辑） ==========
    glViewport(0, 0, m_fbWidth, m_fbHeight);
    glClearColor(0.2f, 0.3f, 0.3f, 1.0f); // 窗口背景色（可选）
    glClear(GL_COLOR_BUFFER_BIT); // 清除默认帧缓冲
    glDisable(GL_DEPTH_TEST); // 绘制2D纹理无需深度测试
    // 绑定全屏着色器，绘制FBO纹理
    m_screenShader->bind();
    m_screenVAO.bind();
    m_screenVBO.bind();
    m_screenEBO.bind();
    // 绑定FBO的颜色纹理到纹理单元0，关联采样器
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_outColorId); // m_texColorId是FBO的颜色纹理ID
    m_screenShader->setUniformValue("screenTexture", 0);
    glDrawElements(GL_TRIANGLES, GLsizei(6), GL_UNSIGNED_INT, 0);
    // 解绑全屏绘制资源
    m_screenEBO.release();
    m_screenVBO.release();
    m_screenVAO.release();
    m_screenShader->release();
}


void OpenGLWidgetMeshAbr::genTexture2D(QImage& _qImg, GLuint& _texId)
{
    if (_texId == 0 || _qImg.isNull() || _qImg.width() <= 0 || _qImg.height() <= 0)
        return;
    const QImage uploadImage = _qImg.convertToFormat(QImage::Format_RGBA8888);
    glBindTexture(GL_TEXTURE_2D, _texId);
    // 加载纹理图片（Qt可使用QImage，OpenGL用stb_image）
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, uploadImage.width(), uploadImage.height(),
        0, GL_RGBA, GL_UNSIGNED_BYTE, uploadImage.constBits());
    glGenerateMipmap(GL_TEXTURE_2D);
    // 7. 设置纹理采样参数（关键！否则纹理全黑）
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);
}
void OpenGLWidgetMeshAbr::cvMat3CToQImageRGB32(const cv::Mat& mat, QImage& qimg) {
    if (mat.empty() || mat.channels() != 3) {
        return;
    }

    cv::Mat mmm;
    cv::cvtColor(mat, mmm, cv::COLOR_BGR2BGRA);
    // BGR → BGR0（Format_RGB32的小端布局是BGR0），无需转RGB
    qimg = QImage(
        reinterpret_cast<const uchar*>(mmm.data),
        mmm.cols,
        mmm.rows,
        mmm.step,
        QImage::Format_RGB32
    );
    qimg = qimg.copy();
    return;
}


void OpenGLWidgetMeshAbr::initJustRenderProgram()
{
    m_screenProgramReady = false;
    m_screenShader = std::make_unique<QOpenGLShaderProgram>();
    // ========== 新增：初始化全屏绘制的着色器和VAO/VBO ==========
// 1. 编译全屏着色器（极简，仅采样纹理）
    std::string sPath = SHADERPATH;
    std::string vertPath = sPath + "/vShaderWindows.vert";
    std::string fragPath = sPath + "/fShaderWindows.frag";
    QString qvpath = QString::fromStdString(vertPath);
    QString qfpath = QString::fromStdString(fragPath);
    if (!m_screenShader->addShaderFromSourceFile(QOpenGLShader::Vertex, qvpath))
    {
        std::cerr << "[QT_LYJ] screen vertex shader compile failed: " << vertPath
            << "\n" << m_screenShader->log().toStdString() << std::endl;
        m_screenShader.reset();
        return;
    }
    if (!m_screenShader->addShaderFromSourceFile(QOpenGLShader::Fragment, qfpath))
    {
        std::cerr << "[QT_LYJ] screen fragment shader compile failed: " << fragPath
            << "\n" << m_screenShader->log().toStdString() << std::endl;
        m_screenShader.reset();
        return;
    }
    if (!m_screenShader->link()) {
        std::cerr << "[QT_LYJ] screen shader link failed: " << vertPath << " / " << fragPath
            << "\n" << m_screenShader->log().toStdString() << std::endl;
        m_screenShader.reset();
        return;
    }
    m_screenProgramReady = true;
    m_screenShader->bind();

    // 2. 初始化全屏四边形VAO/VBO（覆盖整个NDC空间，无需投影矩阵）
        // 坐标          // 纹理坐标
    float quadVertices[] = {
        -1.f,  1.f,   0.0f, 1.0f,
        -1.f, -1.f,   0.0f, 0.0f,
         1.f, -1.f,   1.0f, 0.0f,
        -1.f,  1.f,   0.0f, 1.0f,
         1.f, -1.f,   1.0f, 0.0f,
         1.f,  1.f,   1.0f, 1.0f
    };
    m_screenVAO.create();
    m_screenVAO.bind();
    m_screenVBO.create();
    m_screenVBO.bind();
    m_screenVBO.allocate(quadVertices, sizeof(quadVertices));

    // 设置顶点属性：坐标（location=0）+ 纹理坐标（location=1）
    m_screenShader->enableAttributeArray(0);
    m_screenShader->setAttributeBuffer(0, GL_FLOAT, 0, 2, 4 * sizeof(float));
    m_screenShader->enableAttributeArray(1);
    m_screenShader->setAttributeBuffer(1, GL_FLOAT, 2 * sizeof(float), 2, 4 * sizeof(float));
    m_screenShader->setUniformValue("screenTexture", 0); // 告诉着色器采样器用单元0

    unsigned int indices[6] = {
        0, 1, 2,
        3, 4, 5
    };
    m_screenEBO.create();
    m_screenEBO.bind();
    m_screenEBO.allocate(indices, sizeof(indices));

    m_screenEBO.release();
    m_screenVBO.release();
    m_screenVAO.release();
    m_screenShader->release();
}






/********************************************OpenGLWidgetPly***************************************************/
OpenGLWidgetPly::OpenGLWidgetPly(int _w, int _h, QWidget* parent)
    :OpenGLWidgetMeshAbr(_w, _h, parent)
{
    m_vtxStep = 3;
    m_pointStep = 3;
    m_uvStep = 0;
    std::string sPath = SHADERPATH;
    m_vPath = sPath + "/vShaderMesh.vert";
    m_fPath = sPath + "/fShaderMesh.frag";

    m_verticesDefault = std::vector<float>{
    -0.5f, -0.5f, -0.5f,
     0.5f, -0.5f, -0.5f,
     0.5f,  0.5f, -0.5f,
    -0.5f,  0.5f, -0.5f,
    -0.5f, -0.5f,  0.5f,
     0.5f, -0.5f,  0.5f,
     0.5f,  0.5f,  0.5f,
    -0.5f,  0.5f,  0.5f
    };
    m_indicesDefault = std::vector<unsigned int>{
        // 底面（后平面，-z）：拆分为 0→1→2 和 0→2→3
        0, 1, 2,
        0, 2, 3,
        // 顶面（前平面，+z）：拆分为 4→5→6 和 4→6→7
        4, 5, 6,
        4, 6, 7,
        // 左侧面（下平面，-y）：拆分为 0→1→5 和 0→5→4
        0, 1, 5,
        0, 5, 4,
        // 右侧面（上平面，+y）：拆分为 2→3→7 和 2→7→6
        2, 3, 7,
        2, 7, 6,
        // 前侧面（左平面，-x）：拆分为 0→3→7 和 0→7→4
        0, 3, 7,
        0, 7, 4,
        // 后侧面（右平面，+x）：拆分为 1→2→6 和 1→6→5
        1, 2, 6,
        1, 6, 5
    };
    m_vertices = m_verticesDefault.data();
    m_vSize = m_verticesDefault.size();
    m_indices = m_indicesDefault.data();
    m_iSize = m_indicesDefault.size();
}
OpenGLWidgetPly::~OpenGLWidgetPly()
{
}


void OpenGLWidgetPly::setVertices(const float* const _vtcs, unsigned long long _sz)
{
    if (_vtcs == nullptr || _sz == 0)
    {
        m_vSize = 0;
        m_verticesDefault.clear();
        m_vertices = nullptr;
        m_hasBounds = false;
        return;
    }
    m_vSize = _sz * m_vtxStep;
    m_verticesDefault.assign(m_vSize, -1);
    m_vertices = m_verticesDefault.data();
    for (int i = 0; i < _sz; ++i)
    {
        m_verticesDefault[m_vtxStep * i] = _vtcs[3 * i];
        m_verticesDefault[m_vtxStep * i + 1] = _vtcs[3 * i + 1];
        m_verticesDefault[m_vtxStep * i + 2] = _vtcs[3 * i + 2];
    }
    QVector3D minPoint(m_verticesDefault[0], m_verticesDefault[1], m_verticesDefault[2]);
    QVector3D maxPoint = minPoint;
    for (unsigned long long i = 1; i < _sz; ++i)
    {
        const QVector3D point(m_verticesDefault[m_vtxStep * i], m_verticesDefault[m_vtxStep * i + 1],
            m_verticesDefault[m_vtxStep * i + 2]);
        minPoint.setX(std::min(minPoint.x(), point.x()));
        minPoint.setY(std::min(minPoint.y(), point.y()));
        minPoint.setZ(std::min(minPoint.z(), point.z()));
        maxPoint.setX(std::max(maxPoint.x(), point.x()));
        maxPoint.setY(std::max(maxPoint.y(), point.y()));
        maxPoint.setZ(std::max(maxPoint.z(), point.z()));
    }
    // 网格常带有少量离群点，直接用完整包围盒会让视角落到离群点上。
    // 抽样后取 1%/99% 分位数作为自适应边界，保证主体几何在视野内。
    if (_sz >= 256)
    {
        const size_t sampleStride = std::max<size_t>(1, static_cast<size_t>(_sz) / 60000);
        std::vector<float> xs, ys, zs;
        xs.reserve(static_cast<size_t>(_sz) / sampleStride + 1);
        ys.reserve(xs.capacity());
        zs.reserve(xs.capacity());
        for (unsigned long long i = 0; i < _sz; i += sampleStride)
        {
            xs.push_back(m_verticesDefault[m_vtxStep * i]);
            ys.push_back(m_verticesDefault[m_vtxStep * i + 1]);
            zs.push_back(m_verticesDefault[m_vtxStep * i + 2]);
        }
        if (xs.size() >= 8)
        {
            const auto percentile = [](std::vector<float>& values, double ratio) {
                std::sort(values.begin(), values.end());
                const size_t index = std::min(values.size() - 1,
                    static_cast<size_t>(ratio * static_cast<double>(values.size() - 1)));
                return values[index];
            };
            const QVector3D low(percentile(xs, 0.01), percentile(ys, 0.01), percentile(zs, 0.01));
            const QVector3D high(percentile(xs, 0.99), percentile(ys, 0.99), percentile(zs, 0.99));
            if ((high - low).lengthSquared() > 1.0e-6f)
            {
                minPoint = low;
                maxPoint = high;
                // 用 5%/95% 分位数判断主方向，避免少量竖直离群结构影响“平面”判断。
                m_boundsExtent = QVector3D(
                    percentile(xs, 0.95) - percentile(xs, 0.05),
                    percentile(ys, 0.95) - percentile(ys, 0.05),
                    percentile(zs, 0.95) - percentile(zs, 0.05));
            }
            else
                m_boundsExtent = high - low;
        }
    }
    m_boundsCenter = (minPoint + maxPoint) * 0.5f;
    m_boundsRadius = std::max((maxPoint - minPoint).length() * 0.5f, 1.0e-3f);
    m_hasBounds = true;
    fitViewToBounds();
}
void OpenGLWidgetPly::setVerticesTexture(const float* const _vtcs, const float* const _uvs, const QImage& _img, unsigned long long _sz)
{
    return;
}
void OpenGLWidgetPly::setIndices(const unsigned int* _inds, unsigned long long _sz)
{
	if (_inds == nullptr || _sz == 0)
	{
		m_iSize = 0;
		m_indicesDefault.clear();
		m_indices = nullptr;
		return;
	}
	m_iSize = _sz * 3;
	m_indicesDefault.assign(_inds, _inds + m_iSize);
	m_indices = m_indicesDefault.data();
}

void OpenGLWidgetMeshAbr::fitViewToBounds()
{
    if (!m_hasBounds)
        return;

    const float radius = std::max(m_boundsRadius, 1.0e-3f);
    const float distance = radius * 2.5f;
    // 平面状网格（如仅由稀疏点重建出的天花板/地面）从最小跨度方向观察，
    // 否则默认从 -Z 方向观察。
    QVector3D direction(0.0f, 0.0f, 1.0f);
    QVector3D up(0.0f, 1.0f, 0.0f);
    const float ex = std::max(m_boundsExtent.x(), 1.0e-4f);
    const float ey = std::max(m_boundsExtent.y(), 1.0e-4f);
    const float ez = std::max(m_boundsExtent.z(), 1.0e-4f);
    if (ey <= ex * 0.35f && ey <= ez * 0.35f)
    {
        direction = QVector3D(0.0f, -1.0f, 0.0f);
        up = QVector3D(0.0f, 0.0f, -1.0f);
    }
    else if (ex <= ey * 0.35f && ex <= ez * 0.35f)
    {
        direction = QVector3D(1.0f, 0.0f, 0.0f);
    }
    else if (ez <= ex * 0.35f && ez <= ey * 0.35f)
    {
        direction = QVector3D(0.0f, 0.0f, 1.0f);
    }

    m_viewInit.setToIdentity();
    m_viewInit.lookAt(m_boundsCenter - direction * distance,
        m_boundsCenter, up);
    m_rotationCenter = m_boundsCenter;
    m_viewRotation.setToIdentity();
    m_zoom = 1.0f;
    m_detX = 0.0f;
    m_detY = 0.0f;
    m_viewInitialized = true;
}

void OpenGLWidgetMeshAbr::setViewFromPose(const COMMON_LYJ::Pose3D& pose)
{
    const Eigen::Matrix3d rotation = pose.getR();
    const Eigen::Vector3d translation = pose.gett();
    const Eigen::Vector3d center = -rotation.transpose() * translation;
    const Eigen::Vector3d forward = rotation.transpose() * Eigen::Vector3d(0.0, 0.0, 1.0);
    Eigen::Vector3d up = rotation.transpose() * Eigen::Vector3d(0.0, -1.0, 0.0);
    if (up.norm() < 1.0e-6)
        up = Eigen::Vector3d(0.0, 1.0, 0.0);
    m_viewInit.setToIdentity();
    m_viewInit.lookAt(
        QVector3D(static_cast<float>(center.x()), static_cast<float>(center.y()), static_cast<float>(center.z())),
        QVector3D(static_cast<float>((center + forward).x()),
            static_cast<float>((center + forward).y()),
            static_cast<float>((center + forward).z())),
        QVector3D(static_cast<float>(up.x()), static_cast<float>(up.y()), static_cast<float>(up.z())));
    m_viewRotation.setToIdentity();
    m_rotationCenter = QVector3D(static_cast<float>(center.x()),
        static_cast<float>(center.y()), static_cast<float>(center.z()));
    m_zoom = 1.0f;
    m_detX = 0.0f;
    m_detY = 0.0f;
    m_viewInitialized = true;
}


void OpenGLWidgetPly::setAttribute()
{
    // 配置顶点属性
    m_program->enableAttributeArray(0);
    m_program->setAttributeBuffer(0, GL_FLOAT, 0, m_pointStep, m_vtxStep * sizeof(GLfloat));
}
void OpenGLWidgetPly::initTexture()
{
    return;
}
void OpenGLWidgetPly::updateMatrixAndUBO()
{
    //updateViewInit();
    QMatrix4x4 mTmp;
    mTmp.setToIdentity();
    mTmp.translate(m_rotationCenter);
    mTmp *= m_viewRotation;
    mTmp.translate(-m_rotationCenter);
    mTmp.scale(m_zoom);
    // m_detX/m_detY 为屏幕空间平移（右/上为正），在 viewInit 之后叠加。
    QMatrix4x4 pan;
    pan.translate(m_detX, m_detY, 0.0f);
    m_view = pan * m_viewInit * mTmp;
    // 传递矩阵到Shader
    m_program->setUniformValue("model", m_model);
    m_program->setUniformValue("view", m_view);
    m_program->setUniformValue("projection", m_projection);
}
void OpenGLWidgetPly::drawFBO()
{
    if (m_bDrawVertices)
    {
        glPointSize(m_pointSize);
        glDrawArrays(GL_POINTS, 0, m_vSize / m_vtxStep);
    }
    if (m_bDrawFaces && (m_iSize > 0))
        glDrawElements(GL_TRIANGLES, GLsizei(m_iSize), GL_UNSIGNED_INT, 0);
    //glDrawElements(GL_QUADS, 24, GL_UNSIGNED_INT, 0);
    //glDrawArrays(GL_LINES, 0, 8);
    //glDrawArrays(GL_LINE_LOOP, 0, 4);
    //glDrawArrays(GL_LINE_LOOP, 4, 4);
}




/********************************************OpenGLWidgetObj***************************************************/
OpenGLWidgetObj::OpenGLWidgetObj(int _w, int _h, QWidget* parent)
    :OpenGLWidgetPly(_w, _h, parent)
{
    m_vtxStep = 5;
    m_pointStep = 3;
    m_uvStep = 2;
    std::string sPath = SHADERPATH;
    m_vPath = sPath + "/vShaderObj.vert";
    m_fPath = sPath + "/fShaderFBO.frag";

    m_verticesDefault = std::vector<float>{
    -0.5f, -0.5f, -0.5f,  0.0f, 0.0f,
     0.5f, -0.5f, -0.5f,  1.0f, 0.0f,
     0.5f,  0.5f, -0.5f,  1.0f, 1.0f,
    -0.5f,  0.5f, -0.5f,  0.0f, 1.0f,
    -0.5f, -0.5f,  0.5f,  0.0f, 0.0f,
     0.5f, -0.5f,  0.5f,  1.0f, 0.0f,
     0.5f,  0.5f,  0.5f,  1.0f, 1.0f,
    -0.5f,  0.5f,  0.5f,  0.0f, 1.0f
    };
    m_indicesDefault = std::vector<unsigned int>{
        // 底面（后平面，-z）：拆分为 0→1→2 和 0→2→3
        0, 1, 2,
        0, 2, 3,
        // 顶面（前平面，+z）：拆分为 4→5→6 和 4→6→7
        4, 5, 6,
        4, 6, 7,
        // 左侧面（下平面，-y）：拆分为 0→1→5 和 0→5→4
        0, 1, 5,
        0, 5, 4,
        // 右侧面（上平面，+y）：拆分为 2→3→7 和 2→7→6
        2, 3, 7,
        2, 7, 6,
        // 前侧面（左平面，-x）：拆分为 0→3→7 和 0→7→4
        0, 3, 7,
        0, 7, 4,
        // 后侧面（右平面，+x）：拆分为 1→2→6 和 1→6→5
        1, 2, 6,
        1, 6, 5
    };
    m_vertices = m_verticesDefault.data();
    m_vSize = m_verticesDefault.size();
    m_indices = m_indicesDefault.data();
    m_iSize = m_indicesDefault.size();
}
OpenGLWidgetObj::~OpenGLWidgetObj()
{
}


void OpenGLWidgetObj::setVerticesTexture(const float* const _vtcs, const float* const _uvs, const QImage& _img, unsigned long long _sz)
{
    if (_vtcs == nullptr || _uvs == nullptr || _sz == 0)
    {
        m_vSize = 0;
        m_verticesDefault.clear();
        m_vertices = nullptr;
        m_texture = QImage();
        m_hasBounds = false;
        return;
    }
    m_vSize = _sz * m_vtxStep;
    m_verticesDefault.assign(m_vSize, -1);
    m_vertices = m_verticesDefault.data();
    for (int i = 0; i < _sz; ++i)
    {
        m_verticesDefault[m_vtxStep * i] = _vtcs[3 * i];
        m_verticesDefault[m_vtxStep * i + 1] = _vtcs[3 * i + 1];
        m_verticesDefault[m_vtxStep * i + 2] = _vtcs[3 * i + 2];
        m_verticesDefault[m_vtxStep * i + 3] = _uvs[2 * i];
        m_verticesDefault[m_vtxStep * i + 4] = _uvs[2 * i + 1];
    }
    m_texture = _img;
    QVector3D minPoint(m_verticesDefault[0], m_verticesDefault[1], m_verticesDefault[2]);
    QVector3D maxPoint = minPoint;
    for (unsigned long long i = 1; i < _sz; ++i)
    {
        const QVector3D point(m_verticesDefault[m_vtxStep * i], m_verticesDefault[m_vtxStep * i + 1],
            m_verticesDefault[m_vtxStep * i + 2]);
        minPoint.setX(std::min(minPoint.x(), point.x()));
        minPoint.setY(std::min(minPoint.y(), point.y()));
        minPoint.setZ(std::min(minPoint.z(), point.z()));
        maxPoint.setX(std::max(maxPoint.x(), point.x()));
        maxPoint.setY(std::max(maxPoint.y(), point.y()));
        maxPoint.setZ(std::max(maxPoint.z(), point.z()));
    }
    m_boundsCenter = (minPoint + maxPoint) * 0.5f;
    m_boundsRadius = std::max((maxPoint - minPoint).length() * 0.5f, 1.0e-3f);
    m_hasBounds = true;
    fitViewToBounds();
}

void OpenGLWidgetObj::setHoverTexturePreviewCallback(HoverTexturePreviewCallback callback)
{
    hoverTexturePreviewCallback_ = std::move(callback);
    setMouseTracking(true);
    connect(&hoverPreviewTimer_, &QTimer::timeout, this, &OpenGLWidgetObj::updateHoverTexturePreview,
        Qt::UniqueConnection);
    hoverPreviewTimer_.setSingleShot(true);
}

void OpenGLWidgetObj::mouseMoveEvent(QMouseEvent* event)
{
    OpenGLWidgetPly::mouseMoveEvent(event);
    hoverPreviewPos_ = event->pos();
    if (hoverTexturePreviewCallback_)
        hoverPreviewTimer_.start(180);
}

void OpenGLWidgetObj::leaveEvent(QEvent* event)
{
    hoverPreviewTimer_.stop();
    if (hoverTexturePreviewCallback_)
        hoverTexturePreviewCallback_(QImage(), -1, QPointF(-1.0, -1.0));
    OpenGLWidgetPly::leaveEvent(event);
}

void OpenGLWidgetObj::updateHoverTexturePreview()
{
    if (!hoverTexturePreviewCallback_)
        return;
    const auto clearPreview = [this]() { hoverTexturePreviewCallback_(QImage(), -1, QPointF(-1.0, -1.0)); };
    if (m_texture.isNull() || m_indices == nullptr || m_iSize < 3 || m_w <= 0 || m_h <= 0)
    {
        clearPreview();
        return;
    }

    const int x = std::clamp(hoverPreviewPos_.x(), 0, m_w - 1);
    const int y = std::clamp(hoverPreviewPos_.y(), 0, m_h - 1);
    const size_t fboIndex = static_cast<size_t>(m_h - y - 1) * static_cast<size_t>(m_w) + x;
    if (fboIndex >= fids.size())
    {
        clearPreview();
        return;
    }
    const uint faceId = fids[fboIndex];
    if (faceId == UINT_MAX || faceId * 3 + 2 >= static_cast<uint>(m_iSize))
    {
        clearPreview();
        return;
    }

    float minU = 1.0f, maxU = 0.0f, minV = 1.0f, maxV = 0.0f;
    QPointF screenPoints[3];
    const QMatrix4x4 mvp = m_projection * m_view * m_model;
    for (int corner = 0; corner < 3; ++corner)
    {
        const uint vertexId = m_indices[faceId * 3 + corner];
        if (vertexId * m_vtxStep + 4 >= static_cast<uint>(m_vSize))
        {
            clearPreview();
            return;
        }
        const float u = m_vertices[vertexId * m_vtxStep + 3];
        const float v = m_vertices[vertexId * m_vtxStep + 4];
        if (!std::isfinite(u) || !std::isfinite(v))
        {
            clearPreview();
            return;
        }
        minU = std::min(minU, u);
        maxU = std::max(maxU, u);
        minV = std::min(minV, v);
        maxV = std::max(maxV, v);

        const QVector4D clip = mvp * QVector4D(
            m_vertices[vertexId * m_vtxStep],
            m_vertices[vertexId * m_vtxStep + 1],
            m_vertices[vertexId * m_vtxStep + 2], 1.0f);
        if (std::abs(clip.w()) < 1e-6f)
        {
            clearPreview();
            return;
        }
        const QVector3D ndc = clip.toVector3DAffine();
        screenPoints[corner] = QPointF((ndc.x() + 1.0f) * 0.5f * m_w,
            (1.0f - ndc.y()) * 0.5f * m_h);
    }

    const int imageWidth = m_texture.width();
    const int imageHeight = m_texture.height();
    const double denominator = (screenPoints[1].y() - screenPoints[2].y()) *
        (screenPoints[0].x() - screenPoints[2].x()) +
        (screenPoints[2].x() - screenPoints[1].x()) *
        (screenPoints[0].y() - screenPoints[2].y());
    float centerU = (minU + maxU) * 0.5f;
    float centerV = (minV + maxV) * 0.5f;
    if (std::abs(denominator) <= 1e-6)
    {
        clearPreview();
        return;
    }
    const double w0 = ((screenPoints[1].y() - screenPoints[2].y()) *
            (hoverPreviewPos_.x() - screenPoints[2].x()) +
            (screenPoints[2].x() - screenPoints[1].x()) *
            (hoverPreviewPos_.y() - screenPoints[2].y())) / denominator;
    const double w1 = ((screenPoints[2].y() - screenPoints[0].y()) *
            (hoverPreviewPos_.x() - screenPoints[2].x()) +
            (screenPoints[0].x() - screenPoints[2].x()) *
            (hoverPreviewPos_.y() - screenPoints[2].y())) / denominator;
    const double w2 = 1.0 - w0 - w1;
    if (w0 < -0.05 || w1 < -0.05 || w2 < -0.05)
    {
        clearPreview();
        return;
    }
    {
        centerU = static_cast<float>(w0 * m_vertices[m_indices[faceId * 3] * m_vtxStep + 3] +
                w1 * m_vertices[m_indices[faceId * 3 + 1] * m_vtxStep + 3] +
                w2 * m_vertices[m_indices[faceId * 3 + 2] * m_vtxStep + 3]);
        centerV = static_cast<float>(w0 * m_vertices[m_indices[faceId * 3] * m_vtxStep + 4] +
                w1 * m_vertices[m_indices[faceId * 3 + 1] * m_vtxStep + 4] +
                w2 * m_vertices[m_indices[faceId * 3 + 2] * m_vtxStep + 4]);
    }
    centerU = std::clamp(centerU, 0.0f, 1.0f);
    centerV = std::clamp(centerV, 0.0f, 1.0f);
    const int cropWidth = std::max(320, static_cast<int>(std::ceil((maxU - minU) * imageWidth * 2.5f)));
    const int cropHeight = std::max(240, static_cast<int>(std::ceil((maxV - minV) * imageHeight * 2.5f)));
    const int centerX = static_cast<int>(std::lround(centerU * imageWidth));
    const int centerY = static_cast<int>(std::lround((1.0f - centerV) * imageHeight));
    const int left = centerX - cropWidth / 2;
    const int top = centerY - cropHeight / 2;
    const int right = left + cropWidth;
    const int bottom = top + cropHeight;
    const QRect crop = QRect(left, top, right - left, bottom - top).intersected(m_texture.rect());
    if (crop.width() < 2 || crop.height() < 2)
    {
        clearPreview();
        return;
    }
    QImage preview = m_texture.copy(crop).convertToFormat(QImage::Format_RGB32);
    QPainter painter(&preview);
    painter.setPen(QPen(Qt::red, std::max(2, std::min(preview.width(), preview.height()) / 120)));
    const QRectF faceRect(
        minU * imageWidth - crop.left(),
        (1.0f - maxV) * imageHeight - crop.top(),
        std::max(1.0f, (maxU - minU) * imageWidth),
        std::max(1.0f, (maxV - minV) * imageHeight));
    painter.drawRect(faceRect);
    hoverTexturePreviewCallback_(preview, static_cast<int>(faceId), QPointF(centerU, centerV));
}


void OpenGLWidgetObj::setAttribute()
{
    // 配置顶点属性
    m_program->enableAttributeArray(0);
    m_program->setAttributeBuffer(0, GL_FLOAT, 0, m_pointStep, m_vtxStep * sizeof(GLfloat));
    // 3. 配置VAO/VBO，添加纹理坐标属性
    m_program->enableAttributeArray(1);
    m_program->setAttributeBuffer(1, GL_FLOAT, m_pointStep * sizeof(GLfloat), m_uvStep, m_vtxStep * sizeof(GLfloat));
    m_program->setUniformValue("ourTexture", 0); // 告诉着色器采样器用单元0
}
void OpenGLWidgetObj::initTexture()
{
    // 2. 加载纹理图片
    if (m_texture.isNull())
        return;
    glGenTextures(1, &m_textureID);
    QImage imgOpengl = m_texture.convertToFormat(QImage::Format_RGBA8888).mirrored(false, true);
    genTexture2D(imgOpengl, m_textureID);
}
void OpenGLWidgetObj::drawFBO()
{
    glActiveTexture(GL_TEXTURE0); // 激活纹理单元0（默认）
    if (m_bDrawTexture && m_textureID != 0)
        glBindTexture(GL_TEXTURE_2D, m_textureID);
    else
        glBindTexture(GL_TEXTURE_2D, m_textureIDDefault);
    if (m_bDrawVertices)
    {
        glPointSize(m_pointSize);
        glDrawArrays(GL_POINTS, 0, m_vSize / m_vtxStep);
    }
    if (m_bDrawFaces && (m_iSize > 0))
        glDrawElements(GL_TRIANGLES, GLsizei(m_iSize), GL_UNSIGNED_INT, 0);
}





/********************************************MyOpenGLWidgetTs***************************************************/
MyOpenGLWidgetTs::MyOpenGLWidgetTs(int _w, int _h, QWidget* parent)
    :OpenGLWidgetObj(_w, _h, parent)
{
    setMouseTracking(true);
    connect(&previewTimer_, &QTimer::timeout, this, &MyOpenGLWidgetTs::updateTexturePreview);
    previewTimer_.setSingleShot(true);
    std::string sPath = SHADERPATH;
    m_vPath = sPath + "/vShaderTs.vert";
    m_fPath = sPath + "/fShaderTs.frag";
}

void MyOpenGLWidgetTs::setTexturePreviewCallback(TexturePreviewCallback callback)
{
    texturePreviewCallback_ = std::move(callback);
}
MyOpenGLWidgetTs::~MyOpenGLWidgetTs()
{
    if (m_contextAboutToBeDestroyed)
        QObject::disconnect(m_contextAboutToBeDestroyed);
    if (context() && context()->isValid())
    {
        makeCurrent();
        cleanupGL();
        doneCurrent();
    }
    else
    {
        cleanupGL();
    }
}

void MyOpenGLWidgetTs::paintGL()
{
    if (hasPendingPoseView_)
    {
        setViewFromPose(pendingPoseView_);
        hasPendingPoseView_ = false;
    }
    OpenGLWidgetMeshAbr::paintGL();
}

void MyOpenGLWidgetTs::setLazyFrames(size_t frameCount, LazyFrameLoader loader)
{
    lazyFrames_ = true;
    lazyFrameCount_ = frameCount;
    lazyLoader_ = std::move(loader);
    curId_ = 0;
    lazySide_ = 0;
    lazyCurrentKey_ = static_cast<size_t>(-1);
    lazyCurrentTexture_ = 0;
    clearLazyTextures();

    // 懒加载模式下没有逐帧可见性数据，所有顶点都允许采样纹理。
    if (m_vertices && m_vtxStep > 3)
    {
        for (int index = 0; index + 3 < m_vSize; index += m_vtxStep)
            m_vertices[index + 3] = 1.0f;
        if (m_vbo.isCreated() && QOpenGLContext::currentContext())
            m_vbo.write(0, m_vertices, m_vSize * sizeof(float));
    }
    update();
}

void MyOpenGLWidgetTs::setCurrentFrame(int frame)
{
    if (!lazyFrames_ || lazyFrameCount_ == 0)
        return;
    const int clamped = std::clamp(frame, 0, static_cast<int>(lazyFrameCount_) - 1);
    if (static_cast<size_t>(clamped) == curId_)
        return;
    curId_ = static_cast<size_t>(clamped);
    update();
}

void MyOpenGLWidgetTs::setSide(int side)
{
    side = side == 0 ? 0 : 1;
    if (lazySide_ == side)
        return;
    lazySide_ = side;
    update();
}

void MyOpenGLWidgetTs::clearLazyTextures()
{
    if (!lazyCache_.empty() && QOpenGLContext::currentContext())
    {
        for (auto& item : lazyCache_)
        {
            if (item.second.texture != 0)
                glDeleteTextures(1, &item.second.texture);
            if (item.second.depthTexture != 0)
                glDeleteTextures(1, &item.second.depthTexture);
        }
    }
    lazyCache_.clear();
}

void MyOpenGLWidgetTs::cleanupGL()
{
    depthProgram_.reset();
    depthProgramReady_ = false;
    if (QOpenGLContext::currentContext())
    {
        for (GLuint texture : textures_)
        {
            if (texture != 0)
                glDeleteTextures(1, &texture);
        }
        clearLazyTextures();
    }
    textures_.clear();
    lazyCache_.clear();
    lazyCurrentKey_ = static_cast<size_t>(-1);
    lazyCurrentTexture_ = 0;
    lazyCurrentDepthTexture_ = 0;
    OpenGLWidgetMeshAbr::cleanupGL();
}

GLuint MyOpenGLWidgetTs::renderDepthMap(const COMMON_LYJ::Pose3D& pose,
    const QT_LYJ::ProjectorCamera& camera, int width, int height)
{
    if (m_iSize == 0 || width <= 0 || height <= 0)
        return 0;

    if (!depthProgramReady_ || !depthProgram_)
    {
        const QString vertexPath = QString::fromStdString(std::string(SHADERPATH) + "/vShaderDepth.vert");
        const QString fragmentPath = QString::fromStdString(std::string(SHADERPATH) + "/fShaderDepth.frag");
        depthProgram_ = std::make_unique<QOpenGLShaderProgram>();
        if (!depthProgram_->addShaderFromSourceFile(QOpenGLShader::Vertex, vertexPath) ||
            !depthProgram_->addShaderFromSourceFile(QOpenGLShader::Fragment, fragmentPath) ||
            !depthProgram_->link())
        {
            std::cerr << "[QT_LYJ] depth program link failed: " << depthProgram_->log().toStdString() << std::endl;
            depthProgram_.reset();
            return 0;
        }
        depthProgramReady_ = true;
    }

    GLuint texture = 0;
    glGenTextures(1, &texture);
    if (texture == 0)
        return 0;
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, width, height, 0, GL_RED, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    GLuint fbo = 0;
    GLuint depthBuffer = 0;
    glGenFramebuffers(1, &fbo);
    glGenRenderbuffers(1, &depthBuffer);
    // 主场景还要继续绘制，切到深度图之前先保存主场景的帧缓冲。
    GLint previousFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    glBindRenderbuffer(GL_RENDERBUFFER, depthBuffer);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthBuffer);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFbo));
        glDeleteRenderbuffers(1, &depthBuffer);
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &texture);
        return 0;
    }

    GLint previousViewport[4] = { 0, 0, 0, 0 };
    glGetIntegerv(GL_VIEWPORT, previousViewport);
    const GLboolean depthTestWasEnabled = glIsEnabled(GL_DEPTH_TEST);

    glViewport(0, 0, width, height);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    QMatrix4x4 model;
    const Eigen::Matrix3d rotation = pose.getR();
    const Eigen::Vector3d translation = pose.gett();
    for (int row = 0; row < 3; ++row)
    {
        for (int column = 0; column < 3; ++column)
            model(row, column) = static_cast<float>(rotation(row, column));
        model(row, 3) = static_cast<float>(translation(row));
    }

    depthProgram_->bind();
    depthProgram_->setUniformValue("model", model);
    depthProgram_->setUniformValue("cameraSize", QVector2D(static_cast<float>(width), static_cast<float>(height)));
    depthProgram_->setUniformValueArray("cameraParameters", camera.parameters.data(), 8, 1);
    depthProgram_->setUniformValue("cameraModel",
        camera.model == QT_LYJ::ProjectorCameraModel::Fisheye ? 1 : 0);
    m_vao.bind();
    glDrawElements(GL_TRIANGLES, GLsizei(m_iSize), GL_UNSIGNED_INT, 0);
    // renderFBO 在 updateMatrixAndUBO 之后还要继续用同一个 VAO 画主场景，
    // 这里不能 release，否则主场景会没有顶点属性。
    m_vao.bind();
    depthProgram_->release();

    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFbo));
    glViewport(previousViewport[0], previousViewport[1], previousViewport[2], previousViewport[3]);
    if (!depthTestWasEnabled)
        glDisable(GL_DEPTH_TEST);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glDeleteRenderbuffers(1, &depthBuffer);
    glDeleteFramebuffers(1, &fbo);
    glBindTexture(GL_TEXTURE_2D, 0);
    // 后续 updateMatrixAndUBO 还要给主程序设置 uniform，恢复主程序绑定。
    m_program->bind();
    return texture;
}

bool MyOpenGLWidgetTs::ensureLazyTexture()
{
    lazyCurrentTexture_ = 0;
    lazyCurrentDepthTexture_ = 0;
    if (!lazyFrames_ || !lazyLoader_ || lazyFrameCount_ == 0 || curId_ >= lazyFrameCount_)
        return false;

    const size_t key = curId_ * 2 + static_cast<size_t>(lazySide_);
    const auto cached = lazyCache_.find(key);
    if (cached != lazyCache_.end())
    {
        cached->second.use = ++lazyUseCounter_;
        lazyCurrentKey_ = key;
        lazyCurrentTexture_ = cached->second.texture;
        return cached->second.texture != 0;
    }

    QImage image;
    COMMON_LYJ::Pose3D pose;
    QT_LYJ::ProjectorCamera camera;
    if (!lazyLoader_(curId_, lazySide_, image, pose, camera) || image.isNull())
        return false;

    GLuint texture = 0;
    glGenTextures(1, &texture);
    if (texture == 0)
        return false;
    // 与旧路径保持一致：OpenGL 纹理原点在左下角，上传前垂直翻转。
    QImage upload = image.convertToFormat(QImage::Format_RGBA8888).mirrored(false, true);
    genTexture2D(upload, texture);
    if (texture == 0)
        return false;

    LazyCacheEntry entry;
    entry.image = image;
    entry.pose = pose;
    entry.camera = camera;
    entry.texture = texture;
    entry.use = ++lazyUseCounter_;
    // 深度图按需生成：只有当前显示视角与源相机明显不同才需要源视角遮挡测试。
    lazyCache_[key] = entry;
    lazyCurrentDepthTexture_ = 0;

    // 纹理缓存只保留最近使用的若干帧，避免上千帧数据占用显存。
    constexpr size_t kMaxCachedFrames = 10;
    while (lazyCache_.size() > kMaxCachedFrames)
    {
        auto oldest = lazyCache_.begin();
        for (auto it = lazyCache_.begin(); it != lazyCache_.end(); ++it)
        {
            if (it->second.use < oldest->second.use)
                oldest = it;
        }
        if (oldest->first == key)
            break;
        if (oldest->second.texture != 0)
            glDeleteTextures(1, &oldest->second.texture);
        if (oldest->second.depthTexture != 0)
            glDeleteTextures(1, &oldest->second.depthTexture);
        lazyCache_.erase(oldest);
    }

    lazyCurrentKey_ = key;
    lazyCurrentTexture_ = texture;
    return true;
}


void MyOpenGLWidgetTs::setData(const std::vector<COMMON_LYJ::Pose3D>& _Tcws, const std::vector<QT_LYJ::ProjectorCamera>& _cams, const std::vector<COMMON_LYJ::CompressedImage>& _comImgs, const std::vector<COMMON_LYJ::BitFlagVec>& _pValids)
{
    lazyFrames_ = false;
    Tcws_ = _Tcws;
    cams_ = _cams;
    curId_ = 0;
    const size_t sz = Tcws_.size();
    comImgs_.clear();
    pValids_.clear();
    if (sz == 0 || _comImgs.empty() || _pValids.empty())
        return;
    comImgs_.resize(sz);
    pValids_.resize(sz);
    previewImages_.clear();
    for (size_t i = 0; i < sz; ++i)
    {
        comImgs_[i] = _comImgs[std::min(i, _comImgs.size() - 1)];
        pValids_[i] = _pValids[std::min(i, _pValids.size() - 1)];
    }
}

void MyOpenGLWidgetTs::mouseMoveEvent(QMouseEvent* event)
{
    OpenGLWidgetObj::mouseMoveEvent(event);
    previewPos_ = event->pos();
    previewTimer_.start(previewDelayMs_);
    // 悬停时也要刷新面片 ID 缓冲，否则纹理预览会落在旧面片上。
    if (!m_isPressLeft && !m_isPressRight && !m_isPressZoom)
    {
        m_pickRequested = true;
        update();
    }
}

void MyOpenGLWidgetTs::leaveEvent(QEvent* event)
{
    previewTimer_.stop();
    if (texturePreviewCallback_)
        texturePreviewCallback_(QImage(), -1, QPointF(-1.0, -1.0));
    OpenGLWidgetObj::leaveEvent(event);
}

namespace
{
    bool projectTexturePoint(const COMMON_LYJ::Pose3D& pose,
        const QT_LYJ::ProjectorCamera& camera, const float* point, QPointF& pixel)
    {
        Eigen::Vector3d world(point[0], point[1], point[2]);
        Eigen::Vector3d cameraPoint = pose.getR() * world + pose.gett();
        if (cameraPoint.z() <= 1e-6 || camera.width <= 0 || camera.height <= 0)
            return false;

        double nx = cameraPoint.x() / cameraPoint.z();
        double ny = cameraPoint.y() / cameraPoint.z();
        if (camera.model == QT_LYJ::ProjectorCameraModel::Fisheye)
        {
            const double radius = std::hypot(nx, ny);
            if (radius > 1e-12)
            {
                const double theta = std::atan(radius);
                const double theta2 = theta * theta;
                const double theta4 = theta2 * theta2;
                const double theta6 = theta4 * theta2;
                const double theta8 = theta4 * theta4;
                const double distorted = theta * (1.0 + camera.parameters[4] * theta2
                    + camera.parameters[5] * theta4 + camera.parameters[6] * theta6
                    + camera.parameters[7] * theta8);
                const double scale = distorted / radius;
                nx *= scale;
                ny *= scale;
            }
        }

        pixel = QPointF(camera.parameters[0] * nx + camera.parameters[2],
            camera.parameters[1] * ny + camera.parameters[3]);
        return true;
    }
}

void MyOpenGLWidgetTs::updateTexturePreview()
{
    if (!texturePreviewCallback_)
        return;
    if (lazyFrames_)
    {
        updateLazyPreview();
        return;
    }
    const auto clearPreview = [this]() { texturePreviewCallback_(QImage(), -1, QPointF(-1.0, -1.0)); };
    if (Tcws_.empty() || cams_.empty() || comImgs_.empty() || m_indices == nullptr ||
        m_iSize < 3 || m_w <= 0 || m_h <= 0 || curId_ >= Tcws_.size())
    {
        clearPreview();
        return;
    }

    const size_t frameId = std::min<size_t>(curId_, comImgs_.size() - 1);
    const size_t cameraId = cams_.size() == 1 ? 0 : std::min(frameId, cams_.size() - 1);
    const QT_LYJ::ProjectorCamera& camera = cams_[cameraId];
    if (previewImages_.size() <= frameId)
        previewImages_.resize(frameId + 1);
    if (previewImages_[frameId].isNull())
    {
        cv::Mat cvImage;
        bool decoded = false;
        try { decoded = comImgs_[frameId].decompressCVMat(cvImage); }
        catch (const std::exception&) { decoded = false; }
        if (!decoded)
        {
            clearPreview();
            return;
        }
        cvMat3CToQImageRGB32(cvImage, previewImages_[frameId]);
    }
    const QImage& image = previewImages_[frameId];
    if (image.isNull())
    {
        clearPreview();
        return;
    }
    showFacePreview(image, Tcws_[curId_], camera);
}

void MyOpenGLWidgetTs::updateLazyPreview()
{
    if (!texturePreviewCallback_)
        return;
    const auto clearPreview = [this]() { texturePreviewCallback_(QImage(), -1, QPointF(-1.0, -1.0)); };
    if (!lazyFrames_ || lazyCurrentKey_ == static_cast<size_t>(-1))
    {
        clearPreview();
        return;
    }
    const auto found = lazyCache_.find(lazyCurrentKey_);
    if (found == lazyCache_.end() || found->second.image.isNull())
    {
        clearPreview();
        return;
    }
    showFacePreview(found->second.image, found->second.pose, found->second.camera);
}

void MyOpenGLWidgetTs::showFacePreview(const QImage& image, const COMMON_LYJ::Pose3D& pose,
    const QT_LYJ::ProjectorCamera& camera)
{
    if (!texturePreviewCallback_ || image.isNull() || m_indices == nullptr || m_iSize < 3 ||
        m_w <= 0 || m_h <= 0)
    {
        if (texturePreviewCallback_)
            texturePreviewCallback_(QImage(), -1, QPointF(-1.0, -1.0));
        return;
    }
    const auto clearPreview = [this]() { texturePreviewCallback_(QImage(), -1, QPointF(-1.0, -1.0)); };
    const QPoint fbPos = framebufferPointFor(previewPos_);
    const size_t fboIndex = static_cast<size_t>(fbPos.y()) * static_cast<size_t>(m_fbWidth)
        + static_cast<size_t>(fbPos.x());
    if (fboIndex >= fids.size())
    {
        clearPreview();
        return;
    }
    const uint faceId = fids[fboIndex];
    if (faceId == UINT_MAX || faceId * 3 + 2 >= static_cast<uint>(m_iSize))
    {
        clearPreview();
        return;
    }

    QPointF projected[3];
    QRectF bounds;
    bool valid = true;
    for (int corner = 0; corner < 3; ++corner)
    {
        const uint vertexId = m_indices[faceId * 3 + corner];
        if (vertexId * m_vtxStep + 2 >= static_cast<uint>(m_vSize) ||
            !projectTexturePoint(pose, camera,
                &m_vertices[vertexId * m_vtxStep], projected[corner]))
        {
            valid = false;
            break;
        }
        if (corner == 0)
            bounds = QRectF(projected[corner], QSizeF(0, 0));
        else
            bounds = bounds.united(QRectF(projected[corner], QSizeF(0, 0)));
    }
    if (!valid)
    {
        clearPreview();
        return;
    }

    const double margin = std::max(24.0, std::max(bounds.width(), bounds.height()) * 0.35);
    QRect crop(static_cast<int>(std::floor(bounds.left() - margin)),
        static_cast<int>(std::floor(bounds.top() - margin)),
        static_cast<int>(std::ceil(bounds.width() + margin * 2.0)),
        static_cast<int>(std::ceil(bounds.height() + margin * 2.0)));
    crop = crop.intersected(image.rect());
    if (crop.width() < 2 || crop.height() < 2)
    {
        clearPreview();
        return;
    }

    QImage preview = image.copy(crop).convertToFormat(QImage::Format_RGB32);
    QPainter painter(&preview);
    painter.setPen(QPen(Qt::red, std::max(2, std::min(preview.width(), preview.height()) / 120)));
    const QRectF faceRect(
        bounds.left() - crop.left(), bounds.top() - crop.top(),
        std::max(1.0, bounds.width()), std::max(1.0, bounds.height()));
    painter.drawRect(faceRect);
    const QPointF uvCenter(
        std::clamp(bounds.center().x() / static_cast<qreal>(camera.width), 0.0, 1.0),
        std::clamp(bounds.center().y() / static_cast<qreal>(camera.height), 0.0, 1.0));
    texturePreviewCallback_(preview, static_cast<int>(faceId), uvCenter);
}


void MyOpenGLWidgetTs::keyPressEvent(QKeyEvent* event)
{
    if (lazyFrames_ && lazyFrameCount_ > 0 &&
        (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right))
    {
        const int count = static_cast<int>(lazyFrameCount_);
        const int step = event->key() == Qt::Key_Left ? -1 : 1;
        curId_ = static_cast<size_t>((static_cast<int>(curId_) + step + count) % count);
        emit frameChanged(static_cast<int>(curId_));
        previewTimer_.start(0);
        update();
        return;
    }
    if (lazyFrames_ && event->key() == Qt::Key_B)
    {
        lazySide_ = lazySide_ == 0 ? 1 : 0;
        emit sideChanged(lazySide_);
        event->accept();
        update();
        return;
    }
    if (!lazyFrames_ && (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right))
    {
        if (Tcws_.empty())
            return;
        curId_ = event->key() == Qt::Key_Right
            ? (curId_ + 1 >= static_cast<int>(Tcws_.size()) ? 0 : curId_ + 1)
            : (curId_ - 1 < 0 ? static_cast<int>(Tcws_.size()) - 1 : curId_ - 1);
        previewTimer_.start(0);
        update();
        return;
    }
    OpenGLWidgetObj::keyPressEvent(event);
}


void MyOpenGLWidgetTs::setAttribute()
{
    // 配置顶点属性
    m_program->enableAttributeArray(0);
    m_program->setAttributeBuffer(0, GL_FLOAT, 0, m_pointStep, m_vtxStep * sizeof(GLfloat));
    // 3. 配置VAO/VBO，添加纹理坐标属性
    m_program->enableAttributeArray(1);
    m_program->setAttributeBuffer(1, GL_FLOAT, m_pointStep * sizeof(GLfloat), m_uvStep, m_vtxStep * sizeof(GLfloat));
    m_program->setUniformValue("ourTexture", 0); // 告诉着色器采样器用单元0, GL_TEXTURE0
}
void MyOpenGLWidgetTs::initTexture()
{
    if (lazyFrames_)
        return; // 懒加载模式在绘制当前帧时才解码、上传纹理
    // 2. 加载纹理图片
    const int sz = static_cast<int>(std::min(Tcws_.size(), comImgs_.size()));
    if (sz <= 0)
        return;
    previewImages_.resize(sz);
    textures_.resize(sz, 0);
    glGenTextures(sz, textures_.data());
    for (int i = 0; i < sz; ++i)
    {
        cv::Mat cvM;
        bool decoded = false;
        try { decoded = comImgs_[i].decompressCVMat(cvM); }
        catch (const std::exception&) { decoded = false; }
        if (!decoded)
            continue;
        QImage image;
        cvMat3CToQImageRGB32(cvM, image);
        QImage imgOpengl = image.convertToFormat(QImage::Format_RGBA8888).mirrored(false, true);
        genTexture2D(imgOpengl, textures_[i]);
    }
}
void MyOpenGLWidgetTs::updateMatrixAndUBO()
{
    //updateViewInit();
    QMatrix4x4 mTmp;
    mTmp.setToIdentity();
    mTmp.translate(m_rotationCenter);
    mTmp *= m_viewRotation;
    mTmp.translate(-m_rotationCenter);
    mTmp.scale(m_zoom);
    // m_detX/m_detY 为屏幕空间平移（右/上为正），在 viewInit 之后叠加。
    QMatrix4x4 pan;
    pan.translate(m_detX, m_detY, 0.0f);
    m_view = pan * m_viewInit * mTmp;

    if (lazyFrames_)
    {
        m_model.setToIdentity();
        ensureLazyTexture();
        const auto found = lazyCache_.find(lazyCurrentKey_);
        bool hasFrame = false;
        QT_LYJ::ProjectorCamera camera;
        if (found != lazyCache_.end())
        {
            LazyCacheEntry& entry = found->second;
            camera = entry.camera;
            for (int i = 0; i < 3; ++i)
            {
                for (int j = 0; j < 3; ++j)
                    m_model(i, j) = entry.pose.getR()(i, j);
                m_model(i, 3) = entry.pose.gett()(i);
            }
            hasFrame = true;

            // 只有显示视角和源相机视角明显不同时，才需要从源相机渲染深度图做遮挡判断；
            // 在“相机视角”下显示深度测试已经能处理遮挡，省掉这张深度图和逐片元采样。
            bool needOcclusion = false;
            if (m_iSize > 0)
            {
                bool invertible = false;
                const QMatrix4x4 inverseView = m_view.inverted(&invertible);
                if (invertible)
                {
                    const Eigen::Matrix3d R = entry.pose.getR();
                    const Eigen::Vector3d t = entry.pose.gett();
                    const Eigen::Vector3d sourceCenter = -R.transpose() * t;
                    const Eigen::Vector3d sourceForward = R.transpose() * Eigen::Vector3d(0.0, 0.0, 1.0);

                    const QVector3D viewCenter = inverseView.map(QVector3D(0.0f, 0.0f, 0.0f));
                    const QVector3D viewForward = inverseView.mapVector(QVector3D(0.0f, 0.0f, -1.0f)).normalized();
                    const QVector3D sourceForwardQ(static_cast<float>(sourceForward.x()),
                        static_cast<float>(sourceForward.y()), static_cast<float>(sourceForward.z()));
                    const QVector3D sourceCenterQ(static_cast<float>(sourceCenter.x()),
                        static_cast<float>(sourceCenter.y()), static_cast<float>(sourceCenter.z()));
                    const float cosine = QVector3D::dotProduct(viewForward, sourceForwardQ.normalized());
                    const float centerDistance = (viewCenter - sourceCenterQ).length();
                    needOcclusion = cosine < 0.9995f || centerDistance > 0.01f;
                }
            }

            if (needOcclusion)
            {
                if (entry.depthTexture == 0)
                    entry.depthTexture = renderDepthMap(entry.pose, entry.camera,
                        entry.camera.width, entry.camera.height);
                lazyCurrentDepthTexture_ = entry.depthTexture;
            }
        }
        m_program->setUniformValue("model", m_model);
        m_program->setUniformValue("view", m_view);
        m_program->setUniformValue("projection", m_projection);
        m_program->setUniformValue("cameraSize",
            QVector2D(hasFrame ? camera.width : 0, hasFrame ? camera.height : 0));
        if (hasFrame)
        {
            m_program->setUniformValueArray("cameraParameters", camera.parameters.data(), 8, 1);
            m_program->setUniformValue("cameraModel",
                camera.model == QT_LYJ::ProjectorCameraModel::Fisheye ? 1 : 0);
        }
        else
        {
            float zeros[8] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
            m_program->setUniformValueArray("cameraParameters", zeros, 8, 1);
            m_program->setUniformValue("cameraModel", 0);
        }
        return;
    }

    if (Tcws_.empty() || cams_.empty() || comImgs_.empty() || pValids_.empty() ||
        curId_ >= Tcws_.size() || curId_ >= pValids_.size())
        return;
    COMMON_LYJ::Pose3D T = Tcws_[curId_];
    for (int i = 0; i < 3; ++i)
    {
        for (int j = 0; j < 3; ++j)
        {
            m_model(i, j) = T.getR()(i, j);
        }
        m_model(i, 3) = T.gett()(i);
    }
    const size_t cameraId = cams_.size() == 1 ? 0 : std::min<size_t>(curId_, cams_.size() - 1);
    const QT_LYJ::ProjectorCamera& camera = cams_[cameraId];
    const int pVSz = static_cast<int>(std::min<size_t>(pValids_[curId_].size(),
        static_cast<size_t>(m_vSize / m_vtxStep)));
    for (int i = 0; i < pVSz; ++i)
    {
        if (pValids_[curId_][i])
            m_vertices[i * m_vtxStep + 3] = 1;
        else
            m_vertices[i * m_vtxStep + 3] = -1;
    }
    // 传递矩阵到Shader
    m_program->setUniformValue("model", m_model);
    m_program->setUniformValue("view", m_view);
    m_program->setUniformValue("projection", m_projection);
    m_program->setUniformValue("cameraSize", QVector2D(camera.width, camera.height));
    m_program->setUniformValueArray("cameraParameters", camera.parameters.data(), 8, 1);
    m_program->setUniformValue("cameraModel", camera.model == QT_LYJ::ProjectorCameraModel::Fisheye ? 1 : 0);
    m_vbo.write(0, m_vertices, m_vSize * sizeof(float));
}
void MyOpenGLWidgetTs::drawFBO()
{
    glActiveTexture(GL_TEXTURE0); // 激活纹理单元0（默认）
    GLuint textureId = 0;
    if (m_bDrawTexture)
    {
        if (lazyFrames_)
            textureId = lazyCurrentTexture_;
        else if (curId_ < textures_.size())
            textureId = textures_[curId_];
    }
    glBindTexture(GL_TEXTURE_2D, textureId != 0 ? textureId : m_textureIDDefault);
    m_program->setUniformValue("hasDepth", 0);
    if (lazyFrames_ && lazyCurrentDepthTexture_ != 0 && m_iSize > 0)
    {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, lazyCurrentDepthTexture_);
        glActiveTexture(GL_TEXTURE0);
        m_program->setUniformValue("depthTexture", 1);
        m_program->setUniformValue("hasDepth", 1);
    }
    if (m_bDrawVertices)
    {
        glPointSize(m_pointSize);
        glDrawArrays(GL_POINTS, 0, m_vSize / m_vtxStep);
    }
    if (m_bDrawFaces)
        glDrawElements(GL_TRIANGLES, GLsizei(m_iSize), GL_UNSIGNED_INT, 0);
}
