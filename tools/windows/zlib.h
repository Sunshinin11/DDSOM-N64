/* O gerador ja entrega os arquivos soltos (o Python abre o zip): aqui so existe para compilar machine/romset.cpp */
#pragma once
#include <string.h>
typedef struct { const unsigned char *next_in; unsigned avail_in; unsigned long total_in; unsigned char *next_out; unsigned avail_out; unsigned long total_out; const char *msg; void *state, *zalloc, *zfree, *opaque; int data_type; } z_stream;
typedef unsigned char Bytef; typedef unsigned int uInt; typedef unsigned long uLong;
enum { Z_OK = 0, Z_STREAM_END = 1, Z_FINISH = 4, Z_DATA_ERROR = -3 };
#define MAX_WBITS 15
#define Z_NULL 0
static inline int inflateInit2(z_stream *, int) { return Z_DATA_ERROR; } static inline int inflate(z_stream *, int) { return Z_DATA_ERROR; } static inline int inflateEnd(z_stream *) { return Z_OK; }
static inline uLong crc32(uLong c, const Bytef *p, uInt n) { c = ~c & 0xffffffffu; while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & -(c & 1)); } return ~c & 0xffffffffu; }
