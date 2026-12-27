/*
 * signature.c: recognizes a filesystem by the bytes at fixed positions, see
 * signature.h. This has nothing from Windows in it.
 */

#include "signature.h"

static int Digit(wchar_t c)
{
    if (c >= L'0' && c <= L'9') {
        return c - L'0';
    }
    if (c >= L'A' && c <= L'F') {
        return c - L'A' + 10;
    }
    if (c >= L'a' && c <= L'f') {
        return c - L'a' + 10;
    }
    return -1;
}

/* the byte at a position, -1 on an error */
static int GetByte(SIGNATURE_VOLUME *Volume, unsigned long Position)
{
    unsigned long Block = Position - Position % SIGNATURE_BLOCK;

    if (!Volume->Valid || Volume->Position != Block) {
        Volume->Valid = 0;
        Volume->Error = Volume->Read(Volume->Context, Block, Volume->Buffer);
        if (Volume->Error) {
            return -1;
        }
        Volume->Position = Block;
        Volume->Valid = 1;
    }
    return Volume->Buffer[Position % SIGNATURE_BLOCK];
}

/*
 * One condition. Text is moved to its end. Result is not changed if the
 * condition is true, and set to 0 or -1 otherwise. Volume can be NULL to look
 * only at the text. Returns the number of bytes, 0 if the text is wrong.
 */
static unsigned long Condition(SIGNATURE_VOLUME *Volume, const wchar_t **Text,
                               int *Result, int *Positive)
{
    const wchar_t   *p = *Text;
    unsigned long   Position = 0, Count = 0;
    int             Equal = 1, Failed = 0, Not;

    if (*p < L'0' || *p > L'9') {
        return 0;
    }
    for (; *p >= L'0' && *p <= L'9'; p++) {
        Position = Position * 10 + (unsigned long)(*p - L'0');
        if (Position >= SIGNATURE_AREA) {
            return 0;
        }
    }
    if (*p != L':' && *p != L'!') {
        return 0;
    }
    Not = *p++ == L'!';

    while (Digit(p[0]) >= 0) {
        int Value;

        if (Digit(p[1]) < 0 || Position + Count >= SIGNATURE_AREA) {
            return 0;
        }
        if (Volume && *Result == 1 && Equal && !Failed) {
            Value = GetByte(Volume, Position + Count);
            if (Value < 0) {
                Failed = 1;
            } else if (Value != Digit(p[0]) * 16 + Digit(p[1])) {
                Equal = 0;
            }
        }
        Count++;
        p += 2;
    }

    if (Failed) {
        *Result = -1;
    } else if (*Result == 1 && Equal == Not) {
        *Result = 0;
    }
    if (!Not) {
        *Positive = 1;
    }
    *Text = p;
    return Count;
}

/* like SignatureMatch, but returns -2 if the text is wrong */
static int Parse(SIGNATURE_VOLUME *Volume, const wchar_t *Text)
{
    int Found = 0, Alternatives = 0;

    for (;;) {
        unsigned long   Total = 0, Count;
        int             Result = 1, Positive = 0;

        while (*Text == L' ') {
            Text++;
        }
        if (*Text == 0) {
            return Alternatives ? Found : -2;
        }

        for (;;) {
            Count = Condition(Volume, &Text, &Result, &Positive);
            if (Count == 0) {
                return -2;
            }
            Total += Count;
            if (*Text != L'+') {
                break;
            }
            Text++;
        }
        if ((*Text != 0 && *Text != L' ') || !Positive ||
            Total < SIGNATURE_MINIMUM) {
            return -2;
        }
        Alternatives++;

        /* look at the rest of the text too, it can have a mistake */
        if (Volume && Result && Found == 0) {
            Found = Result;
            Volume = NULL;
        }
    }
}

int SignatureValid(const wchar_t *Text)
{
    return Parse(NULL, Text) != -2;
}

int SignatureMatch(SIGNATURE_VOLUME *Volume, const wchar_t *Text)
{
    int Result = Parse(Volume, Text);

    return Result == -2 ? 0 : Result;
}

const char *SignatureForeign(SIGNATURE_VOLUME *Volume)
{
    static const struct {
        const char      *Name;
        const wchar_t   *Text;
    } List[] = {
        {"LUKS",        L"0:4C554B53BABE"},
        {"BitLocker",   L"3:2D4656452D46532D"},
        {"NTFS",        L"3:4E54465320202020"},
        {"exFAT",       L"3:4558464154202020"},
        {"FAT32",       L"82:4641543332202020"}
    };
    size_t i;

    for (i = 0; i < sizeof(List) / sizeof(List[0]); i++) {
        if (SignatureMatch(Volume, List[i].Text) == 1) {
            return List[i].Name;
        }
    }
    return NULL;
}
