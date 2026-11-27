#include "ExperimentDialog.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTextEdit>
#include <QVBoxLayout>
namespace pl {
ExperimentDialog::ExperimentDialog(const QString &defaultDirectory, QWidget *parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("Новый эксперимент"));
    setMinimumWidth(560);
    auto *layout = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    name_ = new QLineEdit;
    name_->setObjectName("experimentName");
    name_->setMaxLength(200);
    description_ = new QTextEdit;
    description_->setMaximumHeight(90);
    description_->setAcceptRichText(false);
    auto *task = new QComboBox;
    task->addItem(QStringLiteral("Умножение квадратных матриц"));
    directory_ = new QLineEdit(defaultDirectory);
    auto *row = new QHBoxLayout;
    row->addWidget(directory_);
    auto *browse = new QPushButton(QStringLiteral("Обзор…"));
    row->addWidget(browse);
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getExistingDirectory(this, QStringLiteral("Каталог экспериментов"),
                                                               directory_->text());
        if (!path.isEmpty())
            directory_->setText(path);
    });
    form->addRow(QStringLiteral("Название"), name_);
    form->addRow(QStringLiteral("Описание"), description_);
    form->addRow(QStringLiteral("Задача"), task);
    form->addRow(QStringLiteral("Путь сохранения"), row);
    auto *technologies = new QHBoxLayout;
    for (const QString &text : {QStringLiteral("Sequential C++"), QStringLiteral("OpenMP"),
                                QStringLiteral("MPI"), QStringLiteral("CUDA")}) {
        auto *check = new QCheckBox(text);
        check->setChecked(text == "Sequential C++");
        check->setEnabled(false);
        technologies->addWidget(check);
    }
    form->addRow(QStringLiteral("Технологии"), technologies);
    layout->addLayout(form);
    error_ = new QLabel;
    error_->setObjectName("errorLabel");
    error_->setWordWrap(true);
    layout->addWidget(error_);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setText(QStringLiteral("Создать"));
    buttons->button(QDialogButtonBox::Save)->setObjectName("primaryButton");
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Отмена"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (name_->text().trimmed().isEmpty()) {
            error_->setText(QStringLiteral("Введите название эксперимента."));
            name_->setFocus();
            return;
        }
        const QFileInfo path(directory_->text());
        if (!path.isDir() || !path.isWritable()) {
            error_->setText(QStringLiteral("Выберите доступный для записи каталог."));
            return;
        }
        accept();
    });
}
QString ExperimentDialog::experimentName() const {
    return name_->text();
}
QString ExperimentDialog::description() const {
    return description_->toPlainText();
}
QString ExperimentDialog::directory() const {
    return directory_->text();
}
} // namespace pl
