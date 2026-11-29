#pragma once

#include <QStringList>
#include <QVector>
#include <QWidget>

class QLabel;

namespace pl {
class InspectionPanel final : public QWidget {
  public:
    enum class State { Neutral, Available, Missing, Checking, Error };

    explicit InspectionPanel(const QStringList &titles, QWidget *parent = nullptr);
    void setReading(int index, const QString &value, const QString &detail, State state = State::Neutral);

  private:
    struct ReadingLabels {
        QLabel *value;
        QLabel *detail;
    };
    QVector<ReadingLabels> labels_;
};
} // namespace pl
