/*
 * signature.h: recognizes a filesystem by the bytes at fixed positions.
 *
 * The text has one or more alternatives, separated by spaces. An alternative
 * has one or more conditions with a "+" in between, all must be true:
 *
 *   position:bytes     the volume has these bytes at this position
 *   position!bytes     the volume does not have them
 *
 * The position is decimal, from the start of the volume. The bytes are
 * hexadecimal, in the order on the disk. For example HFS, but not HFS+ in an
 * HFS wrapper:
 *
 *   1024:4244+1148!482B+1148!4858
 */

#ifndef _SIGNATURE_H_
#define _SIGNATURE_H_

#include <stddef.h>
#include <wchar.h>

#define SIGNATURE_AREA      0x100000    /* only the first MB can be used */
#define SIGNATURE_BLOCK     4096        /* alignment and size of all reads */
#define SIGNATURE_MINIMUM   4           /* bytes in each alternative */

/*
 * Reads SIGNATURE_BLOCK bytes. Returns 0, or an error code. What is after the
 * end of the volume must be set to zero.
 */
typedef unsigned long (*SIGNATURE_READ)(void *Context, unsigned long Position,
                                        unsigned char *Buffer);

typedef struct _SIGNATURE_VOLUME {
    SIGNATURE_READ  Read;
    void            *Context;
    unsigned char   *Buffer;            /* SIGNATURE_BLOCK bytes, aligned */
    unsigned long   Position;           /* of the block in Buffer */
    int             Valid;              /* Buffer has been read */
    unsigned long   Error;              /* from Read */
} SIGNATURE_VOLUME;

/* 1 if the text can be used, 0 if there is a mistake in it */
int SignatureValid(const wchar_t *Text);

/* 1 if an alternative is true, 0 if none is, -1 on an error in Volume->Error */
int SignatureMatch(SIGNATURE_VOLUME *Volume, const wchar_t *Text);

/*
 * The name of a filesystem or an encryption that belongs to someone else, or
 * NULL. The old signature of another filesystem can still be on such a volume.
 */
const char *SignatureForeign(SIGNATURE_VOLUME *Volume);

#endif /* _SIGNATURE_H_ */
