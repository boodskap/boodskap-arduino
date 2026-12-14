// SPDX-License-Identifier: Apache-2.0
// Boodskap for Arduino: is a new program really from this Space? Everything a board needs to answer
// that before it writes one byte: reading the "update" command, SHA-256, SHA-512 and checking an
// Ed25519 signature (RFC 8032; checking only: a board never signs and holds no secret key).
//
// It touches no network and nothing of a board, so it is tested on a computer as it is (test/host).
// The arithmetic follows TweetNaCl (public domain), written out here so that no library is needed.
//
// Apache-2.0.
#pragma once
#include <Arduino.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// The tables below stay in the board's flash where the board can read them from there.
#ifdef pgm_read_dword
#define BOODSKAP_FLASH PROGMEM
#define BOODSKAP_FLASH_32(table, i) ((uint32_t)pgm_read_dword(&(table)[i]))
#define BOODSKAP_FLASH_COPY(to, from, size) memcpy_P(to, from, size)
#else
#define BOODSKAP_FLASH
#define BOODSKAP_FLASH_32(table, i) ((table)[i])
#define BOODSKAP_FLASH_COPY(to, from, size) memcpy(to, from, size)
#endif

// Checking a signature takes a board a moment (ESP8266: seconds). This is called now and then
// meanwhile, so the board's watchdog is fed. Boodskap.h makes it yield().
#ifndef BOODSKAP_BREATHE
#define BOODSKAP_BREATHE()
#endif

// ---------- SHA-256 (FIPS 180-4), a piece at a time ----------

static const uint32_t BOODSKAP_K256[64] BOODSKAP_FLASH = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

struct BoodskapSha256 {
  BoodskapSha256() { begin(); }
  void begin() {
    static const uint32_t start[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(_h, start, sizeof _h);
    _fill = 0;
    _length = 0;
  }
  void update(const uint8_t* data, size_t size) {
    _length += size;
    for (size_t i = 0; i < size; i++) {
      _block[_fill++] = data[i];
      if (_fill == 64) {
        step();
        _fill = 0;
      }
    }
  }
  // The 32 bytes. Call begin() before using it again.
  void finish(uint8_t out[32]) {
    uint64_t bits = _length * 8;
    uint8_t end = 0x80;
    update(&end, 1);
    end = 0;
    while (_fill != 56) update(&end, 1);
    uint8_t size[8];
    for (int i = 0; i < 8; i++) size[i] = (uint8_t)(bits >> (56 - 8 * i));
    update(size, 8);
    for (int i = 0; i < 8; i++) {
      out[4 * i] = (uint8_t)(_h[i] >> 24);
      out[4 * i + 1] = (uint8_t)(_h[i] >> 16);
      out[4 * i + 2] = (uint8_t)(_h[i] >> 8);
      out[4 * i + 3] = (uint8_t)_h[i];
    }
  }

 private:
  static uint32_t turn(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
  void step() {
    uint32_t w[16];
    uint32_t v[8];
    memcpy(v, _h, sizeof v);
    for (int i = 0; i < 64; i++) {
      uint32_t word;
      if (i < 16) {
        word = ((uint32_t)_block[4 * i] << 24) | ((uint32_t)_block[4 * i + 1] << 16) | ((uint32_t)_block[4 * i + 2] << 8) | _block[4 * i + 3];
      } else {
        // Only the last 16 words are ever needed, so only 16 are kept.
        uint32_t a = w[(i + 1) & 15], b = w[(i + 14) & 15];
        word = w[i & 15] + (turn(a, 7) ^ turn(a, 18) ^ (a >> 3)) + w[(i + 9) & 15] + (turn(b, 17) ^ turn(b, 19) ^ (b >> 10));
      }
      w[i & 15] = word;
      uint32_t t1 = v[7] + (turn(v[4], 6) ^ turn(v[4], 11) ^ turn(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + BOODSKAP_FLASH_32(BOODSKAP_K256, i) + word;
      uint32_t t2 = (turn(v[0], 2) ^ turn(v[0], 13) ^ turn(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
      for (int j = 7; j > 0; j--) v[j] = v[j - 1];
      v[4] += t1;
      v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) _h[i] += v[i];
  }

  uint32_t _h[8];
  uint8_t _block[64];
  uint32_t _fill;
  uint64_t _length;
};

// ---------- SHA-512 (FIPS 180-4), a piece at a time. Ed25519 is built on it. ----------

static const uint64_t BOODSKAP_K512[80] BOODSKAP_FLASH = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
    0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL,
};

struct BoodskapSha512 {
  BoodskapSha512() { begin(); }
  void begin() {
    static const uint64_t start[8] = {0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
                                      0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL};
    memcpy(_h, start, sizeof _h);
    _fill = 0;
    _length = 0;
  }
  void update(const uint8_t* data, size_t size) {
    _length += size;
    for (size_t i = 0; i < size; i++) {
      _block[_fill++] = data[i];
      if (_fill == 128) {
        step();
        _fill = 0;
      }
    }
  }
  // The 64 bytes. Call begin() before using it again.
  void finish(uint8_t out[64]) {
    uint64_t bits = _length * 8;
    uint8_t end = 0x80;
    update(&end, 1);
    end = 0;
    while (_fill != 112) update(&end, 1);
    // The size is 16 bytes; nothing here is long enough to need the first 8.
    uint8_t size[16] = {0};
    for (int i = 0; i < 8; i++) size[8 + i] = (uint8_t)(bits >> (56 - 8 * i));
    update(size, 16);
    for (int i = 0; i < 8; i++) {
      for (int j = 0; j < 8; j++) out[8 * i + j] = (uint8_t)(_h[i] >> (56 - 8 * j));
    }
  }

 private:
  static uint64_t turn(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }
  void step() {
    uint64_t w[16];
    uint64_t v[8];
    memcpy(v, _h, sizeof v);
    for (int i = 0; i < 80; i++) {
      uint64_t word = 0;
      if (i < 16) {
        for (int j = 0; j < 8; j++) word = (word << 8) | _block[8 * i + j];
      } else {
        uint64_t a = w[(i + 1) & 15], b = w[(i + 14) & 15];
        word = w[i & 15] + (turn(a, 1) ^ turn(a, 8) ^ (a >> 7)) + w[(i + 9) & 15] + (turn(b, 19) ^ turn(b, 61) ^ (b >> 6));
      }
      w[i & 15] = word;
      uint64_t k;
      BOODSKAP_FLASH_COPY(&k, &BOODSKAP_K512[i], sizeof k);
      uint64_t t1 = v[7] + (turn(v[4], 14) ^ turn(v[4], 18) ^ turn(v[4], 41)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k + word;
      uint64_t t2 = (turn(v[0], 28) ^ turn(v[0], 34) ^ turn(v[0], 39)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
      for (int j = 7; j > 0; j--) v[j] = v[j - 1];
      v[4] += t1;
      v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) _h[i] += v[i];
  }

  uint64_t _h[8];
  uint8_t _block[128];
  uint32_t _fill;
  uint64_t _length;
};

// ---------- Ed25519: is this signature by the holder of this public key? ----------
// Numbers modulo 2^255 - 19 are 16 limbs of 16 bits, each in a 64-bit place (as in TweetNaCl).
// Nothing here is secret, so nothing needs to take the same time whatever the numbers are.

namespace boodskap_ed25519 {
typedef int64_t Gf[16];

// d, 2d, the base point's x and y, and the square root of -1: 16 limbs each, lowest first.
static const uint16_t NUMBERS[5][16] BOODSKAP_FLASH = {
    {0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070, 0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203},
    {0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0, 0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406},
    {0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c, 0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169},
    {0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666},
    {0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43, 0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83},
};
enum { NUMBER_D = 0, NUMBER_D2 = 1, NUMBER_X = 2, NUMBER_Y = 3, NUMBER_I = 4 };
// The order of the group, lowest byte first.
static const uint8_t ORDER[32] BOODSKAP_FLASH = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
                                                 0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0x10};

// What the checking works in. About 3 KB: taken from the heap for the moment it is needed, because a
// board's stack is smaller than that.
struct Work {
  Gf p[4], q[4], b[4];  // three points
  Gf t[9];              // numbers in the making
  Gf fixed;             // one of NUMBERS, unpacked
  int64_t x[64];
  uint8_t order[32];
};

inline void number(Gf out, int which) {
  uint16_t limbs[16];
  BOODSKAP_FLASH_COPY(limbs, NUMBERS[which], sizeof limbs);
  for (int i = 0; i < 16; i++) out[i] = limbs[i];
}
inline void set(Gf out, const Gf in) {
  for (int i = 0; i < 16; i++) out[i] = in[i];
}
inline void small(Gf out, int64_t value) {
  for (int i = 0; i < 16; i++) out[i] = 0;
  out[0] = value;
}
inline void carry(Gf o) {
  for (int i = 0; i < 16; i++) {
    o[i] += (int64_t)1 << 16;
    int64_t c = o[i] >> 16;
    o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
    o[i] -= c * 65536;
  }
}
// Swaps p and q when b is 1.
inline void swap(Gf p, Gf q, int b) {
  int64_t mask = ~((int64_t)b - 1);
  for (int i = 0; i < 16; i++) {
    int64_t t = mask & (p[i] ^ q[i]);
    p[i] ^= t;
    q[i] ^= t;
  }
}
inline void pack(uint8_t out[32], const Gf n) {
  Gf m, t;
  set(t, n);
  carry(t);
  carry(t);
  carry(t);
  for (int j = 0; j < 2; j++) {
    m[0] = t[0] - 0xffed;
    for (int i = 1; i < 15; i++) {
      m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
      m[i - 1] &= 0xffff;
    }
    m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
    int b = (int)((m[15] >> 16) & 1);
    m[14] &= 0xffff;
    swap(t, m, 1 - b);
  }
  for (int i = 0; i < 16; i++) {
    out[2 * i] = (uint8_t)(t[i] & 0xff);
    out[2 * i + 1] = (uint8_t)(t[i] >> 8);
  }
}
inline bool same(const Gf a, const Gf b) {
  uint8_t c[32], d[32];
  pack(c, a);
  pack(d, b);
  return memcmp(c, d, 32) == 0;
}
inline int odd(const Gf a) {
  uint8_t d[32];
  pack(d, a);
  return d[0] & 1;
}
inline void unpack(Gf out, const uint8_t in[32]) {
  for (int i = 0; i < 16; i++) out[i] = in[2 * i] + ((int64_t)in[2 * i + 1] << 8);
  out[15] &= 0x7fff;
}
inline void plus(Gf o, const Gf a, const Gf b) {
  for (int i = 0; i < 16; i++) o[i] = a[i] + b[i];
}
inline void minus(Gf o, const Gf a, const Gf b) {
  for (int i = 0; i < 16; i++) o[i] = a[i] - b[i];
}
inline void times(Gf o, const Gf a, const Gf b) {
  int64_t t[31];
  for (int i = 0; i < 31; i++) t[i] = 0;
  for (int i = 0; i < 16; i++) {
    for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
  }
  for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
  for (int i = 0; i < 16; i++) o[i] = t[i];
  carry(o);
  carry(o);
}
// in to the power 2^255 - 21 (one over it) when `inverse`, else to the power 2^252 - 3 (for square roots).
inline void power(Gf out, const Gf in, bool inverse) {
  Gf c;
  set(c, in);
  for (int a = inverse ? 253 : 250; a >= 0; a--) {
    times(c, c, c);
    if (inverse ? (a != 2 && a != 4) : (a != 1)) times(c, c, in);
  }
  set(out, c);
}
// p = p + q, two points.
inline void add(Work& w, Gf p[4], Gf q[4]) {
  Gf* t = w.t;  // a b c d t e f g h
  minus(t[0], p[1], p[0]);
  minus(t[4], q[1], q[0]);
  times(t[0], t[0], t[4]);
  plus(t[1], p[0], p[1]);
  plus(t[4], q[0], q[1]);
  times(t[1], t[1], t[4]);
  times(t[2], p[3], q[3]);
  number(w.fixed, NUMBER_D2);
  times(t[2], t[2], w.fixed);
  times(t[3], p[2], q[2]);
  plus(t[3], t[3], t[3]);
  minus(t[5], t[1], t[0]);
  minus(t[6], t[3], t[2]);
  plus(t[7], t[3], t[2]);
  plus(t[8], t[1], t[0]);
  times(p[0], t[5], t[6]);
  times(p[1], t[8], t[7]);
  times(p[2], t[7], t[6]);
  times(p[3], t[5], t[8]);
}
// p = s times q. q is used up.
inline void multiply(Work& w, Gf p[4], Gf q[4], const uint8_t s[32]) {
  small(p[0], 0);
  small(p[1], 1);
  small(p[2], 1);
  small(p[3], 0);
  for (int i = 255; i >= 0; i--) {
    int b = (s[i / 8] >> (i & 7)) & 1;
    for (int j = 0; j < 4; j++) swap(p[j], q[j], b);
    add(w, q, p);
    add(w, p, p);
    for (int j = 0; j < 4; j++) swap(p[j], q[j], b);
    if ((i & 15) == 0) BOODSKAP_BREATHE();
  }
}
inline void packPoint(Work& w, uint8_t out[32], Gf p[4]) {
  power(w.t[2], p[2], true);
  times(w.t[0], p[0], w.t[2]);
  times(w.t[1], p[1], w.t[2]);
  pack(out, w.t[1]);
  out[31] ^= (uint8_t)(odd(w.t[0]) << 7);
}
// The point a public key names, with its sign turned. False when the 32 bytes name no point.
inline bool unpackTurned(Work& w, Gf r[4], const uint8_t key[32]) {
  Gf* t = w.t;  // t chk num den den2 den4 den6
  small(r[2], 1);
  unpack(r[1], key);
  times(t[2], r[1], r[1]);
  number(w.fixed, NUMBER_D);
  times(t[3], t[2], w.fixed);
  minus(t[2], t[2], r[2]);
  plus(t[3], r[2], t[3]);
  times(t[4], t[3], t[3]);
  times(t[5], t[4], t[4]);
  times(t[6], t[5], t[4]);
  times(t[0], t[6], t[2]);
  times(t[0], t[0], t[3]);
  power(t[0], t[0], false);
  times(t[0], t[0], t[2]);
  times(t[0], t[0], t[3]);
  times(t[0], t[0], t[3]);
  times(r[0], t[0], t[3]);
  times(t[1], r[0], r[0]);
  times(t[1], t[1], t[3]);
  if (!same(t[1], t[2])) {
    number(w.fixed, NUMBER_I);
    times(r[0], r[0], w.fixed);
  }
  times(t[1], r[0], r[0]);
  times(t[1], t[1], t[3]);
  if (!same(t[1], t[2])) return false;
  if (odd(r[0]) == (key[31] >> 7)) {
    small(t[0], 0);
    minus(r[0], t[0], r[0]);
  }
  times(r[3], r[0], r[1]);
  return true;
}
// A 64-byte number, made less than the group's order: the lowest 32 bytes of `r` hold it afterwards.
inline void reduce(Work& w, uint8_t r[64]) {
  int64_t* x = w.x;
  const uint8_t* order = w.order;
  for (int i = 0; i < 64; i++) x[i] = r[i];
  for (int i = 63; i >= 32; i--) {
    int64_t over = 0;
    int j;
    for (j = i - 32; j < i - 12; j++) {
      x[j] += over - 16 * x[i] * order[j - (i - 32)];
      over = (x[j] + 128) >> 8;
      x[j] -= over * 256;
    }
    x[j] += over;
    x[i] = 0;
  }
  int64_t over = 0;
  for (int j = 0; j < 32; j++) {
    x[j] += over - (x[31] >> 4) * order[j];
    over = x[j] >> 8;
    x[j] &= 255;
  }
  for (int j = 0; j < 32; j++) x[j] -= over * order[j];
  for (int i = 0; i < 32; i++) {
    x[i + 1] += x[i] >> 8;
    r[i] = (uint8_t)(x[i] & 255);
  }
}
// Is the second half of a signature a number below the group's order? RFC 8032 wants it so.
inline bool below(const uint8_t s[32], const uint8_t order[32]) {
  for (int i = 31; i >= 0; i--) {
    if (s[i] < order[i]) return true;
    if (s[i] > order[i]) return false;
  }
  return false;
}
}  // namespace boodskap_ed25519

// True when `signature` (64 bytes) is the Ed25519 signature of `message` by the holder of
// `publicKey` (32 bytes). Pure Ed25519 as in RFC 8032: no prehash, no context.
inline bool boodskapEd25519Verify(const uint8_t signature[64], const uint8_t* message, size_t length, const uint8_t publicKey[32]) {
  namespace ed = boodskap_ed25519;
  ed::Work* w = (ed::Work*)malloc(sizeof(ed::Work));
  if (!w) return false;  // no memory to check it: then it is not taken
  BOODSKAP_FLASH_COPY(w->order, ed::ORDER, 32);
  bool ok = false;
  if (ed::below(signature + 32, w->order) && ed::unpackTurned(*w, w->q, publicKey)) {
    uint8_t h[64];
    BoodskapSha512 hash;
    hash.update(signature, 32);
    hash.update(publicKey, 32);
    hash.update(message, length);
    hash.finish(h);
    ed::reduce(*w, h);
    ed::multiply(*w, w->p, w->q, h);  // h times the key's point, turned
    ed::number(w->q[0], ed::NUMBER_X);
    ed::number(w->q[1], ed::NUMBER_Y);
    ed::small(w->q[2], 1);
    ed::times(w->q[3], w->q[0], w->q[1]);
    ed::multiply(*w, w->b, w->q, signature + 32);  // s times the base point
    ed::add(*w, w->p, w->b);
    uint8_t r[32];
    ed::packPoint(*w, r, w->p);
    ok = memcmp(r, signature, 32) == 0;
  }
  free(w);
  return ok;
}

// ---------- base64 and hex ----------

// Reads base64 (the standard alphabet, with its padding) into `out`. Returns how many bytes, or -1
// when the text is not base64 or would not fit in `most`.
inline int boodskapBase64(const char* text, size_t length, uint8_t* out, size_t most) {
  if (length % 4 != 0) return -1;
  size_t count = 0;
  for (size_t i = 0; i < length; i += 4) {
    uint32_t group = 0;
    int padding = 0;
    for (int j = 0; j < 4; j++) {
      char c = text[i + j];
      int value;
      if (c >= 'A' && c <= 'Z') value = c - 'A';
      else if (c >= 'a' && c <= 'z') value = c - 'a' + 26;
      else if (c >= '0' && c <= '9') value = c - '0' + 52;
      else if (c == '+') value = 62;
      else if (c == '/') value = 63;
      else if (c == '=' && i + 4 == length && j >= 2) {
        value = 0;
        padding++;
      } else return -1;
      if (padding > 0 && c != '=') return -1;  // a letter after the padding began
      group = (group << 6) | (uint32_t)value;
    }
    for (int j = 0; j < 3 - padding; j++) {
      if (count == most) return -1;
      out[count++] = (uint8_t)(group >> (16 - 8 * j));
    }
  }
  return (int)count;
}

// A Space's public key for updates, as it is handed around: 44 signs of base64 for its 32 bytes.
inline bool boodskapUpdateKey(const char* base64, uint8_t out[32]) {
  return base64 && strlen(base64) == 44 && boodskapBase64(base64, 44, out, 32) == 32;
}

// The same key as 64 letters of hex, which is how the board's setup line carries it.
inline bool boodskapUpdateKeyHex(const char* hex, uint8_t out[32]) {
  if (!hex || strlen(hex) != 64) return false;
  for (int i = 0; i < 64; i++) {
    char c = hex[i];
    int value = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (value < 0) return false;
    if (i % 2 == 0) out[i / 2] = (uint8_t)(value << 4);
    else out[i / 2] |= (uint8_t)value;
  }
  return true;
}

// Bytes as lowercase hex.
inline String boodskapHex(const uint8_t* bytes, size_t size) {
  static const char letters[] = "0123456789abcdef";
  String out;
  out.reserve((unsigned int)(size * 2));
  for (size_t i = 0; i < size; i++) {
    out += letters[bytes[i] >> 4];
    out += letters[bytes[i] & 15];
  }
  return out;
}

// ---------- The "update" command ----------

// What an "update" command says. Its value is one line of four parts with one space between them:
//   <firmware id> <version> <sha256 of the file, 64 lowercase hex letters> <signature, base64 of 64 bytes>
struct BoodskapUpdate {
  String id;
  String version;
  String sha256;
  uint8_t signature[64];
  bool ok;
};

// May a version be called this? 1 to 24 signs: letters, digits, dot, underscore, dash.
inline bool boodskapVersionOk(const char* version) {
  if (!version) return false;
  size_t length = strlen(version);
  if (length < 1 || length > 24) return false;
  for (size_t i = 0; i < length; i++) {
    char c = version[i];
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return false;
  }
  return true;
}

// Reads a command's value. Strict: exactly four parts of exactly those shapes, or `ok` is false.
inline BoodskapUpdate readUpdate(const char* value) {
  BoodskapUpdate update;
  update.ok = false;
  memset(update.signature, 0, sizeof update.signature);
  if (!value) return update;
  const char* part[4];
  size_t size[4];
  int parts = 0;
  for (const char* at = value;;) {
    const char* end = at;
    while (*end && *end != ' ') end++;
    if (parts == 4) return update;  // a fifth part
    part[parts] = at;
    size[parts] = (size_t)(end - at);
    parts++;
    if (!*end) break;
    at = end + 1;
  }
  if (parts != 4) return update;
  // The id becomes part of an address: letters, digits, underscore and dash only, so it cannot lead anywhere else.
  if (size[0] < 1 || size[0] > 64) return update;
  for (size_t i = 0; i < size[0]; i++) {
    char c = part[0][i];
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return update;
  }
  if (size[2] != 64) return update;
  for (size_t i = 0; i < 64; i++) {
    char c = part[2][i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return update;
  }
  if (size[3] != 88 || boodskapBase64(part[3], 88, update.signature, 64) != 64) return update;
  String* into[3] = {&update.id, &update.version, &update.sha256};
  for (int n = 0; n < 3; n++) {
    into[n]->reserve((unsigned int)size[n]);
    for (size_t i = 0; i < size[n]; i++) *into[n] += part[n][i];
  }
  update.ok = boodskapVersionOk(update.version.c_str());
  return update;
}

// The text a Space's firmware key signs: four lines, each ended by a new line.
inline String updateText(const char* spaceKey, const char* version, const char* sha256) {
  String text = "boodskap-firmware-v1\n";
  text += spaceKey;
  text += '\n';
  text += version;
  text += '\n';
  text += sha256;
  text += '\n';
  return text;
}

// Did the Space with this key sign this update, for the Space `spaceKey`? Asked before anything is fetched.
inline bool updateSigned(const BoodskapUpdate& update, const char* spaceKey, const uint8_t publicKey[32]) {
  if (!update.ok || !spaceKey || !*spaceKey) return false;
  String text = updateText(spaceKey, update.version.c_str(), update.sha256.c_str());
  return boodskapEd25519Verify(update.signature, (const uint8_t*)text.c_str(), text.length(), publicKey);
}
