/* BTOS — Décompression DEFLATE (RFC 1951) écrite de zéro, avec les enveloppes zlib (RFC 1950) et gzip (RFC 1952).
 * Sert aux images PNG, et pourra servir aux réponses HTTP compressées (Content-Encoding: gzip).
 * Chaque fonction renvoie un tampon alloué (à libérer avec kfree) ou NULL ; max = taille de sortie maximale. */
#pragma once
#include <stdint.h>

uint8_t *inflate_raw(const uint8_t *in, int len, int *outlen, int max);
uint8_t *zlib_inflate(const uint8_t *in, int len, int *outlen, int max);
uint8_t *gzip_inflate(const uint8_t *in, int len, int *outlen, int max);
