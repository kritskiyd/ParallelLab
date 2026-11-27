#pragma once
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
namespace pl {
class CodeEditor;
class LineNumberArea : public QWidget {
  public:
    explicit LineNumberArea(CodeEditor *editor);

  protected:
    void paintEvent(QPaintEvent *event) override;

  private:
    CodeEditor *editor_;
};
class CodeEditor : public QPlainTextEdit {
    Q_OBJECT
  public:
    explicit CodeEditor(QWidget *parent = nullptr);
    int numberAreaWidth() const;
    void paintNumbers(QPaintEvent *event);

  protected:
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

  private:
    void updateMargins();
    LineNumberArea *numbers_;
};
class CppSyntaxHighlighter : public QSyntaxHighlighter {
  public:
    explicit CppSyntaxHighlighter(QTextDocument *document);

  protected:
    void highlightBlock(const QString &text) override;

  private:
    struct Rule {
        QRegularExpression expression;
        QTextCharFormat format;
    };
    QVector<Rule> rules_;
    QTextCharFormat comment_;
};
} // namespace pl
