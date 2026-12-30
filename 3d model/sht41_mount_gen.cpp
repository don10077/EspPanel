// Генератор модели: крепление Guition 4848S040 на подрозетник + отсек для SHT41.
// Берёт исходную пластину (STL), добавляет термоизолированный отсек в левом нижнем углу
// и выводит две детали: пластину с отсеком и отдельную крышку отсека.
#include <manifold/manifold.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <vector>
#include <array>
#include <cmath>

using namespace manifold;

// ---------- Ввод/вывод STL ----------
// Чтение бинарного STL со склейкой совпадающих вершин (нужно для manifold)
static Manifold loadStl(const char* path) {
  std::ifstream f(path, std::ios::binary);
  char hdr[80]; f.read(hdr, 80);
  uint32_t n; f.read((char*)&n, 4);
  MeshGL m; m.numProp = 3;
  std::map<std::array<int64_t, 3>, uint32_t> idx;  // квантованная вершина -> индекс
  for (uint32_t i = 0; i < n; i++) {
    float d[12]; uint16_t a;
    f.read((char*)d, 48); f.read((char*)&a, 2);
    for (int k = 0; k < 3; k++) {
      float* v = d + 3 + 3 * k;
      std::array<int64_t, 3> key{llround(v[0] * 1e4), llround(v[1] * 1e4), llround(v[2] * 1e4)};
      auto it = idx.find(key);
      uint32_t id;
      if (it == idx.end()) {
        id = m.vertProperties.size() / 3;
        m.vertProperties.insert(m.vertProperties.end(), {v[0], v[1], v[2]});
        idx[key] = id;
      } else id = it->second;
      m.triVerts.push_back(id);
    }
  }
  Manifold r(m);
  printf("%s: tris=%u status=%d vol=%.1f\n", path, n, (int)r.Status(), r.Volume());
  return r;
}

// Запись бинарного STL
static void saveStl(const Manifold& s, const char* path) {
  MeshGL m = s.GetMeshGL();
  std::ofstream f(path, std::ios::binary);
  char hdr[80] = {0}; strcpy(hdr, "SmartHome Panel SHT41 mount");
  f.write(hdr, 80);
  uint32_t n = m.NumTri(); f.write((char*)&n, 4);
  for (uint32_t t = 0; t < n; t++) {
    float v[3][3];
    for (int k = 0; k < 3; k++)
      for (int c = 0; c < 3; c++) v[k][c] = m.vertProperties[m.triVerts[3 * t + k] * m.numProp + c];
    // нормаль грани
    float ax = v[1][0] - v[0][0], ay = v[1][1] - v[0][1], az = v[1][2] - v[0][2];
    float bx = v[2][0] - v[0][0], by = v[2][1] - v[0][1], bz = v[2][2] - v[0][2];
    float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
    float l = std::sqrt(nx * nx + ny * ny + nz * nz); if (l > 0) { nx /= l; ny /= l; nz /= l; }
    float nn[3] = {nx, ny, nz}; f.write((char*)nn, 12);
    f.write((char*)v, 36);
    uint16_t a = 0; f.write((char*)&a, 2);
  }
  printf("%s: tris=%u vol=%.1f\n", path, n, s.Volume());
}

// Параллелепипед по двум углам
static Manifold box(double x0, double y0, double z0, double x1, double y1, double z1) {
  return Manifold::Cube({x1 - x0, y1 - y0, z1 - z0}).Translate({x0, y0, z0});
}

int main(int argc, char** argv) {
  Manifold plate = loadStl(argv[1]);

  // ---------- Параметры (мм) ----------
  // Система координат исходной пластины: XY 0..86.9, Z=1.1 — сторона стены,
  // Z=2.8 — поверхность со стороны панели, бортик по краю до Z=4.0.
  // На стене (вид спереди): край X=0 — НИЗ, край Y=86.9 — ЛЕВО.
  // Отсек — в левом нижнем углу: между защёлкой (X 1..5, Y 74.6..78.3),
  // винтовой прорезью (верх ~Y 62.3) и центральным окном (X >= 19.5, Y <= 72.5).
  const double ox0 = 7.5, ox1 = 22.5;   // внешний контур отсека по X (заходит в окно на 3 мм)
  const double oy0 = 63.5, oy1 = 83.5;  // внешний контур по Y
  const double wall = 1.6;              // толщина стенок
  const double floorZ = 1.9;            // дно полости (0.8 мм пластика до стены)
  const double topZ = 5.6;              // верх стенок (внутр. высота 3.7 мм)
  const double lidT = 1.2;              // толщина крышки
  const double clr = 0.2;               // зазор посадки крышки
  const double ix0 = ox0 + wall, ix1 = ox1 - wall, iy0 = oy0 + wall, iy1 = oy1 - wall;  // полость

  // ---------- Корпус отсека ----------
  // от плоскости стены (Z=1.1): там, где отсек заходит на окно, нужно своё дно
  Manifold res = plate + box(ox0, oy0, 1.1, ox1, oy1, topZ);

  // Вентканалы от нижнего торца (X=0) в полость. Обходят защёлку:
  // 3 канала ниже неё по Y и 1 канал выше.
  const double tz0 = 1.7, tz1 = 3.4;    // по высоте: под бортиком остаётся 0.6 мм
  const double slots[][2] = {{65.4, 67.4}, {68.7, 70.7}, {72.0, 73.8}, {79.6, 81.6}};
  // Крыша над каналами между бортиком (X<2.5) и стенкой отсека: поверхность пластины
  // всего Z=2.8, поэтому наращиваем до Z=4.0 (уровень бортика). У защёлки не трогаем.
  res = res + box(2.0, 64.8, 2.7, ox0 + 0.1, 74.2, 4.0) + box(2.0, 79.2, 2.7, ox0 + 0.1, 82.0, 4.0);
  for (auto& sl : slots) res = res - box(-1, sl[0], tz0, ix0 + 0.5, sl[1], tz1);

  // Полость отсека (прорезаем и в пластине — до floorZ)
  res = res - box(ix0, iy0, floorZ, ix1, iy1, topZ + 1);

  // Рёбра-опоры вдоль потока воздуха (по X): модуль не лежит на дне, прилегающем к стене
  const double cyc = (iy0 + iy1) / 2;
  for (double dy : {-5.0, 5.0})
    res = res + box(ix0 + 1.5, cyc + dy - 0.5, floorZ - 0.01, ix1 - 0.5, cyc + dy + 0.5, floorZ + 1.0);

  // Вырез под провода в стенке, обращённой к центральному окну
  const double wy0 = 66.0, wy1 = 71.0;
  res = res - box(ix1 - 0.5, wy0, topZ - 2.0, ox1 + 1, wy1, topZ + 1);

  // ---------- Крышка (отдельная деталь, печать плоской стороной вниз) ----------
  Manifold lid = box(ox0, oy0, 0, ox1, oy1, lidT)
               + (box(ix0 + clr, iy0 + clr, lidT - 0.01, ix1 - clr, iy1 - clr, lidT + 1.0)
                  - box(ix0 + clr + 1.0, iy0 + clr + 1.0, lidT, ix1 - clr - 1.0, iy1 - clr - 1.0, lidT + 2));
  lid = lid - box(ix1 - 2.0, wy0, lidT, ox1 + 1, wy1, lidT + 2);  // проход проводов в юбке
  Manifold lidPlaced = lid.Mirror({0, 0, 1}).Translate({0, 0, topZ + lidT});
  lid = lid.Translate({-ox0, -oy0, 0});  // для печати — к началу координат

  saveStl(res, argv[2]);
  // крышка для печати: переворачиваем юбкой вверх уже так и есть (плоская сторона Z=0)
  saveStl(lid, argv[3]);
  saveStl(res + lidPlaced, argv[4]);  // сборка — только для просмотра
  printf("collision lid/plate: %.3f\n", (res ^ lidPlaced).Volume());
  return 0;
}
