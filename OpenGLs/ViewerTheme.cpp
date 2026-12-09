#include "ViewerTheme.h"

#include <QApplication>
#include <QColor>
#include <QPalette>
#include <QString>
#include <QStyleFactory>
#include <QWidget>

namespace QT_LYJ
{
namespace
{
	static QPalette viewerPalette()
	{
		QPalette palette;

		palette.setColor(QPalette::Window, QColor(QStringLiteral("#15181d")));
		palette.setColor(QPalette::WindowText, QColor(QStringLiteral("#e8ecf2")));
		palette.setColor(QPalette::Base, QColor(QStringLiteral("#1c2129")));
		palette.setColor(QPalette::AlternateBase, QColor(QStringLiteral("#20262f")));
		palette.setColor(QPalette::ToolTipBase, QColor(QStringLiteral("#20262f")));
		palette.setColor(QPalette::ToolTipText, QColor(QStringLiteral("#e8ecf2")));
#if QT_VERSION >= QT_VERSION_CHECK(5, 12, 0)
		palette.setColor(QPalette::PlaceholderText, QColor(QStringLiteral("#6d7785")));
#endif
		palette.setColor(QPalette::Text, QColor(QStringLiteral("#e8ecf2")));
		palette.setColor(QPalette::Button, QColor(QStringLiteral("#232a34")));
		palette.setColor(QPalette::ButtonText, QColor(QStringLiteral("#e8ecf2")));
		palette.setColor(QPalette::BrightText, QColor(QStringLiteral("#ffffff")));
		palette.setColor(QPalette::Light, QColor(QStringLiteral("#2e3641")));
		palette.setColor(QPalette::Midlight, QColor(QStringLiteral("#262d36")));
		palette.setColor(QPalette::Dark, QColor(QStringLiteral("#101318")));
		palette.setColor(QPalette::Mid, QColor(QStringLiteral("#1c2129")));
		palette.setColor(QPalette::Shadow, QColor(QStringLiteral("#0b0d10")));
		palette.setColor(QPalette::Highlight, QColor(QStringLiteral("#4f8cff")));
		palette.setColor(QPalette::HighlightedText, QColor(QStringLiteral("#ffffff")));
		palette.setColor(QPalette::Link, QColor(QStringLiteral("#5c95ff")));
		palette.setColor(QPalette::LinkVisited, QColor(QStringLiteral("#4f8cff")));

		palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor(QStringLiteral("#66707d")));
		palette.setColor(QPalette::Disabled, QPalette::Text, QColor(QStringLiteral("#66707d")));
		palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(QStringLiteral("#66707d")));
		palette.setColor(QPalette::Disabled, QPalette::Base, QColor(QStringLiteral("#1a1f27")));
		palette.setColor(QPalette::Disabled, QPalette::Button, QColor(QStringLiteral("#1d232b")));
		palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor(QStringLiteral("#33496b")));
		palette.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor(QStringLiteral("#96a0ae")));

		return palette;
	}

	static QString viewerStyleSheet()
	{
		return QString::fromUtf8(R"QSS(
/* Base */
QWidget {
    font-family: "Microsoft YaHei UI", "Segoe UI", sans-serif;
    font-size: 13px;
    color: #e8ecf2;
}
QDialog { background-color: #15181d; }
QMainWindow { background-color: #15181d; }

/* Buttons */
QPushButton {
    color: #e8ecf2;
    background-color: #232a34;
    border: 1px solid #2e3641;
    border-radius: 8px;
    padding: 8px 16px;
    min-height: 18px;
}
QPushButton:hover { background-color: #2b3440; border-color: #4f8cff; }
QPushButton:pressed { background-color: #1a1f27; border-color: #3f74d8; }
QPushButton:focus { border-color: #4f8cff; }
QPushButton:disabled {
    color: #66707d;
    background-color: #1d232b;
    border-color: #262d36;
}
QPushButton#primary {
    color: #ffffff;
    background-color: #4f8cff;
    border: none;
    font-weight: bold;
}
QPushButton#primary:hover { background-color: #5c95ff; }
QPushButton#primary:pressed { background-color: #3f74d8; }
QPushButton#primary:disabled {
    color: #9eabc0;
    background-color: #2d3d59;
}
QPushButton[toolCard="true"],
QPushButton#toolCard {
    color: #e8ecf2;
    background-color: #20262f;
    border: 1px solid #2e3641;
    border-radius: 10px;
    padding: 18px;
    font-size: 15px;
    font-weight: bold;
    text-align: left;
    min-height: 76px;
}
QPushButton[toolCard="true"]:hover,
QPushButton#toolCard:hover { background-color: #232a34; border-color: #5c95ff; }
QPushButton[toolCard="true"]:pressed,
QPushButton#toolCard:pressed { background-color: #1a1f27; border-color: #3f74d8; }
QPushButton[toolCard="true"]:disabled,
QPushButton#toolCard:disabled { color: #66707d; background-color: #1c2129; border-color: #2b323d; }
QPushButton#danger, QPushButton[danger="true"] { color: #ef5b5b; background-color: #232a34; border: 1px solid #ef5b5b; }
QPushButton#danger:hover, QPushButton[danger="true"]:hover { color: #ffffff; background-color: #ef5b5b; border-color: #ef5b5b; }
QPushButton#danger:pressed, QPushButton[danger="true"]:pressed { background-color: #d94f4f; border-color: #d94f4f; }
QPushButton#danger:disabled, QPushButton[danger="true"]:disabled { color: #7c565a; background-color: #20262f; border-color: #3a2b30; }

/* Text entry, spin boxes and combo boxes */
QLineEdit,
QSpinBox,
QDoubleSpinBox,
QComboBox {
    color: #e8ecf2;
    background-color: #1c2129;
    border: 1px solid #2e3641;
    border-radius: 6px;
    padding: 5px 9px;
    min-height: 18px;
    selection-background-color: #4f8cff;
    selection-color: #ffffff;
}
QLineEdit:hover,
QSpinBox:hover,
QDoubleSpinBox:hover,
QComboBox:hover {
    border-color: #3a4350;
}
QLineEdit:focus,
QSpinBox:focus,
QDoubleSpinBox:focus,
QComboBox:focus,
QComboBox:on {
    border-color: #4f8cff;
}
QLineEdit:disabled,
QSpinBox:disabled,
QDoubleSpinBox:disabled,
QComboBox:disabled {
    color: #66707d;
    background-color: #1a1f27;
    border-color: #262d36;
}
QComboBox { padding-right: 28px; }
QComboBox::drop-down {
    subcontrol-origin: padding;
    subcontrol-position: top right;
    width: 24px;
    border: none;
}
QComboBox QAbstractItemView {
    color: #e8ecf2;
    background-color: #1c2129;
    border: 1px solid #2e3641;
    padding: 4px;
    selection-background-color: rgba(79, 140, 255, 51);
    selection-color: #e8ecf2;
}
QComboBox QAbstractItemView::item {
    min-height: 24px;
    padding: 3px 8px;
    border-radius: 4px;
}
QComboBox QAbstractItemView::item:selected {
    color: #e8ecf2;
    background-color: rgba(79, 140, 255, 51);
}
QSpinBox, QDoubleSpinBox { padding-right: 28px; }
QSpinBox::up-button,
QDoubleSpinBox::up-button {
    subcontrol-origin: border;
    subcontrol-position: top right;
    width: 20px;
    border: none;
    border-left: 1px solid #2e3641;
    border-top-right-radius: 6px;
    background-color: #232a34;
}
QSpinBox::up-button:hover, QDoubleSpinBox::up-button:hover { background-color: #2b3440; }
QSpinBox::up-button:pressed, QDoubleSpinBox::up-button:pressed { background-color: #1a1f27; }
QSpinBox::down-button,
QDoubleSpinBox::down-button {
    subcontrol-origin: border;
    subcontrol-position: bottom right;
    width: 20px;
    border: none;
    border-left: 1px solid #2e3641;
    border-bottom-right-radius: 6px;
    background-color: #232a34;
}
QSpinBox::down-button:hover, QDoubleSpinBox::down-button:hover { background-color: #2b3440; }
QSpinBox::down-button:pressed, QDoubleSpinBox::down-button:pressed { background-color: #1a1f27; }

/* Slider */
QSlider { min-height: 18px; }
QSlider::groove:horizontal {
    height: 4px;
    background-color: #2e3641;
    border: none;
    border-radius: 2px;
}
QSlider::sub-page:horizontal {
    background-color: #4f8cff;
    border-radius: 2px;
}
QSlider::add-page:horizontal {
    background-color: #2e3641;
    border-radius: 2px;
}
QSlider::handle:horizontal {
    width: 10px;
    height: 10px;
    margin: -5px 0;
    background-color: #ffffff;
    border: 2px solid #4f8cff;
    border-radius: 7px;
}
QSlider::handle:horizontal:hover {
    background-color: #5c95ff;
    border-color: #5c95ff;
}
QSlider::handle:horizontal:pressed {
    background-color: #3f74d8;
    border-color: #3f74d8;
}
QSlider::handle:horizontal:disabled {
    background-color: #96a0ae;
    border-color: #3a4350;
}

/* Check boxes and radio buttons */
QCheckBox, QRadioButton {
    color: #e8ecf2;
    spacing: 8px;
}
QCheckBox::indicator,
QRadioButton::indicator {
    width: 16px;
    height: 16px;
    background-color: #1c2129;
    border: 1px solid #3a4350;
}
QCheckBox::indicator { border-radius: 4px; }
QRadioButton::indicator { border-radius: 9px; }
QCheckBox::indicator:hover,
QRadioButton::indicator:hover {
    border-color: #4f8cff;
}
QCheckBox::indicator:checked,
QRadioButton::indicator:checked {
    background-color: #4f8cff;
    border-color: #4f8cff;
}
QCheckBox::indicator:disabled,
QRadioButton::indicator:disabled {
    background-color: #20262f;
    border-color: #2b323d;
}
QCheckBox::indicator:checked:disabled,
QRadioButton::indicator:checked:disabled {
    background-color: #33496b;
    border-color: #33496b;
}

/* Group box */
QGroupBox {
    background-color: transparent;
    border: 1px solid #2b323d;
    border-radius: 10px;
    margin-top: 14px;
    padding: 12px 10px 10px 10px;
}
QGroupBox::title {
    subcontrol-origin: margin;
    subcontrol-position: top left;
    left: 12px;
    padding: 0 4px;
    color: #9aa5b4;
    font-size: 12px;
}

/* Labels */
QLabel {
    color: #e8ecf2;
    background-color: transparent;
}
QLabel:disabled { color: #66707d; }
QLabel#title {
    color: #f2f5fa;
    font-size: 20px;
    font-weight: bold;
}
QLabel#subtitle,
QLabel[role="subtle"] {
    color: #8f99a8;
    font-size: 12px;
}
QLabel#sectionTitle {
    color: #cfd6e0;
    font-size: 13px;
    font-weight: bold;
}
QLabel#info {
    color: #aab3c0;
    font-size: 12px;
}

/* Frames */
QFrame#toolbar {
    background-color: #1a1f27;
    border: 1px solid #2b323d;
    border-radius: 10px;
}
QFrame#card {
    background-color: #20262f;
    border: 1px solid #2b323d;
    border-radius: 10px;
}
QFrame#panel {
    background-color: #1a1f27;
    border: none;
    border-radius: 10px;
}

/* Tool tips */
QToolTip {
    color: #e8ecf2;
    background-color: #20262f;
    border: 1px solid #3a4350;
    border-radius: 6px;
    padding: 6px 8px;
    font-size: 12px;
}

/* Scroll bars */
QScrollBar:vertical {
    width: 10px;
    margin: 0;
    border: none;
    background-color: transparent;
}
QScrollBar::handle:vertical {
    min-height: 28px;
    margin: 2px;
    border-radius: 3px;
    background-color: #3a4350;
}
QScrollBar::handle:vertical:hover { background-color: #4f8cff; }
QScrollBar::handle:vertical:pressed { background-color: #3f74d8; }
QScrollBar::add-line:vertical,
QScrollBar::sub-line:vertical {
    width: 0;
    height: 0;
    border: none;
    background-color: transparent;
}
QScrollBar::add-page:vertical,
QScrollBar::sub-page:vertical {
    background-color: transparent;
}
QScrollBar:horizontal {
    height: 10px;
    margin: 0;
    border: none;
    background-color: transparent;
}
QScrollBar::handle:horizontal {
    min-width: 28px;
    margin: 2px;
    border-radius: 3px;
    background-color: #3a4350;
}
QScrollBar::handle:horizontal:hover { background-color: #4f8cff; }
QScrollBar::handle:horizontal:pressed { background-color: #3f74d8; }
QScrollBar::add-line:horizontal,
QScrollBar::sub-line:horizontal {
    width: 0;
    height: 0;
    border: none;
    background-color: transparent;
}
QScrollBar::add-page:horizontal,
QScrollBar::sub-page:horizontal {
    background-color: transparent;
}

/* Progress bar */
QProgressBar {
    min-height: 8px;
    max-height: 8px;
    background-color: #232a34;
    border: none;
    border-radius: 4px;
    text-align: center;
    color: transparent;
}
QProgressBar::chunk {
    background-color: #4f8cff;
    border-radius: 4px;
}

/* Menus */
QMenu {
    color: #e8ecf2;
    background-color: #20262f;
    border: 1px solid #2b323d;
    border-radius: 8px;
    padding: 6px;
}
QMenu::item {
    background-color: transparent;
    padding: 6px 20px;
    border-radius: 5px;
}
QMenu::item:selected {
    color: #ffffff;
    background-color: #4f8cff;
}
QMenu::item:disabled { color: #66707d; }
QMenu::separator {
    height: 1px;
    margin: 5px 8px;
    background-color: #2e3641;
}

/* Status bar */
QStatusBar {
    color: #96a0ae;
    background-color: #1a1f27;
    border: none;
    border-top: 1px solid #2b323d;
}
QStatusBar::item { border: none; }
QStatusBar QLabel {
    color: #96a0ae;
    background-color: transparent;
    font-size: 12px;
}
)QSS");
	}
} // namespace

void applyViewerTheme(QApplication& app)
{
	app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
	app.setPalette(viewerPalette());
	app.setStyleSheet(viewerStyleSheet());
}

void polishWidget(QWidget& widget)
{
	widget.setStyleSheet(viewerStyleSheet());
}
} // namespace QT_LYJ
