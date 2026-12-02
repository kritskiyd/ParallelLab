#pragma once
#include <QDialog>
class QCheckBox;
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
    bool includeCudaNative() const;

  private:
    QLineEdit *name_;
    QTextEdit *description_;
    QLineEdit *directory_;
    QCheckBox *cudaNative_;
    QLabel *error_;
};
} // namespace pl
