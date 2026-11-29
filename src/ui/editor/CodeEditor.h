#pragma once
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
namespace pl {
class CodeEditor;
class LineNumberArea : public QWidget {
  public:
    explicit LineNumberArea(CodeEditor *editor);
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *event) override;

  private:
    CodeEditor *editor_;
};
class CppSyntaxHighlighter : public QSyntaxHighlighter {
  public:
    explicit CppSyntaxHighlighter(QTextDocument *document);
    void updateTheme();

  protected:
    void highlightBlock(const QString &text) override;

  private:
    void rebuildRules();

    struct Rule {
        QRegularExpression expression;
        QTextCharFormat format;
    };
    QVector<Rule> rules_;
    QTextCharFormat comment_;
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
    void highlightCurrentLine();
    void applyTheme();
    LineNumberArea *numbers_;
    CppSyntaxHighlighter *highlighter_;
};
} // namespace pl
