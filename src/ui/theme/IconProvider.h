#pragma once

#include "ui/theme/ThemeManager.h"

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QSize>
#include <QString>

namespace pl {

enum class IconName {
    Home,
    Experiments,
    Workspace,
    Results,
    Analysis,
    System,
    Environment,
    Settings,
    Add,
    Open,
    Save,
    Play,
    Stop,
    Compile,
    Clear,
    Check,
    Warning,
    ChevronDown,
    Close,
    Folder,
    Code,
    FilePlus,
    FolderPlus
};

class IconProvider final {
  public:
    static QIcon icon(IconName name);
    static QIcon icon(IconName name, ThemeRole role);
    static QIcon icon(IconName name, const QColor &color);

    static QPixmap pixmap(IconName name, const QSize &size, ThemeRole role = ThemeRole::TextSecondary,
                          QIcon::Mode mode = QIcon::Normal);
    static QString resourcePath(IconName name);
};

} // namespace pl
