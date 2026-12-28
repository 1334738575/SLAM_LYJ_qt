#include "MatchView.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace FASTSFM_UI
{
    MatchCanvas::MatchCanvas(QWidget *parent)
        : QWidget(parent)
    {
        setMinimumSize(520, 340);
    }

    void MatchCanvas::setPair(const FASTSFM_LYJ::FeatureFrameRecord *frame1,
                              const FASTSFM_LYJ::FeatureFrameRecord *frame2,
                              const QImage &image1,
                              const QImage &image2,
                              const FASTSFM_LYJ::MatchPairRecord &pair,
                              const QString &source_label,
                              int max_lines)
    {
        frame1_ = frame1 != nullptr ? *frame1 : FASTSFM_LYJ::FeatureFrameRecord{};
        frame2_ = frame2 != nullptr ? *frame2 : FASTSFM_LYJ::FeatureFrameRecord{};
        image1_ = image1;
        image2_ = image2;
        pair_ = pair;
        source_label_ = source_label;
        max_lines_ = std::max(1, max_lines);
        has_pair_ = true;
        update();
    }

    void MatchCanvas::setHint(const QString &hint)
    {
        has_pair_ = false;
        hint_ = hint;
        update();
    }

    void MatchCanvas::clear()
    {
        has_pair_ = false;
        hint_ = QStringLiteral("特征匹配完成后，在这里查看匹配示意图");
        image1_ = QImage();
        image2_ = QImage();
        pair_ = FASTSFM_LYJ::MatchPairRecord{};
        update();
    }

    QRectF MatchCanvas::fitRect(const QRectF &area, const QSize &size) const
    {
        if (size.width() <= 0 || size.height() <= 0)
            return area;
        const double scale = std::min(area.width() / static_cast<double>(size.width()),
                                      area.height() / static_cast<double>(size.height()));
        const double width = size.width() * scale;
        const double height = size.height() * scale;
        return QRectF(area.center().x() - width / 2.0,
                      area.center().y() - height / 2.0,
                      width,
                      height);
    }

    void MatchCanvas::paintEvent(QPaintEvent *event)
    {
        (void)event;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.fillRect(rect(), QColor(20, 24, 30));

        if (!has_pair_)
        {
            painter.setPen(QColor(140, 155, 176));
            painter.drawText(rect(), Qt::AlignCenter, hint_);
            return;
        }

        const QRectF content = QRectF(rect()).adjusted(10.0, 30.0, -10.0, -10.0);
        const double gap = 14.0;
        const double half_width = (content.width() - gap) / 2.0;
        const QRectF left_area(content.left(), content.top(), half_width, content.height());
        const QRectF right_area(left_area.right() + gap, content.top(), half_width, content.height());

        QSize size1 = image1_.size();
        if (size1.isEmpty() && frame1_.width > 0)
            size1 = QSize(frame1_.width, frame1_.height);
        QSize size2 = image2_.size();
        if (size2.isEmpty() && frame2_.width > 0)
            size2 = QSize(frame2_.width, frame2_.height);
        const QRectF left_rect = fitRect(left_area, size1);
        const QRectF right_rect = fitRect(right_area, size2);

        auto drawPanel = [&](const QRectF &rect, const QImage &image, int frame_id, const QPoint &offset) {
            if (!image.isNull())
                painter.drawImage(rect, image);
            else
            {
                painter.fillRect(rect, QColor(28, 33, 42));
                painter.setPen(QColor(115, 130, 150));
                painter.drawText(rect, Qt::AlignCenter,
                                 QStringLiteral("帧 %1\n图像不可用").arg(frame_id));
            }
            painter.setPen(QPen(QColor(58, 68, 84), 1.0));
            painter.drawRect(rect);
            painter.setPen(QColor(160, 178, 202));
            QFont font = painter.font();
            font.setPointSizeF(8.8);
            painter.setFont(font);
            painter.drawText(QRectF(rect.left(), rect.top() - 22.0, rect.width(), 18.0),
                             Qt::AlignLeft | Qt::AlignVCenter,
                             QStringLiteral("帧 %1").arg(frame_id));
            (void)offset;
        };
        drawPanel(left_rect, image1_, pair_.id1, QPoint());
        drawPanel(right_rect, image2_, pair_.id2, QPoint());

        // Match lines.
        const int match_count = static_cast<int>(pair_.matches.size());
        const int draw_count = std::min(match_count, max_lines_);
        const int stride = draw_count > 0 ? std::max(1, match_count / draw_count) : 1;
        const bool can_draw_matches = !image1_.isNull() && !image2_.isNull();
        const double scale1 = can_draw_matches ? left_rect.width() / image1_.width() : 1.0;
        const double scale2 = can_draw_matches ? right_rect.width() / image2_.width() : 1.0;

        painter.setRenderHint(QPainter::Antialiasing, true);
        QPen line_pen(QColor(80, 196, 255, 120));
        line_pen.setWidthF(1.0);
        painter.setPen(line_pen);
        int drawn = 0;
        for (int index = 0; can_draw_matches && index < match_count; index += stride)
        {
            if (drawn >= max_lines_)
                break;
            const auto &match = pair_.matches[static_cast<size_t>(index)];
            if (match.first < 0 || match.first >= static_cast<int>(frame1_.keypoints.size()) ||
                match.second < 0 || match.second >= static_cast<int>(frame2_.keypoints.size()))
            {
                continue;
            }
            const QPointF point1(left_rect.left() + frame1_.keypoints[static_cast<size_t>(match.first)].x * scale1,
                                 left_rect.top() + frame1_.keypoints[static_cast<size_t>(match.first)].y * scale1);
            const QPointF point2(right_rect.left() + frame2_.keypoints[static_cast<size_t>(match.second)].x * scale2,
                                 right_rect.top() + frame2_.keypoints[static_cast<size_t>(match.second)].y * scale2);
            painter.drawLine(point1, point2);
            ++drawn;
        }

        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(120, 220, 255, 210));
        for (int index = 0; can_draw_matches && index < match_count; index += stride)
        {
            if (index / stride >= max_lines_)
                break;
            const auto &match = pair_.matches[static_cast<size_t>(index)];
            if (match.first < 0 || match.first >= static_cast<int>(frame1_.keypoints.size()) ||
                match.second < 0 || match.second >= static_cast<int>(frame2_.keypoints.size()))
            {
                continue;
            }
            painter.drawEllipse(QPointF(left_rect.left() + frame1_.keypoints[static_cast<size_t>(match.first)].x * scale1,
                                        left_rect.top() + frame1_.keypoints[static_cast<size_t>(match.first)].y * scale1),
                                1.6, 1.6);
            painter.drawEllipse(QPointF(right_rect.left() + frame2_.keypoints[static_cast<size_t>(match.second)].x * scale2,
                                        right_rect.top() + frame2_.keypoints[static_cast<size_t>(match.second)].y * scale2),
                                1.6, 1.6);
        }

        const QString caption = QString::fromUtf8(u8"%1   ·   %2 ↔ %3   ·   %4 对匹配（显示 %5）")
                                    .arg(source_label_)
                                    .arg(pair_.id1)
                                    .arg(pair_.id2)
                                    .arg(match_count)
                                    .arg(std::min(drawn, max_lines_));
        QFont font = painter.font();
        font.setPointSizeF(8.8);
        painter.setFont(font);
        const QRectF caption_rect(content.left(), content.top() - 26.0, content.width(), 20.0);
        painter.setPen(QColor(150, 168, 192));
        painter.drawText(caption_rect, Qt::AlignRight | Qt::AlignVCenter, caption);
    }

    MatchView::MatchView(ImageProvider *provider, QWidget *parent)
        : QWidget(parent), provider_(provider)
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(8, 8, 8, 8);
        layout->setSpacing(6);

        auto *toolbar = new QHBoxLayout();
        toolbar->setSpacing(8);
        auto *source_label = new QLabel(QStringLiteral("来源"), this);
        source_combo_ = new QComboBox(this);
        source_combo_->setMinimumWidth(210);
        auto *pair_label = new QLabel(QStringLiteral("帧对"), this);
        // Two frame-number inputs instead of a long pair combo box: type or
        // spin any frame ids, the matching record is looked up in both orders.
        frame1_spin_ = new QSpinBox(this);
        frame1_spin_->setRange(0, 0);
        frame1_spin_->setFixedWidth(84);
        frame1_spin_->setToolTip(QStringLiteral("第 1 个帧号（左侧图像）"));
        auto *pair_sep = new QLabel(QStringLiteral("↔"), this);
        frame2_spin_ = new QSpinBox(this);
        frame2_spin_->setRange(0, 0);
        frame2_spin_->setFixedWidth(84);
        frame2_spin_->setToolTip(QStringLiteral("第 2 个帧号（右侧图像）"));
        auto *lines_label = new QLabel(QStringLiteral("最多连线"), this);
        max_lines_ = new QSpinBox(this);
        max_lines_->setRange(50, 10000);
        max_lines_->setSingleStep(100);
        max_lines_->setValue(10000);
        max_lines_->setFixedWidth(86);
        info_label_ = new QLabel(this);
        info_label_->setObjectName(QStringLiteral("hintLabel"));

        toolbar->addWidget(source_label);
        toolbar->addWidget(source_combo_);
        toolbar->addWidget(pair_label);
        toolbar->addWidget(frame1_spin_);
        toolbar->addWidget(pair_sep);
        toolbar->addWidget(frame2_spin_);
        toolbar->addWidget(lines_label);
        toolbar->addWidget(max_lines_);
        toolbar->addStretch(1);
        toolbar->addWidget(info_label_);
        layout->addLayout(toolbar);

        canvas_ = new MatchCanvas(this);
        layout->addWidget(canvas_, 1);

        connect(source_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, &MatchView::onSourceChanged);
        connect(frame1_spin_, QOverload<int>::of(&QSpinBox::valueChanged),
                this, &MatchView::onFrameSpinChanged);
        connect(frame2_spin_, QOverload<int>::of(&QSpinBox::valueChanged),
                this, &MatchView::onFrameSpinChanged);
        connect(max_lines_, QOverload<int>::of(&QSpinBox::valueChanged),
                this, &MatchView::onMaxLinesChanged);

        rebuildSourceCombo();
    }

    void MatchView::setDatasetDir(const QString &dir)
    {
        if (provider_ != nullptr)
            provider_->setDatasetDir(dir);
        updatePair();
    }

    void MatchView::setFeatures(std::vector<FASTSFM_LYJ::FeatureFrameRecord> features)
    {
        features_ = std::move(features);
        updatePair();
    }

    void MatchView::setEpipolar(const FASTSFM_LYJ::EpipolarFileRecord &record)
    {
        epipolar_ = record;
        rebuildSourceCombo();
    }

    void MatchView::setRawMatches(const FASTSFM_LYJ::MatchFileRecord &record)
    {
        raw_matches_ = record;
        rebuildSourceCombo();
    }

    void MatchView::clear()
    {
        features_.clear();
        epipolar_ = FASTSFM_LYJ::EpipolarFileRecord{};
        raw_matches_ = FASTSFM_LYJ::MatchFileRecord{};
        current_source_ = 0;
        rebuildSourceCombo();
    }

    void MatchView::rebuildSourceCombo()
    {
        source_combo_->blockSignals(true);
        const int previous = source_combo_->currentIndex();
        source_combo_->clear();
        source_combo_->addItem(QStringLiteral("几何校验匹配 · matches.bin (%1)")
                                   .arg(epipolar_.pairs.size()));
        source_combo_->addItem(QStringLiteral("原始匹配 · rawmatches.txt (%1)")
                                   .arg(raw_matches_.pairs.size()));
        if (previous >= 0 && previous < source_combo_->count())
            source_combo_->setCurrentIndex(previous);
        else if (!epipolar_.pairs.empty())
            source_combo_->setCurrentIndex(0);
        else if (!raw_matches_.pairs.empty())
            source_combo_->setCurrentIndex(1);
        source_combo_->blockSignals(false);
        current_source_ = source_combo_->currentIndex();
        rebuildPairCombo();
    }

    void MatchView::onSourceChanged(int index)
    {
        current_source_ = index;
        rebuildPairCombo();
    }

    const std::vector<FASTSFM_LYJ::MatchPairRecord> &MatchView::currentPairs() const
    {
        return current_source_ == 1 ? raw_matches_.pairs : epipolar_.pairs;
    }

    void MatchView::rebuildPairCombo()
    {
        const auto &pairs = currentPairs();
        int frame_count = 0;
        for (const auto &frame : features_)
            frame_count = std::max(frame_count, frame.id + 1);
        for (const auto &frame : epipolar_.frames)
            frame_count = std::max(frame_count, frame.id + 1);
        for (const auto &pair : pairs)
            frame_count = std::max(frame_count, std::max(pair.id1, pair.id2) + 1);
        {
            const QSignalBlocker blocker1(frame1_spin_);
            const QSignalBlocker blocker2(frame2_spin_);
            frame1_spin_->setRange(0, std::max(0, frame_count - 1));
            frame2_spin_->setRange(0, std::max(0, frame_count - 1));
            if (!pairs.empty())
            {
                frame1_spin_->setValue(pairs.front().id1);
                frame2_spin_->setValue(pairs.front().id2);
            }
        }
        frame1_spin_->setEnabled(!pairs.empty());
        frame2_spin_->setEnabled(!pairs.empty());
        updatePair();
    }

    const FASTSFM_LYJ::FeatureFrameRecord *MatchView::findFrame(int id) const
    {
        for (const auto &frame : features_)
        {
            if (frame.id == id)
                return &frame;
        }
        for (const auto &frame : epipolar_.frames)
        {
            if (frame.id == id)
                return &frame;
        }
        return nullptr;
    }

    void MatchView::updatePair()
    {
        const auto &pairs = currentPairs();
        if (pairs.empty())
        {
            canvas_->setHint(epipolar_.pairs.empty() && raw_matches_.pairs.empty()
                                 ? QStringLiteral("运行“特征匹配”阶段后，在这里查看匹配示意图")
                                 : QStringLiteral("当前来源没有匹配帧对"));
            info_label_->setText(QStringLiteral("暂无匹配"));
            return;
        }
        const int id_a = frame1_spin_->value();
        const int id_b = frame2_spin_->value();
        const FASTSFM_LYJ::MatchPairRecord *found = nullptr;
        bool reversed = false;
        for (const auto &candidate : pairs)
        {
            if (candidate.id1 == id_a && candidate.id2 == id_b)
            {
                found = &candidate;
                break;
            }
            if (candidate.id1 == id_b && candidate.id2 == id_a)
            {
                found = &candidate;
                reversed = true;
                break;
            }
        }
        if (found == nullptr)
        {
            canvas_->setHint(QStringLiteral("帧对 %1 ↔ %2 没有匹配记录").arg(id_a).arg(id_b));
            info_label_->setText(QStringLiteral("该帧对无匹配"));
            return;
        }
        FASTSFM_LYJ::MatchPairRecord pair = *found;
        if (reversed)
        {
            // Show the user's order: left = id_a, right = id_b.
            std::swap(pair.id1, pair.id2);
            for (auto &match : pair.matches)
                std::swap(match.first, match.second);
        }
        const FASTSFM_LYJ::FeatureFrameRecord *frame1 = findFrame(pair.id1);
        const FASTSFM_LYJ::FeatureFrameRecord *frame2 = findFrame(pair.id2);
        const int width1 = frame1 != nullptr ? frame1->width : 0;
        const int height1 = frame1 != nullptr ? frame1->height : 0;
        const int width2 = frame2 != nullptr ? frame2->width : 0;
        const int height2 = frame2 != nullptr ? frame2->height : 0;
        const QImage image1 = provider_ != nullptr ? provider_->image(pair.id1, width1, height1) : QImage();
        const QImage image2 = provider_ != nullptr ? provider_->image(pair.id2, width2, height2) : QImage();
        const QString source_label = current_source_ == 1 ? QStringLiteral("原始匹配")
                                                           : QStringLiteral("极线匹配");
        canvas_->setPair(frame1, frame2, image1, image2, pair, source_label, max_lines_->value());
        info_label_->setText(QStringLiteral("%1 ↔ %2 · %3 对匹配")
                                 .arg(id_a)
                                 .arg(id_b)
                                 .arg(pair.matches.size()));
    }

    void MatchView::onFrameSpinChanged(int value)
    {
        (void)value;
        updatePair();
    }

    void MatchView::onMaxLinesChanged(int value)
    {
        (void)value;
        updatePair();
    }
}
