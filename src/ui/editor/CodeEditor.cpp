#include "CodeEditor.h"
#include <QFontDatabase>
#include <QKeyEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>
namespace pl {
LineNumberArea::LineNumberArea(CodeEditor *editor) : QWidget(editor), editor_(editor) {}
void LineNumberArea::paintEvent(QPaintEvent *event) {
    editor_->paintNumbers(event);
}
CodeEditor::CodeEditor(QWidget *parent) : QPlainTextEdit(parent), numbers_(new LineNumberArea(this)) {
    auto font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPointSize(10);
    setFont(font);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setTabStopDistance(fontMetrics().horizontalAdvance(' ') * 4);
    new CppSyntaxHighlighter(document());
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateMargins(); });
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &rect, int dy) {
        if (dy)
            numbers_->scroll(0, dy);
        else
            numbers_->update(0, rect.y(), numbers_->width(), rect.height());
        if (rect.contains(viewport()->rect()))
            updateMargins();
    });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        QTextEdit::ExtraSelection selection;
        selection.format.setBackground(QColor("#eef4fc"));
        selection.format.setProperty(QTextFormat::FullWidthSelection, true);
        selection.cursor = textCursor();
        selection.cursor.clearSelection();
        setExtraSelections({selection});
    });
    updateMargins();
}
int CodeEditor::numberAreaWidth() const {
    return 20 + fontMetrics().horizontalAdvance('9') * QString::number(blockCount()).size();
}
void CodeEditor::updateMargins() {
    setViewportMargins(numberAreaWidth(), 0, 0, 0);
}
void CodeEditor::resizeEvent(QResizeEvent *e) {
    QPlainTextEdit::resizeEvent(e);
    const QRect r = contentsRect();
    numbers_->setGeometry(r.left(), r.top(), numberAreaWidth(), r.height());
}
void CodeEditor::paintNumbers(QPaintEvent *event) {
    QPainter p(numbers_);
    p.fillRect(event->rect(), QColor("#f1f3f6"));
    p.setPen(QColor("#687586"));
    QTextBlock block = firstVisibleBlock();
    int number = block.blockNumber();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    while (block.isValid() && top <= event->rect().bottom()) {
        const int height = qRound(blockBoundingRect(block).height());
        if (block.isVisible() && top + height >= event->rect().top())
            p.drawText(0, top, numbers_->width() - 8, fontMetrics().height(), Qt::AlignRight,
                       QString::number(number + 1));
        top += height;
        block = block.next();
        ++number;
    }
}
void CodeEditor::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Tab && !e->modifiers()) {
        insertPlainText("    ");
        return;
    }
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        const QString previous = textCursor().block().text();
        const QString indent = QRegularExpression("^\\s*").match(previous).captured();
        QPlainTextEdit::keyPressEvent(e);
        insertPlainText(indent + (previous.trimmed().endsWith('{') ? "    " : ""));
        return;
    }
    QPlainTextEdit::keyPressEvent(e);
}
CppSyntaxHighlighter::CppSyntaxHighlighter(QTextDocument *doc) : QSyntaxHighlighter(doc) {
    auto add = [this](const QString &pattern, const QColor &color, bool bold = false) {
        QTextCharFormat f;
        f.setForeground(color);
        if (bold)
            f.setFontWeight(QFont::DemiBold);
        rules_.append({QRegularExpression(pattern), f});
    };
    add("\\b(auto|bool|break|case|catch|char|class|concept|const|constexpr|continue|default|delete|do|double|"
        "else|enum|false|float|for|if|int|long|namespace|new|nullptr|private|public|requires|return|short|"
        "sizeof|static|struct|switch|template|this|throw|true|try|typename|unsigned|using|virtual|void|while)"
        "\\b",
        QColor("#7743a6"), true);
    add("\\b(std|QString|vector|string|size_t)\\b", QColor("#126d85"));
    add("\\b[0-9]+(?:\\.[0-9]+)?\\b", QColor("#a75512"));
    add("^\\s*#\\s*\\w+.*", QColor("#246c9c"));
    add("\"(?:[^\"\\\\]|\\\\.)*\"|'(?:[^'\\\\]|\\\\.)*'", QColor("#277246"));
    comment_.setForeground(QColor("#73816f"));
}
void CppSyntaxHighlighter::highlightBlock(const QString &text) {
    for (const auto &rule : rules_) {
        auto matches = rule.expression.globalMatch(text);
        while (matches.hasNext()) {
            const auto m = matches.next();
            setFormat(m.capturedStart(), m.capturedLength(), rule.format);
        }
    }
    setCurrentBlockState(0);
    // Комментарии распознаются отдельно, чтобы маркеры внутри строк не начинали комментарий.
    bool block = previousBlockState() == 1;
    int start = block ? 0 : -1;
    QChar quote;
    bool escape = false;
    for (int i = 0; i < text.size(); ++i) {
        if (block) {
            if (text.mid(i, 2) == "*/") {
                setFormat(start, i + 2 - start, comment_);
                block = false;
                i++;
            }
            continue;
        }
        const QChar c = text[i];
        if (!quote.isNull()) {
            if (escape)
                escape = false;
            else if (c == '\\')
                escape = true;
            else if (c == quote)
                quote = QChar();
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
            continue;
        }
        if (text.mid(i, 2) == "//") {
            setFormat(i, text.size() - i, comment_);
            break;
        }
        if (text.mid(i, 2) == "/*") {
            block = true;
            start = i;
            ++i;
        }
    }
    if (block) {
        setFormat(start, text.size() - start, comment_);
        setCurrentBlockState(1);
    }
}
} // namespace pl
