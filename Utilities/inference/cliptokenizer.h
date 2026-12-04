#ifndef CLIPTOKENIZER_H
#define CLIPTOKENIZER_H

#include <QHash>
#include <QString>
#include <QStringList>
#include <cstdint>
#include <vector>

/*
    CLIP's byte-pair tokenizer (OpenAI's simple_tokenizer.py, MIT), the one SAM 3's
    language encoder was trained with: the text is NFC-normalized, its runs of white space
    made one space, trimmed and lowercased; split by CLIP's pattern (contractions, letter
    runs, single digits, runs of anything else); each piece's UTF-8 bytes mapped to
    GPT-2's printable stand-ins, "</w>" put on the last, and merged by rank.

    The vocabulary is built from the merge list alone, as simple_tokenizer.py builds it:
    the 256 byte symbols, the same with "</w>", one entry per merge, then
    <|startoftext|> 49406 and <|endoftext|> 49407 -- 49408 in all. The merge list is
    merges.txt from openai/clip-vit-base-patch32 (a "#version" line, then 48894 lines of
    "a b"). Checked against Hugging Face's CLIP tokenizer (tst_cliptokenizer).

    ftfy's text repair, which simple_tokenizer.py runs first, is not ported: it mends
    mojibake that typed text does not have.
*/
class ClipTokenizer
{
public:
    static constexpr int64_t kStart = 49406, kEnd = 49407;

    bool load(const QString &mergesPath, QString *error = nullptr);
    bool loadMerges(const QByteArray &text, QString *error = nullptr);
    bool isLoaded() const { return !encoder.isEmpty(); }

    /* The text's tokens, without the start and end tokens. */
    std::vector<int64_t> tokens(const QString &text) const;

    /* The model's input: start, the tokens, end, then 0 to `context`. Tokens past
       context - 2 are dropped (truncated set true), and the last kept is followed by the
       end token, as SAM 3's own tokenizer does. */
    std::vector<int64_t> encode(const QString &text, int context, bool *truncated = nullptr) const;

    /* The text as the tokenizer sees it (NFC, one space, trimmed, lowercased). */
    static QString clean(const QString &text);

private:
    QStringList bpe(const QString &piece) const;

    QHash<QString, int> encoder;            // symbol -> id
    QHash<QString, int> ranks;              // "a b" -> merge rank
    QString byteChar[256];                  // GPT-2's printable stand-in for each byte
    mutable QHash<QString, QStringList> cache;
};

#endif // CLIPTOKENIZER_H
