#include "CodeEditor.h"
#include "ui/theme/ThemeManager.h"
#include <QKeyEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>
namespace pl {
LineNumberArea::LineNumberArea(CodeEditor *editor) : QWidget(editor), editor_(editor) {}
QSize LineNumberArea::sizeHint() const {
    return {editor_->numberAreaWidth(), 0};
}
void LineNumberArea::paintEvent(QPaintEvent *event) {
    editor_->paintNumbers(event);
}
CodeEditor::CodeEditor(QWidget *parent)
    : QPlainTextEdit(parent), numbers_(new LineNumberArea(this)),
      highlighter_(new CppSyntaxHighlighter(document())) {
    setLineWrapMode(QPlainTextEdit::NoWrap);
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateMargins(); });
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &rect, int dy) {
        if (dy)
            numbers_->scroll(0, dy);
        else
            numbers_->update(0, rect.y(), numbers_->width(), rect.height());
        if (rect.contains(viewport()->rect()))
            updateMargins();
    });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] { highlightCurrentLine(); });
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this] { applyTheme(); });
    applyTheme();
}
int CodeEditor::numberAreaWidth() const {
    const int digits = qMax(2, QString::number(qMax(1, blockCount())).size());
    return 18 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits;
}
void CodeEditor::updateMargins() {
    setViewportMargins(numberAreaWidth(), 0, 0, 0);
}
void CodeEditor::highlightCurrentLine() {
    QTextEdit::ExtraSelection selection;
    selection.format.setBackground(ThemeManager::color(ThemeRole::EditorCurrentLine));
    selection.format.setProperty(QTextFormat::FullWidthSelection, true);
    selection.cursor = textCursor();
    selection.cursor.clearSelection();
    setExtraSelections({selection});
    numbers_->update();
}
void CodeEditor::applyTheme() {
    const QFont mono = ThemeManager::monoFont();
    setFont(mono);
    numbers_->setFont(mono);
    setTabStopDistance(fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 4);
    updateMargins();
    const QRect r = contentsRect();
    numbers_->setGeometry(r.left(), r.top(), numberAreaWidth(), r.height());
    highlightCurrentLine();
    if (highlighter_)
        highlighter_->updateTheme();
    numbers_->update();
    viewport()->update();
}
void CodeEditor::resizeEvent(QResizeEvent *e) {
    QPlainTextEdit::resizeEvent(e);
    const QRect r = contentsRect();
    numbers_->setGeometry(r.left(), r.top(), numberAreaWidth(), r.height());
}
void CodeEditor::paintNumbers(QPaintEvent *event) {
    QPainter p(numbers_);
    p.fillRect(event->rect(), ThemeManager::color(ThemeRole::EditorGutter));
    p.setPen(ThemeManager::color(ThemeRole::Border));
    p.drawLine(numbers_->width() - 1, event->rect().top(), numbers_->width() - 1, event->rect().bottom());
    const QColor normalColor = ThemeManager::color(ThemeRole::EditorGutterText);
    const QColor activeColor = ThemeManager::color(ThemeRole::TextPrimary);
    const int currentBlock = textCursor().blockNumber();
    QTextBlock block = firstVisibleBlock();
    int number = block.blockNumber();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    while (block.isValid() && top <= event->rect().bottom()) {
        const int height = qRound(blockBoundingRect(block).height());
        if (block.isVisible() && top + height >= event->rect().top()) {
            p.setPen(number == currentBlock ? activeColor : normalColor);
            p.drawText(0, top, numbers_->width() - 8, fontMetrics().height(), Qt::AlignRight | Qt::AlignVCenter,
                       QString::number(number + 1));
        }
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
    rebuildRules();
}
void CppSyntaxHighlighter::updateTheme() {
    rebuildRules();
    rehighlight();
}
void CppSyntaxHighlighter::rebuildRules() {
    rules_.clear();
    auto add = [this](const QString &pattern, ThemeRole role, bool bold = false) {
        QTextCharFormat f;
        f.setForeground(ThemeManager::color(role));
        if (bold)
            f.setFontWeight(QFont::DemiBold);
        rules_.append({QRegularExpression(pattern), f});
    };
    add("\\b(auto|bool|break|case|catch|char|class|concept|const|constexpr|continue|default|delete|do|double|"
        "else|enum|false|float|for|if|int|long|namespace|new|nullptr|private|public|requires|return|short|"
        "sizeof|static|struct|switch|template|this|throw|true|try|typename|unsigned|using|virtual|void|while|"
        "__global__|__device__|__host__|__shared__)\\b",
        ThemeRole::EditorKeyword, true);
    add("\\b(std|QString|vector|string|size_t|int32_t|int64_t|uint32_t|uint64_t|dim3|threadIdx|blockIdx|"
        "blockDim|gridDim)\\b",
        ThemeRole::EditorType);
    add("\\b(?:0[xX][0-9a-fA-F]+|[0-9]+(?:\\.[0-9]+)?[fFuUlL]*)\\b", ThemeRole::EditorNumber);
    add("^\\s*#\\s*\\w+.*", ThemeRole::EditorPreprocessor);
    add("\"(?:[^\"\\\\]|\\\\.)*\"|'(?:[^'\\\\]|\\\\.)*'", ThemeRole::EditorString);
    comment_.setForeground(ThemeManager::color(ThemeRole::EditorComment));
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
