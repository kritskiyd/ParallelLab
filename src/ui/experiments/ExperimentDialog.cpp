#include "ExperimentDialog.h"
#include "ui/theme/IconProvider.h"
#include <QCheckBox>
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
    setWindowTitle(QStringLiteral("Новое решение"));
    setMinimumWidth(560);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(ThemeManager::Space24, ThemeManager::Space16, ThemeManager::Space24,
                               ThemeManager::Space16);
    layout->setSpacing(ThemeManager::Space12);
    auto *heading = new QLabel(QStringLiteral("Новое решение"));
    heading->setObjectName("sectionTitle");
    layout->addWidget(heading);
    auto *form = new QFormLayout;
    form->setHorizontalSpacing(ThemeManager::Space16);
    form->setVerticalSpacing(ThemeManager::Space8);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    name_ = new QLineEdit;
    name_->setObjectName("experimentName");
    name_->setMaxLength(200);
    description_ = new QTextEdit;
    description_->setMaximumHeight(90);
    description_->setAcceptRichText(false);
    directory_ = new QLineEdit(defaultDirectory);
    directory_->setAccessibleName(QStringLiteral("Путь сохранения"));
    auto *row = new QHBoxLayout;
    row->addWidget(directory_);
    auto *browse = new QPushButton(QStringLiteral("Обзор…"));
    browse->setIcon(IconProvider::icon(IconName::Folder));
    row->addWidget(browse);
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getExistingDirectory(this, QStringLiteral("Каталог экспериментов"),
                                                               directory_->text());
        if (!path.isEmpty())
            directory_->setText(path);
    });
    form->addRow(QStringLiteral("&Название"), name_);
    form->addRow(QStringLiteral("&Описание"), description_);
    form->addRow(QStringLiteral("Путь сохранения"), row);
    auto *technologies = new QVBoxLayout;
    technologies->setSpacing(ThemeManager::Space8);
    auto *baseImplementation = new QLabel(QStringLiteral("Базовая реализация — Sequential C++"));
    baseImplementation->setObjectName("baseImplementationLabel");
    technologies->addWidget(baseImplementation);
    cudaNative_ = new QCheckBox(QStringLiteral("Добавить CUDA Native / GPU"));
    cudaNative_->setObjectName("createCudaNative");
    cudaNative_->setMinimumHeight(24);
    cudaNative_->setToolTip(QStringLiteral("Создать исходник .cu для компиляции через nvcc и запуска на GPU."));
    technologies->addWidget(cudaNative_);
    form->addRow(QStringLiteral("Реализации"), technologies);
    layout->addLayout(form);
    error_ = new QLabel;
    error_->setObjectName("errorLabel");
    error_->setWordWrap(true);
    layout->addWidget(error_);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setText(QStringLiteral("Создать"));
    buttons->button(QDialogButtonBox::Save)->setObjectName("primaryButton");
    buttons->button(QDialogButtonBox::Save)->setIcon(IconProvider::icon(IconName::Add, ThemeRole::OnAccent));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Отмена"));
    layout->addWidget(buttons);
    name_->setFocus();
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
bool ExperimentDialog::includeCudaNative() const {
    return cudaNative_->isChecked();
}
} // namespace pl
