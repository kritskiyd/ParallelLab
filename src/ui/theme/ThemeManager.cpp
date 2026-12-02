#include "ui/theme/ThemeManager.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFile>
#include <QFontDatabase>
#include <QStyle>
#include <QWidget>

namespace pl {
namespace {

ThemeMode &storedMode() {
    static ThemeMode mode = ThemeMode::Dark;
    return mode;
}

QString selectAvailableFamily(const QStringList &candidates) {
    const QStringList installed = QFontDatabase::families();
    for (const QString &candidate : candidates) {
        if (installed.contains(candidate, Qt::CaseInsensitive))
            return candidate;
    }
    return {};
}

const QString &rawQssTemplate() {
    static const QString cached = [] {
        QFile file(QStringLiteral(":/styles/theme.qss"));
        if (!file.open(QIODevice::ReadOnly))
            return QString{};
        return QString::fromUtf8(file.readAll());
    }();
    return cached;
}

} // namespace

ThemeManager &ThemeManager::instance() {
    static ThemeManager singleton;
    return singleton;
}

void ThemeManager::apply(ThemeMode mode) {
    storedMode() = mode;
    if (auto *app = qobject_cast<QApplication *>(QCoreApplication::instance())) {
        if (!app->style() ||
            app->style()->objectName().compare(QStringLiteral("fusion"), Qt::CaseInsensitive) != 0) {
            app->setStyle(QStringLiteral("Fusion"));
        }
        app->setFont(baseFont());
        app->setPalette(palette(mode));
        app->setStyleSheet(styleSheet(mode));
        for (QWidget *widget : app->topLevelWidgets()) {
            widget->update();
        }
    }
    emit instance().themeChanged(mode);
}

ThemeMode ThemeManager::mode() {
    return storedMode();
}

QColor ThemeManager::color(ThemeRole role) {
    return colorForMode(role, storedMode());
}

QColor ThemeManager::colorForMode(ThemeRole role, ThemeMode mode) {
    const bool dark = mode == ThemeMode::Dark;
    switch (role) {
    case ThemeRole::Accent:
        return QColor(QStringLiteral("#76B900"));
    case ThemeRole::AccentHover:
        return QColor(dark ? QStringLiteral("#8CD600") : QStringLiteral("#86CC00"));
    case ThemeRole::AccentPressed:
        return QColor(QStringLiteral("#5D9400"));
    case ThemeRole::AccentMuted:
        return QColor(dark ? QStringLiteral("#28351C") : QStringLiteral("#E8F3D6"));
    case ThemeRole::Background:
        return QColor(dark ? QStringLiteral("#101010") : QStringLiteral("#F5F6F7"));
    case ThemeRole::TitleBar:
        return QColor(dark ? QStringLiteral("#080808") : QStringLiteral("#EAECEF"));
    case ThemeRole::Sidebar:
        return QColor(QStringLiteral("#171717"));
    case ThemeRole::Surface:
        return QColor(dark ? QStringLiteral("#1E1E1E") : QStringLiteral("#FFFFFF"));
    case ThemeRole::SurfaceElevated:
        return QColor(dark ? QStringLiteral("#252525") : QStringLiteral("#EDF0F3"));
    case ThemeRole::Border:
        return QColor(dark ? QStringLiteral("#333333") : QStringLiteral("#D0D5DC"));
    case ThemeRole::BorderHover:
        return QColor(dark ? QStringLiteral("#505050") : QStringLiteral("#8D96A3"));
    case ThemeRole::TextPrimary:
        return QColor(dark ? QStringLiteral("#F5F5F5") : QStringLiteral("#14171A"));
    case ThemeRole::TextSecondary:
        return QColor(dark ? QStringLiteral("#B0B0B0") : QStringLiteral("#4A525D"));
    case ThemeRole::TextMuted:
        return QColor(dark ? QStringLiteral("#999999") : QStringLiteral("#646E7A"));
    case ThemeRole::TextDisabled:
        return QColor(dark ? QStringLiteral("#666666") : QStringLiteral("#9AA3AE"));
    case ThemeRole::Success:
        return QColor(dark ? QStringLiteral("#76B900") : QStringLiteral("#4D8200"));
    case ThemeRole::Warning:
        return QColor(dark ? QStringLiteral("#EAB308") : QStringLiteral("#A16207"));
    case ThemeRole::Error:
        return QColor(dark ? QStringLiteral("#EF4444") : QStringLiteral("#DC2626"));
    case ThemeRole::EditorBackground:
        return QColor(dark ? QStringLiteral("#101010") : QStringLiteral("#FFFFFF"));
    case ThemeRole::OnAccent:
        return QColor(QStringLiteral("#000000"));
    case ThemeRole::AccentText:
        return QColor(dark ? QStringLiteral("#8CD600") : QStringLiteral("#4A7800"));
    case ThemeRole::FocusOnAccent:
        return QColor(dark ? QStringLiteral("#F5F5F5") : QStringLiteral("#14171A"));
    case ThemeRole::SelectionBackground:
        return QColor(dark ? QStringLiteral("#28351C") : QStringLiteral("#D9EDC2"));
    case ThemeRole::SelectionText:
        return QColor(dark ? QStringLiteral("#F5F5F5") : QStringLiteral("#14171A"));
    case ThemeRole::SidebarText:
        return QColor(QStringLiteral("#E2E4E7"));
    case ThemeRole::SidebarTextMuted:
        return QColor(QStringLiteral("#999999"));
    case ThemeRole::SidebarHover:
        return QColor(QStringLiteral("#252525"));
    case ThemeRole::SidebarSelected:
        return QColor(QStringLiteral("#28351C"));
    case ThemeRole::SidebarBorder:
        return QColor(QStringLiteral("#2C2C2C"));
    case ThemeRole::SidebarInput:
        return QColor(QStringLiteral("#1E1E1E"));
    case ThemeRole::SuccessMuted:
        return QColor(dark ? QStringLiteral("#202D15") : QStringLiteral("#E8F3D6"));
    case ThemeRole::WarningMuted:
        return QColor(dark ? QStringLiteral("#2E2410") : QStringLiteral("#FEF3C7"));
    case ThemeRole::ErrorMuted:
        return QColor(dark ? QStringLiteral("#331818") : QStringLiteral("#FEE2E2"));
    case ThemeRole::EditorGutter:
        return QColor(dark ? QStringLiteral("#141414") : QStringLiteral("#F5F6F7"));
    case ThemeRole::EditorGutterText:
        return QColor(dark ? QStringLiteral("#787878") : QStringLiteral("#646E7A"));
    case ThemeRole::EditorCurrentLine:
        return QColor(dark ? QStringLiteral("#1A1A1A") : QStringLiteral("#F0F5E6"));
    case ThemeRole::EditorKeyword:
        return QColor(dark ? QStringLiteral("#C792EA") : QStringLiteral("#7C3AED"));
    case ThemeRole::EditorType:
        return QColor(dark ? QStringLiteral("#4FD1C5") : QStringLiteral("#0F766E"));
    case ThemeRole::EditorNumber:
        return QColor(dark ? QStringLiteral("#F78C6C") : QStringLiteral("#B45309"));
    case ThemeRole::EditorPreprocessor:
        return QColor(dark ? QStringLiteral("#82AAFF") : QStringLiteral("#1D4ED8"));
    case ThemeRole::EditorString:
        return QColor(dark ? QStringLiteral("#A3E635") : QStringLiteral("#3F6212"));
    case ThemeRole::EditorComment:
        return QColor(dark ? QStringLiteral("#757575") : QStringLiteral("#64748B"));
    case ThemeRole::ChartGrid:
        return QColor(dark ? QStringLiteral("#2A2A2A") : QStringLiteral("#DDE2E8"));
    case ThemeRole::ChartAxis:
        return QColor(dark ? QStringLiteral("#8A8A8A") : QStringLiteral("#4A525D"));
    case ThemeRole::ChartSeries1:
        return QColor(dark ? QStringLiteral("#76B900") : QStringLiteral("#5D9400"));
    case ThemeRole::ChartSeries2:
        return QColor(dark ? QStringLiteral("#38BDF8") : QStringLiteral("#0284C7"));
    case ThemeRole::ChartSeries3:
        return QColor(dark ? QStringLiteral("#F59E0B") : QStringLiteral("#D97706"));
    case ThemeRole::ChartSeries4:
        return QColor(dark ? QStringLiteral("#C084FC") : QStringLiteral("#7C3AED"));
    case ThemeRole::ChartSeries5:
        return QColor(dark ? QStringLiteral("#F472B6") : QStringLiteral("#BE185D"));
    }
    return QColor();
}

QPalette ThemeManager::palette(ThemeMode mode) {
    const auto c = [mode](ThemeRole role) { return colorForMode(role, mode); };

    QPalette pal;
    pal.setColor(QPalette::Window, c(ThemeRole::Background));
    pal.setColor(QPalette::WindowText, c(ThemeRole::TextPrimary));
    pal.setColor(QPalette::Base, c(ThemeRole::Surface));
    pal.setColor(QPalette::AlternateBase, c(ThemeRole::SurfaceElevated));
    pal.setColor(QPalette::ToolTipBase, c(ThemeRole::SurfaceElevated));
    pal.setColor(QPalette::ToolTipText, c(ThemeRole::TextPrimary));
    pal.setColor(QPalette::PlaceholderText, c(ThemeRole::TextMuted));
    pal.setColor(QPalette::Text, c(ThemeRole::TextPrimary));
    pal.setColor(QPalette::BrightText, c(ThemeRole::TextPrimary));
    pal.setColor(QPalette::Button, c(ThemeRole::SurfaceElevated));
    pal.setColor(QPalette::ButtonText, c(ThemeRole::TextPrimary));
    pal.setColor(QPalette::Light, c(ThemeRole::SurfaceElevated));
    pal.setColor(QPalette::Midlight, c(ThemeRole::ChartGrid));
    pal.setColor(QPalette::Mid, c(ThemeRole::Border));
    pal.setColor(QPalette::Dark, c(ThemeRole::BorderHover));
    pal.setColor(QPalette::Shadow, c(ThemeRole::TitleBar));
    pal.setColor(QPalette::Link, c(ThemeRole::AccentText));
    pal.setColor(QPalette::LinkVisited, c(ThemeRole::AccentPressed));
    pal.setColor(QPalette::Highlight, c(ThemeRole::Accent));
    pal.setColor(QPalette::HighlightedText, c(ThemeRole::OnAccent));
    pal.setColor(QPalette::Accent, c(ThemeRole::Accent));

    pal.setColor(QPalette::Inactive, QPalette::Highlight, c(ThemeRole::SelectionBackground));
    pal.setColor(QPalette::Inactive, QPalette::HighlightedText, c(ThemeRole::SelectionText));

    pal.setColor(QPalette::Disabled, QPalette::WindowText, c(ThemeRole::TextDisabled));
    pal.setColor(QPalette::Disabled, QPalette::Text, c(ThemeRole::TextDisabled));
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, c(ThemeRole::TextDisabled));
    pal.setColor(QPalette::Disabled, QPalette::Base, c(ThemeRole::Background));
    pal.setColor(QPalette::Disabled, QPalette::Button, c(ThemeRole::Surface));
    pal.setColor(QPalette::Disabled, QPalette::Highlight, c(ThemeRole::Border));
    pal.setColor(QPalette::Disabled, QPalette::HighlightedText, c(ThemeRole::TextDisabled));

    return pal;
}

QString ThemeManager::styleSheet(ThemeMode mode) {
    QString qss = rawQssTemplate();
    if (qss.isEmpty())
        return {};

    const bool dark = mode == ThemeMode::Dark;
    const auto hex = [mode](ThemeRole role) { return colorForMode(role, mode).name(QColor::HexRgb); };

    const QList<QPair<QString, QString>> tokens{
        {QStringLiteral("{{ACCENT}}"), hex(ThemeRole::Accent)},
        {QStringLiteral("{{ACCENT_HOVER}}"), hex(ThemeRole::AccentHover)},
        {QStringLiteral("{{ACCENT_PRESSED}}"), hex(ThemeRole::AccentPressed)},
        {QStringLiteral("{{ACCENT_MUTED}}"), hex(ThemeRole::AccentMuted)},
        {QStringLiteral("{{ACCENT_TEXT}}"), hex(ThemeRole::AccentText)},
        {QStringLiteral("{{ON_ACCENT}}"), hex(ThemeRole::OnAccent)},
        {QStringLiteral("{{FOCUS_ON_ACCENT}}"), hex(ThemeRole::FocusOnAccent)},
        {QStringLiteral("{{BACKGROUND}}"), hex(ThemeRole::Background)},
        {QStringLiteral("{{TITLE_BAR}}"), hex(ThemeRole::TitleBar)},
        {QStringLiteral("{{SIDEBAR}}"), hex(ThemeRole::Sidebar)},
        {QStringLiteral("{{SURFACE}}"), hex(ThemeRole::Surface)},
        {QStringLiteral("{{SURFACE_ELEVATED}}"), hex(ThemeRole::SurfaceElevated)},
        {QStringLiteral("{{BORDER}}"), hex(ThemeRole::Border)},
        {QStringLiteral("{{BORDER_HOVER}}"), hex(ThemeRole::BorderHover)},
        {QStringLiteral("{{TEXT_PRIMARY}}"), hex(ThemeRole::TextPrimary)},
        {QStringLiteral("{{TEXT_SECONDARY}}"), hex(ThemeRole::TextSecondary)},
        {QStringLiteral("{{TEXT_MUTED}}"), hex(ThemeRole::TextMuted)},
        {QStringLiteral("{{TEXT_DISABLED}}"), hex(ThemeRole::TextDisabled)},
        {QStringLiteral("{{SUCCESS}}"), hex(ThemeRole::Success)},
        {QStringLiteral("{{SUCCESS_MUTED}}"), hex(ThemeRole::SuccessMuted)},
        {QStringLiteral("{{WARNING}}"), hex(ThemeRole::Warning)},
        {QStringLiteral("{{WARNING_MUTED}}"), hex(ThemeRole::WarningMuted)},
        {QStringLiteral("{{ERROR}}"), hex(ThemeRole::Error)},
        {QStringLiteral("{{ERROR_MUTED}}"), hex(ThemeRole::ErrorMuted)},
        {QStringLiteral("{{EDITOR_BACKGROUND}}"), hex(ThemeRole::EditorBackground)},
        {QStringLiteral("{{SELECTION_BG}}"), hex(ThemeRole::SelectionBackground)},
        {QStringLiteral("{{SELECTION_TEXT}}"), hex(ThemeRole::SelectionText)},
        {QStringLiteral("{{SIDEBAR_TEXT}}"), hex(ThemeRole::SidebarText)},
        {QStringLiteral("{{SIDEBAR_TEXT_MUTED}}"), hex(ThemeRole::SidebarTextMuted)},
        {QStringLiteral("{{SIDEBAR_HOVER}}"), hex(ThemeRole::SidebarHover)},
        {QStringLiteral("{{SIDEBAR_SELECTED}}"), hex(ThemeRole::SidebarSelected)},
        {QStringLiteral("{{SIDEBAR_BORDER}}"), hex(ThemeRole::SidebarBorder)},
        {QStringLiteral("{{SIDEBAR_INPUT}}"), hex(ThemeRole::SidebarInput)},
        {QStringLiteral("{{BUTTON_SECONDARY_BG}}"),
         dark ? QStringLiteral("#252525") : QStringLiteral("#FFFFFF")},
        {QStringLiteral("{{BUTTON_SECONDARY_HOVER}}"),
         dark ? QStringLiteral("#2F2F2F") : QStringLiteral("#E7EBEF")},
        {QStringLiteral("{{BUTTON_SECONDARY_PRESSED}}"),
         dark ? QStringLiteral("#1A1A1A") : QStringLiteral("#DCE2E8")},
        {QStringLiteral("{{BUTTON_DISABLED_BG}}"),
         dark ? QStringLiteral("#181818") : QStringLiteral("#ECEFF2")},
        {QStringLiteral("{{DANGER_HOVER_BG}}"),
         dark ? QStringLiteral("#461E1E") : QStringLiteral("#FECACA")},
        {QStringLiteral("{{DANGER_PRESSED_BG}}"),
         dark ? QStringLiteral("#5C2323") : QStringLiteral("#FCA5A5")},
        {QStringLiteral("{{SCROLL_HANDLE}}"),
         dark ? QStringLiteral("#3B3B3B") : QStringLiteral("#C2C9D2")},
        {QStringLiteral("{{SCROLL_HANDLE_HOVER}}"),
         dark ? QStringLiteral("#575757") : QStringLiteral("#9AA3AE")},

        {QStringLiteral("{{COMBO_ARROW}}"),
         dark ? QStringLiteral(":/icons/ui/chevron-down-light.svg")
              : QStringLiteral(":/icons/ui/chevron-down-dark.svg")},
        {QStringLiteral("{{COMBO_ARROW_DISABLED}}"),
         QStringLiteral(":/icons/ui/chevron-down-disabled.svg")},
        {QStringLiteral("{{SIDEBAR_COMBO_ARROW}}"),
         QStringLiteral(":/icons/ui/chevron-down-light.svg")},
        {QStringLiteral("{{SPIN_UP_ARROW}}"),
         dark ? QStringLiteral(":/icons/ui/chevron-up-light.svg")
              : QStringLiteral(":/icons/ui/chevron-up-dark.svg")},
        {QStringLiteral("{{SPIN_DOWN_ARROW}}"),
         dark ? QStringLiteral(":/icons/ui/chevron-down-light.svg")
              : QStringLiteral(":/icons/ui/chevron-down-dark.svg")},
        {QStringLiteral("{{SPIN_UP_ARROW_DISABLED}}"),
         QStringLiteral(":/icons/ui/chevron-up-disabled.svg")},
        {QStringLiteral("{{SPIN_DOWN_ARROW_DISABLED}}"),
         QStringLiteral(":/icons/ui/chevron-down-disabled.svg")},
        {QStringLiteral("{{TAB_CLOSE_ICON}}"),
         dark ? QStringLiteral(":/icons/ui/close-light.svg")
              : QStringLiteral(":/icons/ui/close-dark.svg")},
        {QStringLiteral("{{TAB_CLOSE_HOVER_ICON}}"),
         QStringLiteral(":/icons/ui/close-accent.svg")},
        {QStringLiteral("{{CHECKBOX_CHECK_ICON}}"),
         QStringLiteral(":/icons/ui/check-black.svg")},

        {QStringLiteral("{{SPACE_4}}"), QString::number(Space4)},
        {QStringLiteral("{{SPACE_8}}"), QString::number(Space8)},
        {QStringLiteral("{{SPACE_12}}"), QString::number(Space12)},
        {QStringLiteral("{{SPACE_16}}"), QString::number(Space16)},
        {QStringLiteral("{{SPACE_24}}"), QString::number(Space24)},
        {QStringLiteral("{{SPACE_32}}"), QString::number(Space32)},
        {QStringLiteral("{{RADIUS}}"), QString::number(Radius)},
        {QStringLiteral("{{RADIUS_LARGE}}"), QString::number(RadiusLarge)},
        {QStringLiteral("{{BUTTON_HEIGHT}}"), QString::number(ButtonHeight)},
        {QStringLiteral("{{BUTTON_HEIGHT_LARGE}}"), QString::number(ButtonHeightLarge)},
        {QStringLiteral("{{INPUT_HEIGHT}}"), QString::number(InputHeight)},
        {QStringLiteral("{{FONT_BASE}}"), QString::number(FontBasePx)},
        {QStringLiteral("{{FONT_SECONDARY}}"), QString::number(FontSecondaryPx)},
        {QStringLiteral("{{FONT_SMALL}}"), QString::number(FontSmallPx)},
        {QStringLiteral("{{FONT_SECTION_TITLE}}"), QString::number(FontSectionTitlePx)},
        {QStringLiteral("{{FONT_PAGE_TITLE}}"), QString::number(FontPageTitlePx)},
        {QStringLiteral("{{FONT_METRIC}}"), QString::number(FontMetricPx)},
        {QStringLiteral("{{FONT_UI_FAMILY}}"),
         QStringLiteral("\"Segoe UI\", \"Noto Sans\", \"DejaVu Sans\", sans-serif")},
        {QStringLiteral("{{FONT_MONO_FAMILY}}"),
         QStringLiteral("\"JetBrains Mono\", \"Consolas\", \"DejaVu Sans Mono\", monospace")}};

    for (const auto &[placeholder, value] : tokens) {
        qss.replace(placeholder, value);
    }
    return qss;
}

QString ThemeManager::modeKey(ThemeMode mode) {
    return mode == ThemeMode::Light ? QStringLiteral("light") : QStringLiteral("dark");
}

ThemeMode ThemeManager::modeFromKey(const QString &key, ThemeMode fallback) {
    const QString normalized = key.trimmed().toLower();
    if (normalized == QStringLiteral("light"))
        return ThemeMode::Light;
    if (normalized == QStringLiteral("dark"))
        return ThemeMode::Dark;
    return fallback;
}

QFont ThemeManager::baseFont() {
    static const QString family = selectAvailableFamily(
        {QStringLiteral("Segoe UI"), QStringLiteral("Noto Sans"), QStringLiteral("DejaVu Sans")});
    QFont font;
    if (!family.isEmpty())
        font.setFamily(family);
    font.setPixelSize(FontBasePx);
    font.setStyleStrategy(QFont::PreferAntialias);
    return font;
}

QFont ThemeManager::monoFont() {
    static const QString family = selectAvailableFamily(
        {QStringLiteral("JetBrains Mono"), QStringLiteral("Consolas"), QStringLiteral("DejaVu Sans Mono")});
    QFont font = family.isEmpty() ? QFontDatabase::systemFont(QFontDatabase::FixedFont) : QFont(family);
    font.setPixelSize(FontBasePx);
    font.setStyleStrategy(QFont::PreferAntialias);
    return font;
}

} // namespace pl
