#pragma once

#include <QColor>
#include <QFont>
#include <QObject>
#include <QPalette>
#include <QString>

namespace pl {

enum class ThemeMode {
    Dark,
    Light
};

enum class ThemeRole {
    Accent,
    AccentHover,
    AccentPressed,
    AccentMuted,
    Background,
    TitleBar,
    Sidebar,
    Surface,
    SurfaceElevated,
    Border,
    BorderHover,
    TextPrimary,
    TextSecondary,
    TextMuted,
    TextDisabled,
    Success,
    Warning,
    Error,
    EditorBackground,
    OnAccent,

    // Semantic and component-specific extension roles
    AccentText,
    FocusOnAccent,
    SelectionBackground,
    SelectionText,
    SidebarText,
    SidebarTextMuted,
    SidebarHover,
    SidebarSelected,
    SidebarBorder,
    SidebarInput,
    SuccessMuted,
    WarningMuted,
    ErrorMuted,
    EditorGutter,
    EditorGutterText,
    EditorCurrentLine,
    EditorKeyword,
    EditorType,
    EditorNumber,
    EditorPreprocessor,
    EditorString,
    EditorComment,
    ChartGrid,
    ChartAxis,
    ChartSeries1,
    ChartSeries2,
    ChartSeries3,
    ChartSeries4,
    ChartSeries5
};

class ThemeManager final : public QObject {
    Q_OBJECT

  public:
    static constexpr int Space4 = 4;
    static constexpr int Space8 = 8;
    static constexpr int Space12 = 12;
    static constexpr int Space16 = 16;
    static constexpr int Space24 = 24;
    static constexpr int Space32 = 32;

    static constexpr int Radius = 4;
    static constexpr int RadiusLarge = 6;
    static constexpr int ButtonHeight = 36;
    static constexpr int ButtonHeightLarge = 40;
    static constexpr int InputHeight = 36;
    static constexpr int IconSize = 18;
    static constexpr int IconSizeSmall = 16;
    static constexpr int IconSizeLarge = 20;
    static constexpr int SidebarWidth = 232;

    static constexpr int FontBasePx = 13;
    static constexpr int FontSecondaryPx = 12;
    static constexpr int FontSmallPx = 11;
    static constexpr int FontSectionTitlePx = 16;
    static constexpr int FontPageTitlePx = 26;
    static constexpr int FontMetricPx = 28;

    static ThemeManager &instance();

    static void apply(ThemeMode mode);
    static ThemeMode mode();
    static QColor color(ThemeRole role);
    static QColor colorForMode(ThemeRole role, ThemeMode mode);

    static QPalette palette(ThemeMode mode = ThemeManager::mode());
    static QString styleSheet(ThemeMode mode = ThemeManager::mode());

    static QString modeKey(ThemeMode mode);
    static ThemeMode modeFromKey(const QString &key, ThemeMode fallback = ThemeMode::Dark);

    static QFont baseFont();
    static QFont monoFont();

  signals:
    void themeChanged(pl::ThemeMode mode);

  private:
    ThemeManager() = default;
    ~ThemeManager() override = default;
};

} // namespace pl
