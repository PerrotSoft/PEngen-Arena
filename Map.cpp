#include "Map.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <unordered_map>
#include "pengine/FileSystem.h"
#include "core/Log.h"

namespace shooter {
void BuildDust(Map& M); void BuildMirage(Map& M); void BuildMini(Map& M);

bool RayAabb(const vec3& o, const vec3& d, const vec3& mn, const vec3& mx, float& tOut) {
    float t0 = 0.0f, t1 = 1e30f;
    for (int a = 0; a < 3; ++a) {
        if (std::fabs(d[a]) < 1e-8f) { if (o[a] < mn[a] || o[a] > mx[a]) return false; continue; }
        float inv = 1.0f / d[a], ta = (mn[a] - o[a]) * inv, tb = (mx[a] - o[a]) * inv;
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta); t1 = std::min(t1, tb);
        if (t0 > t1) return false;
    }
    tOut = t0; return true;
}

void Map::Build(int id) {
    boxes.clear(); spawnsT.clear(); spawnsCT.clear(); waypoints.clear(); parts.clear();
    if (id == 5 || id == 6) {
        if (LoadModelMap(id == 5 ? "Maps/dust2.pmap" : "Maps/mirage.pmap")) { BuildIndex(); return; }
        boxes.clear(); spawnsT.clear(); spawnsCT.clear(); waypoints.clear(); parts.clear(); id = 0;
    }
    if (id == 1) BuildMirage(*this);
    else if (id == 2) BuildMini(*this);
    else { BuildDust(*this); if (id == 3) Scale(1.5f); else if (id == 4) Scale(2.2f); }
    BuildIndex();
}

bool Map::LoadModelMap(const char* file) {
    pengine::Blob blob;
    if (!pengine::FileSystem::Get().Read(pengine::AssetType::Models, file, blob) || blob.data.size() < 8) { LOG_WARN("Карта: файл %s не найден", file); return false; }
    const unsigned char* p = reinterpret_cast<const unsigned char*>(blob.data.data()); const unsigned char* e = p + blob.data.size();
    auto need = [&](size_t n) { return size_t(e - p) >= n; };
    auto U32 = [&]() { uint32_t v; std::memcpy(&v, p, 4); p += 4; return v; };
    auto F32 = [&]() { float v; std::memcpy(&v, p, 4); p += 4; return v; };
    if (std::memcmp(p, "PMAP", 4) != 0) return false; p += 4;
    uint32_t nm = U32();
    for (uint32_t i = 0; i < nm; ++i) {
        if (!need(136)) return false;
        MapPart mp; mp.name.assign(reinterpret_cast<const char*>(p), strnlen(reinterpret_cast<const char*>(p), 64)); p += 64;
        mp.tex.assign(reinterpret_cast<const char*>(p), strnlen(reinterpret_cast<const char*>(p), 64)); p += 64;
        mp.color = glm::vec4(F32(), F32(), F32(), F32());
        uint32_t nv = U32(), ni = U32();
        if (!need(size_t(nv) * 32 + size_t(ni) * 4)) return false;
        mp.mesh.vertices.resize(nv); mp.mesh.indices.resize(ni);
        for (uint32_t v = 0; v < nv; ++v) { auto& x = mp.mesh.vertices[v]; x.position = vec3(F32(), F32(), F32()); x.normal = vec3(F32(), F32(), F32()); x.uv = glm::vec2(F32(), F32()); }
        for (uint32_t k = 0; k < ni; ++k) mp.mesh.indices[k] = U32();
        if (gDetail < 0.999f && mp.mesh.indices.size() > 300) {   // упрощение: оставляем самые крупные треугольники
            auto& I0 = mp.mesh.indices; const auto& V0 = mp.mesh.vertices; const size_t nt0 = I0.size() / 3;
            std::vector<std::pair<float, uint32_t>> ar(nt0);
            for (size_t t = 0; t < nt0; ++t) ar[t] = {glm::length(glm::cross(V0[I0[t*3+1]].position - V0[I0[t*3]].position, V0[I0[t*3+2]].position - V0[I0[t*3]].position)), uint32_t(t)};
            size_t keep = std::max<size_t>(8, size_t(float(nt0) * gDetail));
            if (keep < nt0) {
                std::nth_element(ar.begin(), ar.begin() + long(keep), ar.end(), [](auto& a, auto& b) { return a.first > b.first; });
                std::sort(ar.begin(), ar.begin() + long(keep), [](auto& a, auto& b) { return a.second < b.second; });
                std::vector<uint32_t> ni; ni.reserve(keep * 3);
                for (size_t k = 0; k < keep; ++k) { uint32_t t = ar[k].second; ni.push_back(I0[t*3]); ni.push_back(I0[t*3+1]); ni.push_back(I0[t*3+2]); }
                I0.swap(ni);
            }
        }
        {   // режем на куски по пространству (<=6000 треугольников): 16-битные индексы, отсечение по кадру;
            // каждый кусок двусторонний: копия с обратным обходом и перевёрнутыми нормалями
            const auto& V = mp.mesh.vertices; const auto& I = mp.mesh.indices; const size_t nt = I.size() / 3;
            std::vector<uint32_t> ord(nt); for (size_t t = 0; t < nt; ++t) ord[t] = uint32_t(t);
            auto key = [&](uint32_t t) { vec3 c = (V[I[t * 3]].position + V[I[t * 3 + 1]].position + V[I[t * 3 + 2]].position) / 3.0f; return std::make_pair(int(std::floor(c.x / 14.0f)), int(std::floor(c.z / 14.0f))); };
            std::sort(ord.begin(), ord.end(), [&](uint32_t x, uint32_t y) { return key(x) < key(y); });
            for (size_t s = 0; s < nt; s += 6000) {
                MapPart cp; cp.name = mp.name; cp.tex = mp.tex; cp.color = mp.color;
                std::unordered_map<uint32_t, uint32_t> remap; std::vector<uint32_t> idx;
                for (size_t t = s; t < std::min(nt, s + 6000); ++t) for (int k = 0; k < 3; ++k) {
                    uint32_t o = I[ord[t] * 3 + size_t(k)]; auto it = remap.find(o);
                    if (it == remap.end()) { it = remap.emplace(o, uint32_t(cp.mesh.vertices.size())).first; cp.mesh.vertices.push_back(V[o]); }
                    idx.push_back(it->second);
                }
                const uint32_t n0 = uint32_t(cp.mesh.vertices.size());
                for (uint32_t v = 0; v < n0; ++v) { Vertex x = cp.mesh.vertices[v]; x.normal = -x.normal; cp.mesh.vertices.push_back(x); }
                cp.mesh.indices = idx;
                for (size_t k = 0; k + 2 < idx.size(); k += 3) { cp.mesh.indices.push_back(idx[k] + n0); cp.mesh.indices.push_back(idx[k + 2] + n0); cp.mesh.indices.push_back(idx[k + 1] + n0); }
                parts.push_back(std::move(cp));
            }
        }
    }
    if (!need(4)) return false;
    uint32_t nb = U32(); if (!need(size_t(nb) * 24)) return false;
    boxes.reserve(nb);
    for (uint32_t i = 0; i < nb; ++i) { vec3 a(F32(), F32(), F32()), b(F32(), F32(), F32()); boxes.push_back({a, b, 0}); }
    auto vl = [&](std::vector<vec3>& L) { uint32_t n = U32(); for (uint32_t i = 0; i < n && need(12); ++i) L.push_back(vec3(F32(), F32(), F32())); };
    vl(spawnsT); vl(spawnsCT); vl(waypoints);
    std::vector<vec3> pts; vl(pts); if (pts.size() < 5) return false;
    siteA = pts[0]; siteB = pts[1]; mid = pts[2]; baseT = pts[3]; baseCT = pts[4];
    if (!need(4)) return false; half = F32();
    return !spawnsT.empty() && !spawnsCT.empty();
}

void Map::BuildIndex() {
    gcell = 4.0f; gn = int(std::ceil(half * 2.0f / gcell)) + 2;
    cells.assign(size_t(gn) * gn, {}); stamp.assign(boxes.size(), 0); stampN = 0;
    auto ci = [&](float v) { return std::clamp(int(std::floor((v + half) / gcell)) + 1, 0, gn - 1); };
    for (size_t i = 0; i < boxes.size(); ++i) {
        const Box& b = boxes[i];
        int x0 = ci(b.mn.x), x1 = ci(b.mx.x), z0 = ci(b.mn.z), z1 = ci(b.mx.z);
        for (int z = z0; z <= z1; ++z) for (int x = x0; x <= x1; ++x) cells[size_t(z) * gn + x].push_back(int(i));
    }
}

void Map::Gather(float x0, float z0, float x1, float z1, std::vector<int>& out) const {
    out.clear(); if (cells.empty()) return;
    auto ci = [&](float v) { return std::clamp(int(std::floor((v + half) / gcell)) + 1, 0, gn - 1); };
    ++stampN; if (stampN > 2000000000) { std::fill(stamp.begin(), stamp.end(), 0); stampN = 1; }
    for (int z = ci(z0); z <= ci(z1); ++z) for (int x = ci(x0); x <= ci(x1); ++x)
        for (int i : cells[size_t(z) * gn + x]) if (stamp[size_t(i)] != stampN) { stamp[size_t(i)] = stampN; out.push_back(i); }
}

void Map::Scale(float k) {
    for (auto& b : boxes) { b.mn.x *= k; b.mn.z *= k; b.mx.x *= k; b.mx.z *= k; }
    for (auto& v : spawnsT) { v.x *= k; v.z *= k; } for (auto& v : spawnsCT) { v.x *= k; v.z *= k; } for (auto& v : waypoints) { v.x *= k; v.z *= k; }
    for (vec3* p : {&siteA, &siteB, &mid, &baseT, &baseCT}) { p->x *= k; p->z *= k; }
    half *= k;
}

void BuildDust(Map& M) { M.BuildDustImpl(); }

void Map::BuildDustImpl() {
    boxes.clear(); spawnsT.clear(); spawnsCT.clear(); waypoints.clear();
    auto B = [&](float x0, float z0, float x1, float z1, float h, int kind = 0, float y0 = 0.0f) {
        boxes.push_back({vec3(std::min(x0, x1), y0, std::min(z0, z1)), vec3(std::max(x0, x1), h, std::max(z0, z1)), kind});
    };
    const float H = 5.0f;
    // периметр
    B(-41, -41, 41, -40, 6); B(-41, 40, 41, 41, 6); B(-41, -40, -40, 40, 6); B(40, -40, 41, 40, 6);
    // передняя стена базы Т (z=26): проходы — запад (-34..-24), центр (-8..8), восток (24..34)
    B(-40, 26, -34, 27, H); B(-24, 26, -8, 27, H); B(8, 26, 24, 27, H); B(34, 26, 40, 27, H);
    // стены центрального коридора
    B(-16, -8, -15, 26, H); B(15, -8, 16, 26, H);
    // внутренняя стена длинного пути с «дверью» (z 8..12)
    B(27, -6, 28, 8, H); B(27, 12, 28, 26, H);
    // северная полоса (z=-12): выходы — B (-34..-24), центр на КТ (-4..4), A (28..38)
    B(-40, -12, -34, -11, H); B(-24, -12, -4, -11, H); B(4, -12, 28, -11, H); B(38, -12, 40, -11, H);
    // база КТ: боковые стены
    B(-10, -40, -9, -24, H); B(9, -40, 10, -24, H);
    // ящики: центр, база Т, пути, площадки A и B
    B(-2, 6, 2, 9, 1.2f, 1); B(6, 16, 8.5f, 18.5f, 2.4f, 1);
    B(-6, 32, -3, 34, 1.2f, 1); B(10, 34, 12.5f, 36.5f, 2.4f, 1); B(-20, 34, -18, 36, 1.2f, 1);
    B(20, 0, 22, 2, 1.2f, 1); B(33, 14, 35, 16, 1.2f, 1); B(31, -4, 34, -1, 2.4f, 1);
    B(-30, 5, -28, 7, 1.2f, 1); B(-24, -4, -21.5f, -1.5f, 2.4f, 1); B(-36, 12, -33, 14, 1.2f, 1);
    B(30, -24, 33, -21, 2.4f, 1); B(34, -32, 36, -30, 1.2f, 1); B(24, -20, 26, -18, 1.2f, 1); B(36, -22, 38, -20, 1.2f, 1);
    B(-33, -25, -30, -22, 2.4f, 1); B(-26, -33, -24, -31, 1.2f, 1); B(-36, -18, -34, -16, 1.2f, 1); B(-37, -30, -34.5f, -28, 1.2f, 1);
    B(22, -30, 27, -27, 0.6f, 2); B(-27, -29, -22, -26, 0.6f, 2);              // площадки-ступени
    B(-4, -30, 4, -28, 1.2f, 1);                                                // ящик у КТ

    for (int i = 0; i < 8; ++i) spawnsT.push_back(vec3(-14.0f + 4.0f * i, 0.05f, 35.0f));
    for (int i = 0; i < 8; ++i) spawnsCT.push_back(vec3(-7.0f + 2.0f * i, 0.05f, -36.0f));
    const vec3 wp[] = {{0, 0, 32}, {-29, 0, 30}, {29, 0, 30}, {0, 0, 14}, {0, 0, -4}, {-29, 0, 10}, {-29, 0, -8}, {33, 0, 10}, {22, 0, 4},
                       {30, 0, -8}, {0, 0, -18}, {-29, 0, -20}, {31, 0, -18}, {-20, 0, -26}, {20, 0, -26}, {0, 0, -34}, {-22, 0, 20}, {22, 0, 20}};
    waypoints.assign(std::begin(wp), std::end(wp));
    half = 40.0f; siteA = vec3(31, 0, -26); siteB = vec3(-29, 0, -27); mid = vec3(0, 0, -4); baseT = vec3(0, 0, 33); baseCT = vec3(0, 0, -34);
}

void BuildMirage(Map& M) {
    M.boxes.clear(); M.spawnsT.clear(); M.spawnsCT.clear(); M.waypoints.clear(); M.half = 36.0f;
    auto B = [&](float x0, float z0, float x1, float z1, float h, int kind = 0) { M.boxes.push_back({vec3(std::min(x0, x1), 0, std::min(z0, z1)), vec3(std::max(x0, x1), h, std::max(z0, z1)), kind}); };
    const float H = 5.0f;
    B(-37, -37, 37, -36, 6); B(-37, 36, 37, 37, 6); B(-37, -36, -36, 36, 6); B(36, -36, 37, 36, 6);
    // две линии стен с проходами: слева, центр (мид), справа
    B(-36, 14, -22, 15, H); B(-14, 14, -6, 15, H); B(6, 14, 14, 15, H); B(22, 14, 36, 15, H);
    B(-36, -14, -26, -13, H); B(-18, -14, -10, -13, H); B(10, -14, 18, -13, H); B(26, -14, 36, -13, H);
    // здания у бомбплейсов
    B(-36, -26, -28, -25, H); B(28, -26, 36, -25, H); B(-12, -36, -11, -26, H); B(11, -36, 12, -26, H);
    // «окно» и ящики в мидe, на плейсах и в базах
    B(-4, -2, 4, -1, 1.1f, 1); B(-8, 6, -6, 8, 1.2f, 1); B(6, 6, 8, 8, 2.4f, 1); B(-3, -9, 3, -7, 2.4f, 1);
    B(20, -30, 23, -28, 1.2f, 1); B(26, -22, 29, -19, 2.4f, 1); B(-23, -30, -20, -28, 1.2f, 1); B(-29, -22, -26, -19, 2.4f, 1);
    B(-30, 4, -27, 6, 1.2f, 1); B(27, 2, 30, 4, 1.2f, 1); B(-18, 24, -15, 26, 1.2f, 1); B(15, 24, 18, 26, 1.2f, 1); B(-2, 26, 2, 28, 1.2f, 1);
    B(-34, -8, -31, -6, 1.2f, 1); B(31, -8, 34, -6, 1.2f, 1); B(-3, -22, 3, -20, 1.2f, 1);
    for (int i = 0; i < 8; ++i) M.spawnsT.push_back(vec3(-12.0f + 3.4f * i, 0.05f, 31.0f));
    for (int i = 0; i < 8; ++i) M.spawnsCT.push_back(vec3(-6.0f + 1.7f * i, 0.05f, -32.0f));
    const vec3 wp[] = {{0, 0, 29}, {-30, 0, 24}, {30, 0, 24}, {-18, 0, 15}, {0, 0, 16}, {18, 0, 15}, {-30, 0, 4}, {0, 0, 6}, {30, 0, 4}, {-22, 0, -8}, {0, 0, -5}, {22, 0, -8},
                       {-30, 0, -20}, {30, 0, -20}, {-22, 0, -31}, {22, 0, -31}, {0, 0, -30}, {-14, 0, -18}, {14, 0, -18}};
    M.waypoints.assign(std::begin(wp), std::end(wp));
    M.siteA = vec3(24, 0, -25); M.siteB = vec3(-24, 0, -25); M.mid = vec3(0, 0, 0); M.baseT = vec3(0, 0, 30); M.baseCT = vec3(0, 0, -31);
}

void BuildMini(Map& M) {
    M.boxes.clear(); M.spawnsT.clear(); M.spawnsCT.clear(); M.waypoints.clear(); M.half = 20.0f;
    auto B = [&](float x0, float z0, float x1, float z1, float h, int kind = 0) { M.boxes.push_back({vec3(std::min(x0, x1), 0, std::min(z0, z1)), vec3(std::max(x0, x1), h, std::max(z0, z1)), kind}); };
    const float H = 5.0f;
    B(-21, -21, 21, -20, 6); B(-21, 20, 21, 21, 6); B(-21, -20, -20, 20, 6); B(20, -20, 21, 20, 6);
    B(-12, 6, -4, 7, H); B(4, 6, 12, 7, H); B(-12, -7, -4, -6, H); B(4, -7, 12, -6, H);
    B(-2, -2, 2, 2, 1.2f, 1); B(-16, 0, -14, 2, 1.2f, 1); B(14, -2, 16, 0, 1.2f, 1); B(-8, 12, -6, 14, 1.2f, 1); B(6, -14, 8, -12, 1.2f, 1); B(-1, 12, 1, 14, 2.4f, 1); B(-1, -14, 1, -12, 2.4f, 1);
    for (int i = 0; i < 6; ++i) M.spawnsT.push_back(vec3(-7.0f + 2.8f * i, 0.05f, 17.0f));
    for (int i = 0; i < 6; ++i) M.spawnsCT.push_back(vec3(-7.0f + 2.8f * i, 0.05f, -17.0f));
    const vec3 wp[] = {{0, 0, 15}, {-16, 0, 10}, {16, 0, 10}, {0, 0, 9}, {-16, 0, -2}, {16, 0, 2}, {0, 0, -9}, {-16, 0, -10}, {16, 0, -10}, {0, 0, -15}, {-8, 0, 0}, {8, 0, 0}};
    M.waypoints.assign(std::begin(wp), std::end(wp));
    M.siteA = vec3(13, 0, -12); M.siteB = vec3(-13, 0, -12); M.mid = vec3(0, 0, 4); M.baseT = vec3(0, 0, 15); M.baseCT = vec3(0, 0, -15);
}

bool Map::Raycast(const vec3& o, const vec3& d, float maxT, float& tHit) const {
    float best = maxT; bool hit = false;
    if (cells.empty()) { for (auto& b : boxes) { float t; if (RayAabb(o, d, b.mn, b.mx, t) && t < best && t >= 0.0f) { best = t; hit = true; } } }
    else {
        static thread_local std::vector<int> cand; const float step = gcell * 0.45f; int lx = -999999, lz = -999999;
        auto ci = [&](float v) { return std::clamp(int(std::floor((v + half) / gcell)) + 1, 0, gn - 1); };
        ++stampN; if (stampN > 2000000000) { std::fill(stamp.begin(), stamp.end(), 0); stampN = 1; }
        for (float s = 0.0f; s <= best + step; s += step) {
            vec3 q = o + d * std::min(s, maxT); int cx = ci(q.x), cz = ci(q.z);
            if (cx == lx && cz == lz) continue; lx = cx; lz = cz;
            // соседние клетки тоже: луч шагает с запасом, поэтому проверяем клетку и 8 соседей
            for (int dz = -1; dz <= 1; ++dz) for (int dx = -1; dx <= 1; ++dx) {
                int x = cx + dx, z = cz + dz; if (x < 0 || z < 0 || x >= gn || z >= gn) continue;
                for (int i : cells[size_t(z) * gn + x]) {
                    if (stamp[size_t(i)] == stampN) continue; stamp[size_t(i)] = stampN;
                    const Box& b = boxes[size_t(i)]; float t; if (RayAabb(o, d, b.mn, b.mx, t) && t < best && t >= 0.0f) { best = t; hit = true; }
                }
            }
            if (s > maxT) break;
        }
    }
    // пол
    if (d.y < -1e-6f && o.y > 0.0f) { float t = -o.y / d.y; if (t < best) { best = t; hit = true; } }
    if (hit) tHit = best; return hit;
}

bool Map::Visible(const vec3& a, const vec3& b) const {
    vec3 d = b - a; float len = glm::length(d); if (len < 1e-4f) return true;
    float t; return !Raycast(a, d / len, len, t);
}

void Map::Move(vec3& pos, vec3& vel, float r, float h, float dt, bool& onGround) const {
    onGround = false;
    auto overlaps = [&](const Box& b) {
        return pos.x + r > b.mn.x && pos.x - r < b.mx.x && pos.z + r > b.mn.z && pos.z - r < b.mx.z && pos.y + h > b.mn.y && pos.y < b.mx.y;
    };
    static thread_local std::vector<int> cand;
    for (int axis : {0, 2}) {
        pos[axis] += vel[axis] * dt;
        Gather(pos.x - r - 0.05f, pos.z - r - 0.05f, pos.x + r + 0.05f, pos.z + r + 0.05f, cand);
        for (int bi : cand) {
            const Box& b = boxes[size_t(bi)];
            if (!overlaps(b)) continue;
            if (b.mx.y - pos.y <= 0.45f && b.mx.y > pos.y) { pos.y = b.mx.y; continue; }           // ступенька / низкий ящик: подняться
            if (vel[axis] > 0) pos[axis] = b.mn[axis] - r - 1e-3f; else if (vel[axis] < 0) pos[axis] = b.mx[axis] + r + 1e-3f;
            vel[axis] = 0.0f;
        }
    }
    pos.y += vel.y * dt;
    Gather(pos.x - r - 0.05f, pos.z - r - 0.05f, pos.x + r + 0.05f, pos.z + r + 0.05f, cand);
    for (int bi : cand) {
        const Box& b = boxes[size_t(bi)];
        if (!overlaps(b)) continue;
        if (vel.y <= 0.0f) { pos.y = b.mx.y; onGround = true; } else pos.y = b.mn.y - h - 1e-3f;
        vel.y = 0.0f;
    }
    if (pos.y <= 0.0f) { pos.y = 0.0f; if (vel.y < 0) vel.y = 0.0f; onGround = true; }
    pos.x = std::clamp(pos.x, -half + r, half - r); pos.z = std::clamp(pos.z, -half + r, half - r);
}

} // namespace shooter
