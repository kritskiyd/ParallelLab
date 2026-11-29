#include "InspectionPanel.h"
#include "ui/theme/ThemeManager.h"
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QStyle>
#include <QVBoxLayout>

namespace pl {
namespace {
QString stateProperty(InspectionPanel::State state) {
    switch (state) {
    case InspectionPanel::State::Available:
        return QStringLiteral("success");
    case InspectionPanel::State::Missing:
        return QStringLiteral("warning");
    case InspectionPanel::State::Checking:
        return QStringLiteral("running");
    case InspectionPanel::State::Error:
        return QStringLiteral("error");
    case InspectionPanel::State::Neutral:
        return {};
    }
    return {};
}
} // namespace

InspectionPanel::InspectionPanel(const QStringList &titles, QWidget *parent) : QWidget(parent) {
    auto *grid = new QGridLayout(this);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(ThemeManager::Space12);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    for (int i = 0; i < titles.size(); ++i) {
        auto *card = new QFrame;
        card->setProperty("panel", true);
        auto *layout = new QVBoxLayout(card);
        layout->setContentsMargins(ThemeManager::Space16, ThemeManager::Space12, ThemeManager::Space16,
                                   ThemeManager::Space12);
        layout->setSpacing(ThemeManager::Space8);
        auto *title = new QLabel(titles.at(i));
        title->setObjectName("sectionTitle");
        auto *value = new QLabel;
        value->setObjectName("inspectionValue");
        auto *detail = new QLabel;
        detail->setObjectName("mutedLabel");
        for (auto *label : {value, detail}) {
            label->setTextFormat(Qt::PlainText);
            label->setWordWrap(true);
            label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        }
        value->setAccessibleName(titles.at(i));
        layout->addWidget(title);
        layout->addWidget(value);
        layout->addWidget(detail);
        layout->addStretch();
        labels_.append(ReadingLabels{value, detail});
        grid->addWidget(card, i / 2, i % 2);
    }
}

void InspectionPanel::setReading(int index, const QString &value, const QString &detail, State state) {
    const auto &labels = labels_.at(index);
    labels.value->setText(value);
    labels.detail->setText(detail);
    labels.detail->setVisible(!detail.isEmpty());
    const QString property = stateProperty(state);
    if (labels.value->property("state").toString() != property) {
        labels.value->setProperty("state", property);
        labels.value->style()->unpolish(labels.value);
        labels.value->style()->polish(labels.value);
        labels.value->update();
    }
}
} // namespace pl
