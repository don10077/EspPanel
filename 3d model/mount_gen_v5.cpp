// Генератор крепления Guition ESP32-4848S040C на подрозетник, версия 5: исходная толщина, отсек SHT41 без своей крышки
// (его закрывает задняя крышка панели), бортик и защёлки подняты до уровня верха отсека.
//  - пластина утолщена со стороны стены, отсек SHT41 целиком внутри неё (крышка заподлицо);
//  - крепление к подрозетнику (4 дуговые прорези + окно) сдвинуто в центр пластины;
//  - отдельный вырез под разъём питания H1 (2x4), который после сдвига вышел из окна;
//  - отсек датчика — в левом нижнем углу (вид спереди), вентканалы в нижний торец.
// Сборка: g++ -O2 -std=c++17 gen2.cpp -I<manifold>/include <manifold>/build/src/libmanifold.a
// Запуск: ./gen5 исходная_пластина.stl пластина.stl
#include <manifold/manifold.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <array>
#include <cmath>

using namespace manifold;

// ---------- Ввод/вывод STL ----------
/// Чтение бинарного STL со склейкой совпадающих вершин (нужно для manifold)
static Manifold loadStl(const char* path) {
  std::ifstream f(path, std::ios::binary);
  char hdr[80]; f.read(hdr, 80);
  uint32_t n; f.read((char*)&n, 4);
  MeshGL m; m.numProp = 3;
  std::map<std::array<int64_t, 3>, uint32_t> idx;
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
  return Manifold(m);
}

/// Запись бинарного STL
static void saveStl(const Manifold& s, const char* path) {
  MeshGL m = s.GetMeshGL();
  std::ofstream f(path, std::ios::binary);
  char hdr[80] = {0}; strcpy(hdr, "SmartHome Panel mount v2 (SHT41)");
  f.write(hdr, 80);
  uint32_t n = m.NumTri(); f.write((char*)&n, 4);
  for (uint32_t t = 0; t < n; t++) {
    float v[3][3];
    for (int k = 0; k < 3; k++)
      for (int c = 0; c < 3; c++) v[k][c] = m.vertProperties[m.triVerts[3 * t + k] * m.numProp + c];
    float ax = v[1][0] - v[0][0], ay = v[1][1] - v[0][1], az = v[1][2] - v[0][2];
    float bx = v[2][0] - v[0][0], by = v[2][1] - v[0][1], bz = v[2][2] - v[0][2];
    float nn[3] = {ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx};
    float l = std::sqrt(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
    if (l > 0) for (float& q : nn) q /= l;
    f.write((char*)nn, 12); f.write((char*)v, 36);
    uint16_t a = 0; f.write((char*)&a, 2);
  }
  printf("%s: tris=%u vol=%.1f\n", path, n, s.Volume());
}

/// Параллелепипед по двум углам
static Manifold box(double x0, double y0, double z0, double x1, double y1, double z1) {
  return Manifold::Cube({x1 - x0, y1 - y0, z1 - z0}).Translate({x0, y0, z0});
}

int main(int argc, char** argv) {
  if (argc < 3) { printf("usage: gen5 in.stl plate.stl\n"); return 1; }
  Manifold P = loadStl(argv[1]);

  // ================= Параметры (мм) =================
  // Координаты исходной пластины: XY 0..86.9; Z=1.1 — плоскость стены, Z=2.8 — лицевая
  // (к плате) поверхность, бортик до Z=4.0, защёлки до Z=8.6.
  // Вид спереди на стене: край X=0 — НИЗ, край Y=86.9 — ЛЕВО.
  const double addT   = 0.0;     // толщина основания исходная
  const double zWall  = 1.1 - addT;          // новая плоскость стены (-2.9)
  const double shiftY = 43.45 - 52.30;       // сдвиг узла подрозетника в центр (-8.85)

  // Вырез под разъём H1 (2x4, 5V/GND/TX/RX) — по фото платы X 25..37, Y 64..70.3
  const double h1x0 = 21.5, h1x1 = 38.5, h1y0 = 63.0, h1y1 = 72.6;
  const double slotTrimX = 39.5;  // верхнюю (на стене — левую) прорезь укорачиваем до этого X

  // Отсек под модуль SHT41 10 x 12.5 x 2.4 мм (высота с чипом). Провода — сбоку у торца,
  // обращённого к каналу (нижний по Y край полости, там 2.5 мм под пайку).
  // Слои от стены: дно 0.6 | рёбра 0.4 + модуль 2.4 + зазор 0.3 = 3.1 | сверху — крышка панели
  const double modW = 10.0, modL = 12.5, modH = 2.4, fit = 0.4, wireRoom = 2.4;
  const double ribH = 0.4, floorT = 0.6, cavH = ribH + modH + 0.3, lidT = 0.0, ledge = 0.0, wallW = 1.2;
  const double cavZ0 = zWall + floorT;               // дно полости
  const double lidZ  = cavZ0 + cavH;                 // низ крышки
  const double topZ  = lidZ + lidT;                  // верх стенок отсека = новый уровень бортика (4.8)
  const double dz    = topZ - 4.0;                   // на сколько поднимаем бортик и защёлки (0.8)
  const bool raised  = topZ > 2.8 + 1e-6;            // отсек выступает над лицевой поверхностью
  // Полость. Если отсек выступает — отступаем от защёлки (X<=5), чтобы ей было куда пружинить
  const double ix0 = 8.0, ix1 = ix0 + modW + 0.8;                 // 10.8 по X (модуль 10 + зазоры)
  const double iy0 = 65.1, iy1 = iy0 + wireRoom + modL + fit + 0.4; // 15.7 по Y: пайка + модуль
  const double modY0 = iy0 + wireRoom;                            // начало модуля по Y
  const double ox0 = ix0 - ledge - wallW, ox1 = ix1 + ledge + wallW;   // внешний контур бобышки
  const double oy0 = iy0 - ledge - wallW, oy1 = iy1 + ledge + wallW;
  printf("addT=%.1f: отсек Z %.2f..%.2f, выступ над лицевой поверхностью %.2f мм\n", addT, cavZ0, topZ, std::max(0.0, topZ - 2.8));

  // ================= 1. «Негативы» исходного узла крепления =================
  // Всё, чего нет в центральной зоне пластины ниже лицевой поверхности: окно, прорези, зенковки
  Manifold neg = box(5.5, 5.5, 1.1001, 81.4, 86.0, 2.799) - P;
  Manifold slotsNeg;            // прорези + зенковки (без окна)
  for (auto& part : neg.Decompose()) {
    auto b = part.BoundingBox();
    if (b.max.x - b.min.x > 40 && b.max.y - b.min.y > 30) continue;  // это окно — пропускаем
    if (part.Volume() < 1.0) continue;                                // мусор
    slotsNeg += part;
  }
  // Зенковки выводим выше лицевой поверхности, иначе остаётся «плёнка» 0.001 мм
  slotsNeg += Manifold::Extrude(slotsNeg.Slice(2.79), 1.0).Translate({0, 0, 2.7});
  // Сквозная часть прорезей продлевается вниз на всю новую толщину
  Polygons through = slotsNeg.Slice(1.3);
  Manifold slotsThrough = Manifold::Extrude(through, 1.5 + addT).Translate({0, 0, zWall - 0.2});

  // ================= 2. Новая заготовка =================
  // Заполняем старые прорези/окно и утолщаем со стороны стены по контуру пластины
  Polygons outline = P.Slice(1.2);
  // оставляем только внешний контур (наибольшая положительная площадь)
  size_t best = 0; double bestA = -1e9;
  for (size_t i = 0; i < outline.size(); i++) {
    double A = 0; auto& l = outline[i];
    for (size_t k = 0; k < l.size(); k++) { auto& p = l[k]; auto& q = l[(k + 1) % l.size()]; A += p.x * q.y - q.x * p.y; }
    if (A > bestA) { bestA = A; best = i; }
  }
  Manifold prism = Manifold::Extrude({outline[best]}, 20).Translate({0, 0, -10});  // контур пластины
  Manifold base = prism ^ box(-1, -1, zWall, 90, 90, 1.15);            // утолщение со стороны стены
  Manifold fill = prism ^ box(5.5, 5.5, 1.1, 81.4, 86.0, 2.8);         // заделка старых отверстий
  // след старой верхней зенковки в бортике — заполняем до уровня бортика
  Manifold rimFix = prism ^ box(32.5, 84.4, 2.7, 54.5, 87.0, 4.0);
  Manifold res = P + fill + base + rimFix;

  // ================= 3. Узел подрозетника в центре =================
  Manifold sN = slotsNeg.Translate({0, shiftY, 0});
  Manifold sT = slotsThrough.Translate({0, shiftY, 0});
  // верхняя прорезь после сдвига попадает на H1 — обрезаем её левый конец
  Manifold keep = box(-10, -10, -10, 100, 100, 10) - box(-10, h1y0 - 1, -10, slotTrimX, 100, 10);
  res = res - (sN ^ keep) - (sT ^ keep);
  // центральное окно 48.1 x 40.7 со сдвигом
  res = res - box(19.4, 31.96 + shiftY, zWall - 1, 67.5, 72.64 + shiftY, 3.0);
  // вырез под разъём питания H1 (сливается с окном)
  res = res - box(h1x0, h1y0, zWall - 1, h1x1, h1y1, 3.0);

  // ================= 4. Отсек SHT41 =================
  if (raised) {
    // бобышка над лицевой поверхностью (снизу с запасом в тело пластины)
    res = res + box(ox0, oy0, 2.7, ox1, oy1, topZ);
    // крыша над вентканалами между бортиком и бобышкой (поверхность там всего Z=2.8)
    res = res + box(2.0, 64.8, 2.7, ox0 + 0.1, 73.6, 4.0) + box(2.0, 79.0, 2.7, ox0 + 0.1, 81.0, 4.0);
  }
  res = res - box(ix0, iy0, cavZ0, ix1, iy1, lidZ + 0.01);                                     // полость
  res = res - box(ix0 - ledge, iy0 - ledge, lidZ, ix1 + ledge, iy1 + ledge, topZ + 1);         // гнездо крышки
  // вентканалы в нижний торец; под защёлкой (Y 74.6..78.3) не режем — там её основание
  const double tz1 = topZ - 0.6;                 // над каналом 0.6 мм (под поднятым бортиком)
  const double slots[][2] = {{66.0, 68.0}, {69.0, 71.0}, {72.0, 73.4}, {79.2, 80.4}};
  // рёбра-опоры 0.5 мм вдоль потока воздуха
  const double cy = modY0 + modL / 2 + 0.2;
  for (double dy : {-4.0, 4.0})
    res = res + box(ix0 + 1.0, cy + dy - 0.5, cavZ0 - 0.01, ix1 - 1.0, cy + dy + 0.5, cavZ0 + ribH);
  // упор: модуль не съезжает в зону пайки (низкий бортик 0.4 мм поперёк полости)
  res = res + box(ix0, modY0 - 0.6, cavZ0 - 0.01, ix1, modY0, cavZ0 + ribH);
  // канал для проводов в вырез H1 на уровне платы модуля (открыт сверху; потом — термоклей)
  res = res - box(ix1 - 0.5, iy0 + 0.2, cavZ0 + ribH, h1x0 + 0.5, iy0 + 3.2, topZ + 1);

  // ================= 5. Подъём бортика и защёлок на dz =================
  // Защёлки (4 шт., 4x4 мм) срезаем выше бортика и ставим обратно на dz выше
  const double clipXY[4][2] = {{1.0, 8.6}, {1.0, 74.3}, {81.9, 8.6}, {81.9, 74.3}};
  Manifold clipBoxes;
  for (auto& c : clipXY) clipBoxes += box(c[0] - 0.05, c[1] - 0.05, 3.95, c[0] + 4.05, c[1] + 4.05, 10);
  Manifold clipTops = P ^ clipBoxes;
  res = res - clipBoxes;
  // Всё, что было на уровне бортика (бортик, основания защёлок, крыши вентканалов, стенки отсека),
  // вытягиваем вверх до topZ
  res = res + Manifold::Extrude(res.Slice(3.9), dz + 0.1).Translate({0, 0, 3.9});
  res = res + clipTops.Translate({0, 0, dz});
  // вентканалы режем после подъёма, чтобы над ними осталась крыша 0.6 мм
  for (auto& sl : slots) res = res - box(-1, sl[0], cavZ0, ix0 + 0.5, sl[1], tz1);

  // для печати: плоскость стены на столе (Z=0)
  saveStl(res.Translate({0, 0, -zWall}), argv[2]);
  printf("status=%d genus=%d  bbox z %.2f..%.2f\n", (int)res.Status(), res.Genus(),
         res.BoundingBox().min.z, res.BoundingBox().max.z);
  return 0;
}
