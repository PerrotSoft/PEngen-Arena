#pragma once
// ===========================================================================
// ОРУЖИЕ. Таблица ниже — единственное место, где задаются параметры; чтобы добавить новое оружие,
// допишите строку в kWeapons (и константу в enum W) — всё остальное (меню, HUD, магазин) подхватится само.
// ===========================================================================
#include <glm/glm.hpp>

namespace shooter {

enum W { W_Knife, W_Katana, W_Butterfly, W_SuperKatana, W_GoldKatana, W_GoldKnife, W_GoldButterfly, W_RainbowKnife,
         W_Pistol, W_PistolSil, W_AK47, W_Shotgun, W_AWP, W_AWPSil, W_Banana, W_AKElite, W_Frag, W_Flash, W_Count };

struct WeaponDef {
    const char* name;
    int slot;              // 0 — ближний бой, 1 — пистолет, 2 — основное
    bool melee;
    int dmg;               // урон за попадание (дробь: за одну дробинку)
    float headMul;         // множитель урона в голову
    float cd;              // пауза между выстрелами/ударами, сек
    int mag, reserve;      // патронов в обойме / запас
    float reload;          // перезарядка, сек
    float spread;          // разброс (радианы-ish), стоя
    float moveSpread;      // добавка к разбросу при движении
    int pellets;           // дробинок за выстрел
    float range;           // дальность: удар (м) или максимум для дробовика (метры спада урона)
    bool autoFire, silenced, scope;
    int price;             // цена в монетах (0 — выдано сразу)
    glm::vec3 size;        // размер модели от первого лица (x вбок, y вверх, z вперёд), м
    glm::vec3 color;
    bool gold, rainbow;
    int model;             // индекс в kModels (3D-модель от первого лица), -1 — собирается из кубиков
};

// ===========================================================================
// 3D-МОДЕЛИ ОРУЖИЯ. Чтобы добавить модель: положите файл в Pengine/Models, текстуры в Pengine/Textures,
// допишите строку в kModels и укажите её номер в последнем поле оружия (kWeapons). Всё.
//   scale  — масштаб (подберите, чтобы оружие было ~0.3–1 м);   center — точка модели, которая держится «в руке»;
//   orient — 0: ствол вдоль оси Z модели, 1: клинок вдоль оси Y модели (ножи), 2: ствол вдоль -Z (если модель смотрит «в камеру», поставьте 2);
//   шаблоны текстур: {mat} заменяется на имя материала подмеша; пустая строка — карты нет;
//   skip   — имя подмеша, который не показывать (например пули).
// ===========================================================================
struct ModelDef {
    const char* key; const char* file; float scale; glm::vec3 center; int orient;
    const char* tex; const char* nrm; const char* rough; const char* metal;
    glm::vec3 tint; float metallic; const char* skip;
};
inline const ModelDef kModels[] = {
 { "knife",  "HuntingKnife.fbx",  0.085f, {0.10f, 1.30f, 0.10f}, 1, "Knife_{mat}_BaseColor.jpeg", "Knife_{mat}_Normal.jpeg", "Knife_{mat}_Roughness.jpeg", "Knife_{mat}_Metallic.jpeg", {1,1,1}, 0.6f, "" },
 { "ak",     "AK47.fbx",          0.95f,  {0.0f, 0.10f, -0.05f}, 0, "ak47_Albedo.png", "ak47_Normal.png", "ak47_Roughness.png", "ak47_Metallic.png", {1,1,1}, 0.6f, "bullets" },
 { "awp",    "AWP.glb",           0.95f,  {0.0f, 0.03f, 0.05f},  0, "AWP_tex_chr_prop1318_00_diff_2.png", "", "", "", {1,1,1}, 0.6f, "" },
 { "banana", "Banana_Rifle.glb",  0.0075f,{0.0f, 2.0f, 14.0f},   0, "", "", "", "", {0.85f, 0.68f, 0.08f}, 0.1f, "" },
};
constexpr int kModelCount = int(sizeof(kModels) / sizeof(kModels[0]));

// СКИНЫ: оттенок/блеск, применяется к любому оружию. Добавьте строку — появится в меню «Снаряжение».
struct SkinDef { const char* name; glm::vec3 tint; float metallic, glow; bool rainbow; };
inline const SkinDef kSkins[] = {
 { "Стандарт",  {1.00f,1.00f,1.00f}, -1.0f, 0.0f, false },
 { "Золото",    {1.00f,0.80f,0.20f},  1.0f, 0.25f, false },
 { "Красный",   {1.00f,0.22f,0.22f},  0.5f, 0.0f, false },
 { "Синий",     {0.30f,0.50f,1.00f},  0.5f, 0.0f, false },
 { "Неон",      {0.30f,1.00f,0.45f},  0.3f, 0.6f, false },
 { "Чёрный",    {0.16f,0.16f,0.18f},  0.8f, 0.0f, false },
 { "Радуга",    {1.00f,1.00f,1.00f},  0.6f, 0.5f, true  },
};
constexpr int kSkinCount = int(sizeof(kSkins) / sizeof(kSkins[0]));

inline const WeaponDef kWeapons[W_Count] = {
 //  name              slot melee dmg head  cd    mag res reload spread  move  pel range  auto  sil   scope price  size                    color                   gold  rainbow
 { "Нож",             0, true,  35, 1.0f, 0.12f, 0,  0, 0.0f, 0.0f,  0.0f, 1, 2.0f, true,  false, false, 0,    {0.02f,0.07f,0.34f}, {0.75f,0.77f,0.80f}, false, false, 0 },
 { "Катана",          0, true,  55, 1.0f, 0.75f, 0,  0, 0.0f, 0.0f,  0.0f, 1, 3.4f, false, false, false, 0,    {0.02f,0.05f,0.85f}, {0.85f,0.88f,0.95f}, false, false, -1 },
 { "Нож-бабочка",     0, true,  60, 1.0f, 0.30f, 0,  0, 0.0f, 0.0f,  0.0f, 1, 1.7f, false, false, false, 0,    {0.03f,0.08f,0.30f}, {0.70f,0.72f,0.78f}, false, false, -1 },
 { "Супер-катана",    0, true,  80, 1.0f, 0.55f, 0,  0, 0.0f, 0.0f,  0.0f, 1, 3.9f, false, false, false, 250,  {0.02f,0.05f,0.95f}, {0.55f,0.80f,1.00f}, false, false, -1 },
 { "Золотая катана",  0, true, 100, 1.0f, 0.30f, 0,  0, 0.0f, 0.0f,  0.0f, 1, 4.4f, true,  false, false, 900,  {0.02f,0.05f,0.95f}, {1.00f,0.80f,0.20f}, true,  false, -1 },
 { "Золотой нож",     0, true, 100, 1.0f, 0.07f, 0,  0, 0.0f, 0.0f,  0.0f, 1, 2.6f, true,  false, false, 700,  {0.02f,0.07f,0.36f}, {1.00f,0.80f,0.20f}, true,  false, 0 },
 { "Золотая бабочка", 0, true, 100, 1.0f, 0.12f, 0,  0, 0.0f, 0.0f,  0.0f, 1, 2.4f, true,  false, false, 800,  {0.03f,0.08f,0.32f}, {1.00f,0.80f,0.20f}, true,  false, -1 },
 { "Радужный нож",    0, true, 150, 1.0f, 0.05f, 0,  0, 0.0f, 0.0f,  0.0f, 1, 5.0f, true,  false, false, 2500, {0.03f,0.09f,0.45f}, {1.00f,1.00f,1.00f}, false, true , 0 },
 { "Пистолет",        1, false, 25, 2.4f, 0.17f, 12, 72, 1.5f, 0.004f, 0.012f, 1, 0.0f, false, false, false, 0,    {0.03f,0.12f,0.18f}, {0.20f,0.20f,0.22f}, false, false, -1 },
 { "Пистолет (глуш.)",1, false, 22, 2.4f, 0.26f, 12, 72, 1.6f, 0.003f, 0.010f, 1, 0.0f, false, true,  false, 150,  {0.03f,0.12f,0.30f}, {0.15f,0.15f,0.17f}, false, false, -1 },
 { "АК-47",           2, false, 14, 2.0f, 0.083f,30,150, 2.4f, 0.018f, 0.030f, 1, 0.0f, true,  false, false, 0,    {0.04f,0.14f,0.80f}, {0.35f,0.24f,0.14f}, false, false, 1 },
 { "Дробовик",        2, false, 14, 1.0f, 0.90f, 6, 36,  0.5f, 0.060f, 0.040f, 8, 22.0f,false, false, false, 120,  {0.05f,0.10f,0.85f}, {0.30f,0.20f,0.12f}, false, false, -1 },
 { "AWP",             2, false, 50, 2.0f, 1.40f, 5, 25,  2.6f, 0.030f, 0.080f, 1, 0.0f, false, false, true,  300,  {0.04f,0.12f,1.05f}, {0.18f,0.30f,0.18f}, false, false, 2 },
 { "AWP (глуш.)",     2, false, 50, 2.0f, 1.55f, 5, 25,  2.7f, 0.030f, 0.080f, 1, 0.0f, false, true,  true,  500,  {0.04f,0.12f,1.20f}, {0.12f,0.22f,0.12f}, false, false, 2 },
 // Банан: урон x2, самый дорогой пистолет (3000 монет); ещё редко появляется из «Пистолета (глуш.)» при выдаче/подборе (price -1 — не продаётся)
 { "Банан-пистолет",  1, false, 44, 2.4f, 0.26f, 12, 72, 1.6f, 0.003f, 0.010f, 1, 0.0f, false, true,  true,  3000, {0.03f,0.12f,0.30f}, {0.90f,0.75f,0.10f}, false, false, 3 },
 // АК-47 Элита: прицел + глушитель, самое дорогое оружие
 { "АК-47 Элита",     2, false, 20, 2.0f, 0.083f,30,150, 2.2f, 0.012f, 0.025f, 1, 0.0f, true,  true,  true,  5000, {0.04f,0.14f,0.90f}, {0.20f,0.20f,0.22f}, false, false, 1 },
 // Гранаты (слот 0 вместо ножа): бросок на ЛКМ, 3 штуки
 { "Осколочная граната", 0, false, 0, 1.0f, 0.8f, 1, 2, 1.0f, 0.0f, 0.0f, 1, 0.0f, false, false, false, 200, {0.05f,0.08f,0.08f}, {0.22f,0.38f,0.18f}, false, false, -1 },
 { "Светошумовая (флэш)", 0, false, 0, 1.0f, 0.8f, 1, 2, 1.0f, 0.0f, 0.0f, 1, 0.0f, false, false, false, 150, {0.05f,0.08f,0.08f}, {0.85f,0.86f,0.92f}, false, false, -1 },
};
inline bool IsGrenade(int w) { return w == W_Frag || w == W_Flash; }
constexpr float kBananaChance = 0.10f;      // шанс превращения

inline const WeaponDef& Wpn(int id) { return kWeapons[id < 0 || id >= W_Count ? W_Pistol : id]; }
} // namespace shooter
