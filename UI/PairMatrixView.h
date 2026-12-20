#pragma once

#include <QWidget>

#include "pipeline/FastSfmPipeline.h"

class QLabel;

namespace FASTSFM_UI
{
    class PairMatrixCanvas : public QWidget
    {
    public:
        explicit PairMatrixCanvas(QWidget *parent = nullptr);

        void setPairs(const FASTSFM_LYJ::PairFileRecord &pairs);
        void clear();

        QSize sizeHint() const override { return QSize(700, 620); }

    protected:
        void paintEvent(QPaintEvent *event) override;

    private:
        FASTSFM_LYJ::PairFileRecord pairs_;
    };

    class PairMatrixView : public QWidget
    {
        Q_OBJECT

    public:
        explicit PairMatrixView(QWidget *parent = nullptr);

        void setPairs(const FASTSFM_LYJ::PairFileRecord &pairs);
        void clear();

    private:
        PairMatrixCanvas *canvas_ = nullptr;
        QLabel *summary_label_ = nullptr;
    };
}
