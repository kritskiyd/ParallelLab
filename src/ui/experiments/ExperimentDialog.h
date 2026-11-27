#pragma once
#include <QDialog>
class QLineEdit;
class QTextEdit;
class QLabel;
namespace pl {
class ExperimentDialog : public QDialog {
    Q_OBJECT
  public:
    explicit ExperimentDialog(const QString &defaultDirectory, QWidget *parent = nullptr);
    QString experimentName() const;
    QString description() const;
    QString directory() const;

  private:
    QLineEdit *name_;
    QTextEdit *description_;
    QLineEdit *directory_;
    QLabel *error_;
};
} // namespace pl
