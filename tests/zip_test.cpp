// Lecteur ZIP de l'installeur : extrait une archive avec zip.hpp dans un dossier (comparé ensuite à l'original
// par scripts/test.py). Usage : zip_test <archive.zip> <dossier>
#include <windows.h>
#include <cstdio>
#include <fstream>
#include <iterator>
#include "../src/installer/zip.hpp"

// Noms UTF-8 de l'archive -> chemins UTF-16, comme dans l'installeur.
static std::wstring wide(const std::string& s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  std::wstring w((size_t)n, 0);
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
  return w;
}
static void makeDirs(const std::string& p) {
  std::wstring w = wide(p);
  for (size_t i = 1; i < w.size(); i++)
    if (w[i] == L'/' || w[i] == L'\\')
      CreateDirectoryW(w.substr(0, i).c_str(), nullptr);
  CreateDirectoryW(w.c_str(), nullptr);
}

int main(int argc, char** argv) {
  if (argc < 3)
    return 2;
  std::ifstream f(argv[1], std::ios::binary);
  std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), {});
  gz::Zip z;
  std::string err;
  if (!z.open(data.data(), data.size(), err)) {
    std::printf("ECHEC ouverture : %s\n", err.c_str());
    return 1;
  }
  int bad = 0;
  size_t total = 0;
  for (auto& e : z.entries) {
    if (!gz::safeName(e.name)) {
      std::printf("nom refusé : %s\n", e.name.c_str());
      continue;  // l'archive de test contient volontairement un nom dangereux
    }
    std::string path = std::string(argv[2]) + "/" + e.name;
    if (e.dir) {
      makeDirs(path);
      continue;
    }
    makeDirs(path.substr(0, path.rfind('/')));
    std::vector<uint8_t> out;
    if (!z.extract(e, out, err)) {
      std::printf("ECHEC %s : %s\n", e.name.c_str(), err.c_str());
      bad++;
      continue;
    }
    FILE* o = _wfopen(wide(path).c_str(), L"wb");
    if (!o) {
      std::printf("ECHEC écriture %s\n", e.name.c_str());
      bad++;
      continue;
    }
    fwrite(out.data(), 1, out.size(), o);
    fclose(o);
    total += out.size();
  }
  std::printf("%zu entrées, %zu octets, %d erreur(s)\n", z.entries.size(), total, bad);
  return bad ? 1 : 0;
}
