#include "CudaCpuTranslator.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>

namespace pl {
namespace {
// Маска оставляет позиции токенов неизменными и исключает комментарии и литералы.
QString codeMask(const QString &source, QString &error) {
    QString code = source;
    for (qsizetype position = 0; position < source.size();) {
        const auto begin = position;
        const auto current = source[position++];
        const auto next = position < source.size() ? source[position] : QChar{};
        if (current == '/' && next == '/') {
            const auto end = source.indexOf('\n', position);
            position = end < 0 ? source.size() : end;
        } else if (current == '/' && next == '*') {
            const auto end = source.indexOf("*/", position + 1);
            if (end < 0) {
                error = QStringLiteral("Незакрытый комментарий.");
                return {};
            }
            position = end + 2;
        } else if (current == 'R' && next == '"') {
            error = QStringLiteral("Сырые строковые литералы не входят в поддерживаемое подмножество.");
            return {};
        } else if (current == '"' || current == '\'') {
            bool closed = false;
            while (position < source.size() && source[position] != '\n') {
                const auto character = source[position++];
                if (character == current) {
                    closed = true;
                    break;
                }
                if (character == '\\' && position < source.size())
                    ++position;
            }
            if (!closed) {
                error = QStringLiteral("Незакрытый литерал.");
                return {};
            }
        } else {
            continue;
        }
        for (auto index = begin; index < position; ++index)
            if (code[index] != '\n')
                code[index] = ' ';
    }
    return code;
}

qsizetype matchingDelimiter(QStringView code, qsizetype begin, QChar open, QChar close) {
    int depth = 0;
    for (auto index = begin; index < code.size(); ++index) {
        if (code[index] == open)
            ++depth;
        else if (code[index] == close && --depth == 0)
            return index;
    }
    return -1;
}

qsizetype topLevelComma(QStringView config) {
    int parentheses = 0, brackets = 0, braces = 0;
    qsizetype comma = -1;
    for (qsizetype index = 0; index < config.size(); ++index) {
        switch (config[index].unicode()) {
        case '(':
            ++parentheses;
            break;
        case ')':
            --parentheses;
            break;
        case '[':
            ++brackets;
            break;
        case ']':
            --brackets;
            break;
        case '{':
            ++braces;
            break;
        case '}':
            --braces;
            break;
        case ',':
            if (!parentheses && !brackets && !braces) {
                if (comma >= 0)
                    return -1;
                comma = index;
            }
            break;
        }
        if (parentheses < 0 || brackets < 0 || braces < 0)
            return -1;
    }
    return parentheses || brackets || braces ? -1 : comma;
}

bool isIdentifier(QChar character) {
    return character.isLetterOrNumber() || character == '_';
}
} // namespace

QString CudaCpuTranslator::version() const {
    return QStringLiteral("1.0");
}
bool writeCudaTranslation(const QString &directory, const QString &filename, const QString &source,
                          QString &error) {
    const QDir output(directory);
    const auto generated = output.filePath(filename);
    const auto runtime = output.filePath("parallellab_cuda_cpu.h");
    if (QFileInfo::exists(generated) || QFileInfo::exists(runtime)) {
        error = QStringLiteral("Путь сгенерированного файла уже занят исходником.");
        return false;
    }
    QFile header(":/cuda-cpu/parallellab_cuda_cpu.h");
    if (!header.open(QIODevice::ReadOnly)) {
        error = QStringLiteral("Заголовок CPU-транслятора недоступен.");
        return false;
    }
    const auto write = [&error](const QString &path, const QByteArray &bytes) {
        QSaveFile file(path);
        if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit())
            return true;
        error = QStringLiteral("Не удалось сохранить C++17: %1").arg(file.errorString());
        return false;
    };
    return write(generated, source.toUtf8()) && write(runtime, header.readAll());
}

CudaTranslation CudaCpuTranslator::translate(const QString &input,
                                             const std::optional<CudaLaunchDimensions> &launch) const {
    auto fail = [](const QString &error) { return CudaTranslation{{}, error}; };
    if (launch && !launch->isValid())
        return fail(QStringLiteral("Проверьте допустимые размеры Grid и Block для CPU-режима."));
    const auto coordinates = [](const std::array<int, 3> &axis) {
        return QStringLiteral("%1, %2, %3").arg(axis[0]).arg(axis[1]).arg(axis[2]);
    };
    QString source = input;
    if (source.startsWith(QChar::ByteOrderMark))
        source.remove(0, 1);
    if (source.contains("\\\n") || source.contains("\\\r\n"))
        return fail(QStringLiteral("Продолжение строк обратной косой чертой не поддерживается."));

    QString error;
    QString code = codeMask(source, error);
    if (!error.isEmpty())
        return fail(error);

    static const QRegularExpression include(R"rx(^\s*#\s*include\s*[<"]([^>"]+)[>"])rx");
    for (qsizetype begin = 0; begin < code.size();) {
        const auto newline = code.indexOf('\n', begin);
        const auto end = newline < 0 ? code.size() : newline;
        if (QStringView(code).sliced(begin, end - begin).trimmed().startsWith('#')) {
            const auto match = include.match(source.mid(begin, end - begin));
            if (!match.hasMatch())
                return fail(QStringLiteral("Поддерживаются только директивы #include с именем файла."));
            const auto header = match.captured(1);
            if (header == "cuda_runtime.h" || header == "device_launch_parameters.h")
                source.replace(begin, end - begin, QString(end - begin, ' '));
            else if (header.contains("cuda", Qt::CaseInsensitive) || header == "cooperative_groups.h" ||
                     header.endsWith(".cu"))
                return fail(QStringLiteral("Заголовок CUDA не поддерживается: %1").arg(header));
            code.replace(begin, end - begin, QString(end - begin, ' '));
        }
        begin = end + 1;
    }

    static const QSet<QString> supportedApi{"cudaError_t",
                                            "cudaSuccess",
                                            "cudaErrorInvalidValue",
                                            "cudaErrorMemoryAllocation",
                                            "cudaErrorInvalidMemcpyDirection",
                                            "cudaMemcpyKind",
                                            "cudaMemcpyHostToHost",
                                            "cudaMemcpyHostToDevice",
                                            "cudaMemcpyDeviceToHost",
                                            "cudaMemcpyDeviceToDevice",
                                            "cudaMalloc",
                                            "cudaFree",
                                            "cudaMemcpy",
                                            "cudaDeviceSynchronize"};
    static const QSet<QString> atomicIntrinsics{"atomicAdd", "atomicSub", "atomicMin", "atomicMax",
                                                "atomicInc", "atomicDec", "atomicCAS", "atomicExch",
                                                "atomicAnd", "atomicOr",  "atomicXor"};
    static const QRegularExpression identifiers(R"(\b[A-Za-z_][A-Za-z_0-9]*\b)");
    static const QRegularExpression declaration(R"(__global__\s+void\s+([A-Za-z_][A-Za-z_0-9]*)\s*\()");
    QSet<QString> kernels;
    QList<QPair<qsizetype, qsizetype>> bodies;
    QList<qsizetype> qualifiers;
    auto identifiersFound = identifiers.globalMatch(code);
    while (identifiersFound.hasNext()) {
        const auto token = identifiersFound.next();
        const auto name = token.captured();
        if (name == "__global__") {
            const auto definition =
                declaration.match(code, token.capturedStart(), QRegularExpression::NormalMatch,
                                  QRegularExpression::AnchorAtOffsetMatchOption);
            if (!definition.hasMatch())
                return fail(
                    QStringLiteral("Поддерживается только объявление __global__ void с простым именем."));
            const auto end = matchingDelimiter(code, definition.capturedEnd() - 1, '(', ')');
            if (end < 0)
                return fail(QStringLiteral("Незакрытый список параметров ядра."));
            auto body = end + 1;
            while (body < code.size() && code[body].isSpace())
                ++body;
            if (body == code.size() || (code[body] != ';' && code[body] != '{'))
                return fail(QStringLiteral("Не удалось прочитать объявление ядра."));
            if (code[body] == '{') {
                const auto bodyEnd = matchingDelimiter(code, body, '{', '}');
                if (bodyEnd < 0)
                    return fail(QStringLiteral("Незакрытое тело ядра."));
                bodies.append({body, bodyEnd});
            }
            qualifiers.append(token.capturedStart());
            kernels.insert(definition.captured(1));
        } else if ((name.startsWith("__") && name != "__FILE__" && name != "__LINE__" &&
                    name != "__func__") ||
                   (name.startsWith("cuda") && !supportedApi.contains(name)) ||
                   atomicIntrinsics.contains(name)) {
            return fail(QStringLiteral("Конструкция CUDA не поддерживается: %1").arg(name));
        }
    }
    for (const auto position : qualifiers)
        source.replace(position, 10, QString(10, ' '));

    QString output = QStringLiteral("#include \"parallellab_cuda_cpu.h\"\n#line 1\n");
    qsizetype copied = 0;
    for (auto start = code.indexOf("<<<"); start >= 0; start = code.indexOf("<<<", copied)) {
        for (const auto &body : bodies)
            if (start > body.first && start < body.second)
                return fail(QStringLiteral("Запуск ядра из другого ядра не поддерживается."));
        auto nameEnd = start;
        while (nameEnd > copied && code[nameEnd - 1].isSpace())
            --nameEnd;
        auto nameStart = nameEnd;
        while (nameStart > copied && isIdentifier(code[nameStart - 1]))
            --nameStart;
        const auto name = code.mid(nameStart, nameEnd - nameStart);
        if (!kernels.contains(name) ||
            (nameStart > copied && QStringLiteral(":.>").contains(code[nameStart - 1])))
            return fail(QStringLiteral("Для запуска требуется ранее объявленное ядро с простым именем."));

        const auto configStart = start + 3;
        const auto configEnd = code.indexOf(">>>", configStart);
        if (configEnd < 0)
            return fail(QStringLiteral("Ожидается закрывающий разделитель >>>."));
        const auto comma = topLevelComma(QStringView(code).sliced(configStart, configEnd - configStart));
        if (comma < 0)
            return fail(QStringLiteral("В запуске укажите ровно два параметра: Grid и Block."));
        const auto delimiter = configStart + comma;
        if (QStringView(code).sliced(configStart, comma).trimmed().isEmpty() ||
            QStringView(code).sliced(delimiter + 1, configEnd - delimiter - 1).trimmed().isEmpty())
            return fail(QStringLiteral("Grid и Block обязательны."));
        auto open = configEnd + 3;
        while (open < code.size() && code[open].isSpace())
            ++open;
        if (open == code.size() || code[open] != '(')
            return fail(QStringLiteral("После >>> ожидается список аргументов ядра."));
        const auto close = matchingDelimiter(code, open, '(', ')');
        if (close < 0)
            return fail(QStringLiteral("Незакрытый список аргументов ядра."));
        if (const auto nested = code.indexOf("<<<", configStart); nested >= 0 && nested < close)
            return fail(QStringLiteral("Вложенный запуск ядра не поддерживается."));

        // Схема вызова перенесена из прототипа автора: launchKernel(kernel, dim3(grid), dim3(block), ...).
        const auto grid = launch ? coordinates(launch->grid) : source.mid(configStart, comma).trimmed();
        const auto block = launch ? coordinates(launch->block)
                                  : source.mid(delimiter + 1, configEnd - delimiter - 1).trimmed();
        const auto args = source.mid(open + 1, close - open - 1).trimmed();
        const auto rewritten = QStringLiteral("launchKernel(%1, dim3(%2), dim3(%3)%4)")
                                   .arg(name, grid, block, args.isEmpty() ? QString{} : ", " + args);
        output += source.mid(copied, nameStart - copied);
        output += rewritten;
        const auto lineDifference =
            source.mid(nameStart, close - nameStart + 1).count('\n') - rewritten.count('\n');
        if (lineDifference > 0)
            output += QString(lineDifference, '\n');
        copied = close + 1;
    }
    if (copied == 0)
        return fail(QStringLiteral("Добавьте вызов ядра в форме kernel<<<grid, block>>>(...)."));
    output += source.mid(copied);
    return {output, {}};
}
} // namespace pl
