// Lecteur ZIP minimal (méthodes « stocké » et « deflate »), sans dépendance. Portable (testé sous Linux).
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace gz {

struct Entry {
  std::string name;
  uint16_t method = 0;
  uint32_t crc = 0, csize = 0, usize = 0, lho = 0;
  bool dir = false;
};

// ---------- inflate (algorithme « puff » de Mark Adler) ----------
namespace detail {
struct Huff {
  short count[16];
  short symbol[320];
};
struct State {
  const uint8_t* in;
  size_t inLen, inPos = 0;
  uint32_t bitbuf = 0;
  int bitcnt = 0;
  uint8_t* out;
  size_t outLen, outPos = 0;
  bool err = false;
};
inline int bits(State& s, int need) {
  long val = s.bitbuf;
  while (s.bitcnt < need) {
    if (s.inPos >= s.inLen) {
      s.err = true;
      return 0;
    }
    val |= (long)s.in[s.inPos++] << s.bitcnt;
    s.bitcnt += 8;
  }
  s.bitbuf = (uint32_t)(val >> need);
  s.bitcnt -= need;
  return (int)(val & ((1L << need) - 1));
}
inline int decode(State& s, const Huff& h) {
  int code = 0, first = 0, index = 0;
  for (int len = 1; len <= 15; len++) {
    code |= bits(s, 1);
    if (s.err)
      return -1;
    int count = h.count[len];
    if (code - count < first)
      return h.symbol[index + (code - first)];
    index += count;
    first += count;
    first <<= 1;
    code <<= 1;
  }
  return -10;
}
inline int construct(Huff& h, const short* length, int n) {
  for (int l = 0; l <= 15; l++)
    h.count[l] = 0;
  for (int i = 0; i < n; i++)
    h.count[length[i]]++;
  if (h.count[0] == n)
    return 0;
  int left = 1;
  for (int l = 1; l <= 15; l++) {
    left <<= 1;
    left -= h.count[l];
    if (left < 0)
      return left;
  }
  short offs[16];
  offs[1] = 0;
  for (int l = 1; l < 15; l++)
    offs[l + 1] = offs[l] + h.count[l];
  for (int i = 0; i < n; i++)
    if (length[i] != 0)
      h.symbol[offs[length[i]]++] = (short)i;
  return left;
}
inline int codes(State& s, const Huff& lencode, const Huff& distcode) {
  static const short lens[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
  static const short lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  static const short dists[30] = {1,    2,    3,    4,    5,    7,    9,    13,    17,    25,
                                  33,   49,   65,   97,   129,  193,  257,  385,   513,   769,
                                  1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
  static const short dext[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
  for (;;) {
    int sym = decode(s, lencode);
    if (sym < 0)
      return sym;
    if (sym < 256) {
      if (s.outPos >= s.outLen)
        return 1;
      s.out[s.outPos++] = (uint8_t)sym;
    } else if (sym == 256) {
      return 0;
    } else {
      sym -= 257;
      if (sym >= 29)
        return -10;
      int len = lens[sym] + bits(s, lext[sym]);
      int ds = decode(s, distcode);
      if (ds < 0)
        return ds;
      if (ds >= 30)
        return -10;
      size_t dist = (size_t)dists[ds] + (size_t)bits(s, dext[ds]);
      if (s.err)
        return -1;
      if (dist > s.outPos)
        return -11;
      if (s.outPos + (size_t)len > s.outLen)
        return 1;
      for (int i = 0; i < len; i++) {
        s.out[s.outPos] = s.out[s.outPos - dist];
        s.outPos++;
      }
    }
  }
}
inline int stored(State& s) {
  s.bitbuf = 0;
  s.bitcnt = 0;
  if (s.inPos + 4 > s.inLen)
    return 2;
  unsigned len = s.in[s.inPos] | (s.in[s.inPos + 1] << 8);
  unsigned nlen = s.in[s.inPos + 2] | (s.in[s.inPos + 3] << 8);
  s.inPos += 4;
  if (len != (~nlen & 0xFFFF))
    return -2;
  if (s.inPos + len > s.inLen || s.outPos + len > s.outLen)
    return 2;
  std::memcpy(s.out + s.outPos, s.in + s.inPos, len);
  s.inPos += len;
  s.outPos += len;
  return 0;
}
inline int fixed(State& s) {
  static bool built = false;
  static Huff lencode, distcode;
  if (!built) {
    short lengths[288];
    int i = 0;
    for (; i < 144; i++)
      lengths[i] = 8;
    for (; i < 256; i++)
      lengths[i] = 9;
    for (; i < 280; i++)
      lengths[i] = 7;
    for (; i < 288; i++)
      lengths[i] = 8;
    construct(lencode, lengths, 288);
    for (i = 0; i < 30; i++)
      lengths[i] = 5;
    construct(distcode, lengths, 30);
    built = true;
  }
  return codes(s, lencode, distcode);
}
inline int dynamic(State& s) {
  static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  short lengths[320];
  int nlen = bits(s, 5) + 257, ndist = bits(s, 5) + 1, ncode = bits(s, 4) + 4;
  if (s.err || nlen > 286 || ndist > 30)
    return -3;
  int idx = 0;
  for (; idx < ncode; idx++)
    lengths[order[idx]] = (short)bits(s, 3);
  for (; idx < 19; idx++)
    lengths[order[idx]] = 0;
  Huff lencode, distcode;
  if (construct(lencode, lengths, 19) != 0)
    return -4;
  idx = 0;
  while (idx < nlen + ndist) {
    int sym = decode(s, lencode);
    if (sym < 0)
      return sym;
    if (sym < 16) {
      lengths[idx++] = (short)sym;
    } else {
      int len = 0, rep;
      if (sym == 16) {
        if (idx == 0)
          return -5;
        len = lengths[idx - 1];
        rep = 3 + bits(s, 2);
      } else if (sym == 17)
        rep = 3 + bits(s, 3);
      else
        rep = 11 + bits(s, 7);
      if (idx + rep > nlen + ndist)
        return -6;
      while (rep--)
        lengths[idx++] = (short)len;
    }
  }
  if (s.err)
    return -1;
  if (lengths[256] == 0)
    return -9;
  int err = construct(lencode, lengths, nlen);
  if (err && (err < 0 || nlen != lencode.count[0] + lencode.count[1]))
    return -7;
  err = construct(distcode, lengths + nlen, ndist);
  if (err && (err < 0 || ndist != distcode.count[0] + distcode.count[1]))
    return -8;
  return codes(s, lencode, distcode);
}
}  // namespace detail

// Décompresse un flux deflate brut dans out (taille exacte connue). true si OK.
inline bool inflateRaw(const uint8_t* in, size_t inLen, uint8_t* out, size_t outLen) {
  detail::State s;
  s.in = in;
  s.inLen = inLen;
  s.out = out;
  s.outLen = outLen;
  int last, err = 0;
  do {
    last = detail::bits(s, 1);
    int type = detail::bits(s, 2);
    if (s.err)
      return false;
    err = type == 0 ? detail::stored(s) : type == 1 ? detail::fixed(s) : type == 2 ? detail::dynamic(s) : -1;
    if (err != 0)
      return false;
  } while (!last);
  return s.outPos == outLen;
}

inline uint32_t crc32(const uint8_t* d, size_t n, uint32_t crc = 0) {
  static uint32_t table[256];
  static bool init = false;
  if (!init) {
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int k = 0; k < 8; k++)
        c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[i] = c;
    }
    init = true;
  }
  crc = ~crc;
  for (size_t i = 0; i < n; i++)
    crc = table[(crc ^ d[i]) & 0xFF] ^ (crc >> 8);
  return ~crc;
}

struct Zip {
  const uint8_t* d = nullptr;
  size_t n = 0;
  std::vector<Entry> entries;

  static uint16_t u16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
  static uint32_t u32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
  }

  bool open(const uint8_t* data, size_t size, std::string& err) {
    d = data;
    n = size;
    entries.clear();
    if (n < 22) {
      err = "archive trop petite";
      return false;
    }
    size_t eocd = std::string::npos;
    for (size_t i = n - 22 + 1; i-- > 0;) {
      if (u32(d + i) == 0x06054b50) {
        eocd = i;
        break;
      }
      if (n - i > 66000)
        break;
    }
    if (eocd == std::string::npos) {
      err = "fin d'archive introuvable";
      return false;
    }
    size_t count = u16(d + eocd + 10), cdSize = u32(d + eocd + 12), cdOff = u32(d + eocd + 16);
    if (cdOff + cdSize > n) {
      err = "répertoire central invalide";
      return false;
    }
    size_t p = cdOff;
    for (size_t i = 0; i < count; i++) {
      if (p + 46 > n || u32(d + p) != 0x02014b50) {
        err = "entrée invalide";
        return false;
      }
      Entry e;
      uint16_t flags = u16(d + p + 8);
      (void)flags;
      e.method = u16(d + p + 10);
      e.crc = u32(d + p + 16);
      e.csize = u32(d + p + 20);
      e.usize = u32(d + p + 24);
      size_t nl = u16(d + p + 28), el = u16(d + p + 30), cl = u16(d + p + 32);
      e.lho = u32(d + p + 42);
      if (p + 46 + nl > n) {
        err = "nom invalide";
        return false;
      }
      e.name.assign((const char*)d + p + 46, nl);
      e.dir = !e.name.empty() && (e.name.back() == '/' || e.name.back() == '\\');
      entries.push_back(e);
      p += 46 + nl + el + cl;
    }
    return true;
  }

  bool extract(const Entry& e, std::vector<uint8_t>& out, std::string& err) const {
    size_t p = e.lho;
    if (p + 30 > n || u32(d + p) != 0x04034b50) {
      err = "en-tête local invalide";
      return false;
    }
    size_t start = p + 30 + u16(d + p + 26) + u16(d + p + 28);
    if (start + e.csize > n) {
      err = "données tronquées";
      return false;
    }
    out.assign(e.usize, 0);
    if (e.method == 0) {
      if (e.csize != e.usize) {
        err = "taille incohérente";
        return false;
      }
      if (e.usize)
        std::memcpy(out.data(), d + start, e.usize);
    } else if (e.method == 8) {
      if (e.usize && !inflateRaw(d + start, e.csize, out.data(), e.usize)) {
        err = "décompression échouée";
        return false;
      }
    } else {
      err = "méthode de compression non prise en charge";
      return false;
    }
    if (crc32(out.data(), out.size()) != e.crc) {
      err = "somme de contrôle incorrecte";
      return false;
    }
    return true;
  }
};

// Nom d'entrée sûr : relatif, sans « .. », sans lecteur.
inline bool safeName(const std::string& n) {
  if (n.empty() || n[0] == '/' || n[0] == '\\' || (n.size() > 1 && n[1] == ':'))
    return false;
  size_t i = 0;
  while (i <= n.size()) {
    size_t j = n.find_first_of("/\\", i);
    if (j == std::string::npos)
      j = n.size();
    if (n.substr(i, j - i) == "..")
      return false;
    i = j + 1;
  }
  return true;
}

}  // namespace gz
