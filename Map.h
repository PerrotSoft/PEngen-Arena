#pragma once
// Карта «из кубиков» в духе Dust 2: база Т на юге, база КТ на севере, два бомбплейса (A справа, B слева),
// три пути (длинный справа, центр, тоннель слева). Единицы — метры, Y вверх.
#include <vector>
#include <string>
#include <glm/glm.hpp>
#include "core/Types.h"

namespace shooter {
using glm::vec3;

struct Box { vec3 mn, mx; int kind; };            // kind: 0 стена, 1 ящик, 2 площадка/ступень
struct MapPart { std::string name, tex; glm::vec4 color{1.0f}; MeshData mesh; };
struct Map {
    std::vector<MapPart> parts;                    // готовые 3D-части (карты из модели); если пусто — рисуем коробки
    std::vector<Box> boxes;
    std::vector<vec3> spawnsT, spawnsCT;           // точки возрождения
    std::vector<vec3> waypoints;                   // для ботов
    float half = 40.0f;                            // половина размера арены
    vec3 siteA{0.0f}, siteB{0.0f}, mid{0.0f}, baseT{0.0f}, baseCT{0.0f};   // бомбплейсы, центр, базы (флаги)
    static constexpr int kCount = 7;
    static const char* Name(int id) { static const char* n[] = {"Dust (классика, средняя)", "Мираж-лайт (упрощённая)", "Мини-арена (маленькая)", "Dust XL (большая)", "Dust XXL (гигантская)", "Dust 2 (3D-модель)", "Mirage (3D-модель)"}; return n[id < 0 || id >= kCount ? 0 : id]; }

    void Build(int id = 0);
    static inline float gDetail = 1.0f;            // доля полигонов у карт из моделей (настройка «Детализация карт»)
    bool LoadModelMap(const char* file);
    void BuildIndex();
    // сетка для быстрого поиска коробок
    std::vector<std::vector<int>> cells; int gn = 0; float gcell = 4.0f; mutable std::vector<int> stamp; mutable int stampN = 0;
    void Gather(float x0, float z0, float x1, float z1, std::vector<int>& out) const;
    void Scale(float k);
    void BuildDustImpl();
    // Луч: o + d*t, d нормализован. Возвращает ближайшее пересечение со статикой (t < maxT).
    bool Raycast(const vec3& o, const vec3& d, float maxT, float& tHit) const;
    // Видимость между точками (пуля/ИИ).
    bool Visible(const vec3& a, const vec3& b) const;
    // Кинематическое движение персонажа (ящик radius × height) с коллизией по осям и подъёмом на ступеньки.
    void Move(vec3& pos, vec3& vel, float radius, float height, float dt, bool& onGround) const;
};

// Пересечение луча с AABB (метод плит). Возвращает true и t входа.
bool RayAabb(const vec3& o, const vec3& d, const vec3& mn, const vec3& mx, float& t);
} // namespace shooter
