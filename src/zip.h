#pragma once
#if defined(SKINPACK_HOST_TEST) || defined(SONGPACK_HOST_TEST)
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#else
#include "platform.h"
#endif

struct ZipEntry {
    const char* name;
    uint32_t nameLen;
    uint32_t method, csize, usize, crc, localOffset;
    bool utf8;
};
struct ZipArchive { const uint8_t* data; uint32_t size; ZipEntry* entries; int count; };
// Errors start with "not zip:", "corrupt:", "unsupported:", "too big:" or "no memory:".
bool zipOpen(const uint8_t* data, uint32_t size, ZipArchive* z, char* err, int cap);
bool zipExtract(const ZipArchive* z, int index, uint8_t** out, uint32_t* outSize, char* err, int cap);
void zipClose(ZipArchive* z);
