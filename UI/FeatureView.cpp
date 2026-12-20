#include "FeatureView.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace FASTSFM_UI
{
    FeatureCanvas::FeatureCanvas(QWidget *parent)
        : QWidget(parent)
    {
        setMinimumSize(480, 320);
        setAutoFillBackground(false);
    }

    void FeatureCanvas::setFrame(const FASTSFM_LYJ::FeatureFrameRecord *frame,
                                 const QImage &image,
                                 int pointSize)
    {
        if (frame != nullptr)
        {
            frame_ = *frame;
            has_frame_ = true;
        }
        else
        {
            has_frame_ = false;
            frame_ = FASTSFM_LYJ::FeatureFrameRecord{};
        }
        image_ = image;
        point_size_ = std::max(1, pointSize);
        update();
    }

    void FeatureCanvas::clear()
    {
        has_frame_ = false;
        frame_ = FASTSFM_LYJ::FeatureFrameRecord{};
        image_ = QImage();
        update();
    }

    void FeatureCanvas::paintEvent(QPaintEvent *event)
    {
        (void)event;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.fillRect(rect(), QColor(20, 24, 30));

        if (!has_frame_)
        {
            painter.setPen(QColor(140, 155, 176));
            painter.drawText(rect(), Qt::AlignCenter,
                             QStringLiteral("运行“特征提取”阶段后，在这里查看特征点"));
            return;
        }

        QRectF image_area(12.0, 12.0, width() - 24.0, height() - 24.0);
        QRectF image_rect;
        double scale = 1.0;
        if (!image_.isNull())
        {
            const double sx = image_area.width() / static_cast<double>(image_.width());
            const double sy = image_area.height() / static_cast<double>(image_.height());
            scale = std::min(sx, sy);
            const double draw_width = image_.width() * scale;
            const double draw_height = image_.height() * scale;
            image_rect = QRectF(image_area.center().x() - draw_width / 2.0,
                                image_area.center().y() - draw_height / 2.0,
                                draw_width,
                                draw_height);
            painter.drawImage(image_rect, image_);
            painter.setPen(QPen(QColor(60, 70, 84), 1.0));
            painter.drawRect(image_rect);
        }
        else
        {
            image_rect = image_area;
            painter.setPen(QColor(120, 135, 155));
            painter.drawText(image_rect, Qt::AlignCenter,
                             QStringLiteral("无法加载图像\n请检查数据目录是否正确"));
            painter.setPen(QPen(QColor(56, 64, 76), 1.0));
            painter.drawRect(image_rect);
        }

        // Feature overlay. Large frames are decimated to keep repainting smooth.
        if (!image_.isNull() && !frame_.keypoints.empty())
        {
            const size_t count = frame_.keypoints.size();
            const size_t max_draw = 8000;
            const size_t stride = count > max_draw ? (count / max_draw + 1) : 1;
            painter.setRenderHint(QPainter::Antialiasing, false);
            QPen pen(QColor(64, 200, 255, 220));
            pen.setWidthF(1.0);
            painter.setPen(pen);
            painter.setBrush(QColor(64, 200, 255, 190));
            const double radius = 1.2 + 0.55 * point_size_;
            for (size_t i = 0; i < count; i += stride)
            {
                const QPointF point(image_rect.left() + frame_.keypoints[i].x * scale,
                                    image_rect.top() + frame_.keypoints[i].y * scale);
                painter.drawEllipse(point, radius, radius);
            }
            painter.setRenderHint(QPainter::Antialiasing, true);
        }

        // Overlay caption.
        const QString caption = QStringLiteral("帧 %1   ·   %2 个特征   ·   %3 × %4")
                                    .arg(frame_.id)
                                    .arg(FASTSFM_UI::formatCount(
                                        static_cast<qint64>(frame_.keypoints.size())))
                                    .arg(frame_.width)
                                    .arg(frame_.height);
        QFont font = painter.font();
        font.setPointSizeF(8.8);
        painter.setFont(font);
        QRectF caption_rect(image_rect.left() + 8.0, image_rect.top() + 8.0, 420.0, 24.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(12, 16, 22, 190));
        painter.drawRoundedRect(caption_rect, 4.0, 4.0);
        painter.setPen(QColor(210, 225, 244));
        painter.drawText(caption_rect.adjusted(8.0, 0.0, -8.0, 0.0),
                         Qt::AlignVCenter | Qt::AlignLeft, caption);
    }

    FeatureView::FeatureView(ImageProvider *provider, QWidget *parent)
        : QWidget(parent), provider_(provider)
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(8, 8, 8, 8);
        layout->setSpacing(6);

        auto *toolbar = new QHBoxLayout();
        toolbar->setSpacing(8);
        auto *frame_label = new QLabel(QStringLiteral("帧"), this);
        frame_combo_ = new QComboBox(this);
        frame_combo_->setMinimumWidth(170);
        frame_combo_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        auto *point_label = new QLabel(QStringLiteral("点大小"), this);
        point_size_ = new QSpinBox(this);
        point_size_->setRange(1, 5);
        point_size_->setValue(2);
        point_size_->setFixedWidth(56);
        info_label_ = new QLabel(QStringLiteral("尚未加载特征"), this);
        info_label_->setObjectName(QStringLiteral("hintLabel"));
        toolbar->addWidget(frame_label);
        toolbar->addWidget(frame_combo_);
        toolbar->addSpacing(8);
        toolbar->addWidget(point_label);
        toolbar->addWidget(point_size_);
        toolbar->addStretch(1);
        toolbar->addWidget(info_label_);
        layout->addLayout(toolbar);

        canvas_ = new FeatureCanvas(this);
        layout->addWidget(canvas_, 1);

        connect(frame_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, &FeatureView::onFrameIndexChanged);
        connect(point_size_, QOverload<int>::of(&QSpinBox::valueChanged),
                this, &FeatureView::onPointSizeChanged);
        frame_combo_->setEnabled(false);
    }

    void FeatureView::setDatasetDir(const QString &dir)
    {
        if (provider_ != nullptr)
            provider_->setDatasetDir(dir);
        updateFrame();
    }

    void FeatureView::setFrames(std::vector<FASTSFM_LYJ::FeatureFrameRecord> frames)
    {
        frames_ = std::move(frames);
        current_frame_ = 0;
        rebuildFrameCombo();
        updateFrame();
    }

    void FeatureView::clear()
    {
        frames_.clear();
        current_frame_ = 0;
        frame_combo_->blockSignals(true);
        frame_combo_->clear();
        frame_combo_->blockSignals(false);
        frame_combo_->setEnabled(false);
        info_label_->setText(QStringLiteral("尚未加载特征"));
        canvas_->clear();
    }

    void FeatureView::rebuildFrameCombo()
    {
        const bool had_focus = frame_combo_->hasFocus();
        frame_combo_->blockSignals(true);
        frame_combo_->clear();
        for (const auto &frame : frames_)
        {
            frame_combo_->addItem(QStringLiteral("帧 %1  (%2 点)")
                                      .arg(frame.id)
                                      .arg(frame.keypoints.size()),
                                  frame.id);
        }
        if (!frames_.empty())
            frame_combo_->setCurrentIndex(0);
        frame_combo_->blockSignals(false);
        frame_combo_->setEnabled(!frames_.empty());
        if (had_focus)
            frame_combo_->setFocus();
    }

    void FeatureView::onFrameIndexChanged(int index)
    {
        if (index < 0 || index >= static_cast<int>(frames_.size()))
            return;
        current_frame_ = index;
        updateFrame();
        emit frameActivated(frames_[static_cast<size_t>(index)].id);
    }

    void FeatureView::onPointSizeChanged(int value)
    {
        if (current_frame_ >= 0 && current_frame_ < static_cast<int>(frames_.size()))
        {
            const auto &frame = frames_[static_cast<size_t>(current_frame_)];
            const QImage image = provider_ != nullptr
                                     ? provider_->image(frame.id, frame.width, frame.height)
                                     : QImage();
            canvas_->setFrame(&frame, image, value);
        }
    }

    void FeatureView::updateFrame()
    {
        if (frames_.empty() || current_frame_ < 0 ||
            current_frame_ >= static_cast<int>(frames_.size()))
        {
            info_label_->setText(QStringLiteral("尚未加载特征"));
            canvas_->clear();
            return;
        }
        const auto &frame = frames_[static_cast<size_t>(current_frame_)];
        const QImage image = provider_ != nullptr
                                 ? provider_->image(frame.id, frame.width, frame.height)
                                 : QImage();
        canvas_->setFrame(&frame, image, point_size_->value());
        info_label_->setText(QStringLiteral("%1 × %2   ·   %3 个特征")
                                 .arg(frame.width)
                                 .arg(frame.height)
                                 .arg(FASTSFM_UI::formatCount(
                                     static_cast<qint64>(frame.keypoints.size()))));
    }
}
