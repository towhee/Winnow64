#include "Utilities/inference/cliptokenizer.h"

#include <QFile>
#include <QRegularExpression>
#include <algorithm>
#include <climits>

/* GPT-2's bytes_to_unicode: the printable Latin-1 bytes stand for themselves, the rest
   are moved up past 255 in order. `order` is the dict's order -- the printable bytes
   first, then the others -- which is the order the vocabulary's first 256 ids follow
   (not byte order: "2" is id 17). */
static void byteChars(QString out[256], int order[256])
{
    bool printable[256] = {};
    for (int b = '!'; b <= '~'; ++b) printable[b] = true;
    for (int b = 0xA1; b <= 0xAC; ++b) printable[b] = true;
    for (int b = 0xAE; b <= 0xFF; ++b) printable[b] = true;
    int n = 0, k = 0;
    for (int b = 0; b < 256; ++b) {
        out[b] = QString(QChar(printable[b] ? b : 256 + n++));
        if (printable[b]) order[k++] = b;
    }
    for (int b = 0; b < 256; ++b)
        if (!printable[b]) order[k++] = b;
}

bool ClipTokenizer::load(const QString &mergesPath, QString *error)
{
    QFile f(mergesPath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    return loadMerges(f.readAll(), error);
}

bool ClipTokenizer::loadMerges(const QByteArray &text, QString *error)
{
    encoder.clear();
    ranks.clear();
    cache.clear();
    int order[256];
    byteChars(byteChar, order);

    const QStringList lines = QString::fromUtf8(text).split('\n');
    QStringList merges;
    for (int i = 1; i < lines.size(); ++i) {           // line 0 is "#version: ..."
        const QString l = lines.at(i).trimmed();
        if (!l.isEmpty()) merges << l;
    }
    /* simple_tokenizer.py keeps 49152 - 256 - 2 merges. */
    constexpr int kMerges = 48894;
    if (merges.size() < kMerges) {
        if (error) *error = QString("%1 merges, expected %2").arg(merges.size()).arg(kMerges);
        return false;
    }
    merges = merges.mid(0, kMerges);

    int id = 0;
    for (int k = 0; k < 256; ++k) encoder.insert(byteChar[order[k]], id++);
    for (int k = 0; k < 256; ++k) encoder.insert(byteChar[order[k]] + "</w>", id++);
    for (int r = 0; r < merges.size(); ++r) {
        const QString &m = merges.at(r);
        const int sp = m.indexOf(' ');
        if (sp <= 0) {
            if (error) *error = QString("merge %1 is not a pair: %2").arg(r).arg(m);
            encoder.clear();
            ranks.clear();
            return false;
        }
        ranks.insert(m, r);
        encoder.insert(m.left(sp) + m.mid(sp + 1), id++);
    }
    encoder.insert("<|startoftext|>", id++);
    encoder.insert("<|endoftext|>", id++);
    return true;
}

QString ClipTokenizer::clean(const QString &text)
{
    static const QRegularExpression space("\\s+");
    return text.normalized(QString::NormalizationForm_C).replace(space, " ")
               .trimmed().toLower();
}

QStringList ClipTokenizer::bpe(const QString &piece) const
{
    if (const auto it = cache.constFind(piece); it != cache.constEnd()) return *it;

    /* The piece as symbols: one per character (a surrogate pair is one), the last with
       "</w>". */
    QStringList word;
    for (int i = 0; i < piece.size(); ++i) {
        const int n = (piece.at(i).isHighSurrogate() && i + 1 < piece.size()) ? 2 : 1;
        word << piece.mid(i, n);
        i += n - 1;
    }
    if (word.isEmpty()) return word;
    word.last() += "</w>";

    while (word.size() > 1) {
        int best = INT_MAX, at = -1;
        for (int i = 0; i + 1 < word.size(); ++i) {
            const auto r = ranks.constFind(word.at(i) + ' ' + word.at(i + 1));
            if (r != ranks.constEnd() && *r < best) { best = *r; at = i; }
        }
        if (at < 0) break;
        /* Merge every occurrence of the best pair, left to right. */
        const QString a = word.at(at), b = word.at(at + 1);
        QStringList next;
        for (int i = 0; i < word.size(); ++i) {
            if (i + 1 < word.size() && word.at(i) == a && word.at(i + 1) == b) {
                next << a + b;
                ++i;
            }
            else next << word.at(i);
        }
        word = next;
    }
    cache.insert(piece, word);
    return word;
}

std::vector<int64_t> ClipTokenizer::tokens(const QString &text) const
{
    std::vector<int64_t> out;
    if (!isLoaded()) return out;
    static const QRegularExpression pat(
        "<\\|startoftext\\|>|<\\|endoftext\\|>|'s|'t|'re|'ve|'m|'ll|'d"
        "|[\\p{L}]+|[\\p{N}]|[^\\s\\p{L}\\p{N}]+",
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    auto it = pat.globalMatch(clean(text));
    while (it.hasNext()) {
        const QByteArray bytes = it.next().captured(0).toUtf8();
        QString piece;
        for (const char c : bytes) piece += byteChar[uchar(c)];
        for (const QString &sym : bpe(piece)) {
            const auto e = encoder.constFind(sym);
            if (e != encoder.constEnd()) out.push_back(*e);
        }
    }
    return out;
}

std::vector<int64_t> ClipTokenizer::encode(const QString &text, int context, bool *truncated) const
{
    std::vector<int64_t> t = tokens(text);
    const size_t room = context > 2 ? size_t(context - 2) : 0;
    if (truncated) *truncated = t.size() > room;
    if (t.size() > room) t.resize(room);
    std::vector<int64_t> out(size_t(std::max(context, 0)), 0);
    if (context < 2) return out;
    out[0] = kStart;
    for (size_t i = 0; i < t.size(); ++i) out[i + 1] = t[i];
    out[t.size() + 1] = kEnd;
    return out;
}
