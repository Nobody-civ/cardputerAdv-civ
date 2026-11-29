// Renders the era scenes for every era (day on the left, night on the right) to a PPM, to check them by eye.
#include <cstdlib>
#include "../app/scene.h"
using namespace cz;
int main(int argc, char** argv) {
  int w = argc > 2 ? std::atoi(argv[2]) : 240, h = argc > 3 ? std::atoi(argv[3]) : 56;
  uint32_t t = argc > 4 ? std::atoi(argv[4]) : 12000;
  Canvas cv(w * 2 + 4, (h + 2) * ERA_COUNT);
  for (int e = 0; e < ERA_COUNT; e++) {
    drawScene(cv, 0, e * (h + 2), w, h, e, t, 7, 500);
    drawScene(cv, w + 4, e * (h + 2), w, h, e, t + 33000, 7, 500);
  }
  cv.savePpm(argc > 1 ? argv[1] : "scenes.ppm");
}
