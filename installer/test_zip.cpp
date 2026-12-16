// Test Linux : extrait une archive avec zip.hpp et écrit chaque fichier (comparé ensuite à l'original).
#include <sys/stat.h>
#include <cstdio>
#include <fstream>
#include <iterator>
#include "zip.hpp"
static void mkdirs(const std::string& p) {
  for (size_t i = 1; i < p.size(); i++) if (p[i] == '/') mkdir(p.substr(0, i).c_str(), 0755);
  mkdir(p.c_str(), 0755);
}
int main(int argc, char** argv) {
  std::ifstream f(argv[1], std::ios::binary);
  std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), {});
  gz::Zip z;
  std::string err;
  if (!z.open(data.data(), data.size(), err)) { std::printf("open: %s\n", err.c_str()); return 1; }
  int bad = 0;
  size_t total = 0;
  for (auto& e : z.entries) {
    if (!gz::safeName(e.name)) { std::printf("nom refusé %s\n", e.name.c_str()); bad++; continue; }
    std::string path = std::string(argv[2]) + "/" + e.name;
    if (e.dir) { mkdirs(path); continue; }
    mkdirs(path.substr(0, path.rfind('/')));
    std::vector<uint8_t> out;
    if (!z.extract(e, out, err)) { std::printf("ECHEC %s : %s\n", e.name.c_str(), err.c_str()); bad++; continue; }
    std::ofstream o(path, std::ios::binary);
    o.write((const char*)out.data(), (std::streamsize)out.size());
    total += out.size();
  }
  std::printf("%zu entrées, %zu octets, %d erreur(s)\n", z.entries.size(), total, bad);
  return bad ? 1 : 0;
}
