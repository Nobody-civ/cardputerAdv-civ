// Verifies and applies a pack file exactly the way the app does.
//   czpack_check <packfile> <public-key-hex>      exit 0 only if the pack is accepted
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "../core/tunables.h"
#include "../core/update.h"

int main(int argc, char** argv) {
  if (argc != 3 || std::string(argv[2]).size() != 64) { std::fprintf(stderr, "usage: %s <packfile> <64-hex-char public key>\n", argv[0]); return 2; }
  uint8_t pk[32];
  for (int i = 0; i < 32; i++) pk[i] = static_cast<uint8_t>(std::strtol(std::string(argv[2] + 2 * i, 2).c_str(), nullptr, 16));
  FILE* f = std::fopen(argv[1], "rb");
  if (!f) { std::fprintf(stderr, "cannot open %s\n", argv[1]); return 2; }
  std::vector<uint8_t> d(cz::kPackMaxSize + 1);
  d.resize(std::fread(d.data(), 1, d.size(), f));
  std::fclose(f);

  cz::UpdateManager m; m.setPublicKey(pk);
  cz::UpdateInfo info;
  cz::UpdateResult r = m.apply(d.data(), d.size(), false, &info);
  std::printf("%s\n", cz::updateResultText(r));
  if (r != cz::UpdateResult::Ok) return 1;
  std::printf("version %u: %s\n", info.version, info.message.c_str());
  for (const cz::Tunable& t : cz::kTunables) if (*t.ptr != t.def) std::printf("  %s = %g (default %g)\n", t.name, *t.ptr, t.def);
  return 0;
}
