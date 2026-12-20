#include "PairMatrixView.h"

#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "UiUtils.h"

namespace FASTSFM_UI
{
    PairMatrixCanvas::PairMatrixCanvas(QWidget *parent)
        : QWidget(parent)
    {
        setMinimumSize(420, 360);
    }

    void PairMatrixCanvas::setPairs(const FASTSFM_LYJ::PairFileRecord &pairs)
    {
        pairs_ = pairs;
        update();
    }

    void PairMatrixCanvas::clear()
    {
        pairs_ = FASTSFM_LYJ::PairFileRecord{};
        update();
    }

    void PairMatrixCanvas::paintEvent(QPaintEvent *event)
    {
        (void)event;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.fillRect(rect(), QColor(20, 24, 30));

        const int frame_count = pairs_.frame_count;
        if (frame_count <= 1)
        {
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setPen(QColor(140, 155, 176));
            painter.drawText(rect(), Qt::AlignCenter,
                             QStringLiteral("运行“匹配帧对生成”阶段后，在这里查看帧对矩阵"));
            return;
        }

        const QRectF area = QRectF(rect()).adjusted(52.0, 30.0, -18.0, -38.0);
        const double cell = std::min(area.width(), area.height()) /
                            static_cast<double>(frame_count);
        const double matrix_size = cell * frame_count;
        const QRectF matrix(area.center().x() - matrix_size / 2.0,
                            area.center().y() - matrix_size / 2.0,
                            matrix_size,
                            matrix_size);

        painter.fillRect(matrix, QColor(26, 31, 39));

        // Multi-camera datasets store views interleaved (L0,R0,L1,R1,...).
        // Group by camera for display so the matrix shows two clean bands
        // instead of a checkerboard that looks like cross-camera matches.
        bool group_by_camera = frame_count % 2 == 0 && !pairs_.pairs.empty();
        for (const auto &pair : pairs_.pairs)
        {
            if (pair.id1 >= 0 && pair.id2 >= 0 && pair.id1 % 2 != pair.id2 % 2)
            {
                group_by_camera = false;
                break;
            }
        }
        const auto display_id = [&](int id) {
            if (!group_by_camera)
                return id;
            return id % 2 == 0 ? id / 2 : frame_count / 2 + id / 2;
        };

        // Sparse pair cells.
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(64, 143, 208, 235));
        const double draw_cell = std::max(1.0, cell - 0.35);
        for (const auto &pair : pairs_.pairs)
        {
            if (pair.id1 < 0 || pair.id2 < 0 ||
                pair.id1 >= frame_count || pair.id2 >= frame_count)
                continue;
            const int a = display_id(pair.id1);
            const int b = display_id(pair.id2);
            const double x = matrix.left() + a * cell;
            const double y = matrix.top() + b * cell;
            const double mirrored_x = matrix.left() + b * cell;
            const double mirrored_y = matrix.top() + a * cell;
            painter.drawRect(QRectF(x, y, draw_cell, draw_cell));
            painter.drawRect(QRectF(mirrored_x, mirrored_y, draw_cell, draw_cell));
        }

        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(64, 74, 90), 1.0));
        painter.drawRect(matrix);

        // Axis labels.
        painter.setPen(QColor(150, 166, 188));
        QFont font = painter.font();
        font.setPointSizeF(8.2);
        painter.setFont(font);
        const int tick_step = std::max(1, frame_count / 6);
        for (int frame = 0; frame < frame_count; frame += tick_step)
        {
            const double x = matrix.left() + frame * cell;
            const double y = matrix.top() + frame * cell;
            painter.drawLine(QPointF(x, matrix.bottom()), QPointF(x, matrix.bottom() + 4.0));
            painter.drawLine(QPointF(matrix.left() - 4.0, y), QPointF(matrix.left(), y));
            painter.drawText(QRectF(x - 22.0, matrix.bottom() + 5.0, 44.0, 16.0),
                             Qt::AlignHCenter | Qt::AlignTop,
                             QString::number(frame));
            painter.drawText(QRectF(matrix.left() - 46.0, y - 8.0, 40.0, 16.0),
                             Qt::AlignRight | Qt::AlignVCenter,
                             QString::number(frame));
        }
        painter.setPen(QColor(120, 136, 158));
        painter.drawText(QRectF(matrix.left(), matrix.top() - 22.0, matrix.width(), 18.0),
                         Qt::AlignLeft | Qt::AlignVCenter,
                         QStringLiteral("帧对矩阵  ·  N = %1").arg(frame_count));

        // A subtle diagonal marks the excluded self-pairs.
        painter.setPen(QPen(QColor(70, 82, 100, 120), 1.0));
        painter.drawLine(matrix.topLeft(), matrix.bottomRight());
    }

    PairMatrixView::PairMatrixView(QWidget *parent)
        : QWidget(parent)
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(8, 8, 8, 8);
        layout->setSpacing(6);

        auto *header = new QHBoxLayout();
        auto *title = new QLabel(QStringLiteral("帧对矩阵"), this);
        QFont title_font = title->font();
        title_font.setBold(true);
        title->setFont(title_font);
        summary_label_ = new QLabel(QStringLiteral("尚未加载帧对"), this);
        summary_label_->setObjectName(QStringLiteral("hintLabel"));
        header->addWidget(title);
        header->addStretch(1);
        header->addWidget(summary_label_);
        layout->addLayout(header);

        canvas_ = new PairMatrixCanvas(this);
        layout->addWidget(canvas_, 1);
    }

    void PairMatrixView::setPairs(const FASTSFM_LYJ::PairFileRecord &pairs)
    {
        canvas_->setPairs(pairs);
        const int frame_count = pairs.frame_count;
        const qint64 possible = frame_count > 1
                                    ? static_cast<qint64>(frame_count) * (frame_count - 1) / 2
                                    : 0;
        const qint64 count = static_cast<qint64>(pairs.pairs.size());
        const double density = possible > 0 ? 100.0 * count / possible : 0.0;
        int isolated = 0;
        if (frame_count > 1)
        {
            std::vector<int> degrees(static_cast<size_t>(frame_count), 0);
            for (const auto &pair : pairs.pairs)
            {
                if (pair.id1 >= 0 && pair.id1 < frame_count)
                    ++degrees[static_cast<size_t>(pair.id1)];
                if (pair.id2 >= 0 && pair.id2 < frame_count)
                    ++degrees[static_cast<size_t>(pair.id2)];
            }
            isolated = static_cast<int>(std::count(degrees.begin(), degrees.end(), 0));
        }
        summary_label_->setText(
            QStringLiteral("%1 帧 · %2 个帧对 · 覆盖率 %3% · 孤立帧 %4")
                .arg(frame_count)
                .arg(FASTSFM_UI::formatCount(count))
                .arg(density, 0, 'f', 1)
                .arg(isolated));
    }

    void PairMatrixView::clear()
    {
        canvas_->clear();
        summary_label_->setText(QStringLiteral("尚未加载帧对"));
    }
}
