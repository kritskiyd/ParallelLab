#include "ui/theme/IconProvider.h"

#include <QFile>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPixmapCache>
#include <QSvgRenderer>
#include <QtGlobal>

#include <optional>

namespace pl {
namespace {

QByteArray loadSvgTemplate(IconName name) {
    static QHash<int, QByteArray> cache;
    const int key = static_cast<int>(name);
    if (const auto it = cache.constFind(key); it != cache.constEnd())
        return *it;

    QFile file(IconProvider::resourcePath(name));
    QByteArray data;
    if (file.open(QIODevice::ReadOnly))
        data = file.readAll();
    cache.insert(key, data);
    return data;
}

QColor resolveColor(std::optional<ThemeRole> roleOverride, std::optional<QColor> colorOverride,
                    QIcon::Mode mode) {
    if (colorOverride.has_value()) {
        return mode == QIcon::Disabled ? ThemeManager::color(ThemeRole::TextDisabled) : *colorOverride;
    }

    if (roleOverride.has_value()) {
        const ThemeRole role = *roleOverride;
        if (mode == QIcon::Disabled)
            return ThemeManager::color(ThemeRole::TextDisabled);
        if (mode == QIcon::Selected) {
            if (role == ThemeRole::SidebarText || role == ThemeRole::SidebarTextMuted)
                return ThemeManager::color(ThemeRole::Accent);
            return ThemeManager::color(role);
        }
        if (mode == QIcon::Active) {
            if (role == ThemeRole::SidebarText)
                return QColor(QStringLiteral("#FFFFFF"));
            if (role == ThemeRole::TextSecondary)
                return ThemeManager::color(ThemeRole::TextPrimary);
            return ThemeManager::color(role);
        }
        return ThemeManager::color(role);
    }

    switch (mode) {
    case QIcon::Disabled:
        return ThemeManager::color(ThemeRole::TextDisabled);
    case QIcon::Selected:
        return ThemeManager::color(ThemeRole::Accent);
    case QIcon::Active:
        return ThemeManager::color(ThemeRole::TextPrimary);
    case QIcon::Normal:
        break;
    }
    return ThemeManager::color(ThemeRole::TextSecondary);
}

QPixmap renderTintedSvg(IconName name, const QSize &pixelSize, const QColor &color) {
    if (pixelSize.width() <= 0 || pixelSize.height() <= 0)
        return {};

    const QString colorHex = color.name(QColor::HexArgb);
    const QString cacheKey = QStringLiteral("pl_svg_%1_%2x%3_%4")
                                 .arg(static_cast<int>(name))
                                 .arg(pixelSize.width())
                                 .arg(pixelSize.height())
                                 .arg(colorHex);
    QPixmap cached;
    if (QPixmapCache::find(cacheKey, &cached))
        return cached;

    QByteArray svg = loadSvgTemplate(name);
    if (svg.isEmpty())
        return {};

    svg.replace("currentColor", color.name(QColor::HexRgb).toUtf8());
    QSvgRenderer renderer(svg);
    if (!renderer.isValid())
        return {};

    QPixmap pm(pixelSize);
    pm.fill(Qt::transparent);
    QPainter painter(&pm);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    renderer.render(&painter, QRectF(QPointF(0.0, 0.0), QSizeF(pixelSize)));
    painter.end();

    QPixmapCache::insert(cacheKey, pm);
    return pm;
}

class ThemedSvgIconEngine final : public QIconEngine {
  public:
    ThemedSvgIconEngine(IconName name, std::optional<ThemeRole> roleOverride,
                        std::optional<QColor> colorOverride)
        : name_(name), roleOverride_(roleOverride), colorOverride_(colorOverride) {}

    ThemedSvgIconEngine(const ThemedSvgIconEngine &other) = default;

    QIconEngine *clone() const override { return new ThemedSvgIconEngine(*this); }

    QString key() const override { return QStringLiteral("pl::ThemedSvgIconEngine"); }

    bool isNull() override { return loadSvgTemplate(name_).isEmpty(); }

    QSize actualSize(const QSize &size, QIcon::Mode, QIcon::State) override {
        if (size.isEmpty())
            return {24, 24};
        const int side = qMin(size.width(), size.height());
        return {side, side};
    }

    QList<QSize> availableSizes(QIcon::Mode, QIcon::State) override {
        return {{16, 16}, {18, 18}, {20, 20}, {24, 24}, {32, 32}};
    }

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State) override {
        if (!painter || rect.isEmpty())
            return;
        const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        const QSize pixelSize(qMax(1, qRound(rect.width() * dpr)), qMax(1, qRound(rect.height() * dpr)));
        const QColor color = resolveColor(roleOverride_, colorOverride_, mode);
        QPixmap pm = renderTintedSvg(name_, pixelSize, color);
        if (pm.isNull())
            return;
        pm.setDevicePixelRatio(dpr);
        painter->drawPixmap(rect, pm);
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State, qreal scale) override {
        const QSize effective = size.isEmpty() ? QSize(24, 24) : size;
        const QColor color = resolveColor(roleOverride_, colorOverride_, mode);
        QPixmap pm = renderTintedSvg(name_, effective * scale, color);
        if (!pm.isNull() && scale > 0.0)
            pm.setDevicePixelRatio(scale);
        return pm;
    }

  private:
    IconName name_;
    std::optional<ThemeRole> roleOverride_;
    std::optional<QColor> colorOverride_;
};

} // namespace

QIcon IconProvider::icon(IconName name) {
    return QIcon(new ThemedSvgIconEngine(name, std::nullopt, std::nullopt));
}

QIcon IconProvider::icon(IconName name, ThemeRole role) {
    return QIcon(new ThemedSvgIconEngine(name, role, std::nullopt));
}

QIcon IconProvider::icon(IconName name, const QColor &color) {
    return QIcon(new ThemedSvgIconEngine(name, std::nullopt, color));
}

QPixmap IconProvider::pixmap(IconName name, const QSize &size, ThemeRole role, QIcon::Mode mode) {
    return renderTintedSvg(name, size, resolveColor(role, std::nullopt, mode));
}

QString IconProvider::resourcePath(IconName name) {
    switch (name) {
    case IconName::Home:
        return QStringLiteral(":/icons/home.svg");
    case IconName::Experiments:
        return QStringLiteral(":/icons/experiments.svg");
    case IconName::Workspace:
        return QStringLiteral(":/icons/workspace.svg");
    case IconName::Results:
        return QStringLiteral(":/icons/results.svg");
    case IconName::Analysis:
        return QStringLiteral(":/icons/analysis.svg");
    case IconName::System:
        return QStringLiteral(":/icons/system.svg");
    case IconName::Environment:
        return QStringLiteral(":/icons/environment.svg");
    case IconName::Settings:
        return QStringLiteral(":/icons/settings.svg");
    case IconName::Add:
        return QStringLiteral(":/icons/add.svg");
    case IconName::Open:
        return QStringLiteral(":/icons/open.svg");
    case IconName::Save:
        return QStringLiteral(":/icons/save.svg");
    case IconName::Play:
        return QStringLiteral(":/icons/play.svg");
    case IconName::Stop:
        return QStringLiteral(":/icons/stop.svg");
    case IconName::Compile:
        return QStringLiteral(":/icons/compile.svg");
    case IconName::Clear:
        return QStringLiteral(":/icons/clear.svg");
    case IconName::Check:
        return QStringLiteral(":/icons/check.svg");
    case IconName::Warning:
        return QStringLiteral(":/icons/warning.svg");
    case IconName::ChevronDown:
        return QStringLiteral(":/icons/chevron-down.svg");
    case IconName::Close:
        return QStringLiteral(":/icons/close.svg");
    case IconName::Folder:
        return QStringLiteral(":/icons/folder.svg");
    case IconName::Code:
        return QStringLiteral(":/icons/code.svg");
    case IconName::FilePlus:
        return QStringLiteral(":/icons/file-plus.svg");
    case IconName::FolderPlus:
        return QStringLiteral(":/icons/folder-plus.svg");
    }
    return {};
}

} // namespace pl
