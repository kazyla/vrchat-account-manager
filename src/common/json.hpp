// Mini analyseur / sérialiseur JSON (UTF-8). Suffisant pour l'API du moteur ; aucune dépendance.
#pragma once
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace js {

struct Value {
  enum Type { Null, Bool, Number, String, Array, Object };
  Type type = Null;
  bool b = false;
  double n = 0;
  std::string s;
  std::vector<Value> a;
  std::vector<std::pair<std::string, Value>> o;

  static const Value& none() {
    static const Value v;
    return v;
  }
  static Value boolean(bool v) {
    Value x;
    x.type = Bool;
    x.b = v;
    return x;
  }
  static Value number(double v) {
    Value x;
    x.type = Number;
    x.n = v;
    return x;
  }
  static Value string(const std::string& v) {
    Value x;
    x.type = String;
    x.s = v;
    return x;
  }
  static Value array() {
    Value x;
    x.type = Array;
    return x;
  }
  static Value object() {
    Value x;
    x.type = Object;
    return x;
  }

  bool isNull() const { return type == Null; }
  bool isString() const { return type == String; }
  bool isObject() const { return type == Object; }
  bool isArray() const { return type == Array; }

  const Value& operator[](const std::string& k) const {
    if (type == Object)
      for (auto& kv : o)
        if (kv.first == k)
          return kv.second;
    return none();
  }
  const Value& operator[](size_t i) const { return (type == Array && i < a.size()) ? a[i] : none(); }
  // Accès en écriture : nullptr si la clé est absente (ou si ce n'est pas un objet).
  Value* get(const std::string& k) {
    if (type == Object)
      for (auto& kv : o)
        if (kv.first == k)
          return &kv.second;
    return nullptr;
  }
  bool erase(const std::string& k) {
    if (type == Object)
      for (size_t i = 0; i < o.size(); i++)
        if (o[i].first == k) {
          o.erase(o.begin() + (long)i);
          return true;
        }
    return false;
  }
  bool has(const std::string& k) const {
    if (type == Object)
      for (auto& kv : o)
        if (kv.first == k)
          return true;
    return false;
  }
  size_t size() const { return type == Array ? a.size() : (type == Object ? o.size() : 0); }

  std::string str(const std::string& def = "") const {
    if (type == String)
      return s;
    if (type == Number)
      return numText(n);
    if (type == Bool)
      return b ? "true" : "false";
    return def;
  }
  double num(double def = 0) const { return type == Number ? n : def; }
  bool flag(bool def = false) const { return type == Bool ? b : def; }

  Value& set(const std::string& k, const Value& v) {
    if (type != Object) {
      type = Object;
      o.clear();
    }
    for (auto& kv : o)
      if (kv.first == k) {
        kv.second = v;
        return *this;
      }
    o.emplace_back(k, v);
    return *this;
  }
  Value& push(const Value& v) {
    if (type != Array) {
      type = Array;
      a.clear();
    }
    a.push_back(v);
    return *this;
  }

  static std::string numText(double v) {
    if (std::floor(v) == v && std::fabs(v) < 1e15) {
      char buf[32];
      std::snprintf(buf, sizeof buf, "%.0f", v);
      return buf;
    }
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.10g", v);
    return buf;
  }

  std::string dump() const {
    std::string out;
    write(out);
    return out;
  }

 private:
  static void esc(std::string& out, const std::string& v) {
    out += '"';
    for (unsigned char c : v) {
      switch (c) {
        case '"':
          out += "\\\"";
          break;
        case '\\':
          out += "\\\\";
          break;
        case '\n':
          out += "\\n";
          break;
        case '\r':
          out += "\\r";
          break;
        case '\t':
          out += "\\t";
          break;
        default:
          if (c < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\u%04x", c);
            out += buf;
          } else {
            out += (char)c;
          }
      }
    }
    out += '"';
  }
  void write(std::string& out) const {
    switch (type) {
      case Null:
        out += "null";
        break;
      case Bool:
        out += b ? "true" : "false";
        break;
      case Number:
        out += numText(n);
        break;
      case String:
        esc(out, s);
        break;
      case Array:
        out += '[';
        for (size_t i = 0; i < a.size(); i++) {
          if (i)
            out += ',';
          a[i].write(out);
        }
        out += ']';
        break;
      case Object:
        out += '{';
        for (size_t i = 0; i < o.size(); i++) {
          if (i)
            out += ',';
          esc(out, o[i].first);
          out += ':';
          o[i].second.write(out);
        }
        out += '}';
        break;
    }
  }
};

class Parser {
 public:
  explicit Parser(const std::string& t) : t_(t) {}
  bool parse(Value& out) {
    ws();
    if (!value(out, 0))
      return false;
    ws();
    return p_ == t_.size();
  }

 private:
  const std::string& t_;
  size_t p_ = 0;
  void ws() {
    while (p_ < t_.size() && (t_[p_] == ' ' || t_[p_] == '\t' || t_[p_] == '\n' || t_[p_] == '\r'))
      p_++;
  }
  bool lit(const char* w) {
    size_t n = std::char_traits<char>::length(w);
    if (t_.compare(p_, n, w) == 0) {
      p_ += n;
      return true;
    }
    return false;
  }
  static void utf8(std::string& o, unsigned cp) {
    if (cp < 0x80)
      o += (char)cp;
    else if (cp < 0x800) {
      o += (char)(0xC0 | (cp >> 6));
      o += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      o += (char)(0xE0 | (cp >> 12));
      o += (char)(0x80 | ((cp >> 6) & 0x3F));
      o += (char)(0x80 | (cp & 0x3F));
    } else {
      o += (char)(0xF0 | (cp >> 18));
      o += (char)(0x80 | ((cp >> 12) & 0x3F));
      o += (char)(0x80 | ((cp >> 6) & 0x3F));
      o += (char)(0x80 | (cp & 0x3F));
    }
  }
  bool hex4(unsigned& v) {
    if (p_ + 4 > t_.size())
      return false;
    v = 0;
    for (int i = 0; i < 4; i++) {
      char c = t_[p_++];
      v <<= 4;
      if (c >= '0' && c <= '9')
        v |= c - '0';
      else if (c >= 'a' && c <= 'f')
        v |= c - 'a' + 10;
      else if (c >= 'A' && c <= 'F')
        v |= c - 'A' + 10;
      else
        return false;
    }
    return true;
  }
  bool str(std::string& out) {
    if (p_ >= t_.size() || t_[p_] != '"')
      return false;
    p_++;
    while (p_ < t_.size()) {
      char c = t_[p_++];
      if (c == '"')
        return true;
      if (c != '\\') {
        out += c;
        continue;
      }
      if (p_ >= t_.size())
        return false;
      char e = t_[p_++];
      switch (e) {
        case '"':
          out += '"';
          break;
        case '\\':
          out += '\\';
          break;
        case '/':
          out += '/';
          break;
        case 'b':
          out += '\b';
          break;
        case 'f':
          out += '\f';
          break;
        case 'n':
          out += '\n';
          break;
        case 'r':
          out += '\r';
          break;
        case 't':
          out += '\t';
          break;
        case 'u': {
          unsigned cp;
          if (!hex4(cp))
            return false;
          if (cp >= 0xD800 && cp < 0xDC00 && p_ + 1 < t_.size() && t_[p_] == '\\' && t_[p_ + 1] == 'u') {
            size_t save = p_;
            p_ += 2;
            unsigned lo;
            if (hex4(lo) && lo >= 0xDC00 && lo < 0xE000)
              cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            else
              p_ = save;
          }
          utf8(out, cp);
          break;
        }
        default:
          return false;
      }
    }
    return false;
  }
  bool value(Value& v, int depth) {
    if (depth > 64 || p_ >= t_.size())
      return false;
    char c = t_[p_];
    if (c == '{') {
      p_++;
      v = Value::object();
      ws();
      if (p_ < t_.size() && t_[p_] == '}') {
        p_++;
        return true;
      }
      for (;;) {
        ws();
        std::string k;
        if (!str(k))
          return false;
        ws();
        if (p_ >= t_.size() || t_[p_++] != ':')
          return false;
        ws();
        Value x;
        if (!value(x, depth + 1))
          return false;
        v.o.emplace_back(std::move(k), std::move(x));
        ws();
        if (p_ >= t_.size())
          return false;
        char d = t_[p_++];
        if (d == '}')
          return true;
        if (d != ',')
          return false;
      }
    }
    if (c == '[') {
      p_++;
      v = Value::array();
      ws();
      if (p_ < t_.size() && t_[p_] == ']') {
        p_++;
        return true;
      }
      for (;;) {
        ws();
        Value x;
        if (!value(x, depth + 1))
          return false;
        v.a.push_back(std::move(x));
        ws();
        if (p_ >= t_.size())
          return false;
        char d = t_[p_++];
        if (d == ']')
          return true;
        if (d != ',')
          return false;
      }
    }
    if (c == '"') {
      v = Value::string("");
      return str(v.s);
    }
    if (lit("true")) {
      v = Value::boolean(true);
      return true;
    }
    if (lit("false")) {
      v = Value::boolean(false);
      return true;
    }
    if (lit("null")) {
      v = Value();
      return true;
    }
    char* end = nullptr;
    double n = std::strtod(t_.c_str() + p_, &end);
    if (end == t_.c_str() + p_)
      return false;
    p_ = (size_t)(end - t_.c_str());
    v = Value::number(n);
    return true;
  }
};

inline Value parse(const std::string& text, bool* ok = nullptr) {
  Value v;
  Parser p(text);
  bool good = p.parse(v);
  if (ok)
    *ok = good;
  return good ? v : Value();
}

}  // namespace js
