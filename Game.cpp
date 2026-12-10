#include "Game.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <GLFW/glfw3.h>
#include "core/Log.h"
#include "engine/PeObjects.h"
#include "engine/RenderSystem.h"
#include "assets/ModelAsset.h"

using namespace engine;
namespace shooter {

static float Rand01() { return float(std::rand()) / float(RAND_MAX); }
static float WrapDeg(float a) { while (a > 180.0f) a -= 360.0f; while (a < -180.0f) a += 360.0f; return a; }
static vec3 Dir(float yawDeg, float pitchDeg) {
    float y = glm::radians(yawDeg), p = glm::radians(pitchDeg);
    return glm::normalize(vec3(std::cos(y) * std::cos(p), std::sin(p), std::sin(y) * std::cos(p)));
}
// Поворот сущности по базису: колонки = образы осей X, Y модели.
static vec3 EulerFromBasis(const vec3& x, const vec3& y) {
    vec3 z = glm::cross(x, y);
    return glm::eulerAngles(glm::quat_cast(glm::mat3(x, y, z)));
}

// SpawnObject помечает материал «не задан» (виден фиолетово-зелёной клеткой), пока его не выставят явно
static void Mat(ecs::World& w, ecs::Entity e) { if (auto* po = w.Reg().Get<PEObject>(e)) po->hasMaterial = true; }

// ============================================================ запуск ============================================================
void GameSystem::Init(ecs::World& w) {
    w_ = &w; assets_ = w.Get<AssetSystem>(); win_ = w.Resource<Window>(); cam_ = w.Resource<scene::Camera>();
    LOG_INFO("Игра[1/6]: Init начат");
    std::srand(unsigned(glfwGetTime() * 1000.0));
    { static const float md[] = {0.15f, 0.35f, 0.65f, 1.0f}; Map::gDetail = md[glm::clamp(set_.mapDetail, 0, 3)]; }
    map_.Build();
    LOG_INFO("Игра[2/6]: карта построена");
    // анимации из отдельных файлов подключаем к модели персонажа (кости сопоставляются по имени)
#if defined(ARENA_HAS_ADDCLIPS)
    int a = assets::AddClipsFromFile("Vanguard.fbx", "Anim_Walk.fbx", "walk");
    int b = assets::AddClipsFromFile("Vanguard.fbx", "Anim_Fire.fbx", "fire");
#else
    int a = 0, b = 0;      // старый SDK без AddClipsFromFile: персонажи — кубы без анимации (пересоберите SDK с новым движком)
#endif
#if defined(ARENA_HAS_ADDCLIPS)
    LOG_INFO("Игра[3/6]: загрузка модели персонажа");
    auto asset = assets::LoadModelAsset("Vanguard.fbx");
#else
    std::shared_ptr<const assets::ModelAsset> asset;      // старый SDK: анимаций нет — показываем Vanguard статично (T-поза) с процедурным покачиванием
#endif
    modelOk_ = asset && asset->Skinned() && a > 0 && b > 0;
    if (asset) {
        clipWalk_ = asset->FindClip("walk"); clipFire_ = asset->FindClip("fire");
        for (size_t i = 0; i < asset->bones.size(); ++i) if (asset->bones[i].name == "mixamorig:RightHand") handBone_ = int(i);
    }
    staticModel_ = !modelOk_;
    if (!modelOk_) LOG_WARN("Игра: анимации персонажа недоступны — модель Vanguard показывается статично (пересоберите SDK с новым движком для анимаций)");
    rs_ = w.Get<RenderSystem>(); sh_ = w.Get<ShaderSystem>(); cfg_ = w.Resource<pengine::Config>();
    LOG_INFO("Игра[4/6]: строим мир");
    BuildWorld();
    LOG_INFO("Игра[5/6]: мир готов");
    win_->SetTouchEmulation(std::getenv("PENGINE_TOUCH") != nullptr);
#if defined(__ANDROID__)
    touch_ = true;                                    // сенсорное управление — только на Android (на ПК даже с тач-экраном работает мышь)
#else
    touch_ = std::getenv("PENGINE_TOUCH") != nullptr; // на ПК тач-управление включается только переменной PENGINE_TOUCH=1
#endif
#if defined(GAME_RELEASE)
    const char* modeName = "Release";
#else
    const char* modeName = "Debug";
#endif
    touchAuto_ = touch_; ResetTouchLayout(); LoadSettings(); LoadKeys(); LoadProgress();
    if (audio_.Init()) { sndAK_ = audio_.Load("Sounds/ak_shot.wav"); sndGun_ = audio_.Load("Sounds/gun_shot.wav"); sndStep_ = audio_.Load("Sounds/step.wav"); }
    ApplySettings();
    LOG_INFO("Игра[6/6]: готова (%s, касания: %s)", modeName, touch_ ? "да" : "нет");
#if defined(GAME_DEBUG)
    if (std::getenv("ARENA_DUMP")) for (const char* fn : {"HuntingKnife.fbx", "AK47.fbx", "AWP.glb"}) {
        auto a = assets::LoadModelAsset(fn); if (!a) { LOG_INFO("DUMP %s: не загрузилась", fn); continue; }
        for (size_t i = 0; i < a->meshes.size(); ++i) {
            vec3 lo(1e9f), hi(-1e9f); for (auto& v : a->meshes[i].mesh.vertices) { lo = glm::min(lo, v.position); hi = glm::max(hi, v.position); }
            int mi = a->meshes[i].material; const char* mn = mi >= 0 ? a->materials[size_t(mi)].name.c_str() : "-"; const char* tx = mi >= 0 ? a->materials[size_t(mi)].texture.c_str() : "-";
            LOG_INFO("DUMP %s mesh %zu '%s' mat '%s' tex '%s' emb %d verts %zu min %.3f %.3f %.3f max %.3f %.3f %.3f", fn, i, a->meshes[i].name.c_str(), mn, tx, mi >= 0 ? a->materials[size_t(mi)].embeddedImage : -1, a->meshes[i].mesh.vertices.size(), lo.x, lo.y, lo.z, hi.x, hi.y, hi.z);
        }
    }
    if (const char* a = std::getenv("ARENA_AUTO")) {      // тест без мыши: ARENA_AUTO=host | offline | 127.0.0.1
        std::string m = a;
        if (const char* rl = std::getenv("ARENA_RELAY")) { relayText_ = rl; relayOn_ = true; }
        if (const char* e = std::getenv("ARENA_MODE")) mode_ = std::atoi(e) % M_Count;
        if (const char* e = std::getenv("ARENA_MAP")) mapId_ = std::atoi(e) % Map::kCount;
        if (const char* e = std::getenv("ARENA_TEAM")) myTeam_ = std::atoi(e) & 1;
        if (const char* e = std::getenv("ARENA_TIMELIM")) timeLimit_ = std::atoi(e);
        if (m == "host") StartHost(); else if (m == "offline") StartOffline();
        else if (m.find('#') != std::string::npos) { net::Addr ad; size_t hs = m.find('#'); if (net::Parse(m.substr(0, hs), ad, 27020)) StartClientRelay(ad, m.substr(hs + 1)); }
        else { net::Addr ad; if (net::Parse(m, ad, 27015)) StartClient(ad); }
        if (const char* e = std::getenv("ARENA_TIMESEC")) matchT_ = float(std::atof(e));
    }
#endif
    ApplyServerEnv();
}

void GameSystem::Shutdown(ecs::World&) {
    audio_.Shutdown();
    if (role_ == Role::Host) { net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(8); wr.U8(255); HostBroadcast(wr); }
    sock_.Close();
}

void GameSystem::PlayAt(int snd, const vec3& pos, float vol, float pitch) {
    if (snd < 0 || !cam_) return;
    vec3 d = pos - cam_->position; float dist = glm::length(d);
    float v = vol * std::pow(glm::clamp(1.0f - dist / 38.0f, 0.0f, 1.0f), 1.5f); if (v < 0.01f) return;
    float pan = dist > 0.1f ? glm::clamp(glm::dot(d / dist, cam_->Right()), -1.0f, 1.0f) * 0.8f : 0.0f;
    audio_.Play(snd, v, pitch, pan);
}

void GameSystem::PlayShotSound(int w, const vec3& pos, bool local) {
    int id = sndGun_; float vol = 1.0f, pitch = 1.0f;
    const float jit = 1.0f + (Rand01() - 0.5f) * 0.08f;
    switch (w) {
    case W_AK47: id = sndAK_; vol = 0.85f; pitch = jit; break;
    case W_AKElite: id = sndAK_; vol = 0.25f; pitch = 1.3f * jit; break;
    case W_Pistol: pitch = 1.15f * jit; break;
    case W_Banana: pitch = 1.5f * jit; vol = 0.3f; break;
    case W_PistolSil: pitch = 1.8f * jit; vol = 0.22f; break;
    case W_Shotgun: pitch = 0.55f * jit; break;
    case W_AWP: pitch = 0.5f * jit; break;
    case W_AWPSil: pitch = 0.85f * jit; vol = 0.22f; break;
    default: id = sndStep_; pitch = 0.6f; vol = 0.9f; break;     // удар холодным оружием
    }
    if (local) audio_.Play(id, vol, pitch, 0.0f); else PlayAt(id, pos, vol, pitch);
}

static std::string Fill(const char* tpl, const std::string& mat) {
    std::string s = tpl; size_t p = s.find("{mat}"); if (p != std::string::npos) s.replace(p, 5, mat); return s;
}

void GameSystem::LoadWeaponModels() {
    auto& reg = w_->Reg();
    for (int m = 0; m < kModelCount; ++m) {
        const ModelDef& d = kModels[m]; wm_[m].e.clear();
        auto a = assets::LoadModelAsset(d.file);
        if (!a) { LOG_WARN("Игра: модель %s не загрузилась — будет упрощённая", d.file); continue; }
        for (size_t i = 0; i < a->meshes.size(); ++i) {
            const auto& sm = a->meshes[i];
            if (d.skip[0] && sm.name == d.skip) continue;
            ecs::Entity e = SpawnObject(*w_, "primitive:cube", std::string(d.key) + "_" + std::to_string(i), vec3(0, -50, 0)); Mat(*w_, e);
            auto* mr = reg.Get<MeshRenderer>(e); if (!mr) continue;
            mr->mesh = assets_->AddMesh(std::string("wm_") + d.key + std::to_string(i), sm.mesh);
            mr->castShadow = false; mr->visible = false; mr->color = vec4(d.tint, 1.0f); mr->roughness = 0.5f; mr->metallic = d.metallic;
            const std::string mat = sm.material >= 0 ? a->materials[size_t(sm.material)].name : "";
            if (d.tex[0]) mr->texture = assets_->Texture(Fill(d.tex, mat));
            if (d.nrm[0]) mr->maps[0] = assets_->Texture(Fill(d.nrm, mat));
            if (d.rough[0]) mr->maps[1] = assets_->Texture(Fill(d.rough, mat));
            if (d.metal[0]) mr->maps[2] = assets_->Texture(Fill(d.metal, mat));
            wm_[m].e.push_back(e);
        }
    }
}

void GameSystem::RebuildMap() {
    auto& reg = w_->Reg();
    for (auto e : mapEnts_) reg.Destroy(e);
    mapEnts_.clear();
    ClearObjectives();
    if (!map_.parts.empty()) {
        // карта из 3D-модели: видимая геометрия отдельно, столкновения — коробки из того же файла
        {
            const std::string sz2 = std::to_string(int(map_.half * 2 + 40));
            ecs::Entity fl = SpawnObject(*w_, ("primitive:plane:" + sz2 + ":" + std::to_string(int(map_.half) + 20)).c_str(), "Пол", vec3(0, -0.03f, 0)); Mat(*w_, fl);
            if (auto* mr = reg.Get<MeshRenderer>(fl)) { mr->color = vec4(0.62f, 0.54f, 0.40f, 1.0f); mr->roughness = 0.95f; }
            mapEnts_.push_back(fl);
        }
        for (size_t i = 0; i < map_.parts.size(); ++i) {
            auto& pt = map_.parts[i];
            ecs::Entity e = SpawnObject(*w_, "primitive:cube", "Карта_" + pt.name, vec3(0)); Mat(*w_, e);
            auto* mr = reg.Get<MeshRenderer>(e); if (!mr) continue;
            mr->mesh = assets_->AddMesh("map" + std::to_string(mapId_) + "_" + std::to_string(i), pt.mesh);
            mr->color = pt.color; mr->roughness = 0.9f; mr->metallic = 0.0f;
            if (!pt.tex.empty()) mr->texture = assets_->Texture(pt.tex);
            mapEnts_.push_back(e);
        }
        if (mode_ != M_Classic) BuildObjectives();
        return;
    }
    const std::string sz = std::to_string(int(map_.half * 2 + 4)), uv = std::to_string(int(map_.half + 2));
    ecs::Entity floor = SpawnObject(*w_, ("primitive:plane:" + sz + ":" + uv).c_str(), "Пол", vec3(0, 0, 0));
    mapEnts_.push_back(floor);
    Mat(*w_, floor);
    if (auto* mr = reg.Get<MeshRenderer>(floor)) { mr->color = vec4(0.74f, 0.64f, 0.46f, 1.0f); mr->roughness = 0.95f; }
    int n = 0;
    for (auto& b : map_.boxes) {
        ecs::Entity e = SpawnObject(*w_, "primitive:cube", "Блок", vec3(0));
        if (auto* t = reg.Get<Transform>(e)) { t->position = (b.mn + b.mx) * 0.5f; t->scale = b.mx - b.mn; }
        Mat(*w_, e);
        if (auto* mr = reg.Get<MeshRenderer>(e)) {
            float v = 0.92f + 0.08f * float((n * 37) % 7) / 6.0f;
            vec3 c = b.kind == 0 ? vec3(0.83f, 0.72f, 0.54f) : b.kind == 1 ? vec3(0.56f, 0.38f, 0.20f) : vec3(0.64f, 0.60f, 0.52f);
            mr->color = vec4(c * v, 1.0f); mr->roughness = 0.9f;
        }
        mapEnts_.push_back(e); ++n;
    }
    if (mode_ != M_Classic) BuildObjectives();
}

void GameSystem::BuildWorld() {
    auto& reg = w_->Reg();
    if (auto* rs = w_->Get<RenderSystem>()) {
        rs->env.sunDir = glm::normalize(vec3(-0.45f, -0.75f, -0.30f));
        rs->env.sunColor = vec3(0.95f, 0.84f, 0.68f);
        rs->env.skyAmbient = vec3(0.30f, 0.38f, 0.52f);
        rs->env.groundAmbient = vec3(0.16f, 0.14f, 0.11f);
        rs->env.sky = assets_->Cubemap("Sky");        // небо из базовых ресурсов движка
        rs->env.skyBrightness = 1.0f;
    }
    RebuildMap();
    // оружие от первого лица
    gunView_ = SpawnObject(*w_, "model:Makarov.fbx", "Makarov", vec3(0, -50, 0));
    Mat(*w_, gunView_);
    if (auto* mr = reg.Get<MeshRenderer>(gunView_)) {
        mr->texture = assets_->Texture("Makarov_BaseColor.png");
        mr->maps[0] = assets_->Texture("Makarov_Normal.png"); mr->maps[1] = assets_->Texture("Makarov_Roughness.png"); mr->maps[2] = assets_->Texture("Makarov_Metallic.png");
        mr->color = vec4(1.0f); mr->roughness = 0.5f; mr->metallic = 0.6f; mr->castShadow = false; mr->visible = false;
    }
    LoadWeaponModels();
    gunParts_.clear();                                                               // остальное оружие: модель из нескольких деталей
    for (int i = 0; i < 8; ++i) {
        ecs::Entity e = SpawnObject(*w_, "primitive:cube", "Деталь оружия", vec3(0, -50, 0)); Mat(*w_, e);
        if (auto* mr = reg.Get<MeshRenderer>(e)) { mr->castShadow = false; mr->visible = false; mr->roughness = 0.35f; mr->metallic = 0.8f; }
        gunParts_.push_back(e);
    }
}

void GameSystem::ClearFx() { for (auto& f : fx_) if (f.e) w_->Reg().Destroy(f.e); fx_.clear(); }

int GameSystem::FreeSlot() const { for (int i = 0; i < kMaxPlayers; ++i) if (!pl_[size_t(i)].active) return i; return -1; }

void GameSystem::ResetMatch() {
    for (int i = 0; i < kMaxPlayers; ++i) RemoveEntity(i);
    pl_.assign(kMaxPlayers, Player{});
    ClearFx(); feed_.clear(); lan_.clear(); seenEvents_.clear();
    RefillAll(); medkits_ = 0; score_ = 0; ClearPickups(); pickupT_ = 30.0f; for (int s = 0; s < 3; ++s) matchW_[s] = RollBanana(loadout_[s]); curSlot_ = 2; curW_ = matchW_[2]; reload_ = 0; fireCd_ = 0; recoil_ = 0; hurt_ = 0; hitMark_ = 0; kickPitch_ = 0; mySpawnSeq_ = 0; crouch_ = false; aim_ = false; eyeCur_ = kEye;
}

void GameSystem::AddBots(int n) {
    const auto& names = BotNames();
    for (int k = 0; k < n; ++k) {
        int id = FreeSlot(); if (id < 0) return;
        std::string nm;
        for (int tries = 0; tries < 40; ++tries) {          // имя без повторов в матче
            nm = std::string("Бот ") + names[size_t(std::rand()) % names.size()];
            bool dup = false; for (auto& q : pl_) if (q.active && q.name == nm) dup = true;
            if (!dup) break;
        }
        Player p; p.active = true; p.bot = true; p.name = nm; pl_[size_t(id)] = p; if (mode_ != M_Classic) AssignTeam(id); Respawn(id);
    }
}

void GameSystem::StartOffline() {
    ResetMatch(); sock_.Close(); role_ = Role::Offline; me_ = 0;
    map_.Build(mapId_); RebuildMap(); matchT_ = float(timeLimit_) * 60.0f;
    Player p; p.active = true; p.name = myName_; p.team = mode_ == M_Classic ? 0 : myTeam_; pl_[0] = p; Respawn(0); AddBots(botCount_);
    ModeInit(); screen_ = Screen::Playing; Feed("Бой с ботами начался");
}

void GameSystem::StartHost() {
    ResetMatch(); sock_.Close();
    if (!sock_.Open(kPort, true) && !sock_.Open(uint16_t(kPort + 1), true)) { Notice("Не удалось открыть сетевой порт"); return; }
    role_ = Role::Host; me_ = 0;
    sock_.ClearRelay();
    if (relayOn_) {
        net::Addr ra;
        if (!net::Parse(relayText_, ra, 27020)) { sock_.Close(); role_ = Role::Offline; Notice("Адрес сервера связи не найден.\nУкажите его в окне создания игры."); return; }
        sock_.SetRelay(ra, true, "");
    }
    map_.Build(mapId_); RebuildMap(); matchT_ = float(timeLimit_) * 60.0f;
    Player p; p.active = true; p.name = myName_; p.team = mode_ == M_Classic ? 0 : myTeam_; pl_[0] = p; Respawn(0); AddBots(botCount_ > 0 ? std::min(botCount_, 5) : 0);
    ModeInit(); screen_ = Screen::Playing; if (serverName_.empty()) serverName_ = myName_ + " - игра";
    Feed(sock_.RelayOn() ? std::string("Игра создана через сервер связи - ждём код комнаты") : "Игра создана: " + net::LocalIp() + ":" + std::to_string(sock_.Port()));
    LOG_INFO("Игра: хост %s:%u", net::LocalIp().c_str(), unsigned(sock_.Port()));
}

// Выделенный сервер: игра ведётся без локального игрока (хост-слот пустой), окно показывает только состояние.
void GameSystem::StartDedicated() {
    ResetMatch(); sock_.Close(); sock_.ClearRelay();
    if (!sock_.Open(kPort, true) && !sock_.Open(uint16_t(kPort + 1), true)) { Notice("Не удалось открыть сетевой порт"); return; }
    if (relayOn_) {
        net::Addr ra;
        if (!net::Parse(relayText_, ra, 27020)) { sock_.Close(); Notice("Адрес сервера связи не найден"); return; }
        sock_.SetRelay(ra, true, "");
    }
    role_ = Role::Host; me_ = 0; dedicated_ = true; uptime_ = 0.0f;
    map_.Build(mapId_); RebuildMap(); matchT_ = float(timeLimit_) * 60.0f;
    pl_[0] = Player{};                                                   // слот 0 не занят игроком
    if (serverName_.empty()) serverName_ = "Сервер Pengine";
    AddBots(std::min(botCount_, 8));
    ModeInit(); screen_ = Screen::Server;
    LOG_INFO("Игра: выделенный сервер %s:%u, режим %d, карта %d", net::LocalIp().c_str(), unsigned(sock_.Port()), mode_, mapId_);
}

// Запуск без меню: ARENA_DEDICATED=1 (+ необязательно ARENA_SERVER_NAME/PASS/MAX/MODE/MAP/BOTS/TIME/DIFF/RELAY); остальное берётся из сохранённых настроек.
void GameSystem::ApplyServerEnv() {
    auto E = [](const char* k) -> const char* { const char* v = std::getenv(k); return v && *v ? v : nullptr; };
    if (!E("ARENA_DEDICATED")) return;
    if (auto v = E("ARENA_SERVER_NAME")) serverName_ = v;
    if (auto v = E("ARENA_SERVER_PASS")) password_ = v;
    if (auto v = E("ARENA_SERVER_MAX")) maxPlayers_ = glm::clamp(std::atoi(v), 2, kMaxPlayers);
    if (auto v = E("ARENA_SERVER_MODE")) mode_ = glm::clamp(std::atoi(v), 0, M_Count - 1);
    if (auto v = E("ARENA_SERVER_MAP")) mapId_ = glm::clamp(std::atoi(v), 0, Map::kCount - 1);
    if (auto v = E("ARENA_SERVER_BOTS")) botCount_ = glm::clamp(std::atoi(v), 0, 8);
    if (auto v = E("ARENA_SERVER_TIME")) timeLimit_ = std::max(0, std::atoi(v));
    if (auto v = E("ARENA_SERVER_DIFF")) set_.difficulty = glm::clamp(std::atoi(v), 0, 4);
    if (auto v = E("ARENA_RELAY")) { relayText_ = v; relayOn_ = true; }
    StartDedicated();
}

void GameSystem::StartClientRelay(const net::Addr& relay, const std::string& code) {
    net::Addr v; v.ip = net::Socket::kVirt; v.port = 1;
    StartClient(v);
    sock_.SetRelay(relay, false, code);
}

void GameSystem::StartClient(const net::Addr& a) {
    ResetMatch(); sock_.Close(); sock_.ClearRelay();
    if (!sock_.Open(0, true)) { Notice("Не удалось открыть сетевой порт"); return; }
    role_ = Role::Client; hostAddr_ = a; joinT_ = 0; joinFor_ = 0; lastRecv_ = now_; me_ = -1;
    screen_ = Screen::Connecting;
}

void GameSystem::StopGame(const std::string& notice) {
    if (role_ == Role::Host) { net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(8); wr.U8(255); HostBroadcast(wr); }
    else if (role_ == Role::Client && me_ >= 0) { net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(8); wr.U8(uint8_t(me_)); SendTo(hostAddr_, wr); }
    if (score_ > 0) { int s = score_; for (int i = 0; i < 5; ++i) if (s > top_[i]) std::swap(s, top_[i]); SaveProgress(); }
    sock_.Close(); ResetMatch(); role_ = Role::Offline; me_ = 0;
    win_->SetCursorCaptured(false);
    if (notice.empty()) screen_ = Screen::Menu; else Notice(notice);
}

// ============================================================ возрождение ============================================================
void GameSystem::Respawn(int id) {
    Player& p = pl_[size_t(id)];
    std::vector<vec3> cand;
    if (mode_ == M_Classic) { cand = map_.spawnsT; cand.insert(cand.end(), map_.spawnsCT.begin(), map_.spawnsCT.end()); } else cand = p.team == 0 ? map_.spawnsT : map_.spawnsCT;
    float bestD = -1; vec3 best = cand[0];
    for (int tries = 0; tries < 6; ++tries) {
        vec3 c = cand[size_t(std::rand()) % cand.size()];
        float dmin = 1e9f;
        for (int j = 0; j < kMaxPlayers; ++j) if (j != id && pl_[size_t(j)].active && pl_[size_t(j)].alive) dmin = std::min(dmin, glm::length(pl_[size_t(j)].pos - c));
        if (dmin > bestD) { bestD = dmin; best = c; }
    }
    p.pos = best; p.vel = vec3(0); p.hp = 100; p.alive = true; p.prevHp = 100; p.respawnT = 0; p.spawnSeq++;
    p.yaw = best.z > map_.mid.z ? -90.0f : 90.0f; p.pitch = 0; p.goal = best; p.enemy = -1; p.shownPos = best; p.shownYaw = p.yaw;
    if (id == me_) { mySpawnSeq_ = p.spawnSeq; RefillAll(); reload_ = 0; fireCd_ = 0.4f; onGround_ = true; crouch_ = false; eyeCur_ = kEye; }
}

// ============================================================ главный цикл ============================================================
void GameSystem::Update(ecs::World&, float dt) {
    { static bool first = true; if (first) { first = false; LOG_INFO("Игра: первый кадр Update"); } }
    dt = std::min(dt, 0.05f); now_ += dt;
    auto fb = win_->FramebufferSize(); screen_px_ = vec2(float(fb.x), float(fb.y)); u_ = std::min(screen_px_.x / 1280.0f, screen_px_.y / 720.0f) * (set_.uiScale == 0 ? 0.85f : set_.uiScale == 2 ? 1.2f : 1.0f);
    fpsAcc_ += dt; ++fpsN_; if (fpsAcc_ >= 0.5f) { fps_ = int(fpsN_ / fpsAcc_); fpsAcc_ = 0; fpsN_ = 0; }
    for (auto& f : feed_) f.t -= dt; while (!feed_.empty() && feed_.front().t <= 0) feed_.pop_front();
    if (toastT_ > 0) toastT_ -= dt; if (bannerT_ > 0) bannerT_ -= dt;
    hitMark_ = std::max(0.0f, hitMark_ - dt); hurt_ = std::max(0.0f, hurt_ - dt * 1.6f); flash_ = std::max(0.0f, flash_ - dt);

    const bool playing = screen_ == Screen::Playing;
    if (playing) {
        if (win_->CursorCaptured() == touch_) win_->SetCursorCaptured(!touch_);   // не каждый кадр: вызов сбрасывает дельту мыши
        ReadControls(dt);
        if (role_ != Role::Client) { HostUpdate(dt); UpdatePickups(dt); }
        NetPoll(dt);
        LocalUpdate(dt);
        PlaceCamera();
        if (win_->KeyPressed(GLFW_KEY_ESCAPE) || pauseTap_) { screen_ = Screen::Paused; if (win_->CursorCaptured()) win_->SetCursorCaptured(false); }
    } else {
        if (win_->CursorCaptured()) win_->SetCursorCaptured(false);
        if (role_ != Role::Offline || screen_ == Screen::Browse) NetPoll(dt);
        if (role_ == Role::Host && screen_ == Screen::Server) { uptime_ += dt; UpdatePickups(dt); }
        if (role_ != Role::Client && role_ == Role::Host) HostUpdate(dt);       // пока меню паузы открыто, игра для остальных идёт
        else if (role_ == Role::Offline && screen_ == Screen::Paused) {}         // одиночная игра на паузе стоит
        if (screen_ == Screen::Paused && win_->KeyPressed(GLFW_KEY_ESCAPE)) screen_ = Screen::Playing;
        if (screen_ == Screen::Menu || screen_ == Screen::ConnectIp || screen_ == Screen::Browse || screen_ == Screen::Server) { cam_->position = vec3(0, 14, 44); cam_->yaw = -90.0f + 12.0f * std::sin(now_ * 0.15f); cam_->pitch = -18.0f; }
        if (screen_ == Screen::Connecting || screen_ == Screen::Notice) { cam_->position = vec3(0, 14, 44); cam_->pitch = -18.0f; }
    }
    pauseTap_ = false;
    UiUpdate(dt);
    UpdateVisuals(dt);
#if defined(GAME_DEBUG)
    if (win_->KeyPressed(GLFW_KEY_F3)) showDebug_ = !showDebug_;
    if (playing && std::getenv("ARENA_KILL")) {
        static float tk = 0; static int stage = 0; tk += dt;
        if (stage == 0 && tk > 0.5f) { for (int i = 1; i < kMaxPlayers; ++i) if (pl_[size_t(i)].active && pl_[size_t(i)].bot) { Player& v = pl_[size_t(i)]; v.pos = pl_[size_t(me_)].pos + Dir(cam_->yaw, 0) * 2.5f; v.shownPos = v.pos; stage = 1; killId_ = i; break; } }
        if (stage == 1 && tk > 0.8f) { Player& v = pl_[size_t(killId_)]; v.hitDir = Dir(cam_->yaw, 0); v.hitForce = 1.6f; v.hp = 0; v.alive = false; v.respawnT = 30.0f; stage = 2; Feed("KILLTEST bot " + std::to_string(killId_)); }
    }
    if (playing) {
        if (win_->KeyPressed(GLFW_KEY_F6)) { god_ = !god_; toast_ = god_ ? "GOD: вкл" : "GOD: выкл"; toastT_ = 1.5f; }
        if (role_ != Role::Client && win_->KeyPressed(GLFW_KEY_F7)) AddBots(1);
        if (role_ != Role::Client && win_->KeyPressed(GLFW_KEY_F8)) for (int i = 0; i < kMaxPlayers; ++i) if (pl_[size_t(i)].active && pl_[size_t(i)].bot) { RemoveEntity(i); pl_[size_t(i)] = Player{}; }
    }
#endif
}

void GameSystem::PlaceCamera() {
    Player& me = pl_[size_t(std::max(me_, 0))];
    vec3 eye = me.pos + vec3(0, eyeCur_, 0);
    if (!me.alive) eye.y = me.pos.y + 0.4f + 0.2f * std::min(1.0f, 0.0f);
    float bobY = std::sin(bob_) * 0.035f * std::min(1.0f, glm::length(vec2(me.vel.x, me.vel.z)) / 4.0f);
    cam_->position = eye + vec3(0, bobY, 0);
    cam_->yaw = me.yaw; cam_->pitch = glm::clamp(me.pitch + kickPitch_, -89.0f, 89.0f);
    { float tf = aim_ ? 20.0f : float(set_.fov); cam_->fov += (tf - cam_->fov) * 0.35f; }
#if defined(GAME_DEBUG)
    if (std::getenv("ARENA_FLIP")) wmFlip_ = true;
    if (const char* aw = std::getenv("ARENA_WEAP")) { curW_ = std::atoi(aw); }
    if (std::getenv("ARENA_THIRD")) { float yr = glm::radians(me.yaw); cam_->position = me.pos + vec3(-std::cos(yr) * 3.2f, 1.9f, -std::sin(yr) * 3.2f); cam_->pitch = -22.0f; }
#endif
}

// ============================================================ локальный игрок ============================================================
void GameSystem::LocalUpdate(float dt) {
    if (me_ < 0) return;
    Player& me = pl_[size_t(me_)];
    fireCd_ = std::max(0.0f, fireCd_ - dt); recoil_ = std::max(0.0f, recoil_ - dt * 7.0f); kickPitch_ *= std::max(0.0f, 1.0f - dt * 9.0f);
    if (me.hp < me.prevHp) { hurt_ = 1.0f; }
    me.prevHp = me.hp;
    if (!me.alive) { ctl_.fire = false; return; }
    // взгляд
#if defined(GAME_DEBUG)
    if (std::getenv("ARENA_SPIN")) me.yaw += 25.0f * dt;     // тест: медленный поворот без мыши
#endif
    me.yaw += ctl_.look.x * sens_; me.pitch = glm::clamp(me.pitch - ctl_.look.y * sens_, -89.0f, 89.0f);
    // движение
    vec3 fwd(std::cos(glm::radians(me.yaw)), 0, std::sin(glm::radians(me.yaw))), right(-fwd.z, 0, fwd.x);
    vec2 mv = ctl_.move; float ml = glm::length(mv); if (ml > 1.0f) mv /= ml;
    crouch_ = ctl_.crouch && onGround_ ? true : (ctl_.crouch && crouch_);
    float speed = (ctl_.sprint && !crouch_ && !aim_) ? 6.4f : 4.4f; if (crouch_) speed = 2.3f; if (aim_) speed *= 0.5f; if (Wpn(curW_).melee) speed *= 1.12f;
    vec3 wish = (right * mv.x + fwd * mv.y) * speed;
    float acc = onGround_ ? 45.0f : 7.0f;
    me.vel.x += (wish.x - me.vel.x) * std::min(1.0f, acc * dt); me.vel.z += (wish.z - me.vel.z) * std::min(1.0f, acc * dt);
    me.vel.y -= 22.0f * dt;
    if (ctl_.jump && onGround_) { me.vel.y = 7.4f; onGround_ = false; }
    eyeCur_ += ((crouch_ ? 1.18f : kEye) - eyeCur_) * std::min(1.0f, dt * 14.0f);
    map_.Move(me.pos, me.vel, kRadius, crouch_ ? 1.25f : kHeight, dt, onGround_);
    float hs = glm::length(vec2(me.vel.x, me.vel.z)); if (onGround_) bob_ += dt * hs * 2.3f;
    stepT_ -= dt;
    if (onGround_ && hs > 1.5f && !crouch_ && stepT_ <= 0.0f && screen_ == Screen::Playing) { stepT_ = hs > 6.0f ? 0.3f : 0.43f; audio_.Play(sndStep_, 0.5f * float(set_.stepVol) / 5.0f, 0.95f + Rand01() * 0.1f, 0.0f); }
    for (int i = 0; i < kMaxPlayers; ++i) {
        if (i == me_ || !pl_[size_t(i)].alive) continue;
        botStepT_[i] -= dt; float s = glm::length(vec2(pl_[size_t(i)].vel.x, pl_[size_t(i)].vel.z));
        if (s > 1.5f && botStepT_[i] <= 0.0f) { botStepT_[i] = 0.4f; PlayAt(sndStep_, pl_[size_t(i)].pos, 0.45f * float(set_.stepVol) / 5.0f, 0.9f + Rand01() * 0.1f); }
    }
    me.anim = uint8_t((fireCd_ > 0.1f ? 2 : (hs > 0.5f ? 1 : 0)) | (crouch_ ? 4 : 0) | (ctl_.use ? 8 : 0)); me.weapon = curW_; me.use = ctl_.use;
    // оружие
    if (ctl_.slot > 0 && ctl_.slot - 1 != curSlot_ && Usable(matchW_[ctl_.slot - 1])) SelectSlot(ctl_.slot - 1);
    if (ctl_.swap) SwapWeapon(1);
    if (ctl_.wheel != 0) SwapWeapon(ctl_.wheel > 0 ? 1 : -1);
    AutoSwitchEmpty();
    if (ctl_.heal) UseMedkit();
    const WeaponDef& wd = Wpn(curW_);
    aim_ = wd.scope && !wd.melee && ctl_.aim && reload_ <= 0;
    if (!wd.melee) {
        if (reload_ > 0) { reload_ -= dt; if (reload_ <= 0) { reload_ = 0; int take = std::min(wd.mag - Ammo(), resv_[curW_]); Ammo() += take; resv_[curW_] -= take; } }
        else if (((ctl_.reload && Ammo() < wd.mag) || (Ammo() <= 0 && ctl_.fire)) && resv_[curW_] > 0) { reload_ = wd.reload; aim_ = false; }
    }
    if (ctl_.fire && (wd.autoFire || !prevFire_)) FireLocal();
    prevFire_ = ctl_.fire;
    // сеть
    if (role_ == Role::Client) { stateT_ -= dt; if (stateT_ <= 0) { stateT_ = 1.0f / 30.0f; SendState(); } }
}

void GameSystem::FireLocal() {
    Player& me = pl_[size_t(me_)];
    const WeaponDef& wd = Wpn(curW_);
    if (reload_ > 0 || fireCd_ > 0 || !me.alive) return;
    if (!wd.melee) { if (Ammo() <= 0) return; --Ammo(); }
    if (IsGrenade(curW_)) {
        fireCd_ = wd.cd; recoil_ = 1.0f; me.shotT = 0.3f;
        vec3 o = me.pos + vec3(0, eyeCur_, 0), d = Dir(me.yaw, me.pitch);
        vec3 vel = d * 15.0f + vec3(0, 3.2f, 0) + me.vel * 0.5f;
        if (role_ == Role::Client) {
            net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(5); wr.U8(uint8_t(me_));
            vec3 e = o + d * 0.5f + vel; vec3 o2 = o + d * 0.5f;
            for (int q = 0; q < 3; ++q) wr.F32(o2[q]);
            for (int q = 0; q < 3; ++q) wr.F32(e[q]);
            wr.U8(255); wr.U8(0); wr.U8(uint8_t(curW_)); wr.U8(0);
            SendTo(hostAddr_, wr);
        } else ThrowGrenade(me_, o + d * 0.5f, vel, curW_ == W_Flash ? 1 : 0);
        PlayAt(sndStep_, o, 0.5f, 0.6f);
        return;
    }
    fireCd_ = wd.cd; me.shotT = 0.3f;
    if (wd.melee) recoil_ = 1.0f; else { recoil_ = 1.0f; kickPitch_ += wd.dmg > 40 ? 3.0f : (wd.pellets > 1 ? 4.0f : 1.1f); me.pitch = std::min(89.0f, me.pitch + (wd.autoFire ? 0.35f : 0.25f)); }
    vec3 o = me.pos + vec3(0, eyeCur_, 0);
    float spread = wd.melee ? 0.0f : wd.spread + wd.moveSpread * std::min(1.0f, glm::length(vec2(me.vel.x, me.vel.z)) / 5.0f) + (onGround_ ? 0.0f : 0.03f);
    if (crouch_) spread *= 0.45f; if (aim_) spread *= 0.08f;
    const float maxRange = wd.melee ? wd.range : 120.0f;
    const int pellets = std::max(1, wd.pellets);
    bool anyHit = false;
    for (int k = 0; k < pellets; ++k) {
        vec3 d = glm::normalize(Dir(me.yaw, me.pitch) + vec3(Rand01() - 0.5f, Rand01() - 0.5f, Rand01() - 0.5f) * spread * 2.0f);
        float tWorld = maxRange; map_.Raycast(o, d, maxRange, tWorld);
        int hitId = -1; bool head = false; float tBest = std::min(tWorld, maxRange);
        for (int i = 0; i < kMaxPlayers; ++i) {
            const Player& p = pl_[size_t(i)]; if (!p.active || !p.alive || i == me_) continue;
            const bool cr = (p.anim & 4) != 0; const float h = cr ? 1.25f : kHeight;
            float t; if (RayAabb(o, d, p.pos + vec3(-0.34f, 0, -0.34f), p.pos + vec3(0.34f, h, 0.34f), t) && t < tBest) {
                tBest = t; hitId = i; head = (o.y + d.y * t) > p.pos.y + (cr ? 0.95f : 1.48f);
            }
        }
        vec3 end = o + d * tBest;
        if (hitId >= 0) anyHit = true;
        if (wd.melee && hitId < 0) continue;                          // промах ножом — ничего не происходит
        if (!wd.melee && !wd.silenced) SpawnTracer(o + d * 0.6f + vec3(0, -0.12f, 0), end, k == 0);
        else if (!wd.melee) SpawnTracer(o + d * 0.6f, end, false, false);   // с глушителем: только искра в точке попадания
        if (role_ == Role::Client) {
            net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(5); wr.U8(uint8_t(me_));
            for (int q = 0; q < 3; ++q) wr.F32(o[q]);
            for (int q = 0; q < 3; ++q) wr.F32(end[q]);
            wr.U8(hitId < 0 ? 255 : uint8_t(hitId)); wr.U8(head ? 1 : 0); wr.U8(uint8_t(curW_)); wr.U8(k > 0 ? 1 : 0);
            SendTo(hostAddr_, wr);
        } else HostShot(me_, o, end, hitId, head, curW_, k > 0);
    }
    if (!wd.melee) PlayShotSound(curW_, o, true); else if (anyHit) PlayShotSound(curW_, o, true);
    if (anyHit) hitMark_ = 0.25f;
}

void GameSystem::SpawnTracer(const vec3& a, const vec3& b, bool flash, bool beam) {
    auto& reg = w_->Reg();
    vec3 d = b - a; float len = glm::length(d); if (len < 0.05f) return;
    vec3 z = d / len, x = glm::normalize(glm::cross(vec3(0, 1, 0), z)); if (std::fabs(z.y) > 0.98f) x = vec3(1, 0, 0);
    vec3 y = glm::cross(z, x);
    if (beam) {
    ecs::Entity e = SpawnObject(*w_, "primitive:cube", "Трассер", (a + b) * 0.5f);
    if (auto* t = reg.Get<Transform>(e)) { t->rotation = glm::eulerAngles(glm::quat_cast(glm::mat3(x, y, z))); t->scale = vec3(0.018f, 0.018f, len); }
    Mat(*w_, e);
    if (auto* mr = reg.Get<MeshRenderer>(e)) { mr->color = vec4(1.0f, 0.85f, 0.4f, 1.0f); mr->emissive = vec3(9.0f, 6.0f, 2.0f); mr->castShadow = false; }
    fx_.push_back({e, 0.07f});
    }
    ecs::Entity s = SpawnObject(*w_, "primitive:sphere", "Искра", b);     // искра в точке попадания
    if (auto* t = reg.Get<Transform>(s)) t->scale = vec3(0.12f);
    Mat(*w_, s);
    if (auto* mr = reg.Get<MeshRenderer>(s)) { mr->color = vec4(1, 0.8f, 0.3f, 1); mr->emissive = vec3(10.0f, 6.0f, 1.5f); mr->castShadow = false; }
    fx_.push_back({s, 0.12f});
    if (flash) {
        ecs::Entity l = reg.Create(); reg.Add<Transform>(l, Transform{a, vec3(0), vec3(1)});
        Light lt; lt.color = vec3(1.0f, 0.8f, 0.5f); lt.intensity = 14.0f; lt.radius = 9.0f; lt.marker = false; reg.Add<Light>(l, lt);
        fx_.push_back({l, 0.05f});
    }
}

// ============================================================ хост: правила игры ============================================================
void GameSystem::HostShot(int shooter, const vec3& o, const vec3& end, int hitId, bool head, int weapon, bool cont) {
    if (shooter < 0 || shooter >= kMaxPlayers) return;
    Player& s = pl_[size_t(shooter)];
    if (!s.active || !s.alive) return;
    if (!cont && now_ - s.lastShot < 0.03f) return;               // защита от слишком частых выстрелов
    if (IsGrenade(weapon)) {                                      // граната от клиента: хост её и симулирует
        if (now_ - s.lastShot < 0.5f) return;
        s.lastShot = now_; vec3 v = end - o; float L = glm::length(v); if (L > 30.0f) v *= 30.0f / L;
        ThrowGrenade(shooter, o, v, weapon == W_Flash ? 1 : 0); return;
    }
    const WeaponDef& wd = Wpn(weapon);
    s.lastShot = now_; s.shotT = 0.3f;
    if (hitId >= 0 && hitId < kMaxPlayers && hitId != shooter) {
        Player& v = pl_[size_t(hitId)];
        const bool cr = (v.anim & 4) != 0;
        vec3 chest = v.pos + vec3(0, cr ? 0.75f : 1.1f, 0);
        float dist = glm::length(v.pos - o);
        bool reach = !wd.melee || dist <= wd.range + 1.3f;
        if (v.active && v.alive && reach && (mode_ == M_Classic || v.team != s.team) && map_.Visible(o, chest) && glm::length(end - chest) < 1.6f) {
            float dmgF = float(wd.dmg) * (head ? wd.headMul : 1.0f);
            if (wd.pellets > 1) dmgF *= glm::clamp(1.0f - dist / std::max(wd.range, 1.0f), 0.12f, 1.0f);   // дробовик: на дистанции урон падает
            int dmg = std::max(1, int(dmgF));
            if (!(hitId == me_ && god_)) v.hp -= dmg;
            if (v.hp <= 0) {
                v.hitDir = glm::normalize(end - o + vec3(0, 1e-4f, 0)); v.hitForce = head ? 1.6f : 1.0f; v.hp = 0; v.alive = false; v.respawnT = 3.0f; v.deaths++; s.kills++;
                std::string line = s.name + (head ? "  [в голову]  " : "  >  ") + v.name;
                Feed(line);
                if (shooter == me_) AwardKill(head);
                if (role_ != Role::Client && mode_ != M_Bomb && Rand01() < 0.32f) DropPickup(v.pos, Rand01() < 0.6f ? 0 : 1, 45.0f);
                if (role_ != Role::Client && Rand01() < 0.12f) { static const int dr[] = {W_AK47, W_Shotgun, W_AWP, W_Pistol, W_AWPSil}; DropPickup(v.pos + vec3(0.5f, 0, 0), 2, 45.0f, dr[std::rand() % 5]); }
                net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(7); wr.U8(1); wr.U16(eventSeq_++); wr.U8(uint8_t(shooter)); wr.U8(uint8_t(hitId)); wr.U8(head ? 1 : 0);
                HostBroadcast(wr); HostBroadcast(wr);
            }
        }
    }
    if (!wd.melee && shooter != me_) PlayShotSound(weapon, o, false);
    if (wd.melee || wd.silenced) return;                          // нож и глушитель: другим игрокам трассер не показывается
    net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(7); wr.U8(0); wr.U8(uint8_t(shooter));
    for (int k = 0; k < 3; ++k) wr.F32(o[k]);
    for (int k = 0; k < 3; ++k) wr.F32(end[k]);
    HostBroadcast(wr, shooter);
    if (shooter != me_) SpawnTracer(o, end, true);
}

void GameSystem::HostHurt(int shooter, int victim, int dmg, const vec3& dir) {
    if (victim < 0 || victim >= kMaxPlayers || shooter < 0 || shooter >= kMaxPlayers) return;
    Player& v = pl_[size_t(victim)]; Player& s = pl_[size_t(shooter)];
    if (!v.active || !v.alive) return;
    if (!(victim == me_ && god_)) v.hp -= dmg;
    if (v.hp <= 0) {
        v.hitDir = glm::normalize(dir + vec3(0, 0.3f, 0)); v.hitForce = 1.8f; v.hp = 0; v.alive = false; v.respawnT = 3.0f; v.deaths++; if (victim != shooter) s.kills++;
        Feed(s.name + "  [граната]  " + v.name);
        if (shooter == me_ && victim != me_) AwardKill(false);
        net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(7); wr.U8(1); wr.U16(eventSeq_++); wr.U8(uint8_t(shooter)); wr.U8(uint8_t(victim)); wr.U8(0);
        HostBroadcast(wr); HostBroadcast(wr);
    }
}

void GameSystem::ThrowGrenade(int owner, const vec3& pos, const vec3& vel, int type) {
    Gren g; g.pos = pos; g.vel = vel; g.type = type; g.owner = owner; g.fuse = type == 1 ? 1.4f : 2.0f;
    ecs::Entity e = SpawnObject(*w_, "primitive:sphere", "Граната", pos); Mat(*w_, e);
    if (auto* t = w_->Reg().Get<Transform>(e)) t->scale = vec3(0.13f);
    if (auto* mr = w_->Reg().Get<MeshRenderer>(e)) { mr->color = type == 1 ? vec4(0.9f, 0.9f, 0.95f, 1) : vec4(0.2f, 0.36f, 0.16f, 1); mr->roughness = 0.5f; mr->metallic = 0.6f; }
    g.e = e; gren_.push_back(g);
}

void GameSystem::UpdateGrenades(float dt) {
    for (size_t i = 0; i < gren_.size();) {
        Gren& g = gren_[i];
        g.vel.y -= 17.0f * dt; vec3 pv = g.vel, p = g.pos - vec3(0, 0.1f, 0); bool og = false;
        map_.Move(p, g.vel, 0.1f, 0.2f, dt, og);
        for (int a = 0; a < 3; ++a) if (std::fabs(pv[a]) > 0.3f && g.vel[a] == 0.0f) g.vel[a] = a == 1 ? (pv.y < -2.0f ? -pv.y * 0.35f : 0.0f) : -pv[a] * 0.4f;
        if (og) { g.vel.x *= 1.0f - 3.0f * dt; g.vel.z *= 1.0f - 3.0f * dt; }
        g.pos = p + vec3(0, 0.1f, 0);
        if (auto* t = w_->Reg().Get<Transform>(g.e)) t->position = g.pos;
        g.fuse -= dt;
        if (g.fuse <= 0.0f) { Gren c = g; w_->Reg().Destroy(g.e); gren_.erase(gren_.begin() + long(i)); ExplodeGrenade(c); continue; }
        ++i;
    }
}

void GameSystem::ExplodeGrenade(const Gren& g) {
    auto& reg = w_->Reg();
    ecs::Entity s = SpawnObject(*w_, "primitive:sphere", "Взрыв", g.pos); Mat(*w_, s);
    if (auto* t = reg.Get<Transform>(s)) t->scale = vec3(g.type == 1 ? 1.2f : 3.2f);
    if (auto* mr = reg.Get<MeshRenderer>(s)) { mr->color = vec4(1, 0.8f, 0.4f, 1); mr->emissive = g.type == 1 ? vec3(30, 30, 32) : vec3(12, 6, 1.5f); mr->castShadow = false; }
    fx_.push_back({s, 0.25f});
    ecs::Entity l = reg.Create(); reg.Add<Transform>(l, Transform{g.pos + vec3(0, 0.3f, 0), vec3(0), vec3(1)});
    Light lt; lt.color = g.type == 1 ? vec3(1, 1, 1) : vec3(1, 0.7f, 0.4f); lt.intensity = g.type == 1 ? 90.0f : 50.0f; lt.radius = 22.0f; lt.marker = false; reg.Add<Light>(l, lt);
    fx_.push_back({l, 0.2f});
    PlayAt(sndGun_, g.pos, g.type == 1 ? 0.7f : 1.0f, g.type == 1 ? 1.6f : 0.35f);
    const vec3 c = g.pos + vec3(0, 0.25f, 0);
    for (int i = 0; i < kMaxPlayers; ++i) {
        Player& p = pl_[size_t(i)]; if (!p.active || !p.alive) continue;
        const bool cr = (p.anim & 4) != 0; vec3 chest = p.pos + vec3(0, cr ? 0.75f : 1.1f, 0), eye = p.pos + vec3(0, cr ? 1.0f : 1.6f, 0);
        if (g.type == 1) {
            float d = glm::length(eye - c); if (d > 40.0f || !map_.Visible(c, eye)) continue;
            vec3 to = glm::normalize(c - eye); float facing = glm::dot(Dir(p.yaw, p.pitch), to);
            float k = (0.35f + 0.65f * std::max(0.0f, facing)) * (1.0f - d / 40.0f);
            if (i == me_) flash_ = std::max(flash_, 4.5f * k + 0.5f);
            if (p.bot) p.blind = std::max(p.blind, 4.0f * k + 0.5f);
        } else {
            float d = glm::length(chest - c); if (d > 7.5f || !map_.Visible(c, chest)) continue;
            if (mode_ != M_Classic && i != g.owner && p.team == pl_[size_t(g.owner)].team) continue;
            int dmg = std::max(1, int(130.0f * (1.0f - d / 7.5f)));
            HostHurt(g.owner, i, dmg, glm::normalize(chest - c + vec3(0, 1e-3f, 0)));
        }
    }
}

void GameSystem::HostUpdate(float dt) {
    UpdateGrenades(dt);
    if (timeLimit_ > 0 && role_ != Role::Client && screen_ == Screen::Playing) { matchT_ -= dt; if (matchT_ <= 0) { TimeUp(); return; } }
    for (int i = 0; i < kMaxPlayers; ++i) {
        Player& p = pl_[size_t(i)]; if (!p.active) continue;
        p.shotT = std::max(0.0f, p.shotT - dt);
        if (!p.alive) { if (mode_ == M_Bomb) continue; p.respawnT -= dt; if (p.respawnT <= 0 && !(i == me_ && screen_ != Screen::Playing && role_ == Role::Offline)) Respawn(i); continue; }
        if (p.bot) BotThink(i, dt);
        else if (i != me_ && role_ == Role::Host && now_ - p.lastSeen > 6.0f) { Feed(p.name + " отключился"); RemoveEntity(i); p = Player{}; }
    }
    ModeUpdate(dt);
}

static const float kBotFire[5] = {2.6f, 1.5f, 1.0f, 0.7f, 0.6f}, kBotHit[5] = {0.25f, 0.6f, 1.0f, 1.4f, 1.5f}, kBotTurn[5] = {0.3f, 0.6f, 1.0f, 1.3f, 1.6f}, kBotSpeed[5] = {0.45f, 0.7f, 1.0f, 1.1f, 1.15f};

void GameSystem::BotThink(int id, float dt) {
    Player& b = pl_[size_t(id)];
    const int df = glm::clamp(set_.difficulty, 0, 4); const bool xray = df == 4;
    b.fireCd = std::max(0.0f, b.fireCd - dt); b.thinkT -= dt;
    if (b.blind > 0.0f) { b.blind -= dt; b.enemy = -1; b.thinkT = std::max(b.thinkT, 0.2f); b.fireCd = std::max(b.fireCd, 0.3f); }
    vec3 eye = b.pos + vec3(0, kEye, 0);
    bool sees = false;
    if (b.thinkT <= 0) {
        b.thinkT = (0.2f + 0.1f * Rand01()) * (df == 0 ? 3.0f : 1.0f); b.enemy = -1; float bestD = xray ? 70.0f : 38.0f;
        for (int j = 0; j < kMaxPlayers; ++j) {
            const Player& e = pl_[size_t(j)]; if (j == id || !e.active || !e.alive || !Enemy(id, j)) continue;
            float d = glm::length(e.pos - b.pos);
            if (d < bestD && (xray || map_.Visible(eye, e.pos + vec3(0, 1.2f, 0)))) { bestD = d; b.enemy = j; }
        }
        if (b.enemy < 0 && (glm::length(b.goal - b.pos) < 1.8f || b.goal == vec3(0))) b.goal = map_.waypoints[size_t(std::rand()) % map_.waypoints.size()];
        b.strafe = (Rand01() < 0.5f ? -1.0f : 1.0f);
    }
    b.detour -= dt; b.use = false;
    if (b.enemy >= 0) { const Player& e = pl_[size_t(b.enemy)]; sees = map_.Visible(eye, e.pos + vec3(0, 1.2f, 0)); if (!sees && b.detour <= 0) b.goal = e.pos; }
    else if (mode_ != M_Classic && b.detour <= 0) BotObjective(id, b);
    vec3 want(0); bool shoot = false;
    if (b.enemy >= 0 && sees) {
        const Player& e = pl_[size_t(b.enemy)];
        vec3 to = e.pos + vec3(0, 1.2f, 0) - eye; float dist = glm::length(to);
        float tyaw = glm::degrees(std::atan2(to.z, to.x)), tpitch = glm::degrees(std::asin(glm::clamp(to.y / std::max(dist, 0.01f), -1.0f, 1.0f)));
        float tm = kBotTurn[df];
        float dy = WrapDeg(tyaw - b.yaw); b.yaw += glm::clamp(dy, -250.0f * tm * dt, 250.0f * tm * dt); b.pitch += glm::clamp(tpitch - b.pitch, -150.0f * tm * dt, 150.0f * tm * dt);
        vec3 f(std::cos(glm::radians(b.yaw)), 0, std::sin(glm::radians(b.yaw))), r(-f.z, 0, f.x);
        want = r * b.strafe * 0.6f + (dist > 14.0f ? f : (dist < 7.0f ? -f * 0.5f : vec3(0)));
        shoot = std::fabs(dy) < 6.0f && b.fireCd <= 0;
        if (shoot) {
            b.fireCd = (0.45f + 0.35f * Rand01()) * kBotFire[df];
            vec3 d = Dir(b.yaw, b.pitch); float tw = 120; map_.Raycast(eye, d, 120.0f, tw);
            float hit = glm::clamp((0.62f - dist * 0.012f) * kBotHit[df], 0.04f, 0.88f);
            bool ok = Rand01() < hit; bool head = ok && Rand01() < (df >= 3 ? 0.2f : 0.1f);
            vec3 end = ok ? e.pos + vec3(0, head ? 1.6f : 1.1f, 0) : eye + (d + vec3(Rand01() - 0.5f, Rand01() - 0.5f, Rand01() - 0.5f) * 0.12f) * std::min(tw, dist + 4.0f);
            HostShot(id, eye, end, ok ? b.enemy : -1, head, W_Pistol);
        }
    } else {
        vec3 to = b.goal - b.pos; to.y = 0; float dist = glm::length(to);
        float tm = kBotTurn[df];
        if (dist > 0.3f) { want = to / dist; float tyaw = glm::degrees(std::atan2(to.z, to.x)); b.yaw += glm::clamp(WrapDeg(tyaw - b.yaw), -200.0f * tm * dt, 200.0f * tm * dt); b.pitch *= 0.9f; }
    }
    float wl = glm::length(want); if (wl > 1.0f) want /= wl;
    vec3 target = want * 3.6f * kBotSpeed[df];
    b.vel.x += (target.x - b.vel.x) * std::min(1.0f, 12.0f * dt); b.vel.z += (target.z - b.vel.z) * std::min(1.0f, 12.0f * dt); b.vel.y -= 22.0f * dt;
    bool g; map_.Move(b.pos, b.vel, kRadius, kHeight, dt, g);
    b.stuckT += dt;
    if (b.stuckT > 1.0f) { if (glm::length(b.pos - b.lastPos) < 0.3f && wl > 0.1f) { if (g) b.vel.y = 7.0f; b.goal = map_.waypoints[size_t(std::rand()) % map_.waypoints.size()]; b.detour = 3.5f; } b.lastPos = b.pos; b.stuckT = 0; }
    float hs = glm::length(vec2(b.vel.x, b.vel.z)); b.anim = b.shotT > 0 ? 2 : (hs > 0.5f ? 1 : 0);
}

// ============================================================ сеть ============================================================
void GameSystem::SendTo(const net::Addr& a, const net::Writer& w) { if (sock_.Send(a, w.b.data(), int(w.b.size()))) ++pktOut_; }

void GameSystem::HostBroadcast(const net::Writer& w, int exceptId) {
    if (role_ != Role::Host) return;
    for (int i = 0; i < kMaxPlayers; ++i) { const Player& p = pl_[size_t(i)]; if (p.active && !p.bot && i != me_ && i != exceptId) SendTo(p.addr, w); }
}

void GameSystem::SendState() {
    Player& me = pl_[size_t(me_)];
    net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(4); wr.U8(uint8_t(me_)); wr.U8(mySpawnSeq_);
    for (int k = 0; k < 3; ++k) wr.F32(me.pos[k]);
    wr.F32(me.yaw); wr.F32(me.pitch); wr.U8(me.anim);
    SendTo(hostAddr_, wr);
}

void GameSystem::SendSnapshot() {
    net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(6); wr.U32(tick_++);
    int n = 0; for (auto& p : pl_) if (p.active) ++n;
    wr.U8(uint8_t(n));
    for (int i = 0; i < kMaxPlayers; ++i) {
        const Player& p = pl_[size_t(i)]; if (!p.active) continue;
        wr.U8(uint8_t(i)); wr.U8(uint8_t((p.alive ? 1 : 0) | (p.bot ? 2 : 0) | (p.team ? 4 : 0))); wr.U8(p.spawnSeq); wr.U8(p.anim); wr.U8(uint8_t(std::clamp(p.hp, 0, 255)));
        wr.U16(uint16_t(p.kills)); wr.U16(uint16_t(p.deaths));
        for (int k = 0; k < 3; ++k) wr.F32(p.pos[k]);
        wr.F32(p.yaw); wr.F32(p.pitch); wr.Str(p.name, 24);
    }
    HostBroadcast(wr);
    ModeSend();
}

void GameSystem::NetPoll(float dt) {
    sock_.RelayTick(dt);
    if (sock_.RelayOn() && !dedicated_ && sock_.RelayWait() > 6.0f) { StopGame("Сервер связи не отвечает.\nПроверьте адрес, что сервер запущен и UDP-порт 27020 открыт."); return; }
    if (role_ == Role::Client && sock_.RelayOn() && sock_.RelayError()) { StopGame("Комната с таким кодом не найдена на сервере.\nПроверьте код и что хост уже создал игру."); return; }
    if (!sock_.IsOpen()) return;
    uint8_t buf[1500]; net::Addr from;
    for (int guard = 0; guard < 200; ++guard) { int n = sock_.Recv(buf, sizeof buf, from); if (n <= 0) break; ++pktIn_; HandlePacket(buf, n, from); }
    if (role_ == Role::Host) { snapT_ -= dt; if (snapT_ <= 0) { snapT_ = 0.05f; SendSnapshot(); } }
    if (role_ == Role::Client) {
        if (screen_ == Screen::Connecting) {
            joinFor_ += dt; joinT_ -= dt;
            if (joinT_ <= 0) { joinT_ = 0.5f; net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(1); wr.U8(kProto); wr.Str(myName_, 24); wr.Str(joinPass_, 16); SendTo(hostAddr_, wr); }
            if (joinFor_ > 6.0f) StopGame("Хост не отвечает: " + (sock_.RelayOn() ? std::string("сервер связи") : net::ToString(hostAddr_)) + "\nНа том устройстве должна идти игра «Создать сетевую игру».\nОткройте UDP-порт 27015 (файрвол, роутер).");
        } else if (me_ >= 0 && now_ - lastRecv_ > 6.0f) StopGame("Соединение потеряно");
    }
    if (screen_ == Screen::Browse) {
        discoverT_ -= dt;
        if (discoverT_ <= 0) { discoverT_ = 1.0f; net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(9); wr.U8(kProto); sock_.Broadcast(kPort, wr.b.data(), int(wr.b.size())); sock_.Broadcast(uint16_t(kPort + 1), wr.b.data(), int(wr.b.size())); }
        for (auto& h : lan_) h.seen += dt;
        lan_.erase(std::remove_if(lan_.begin(), lan_.end(), [](const LanHost& h) { return h.seen > 4.0f; }), lan_.end());
    }
}

void GameSystem::HandlePacket(const uint8_t* d, int n, const net::Addr& from) {
    if (n < 3 || d[0] != 'P' || d[1] != '5') return;
    net::Reader r(d + 3, n - 3); const uint8_t type = d[2];
    if (role_ == Role::Host) {
        if (type == 9) {                                    // поиск игр в локальной сети
            net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(10); wr.Str(serverName_.empty() ? myName_ : serverName_, 24);
            wr.U8(uint8_t(HumanCount())); wr.U8(uint8_t(maxPlayers_)); wr.U8(password_.empty() ? 0 : 1); SendTo(from, wr); return;
        }
        if (type == 1) {                                    // вход
            r.U8(); std::string nm = r.Str(24); std::string pw = r.Str(16); if (nm.empty()) nm = "Игрок";
            int id = -1; for (int i = 0; i < kMaxPlayers; ++i) if (pl_[size_t(i)].active && !pl_[size_t(i)].bot && i != me_ && pl_[size_t(i)].addr == from) id = i;
            if (id < 0) {
                if (!password_.empty() && pw != password_) { net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(3); wr.U8(2); SendTo(from, wr); return; }
                if (HumanCount() >= maxPlayers_) { net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(3); wr.U8(1); SendTo(from, wr); return; }
                id = FreeSlot();
                if (id < 0) { for (int i = 0; i < kMaxPlayers && id < 0; ++i) if (pl_[size_t(i)].bot) { RemoveEntity(i); pl_[size_t(i)] = Player{}; id = i; } }   // место освобождает бот
                if (id < 0) { net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(3); wr.U8(1); SendTo(from, wr); return; }
                Player p; p.active = true; p.name = nm; p.addr = from; pl_[size_t(id)] = p; if (mode_ != M_Classic) AssignTeam(id); Respawn(id); Feed(nm + " подключился");
            }
            pl_[size_t(id)].lastSeen = now_;
            net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(2); wr.U8(uint8_t(id)); wr.U8(uint8_t(mode_)); wr.U8(uint8_t(mapId_)); SendTo(from, wr); return;
        }
        int id = -1; for (int i = 0; i < kMaxPlayers; ++i) if (pl_[size_t(i)].active && !pl_[size_t(i)].bot && i != me_ && pl_[size_t(i)].addr == from) id = i;
        if (id < 0) return;
        Player& p = pl_[size_t(id)]; p.lastSeen = now_;
        if (type == 4) {                                    // состояние клиента
            r.U8(); uint8_t ack = r.U8(); vec3 pos; for (int k = 0; k < 3; ++k) pos[k] = r.F32(); float yaw = r.F32(), pitch = r.F32(); uint8_t an = r.U8();
            if (r.ok && ack == p.spawnSeq && p.alive) { p.pos = pos; p.yaw = yaw; p.pitch = pitch; p.anim = an; p.use = (an & 8) != 0; }
        } else if (type == 5) {                             // выстрел клиента
            r.U8(); vec3 o, e; for (int k = 0; k < 3; ++k) o[k] = r.F32(); for (int k = 0; k < 3; ++k) e[k] = r.F32(); uint8_t hit = r.U8(), head = r.U8(), wp = r.U8(), cont = r.U8();
            if (r.ok && wp < W_Count && !Wpn(wp).melee == !Wpn(wp).melee) HostShot(id, o, e, hit == 255 ? -1 : int(hit), head != 0, wp, cont != 0);
        } else if (type == 8) { Feed(p.name + " вышел"); RemoveEntity(id); p = Player{}; }
        return;
    }
    // ---- клиент / браузер ----
    if (type == 10 && screen_ == Screen::Browse) {
        LanHost h; h.addr = from; h.name = r.Str(24); h.players = r.U8(); h.max = r.U8(); h.locked = r.U8() != 0;
        if (!r.ok) return;
        for (auto& x : lan_) if (x.addr == from) { x = h; return; }
        lan_.push_back(h); return;
    }
    if (role_ != Role::Client) return;
    if (from != hostAddr_) return;
    lastRecv_ = now_;
    if (type == 2) { me_ = r.U8(); { int md = r.U8(), mp = r.U8(); if (r.ok && md < M_Count && mp < Map::kCount) { bool re = mp != mapId_ || md != mode_ || mapEnts_.empty(); mode_ = md; mapId_ = mp; if (re) { map_.Build(mapId_); RebuildMap(); } } } if (screen_ == Screen::Connecting) { screen_ = Screen::Playing; lastRecv_ = now_; Feed("Вы подключились"); } }
    else if (type == 3) StopGame(r.U8() == 2 ? "Неверный пароль сервера" : "Сервер полон: нет свободных мест");
    else if (type == 8) { if (r.U8() == 255) StopGame("Хост закрыл игру"); }
    else if (type == 11) ModeRecv(r);
    else if (type == 7) {
        uint8_t kind = r.U8();
        if (kind == 2) { uint16_t ev = r.U16(); std::string t = r.Str(56); if (!r.ok) return; for (auto e : seenEvents_) if (e == ev) return; seenEvents_.push_back(ev); if (seenEvents_.size() > 64) seenEvents_.pop_front(); Banner(t, false); return; }
        if (kind == 0) { uint8_t sh = r.U8(); vec3 o, e; for (int k = 0; k < 3; ++k) o[k] = r.F32(); for (int k = 0; k < 3; ++k) e[k] = r.F32(); if (r.ok && int(sh) != me_) { SpawnTracer(o, e, true); PlayShotSound(W_Pistol, o, false); if (sh < kMaxPlayers) pl_[sh].shotT = 0.3f; } }
        else if (kind == 1) {
            uint16_t ev = r.U16(); uint8_t k1 = r.U8(), v1 = r.U8(), hd = r.U8();
            if (!r.ok) return;
            for (auto e : seenEvents_) if (e == ev) return;
            seenEvents_.push_back(ev); if (seenEvents_.size() > 64) seenEvents_.pop_front();
            if (k1 == me_) AwardKill(hd != 0);
            if (k1 < kMaxPlayers && v1 < kMaxPlayers) Feed(pl_[k1].name + (hd ? "  [в голову]  " : "  >  ") + pl_[v1].name);
        }
    } else if (type == 6) {
        r.U32(); int cnt = r.U8(); bool seen[kMaxPlayers] = {};
        for (int i = 0; i < cnt; ++i) {
            int id = r.U8(); uint8_t fl = r.U8(), sq = r.U8(), an = r.U8(), hp = r.U8(); int kills = r.U16(), deaths = r.U16();
            vec3 pos; for (int k = 0; k < 3; ++k) pos[k] = r.F32(); float yaw = r.F32(), pitch = r.F32(); std::string nm = r.Str(24);
            if (!r.ok || id >= kMaxPlayers) return;
            seen[id] = true; Player& p = pl_[size_t(id)];
            bool wasActive = p.active; p.active = true; p.name = nm; p.bot = (fl & 2) != 0; p.team = (fl & 4) ? 1 : 0; p.hp = hp; p.kills = kills; p.deaths = deaths; p.anim = an;
            bool alive = (fl & 1) != 0;
            if (id == me_) {
                if (sq != mySpawnSeq_) { p.pos = pos; p.vel = vec3(0); p.yaw = yaw; p.pitch = 0; mySpawnSeq_ = sq; RefillAll(); reload_ = 0; p.shownPos = pos; }
                p.alive = alive;
            } else { p.alive = alive; p.pos = pos; p.yaw = yaw; p.pitch = pitch; if (!wasActive) { p.shownPos = pos; p.shownYaw = yaw; } }
            p.spawnSeq = sq;
        }
        for (int i = 0; i < kMaxPlayers; ++i) if (!seen[i] && pl_[size_t(i)].active && i != me_) { RemoveEntity(i); pl_[size_t(i)] = Player{}; }
    }
}

// ============================================================ оружие, лут, прогресс ============================================================
void GameSystem::RefillAll() { for (int w = 0; w < W_Count; ++w) { mags_[w] = Wpn(w).mag; resv_[w] = Wpn(w).reserve; } }

void GameSystem::SelectSlot(int s) {
    if (s < 0 || s > 2 || s == curSlot_) return;
    lastSlot_ = curSlot_; curSlot_ = s; curW_ = matchW_[s]; reload_ = 0; fireCd_ = std::max(fireCd_, 0.35f); aim_ = false;
}

void GameSystem::UseMedkit() {
    if (me_ < 0 || role_ == Role::Client) return;
    Player& me = pl_[size_t(me_)];
    if (medkits_ <= 0 || me.hp >= 100 || !me.alive) return;
    --medkits_; me.hp = std::min(100, me.hp + 50); toast_ = "Аптечка: +50 здоровья"; toastT_ = 1.5f;
}

int GameSystem::ScoreMul(int base) const {
    const float tm = timeLimit_ <= 0 ? 1.0f : timeLimit_ <= 2 ? 2.0f : timeLimit_ <= 3 ? 1.7f : timeLimit_ <= 5 ? 1.35f : 1.1f;
    int bots = 0; for (auto& p : pl_) if (p.active && p.bot) ++bots;
    return std::max(1, int(float(base) * float(1 + glm::clamp(set_.difficulty, 0, 4)) * tm * (1.0f + 0.06f * float(bots))));
}

void GameSystem::TimeUp() {
    std::string res = "Время вышло!\n";
    int mine = std::max(me_, 0); bool win = false;
    if (mode_ == M_Classic) {
        int best = -1, bestK = -1; bool tie = false; for (int i = 0; i < kMaxPlayers; ++i) if (pl_[size_t(i)].active) { if (pl_[size_t(i)].kills > bestK) { bestK = pl_[size_t(i)].kills; best = i; tie = false; } else if (pl_[size_t(i)].kills == bestK) tie = true; }
        if (tie || bestK <= 0) best = -1;
        res += best >= 0 ? "Лидер: " + pl_[size_t(best)].name + " (" + std::to_string(bestK) + " убийств)\n" : std::string("Победителя нет (ничья)\n"); win = best >= 0 && best == mine;
    } else {
        int wt = teamScore_[0] == teamScore_[1] ? -1 : (teamScore_[0] > teamScore_[1] ? 0 : 1);
        res += "Счёт " + std::to_string(teamScore_[0]) + " : " + std::to_string(teamScore_[1]) + (wt < 0 ? " — ничья\n" : std::string(" — победа: ") + TeamName(wt) + "\n"); win = wt == pl_[size_t(mine)].team;
    }
    if (win) { int pts = ScoreMul(40); score_ += pts; coins_ += pts / 4; res += "Победа! +" + std::to_string(pts) + " очков\n"; }
    res += "Ваш счёт: " + std::to_string(score_);
    if (score_ > best_) best_ = score_;
    StopGame(); Notice(res);
}

void GameSystem::AwardKill(bool head) {
    int pts = ScoreMul(10 + (head ? 5 : 0));                       // больше очков: выше сложность, короче лимит времени, больше ботов
    score_ += pts; coins_ += std::max(1, pts / 5);
    if (score_ > best_) best_ = score_;
    toast_ = "+" + std::to_string(pts) + " очков"; toastT_ = 1.2f;
    SaveProgress();
}

void GameSystem::LoadProgress() {
    owned_ = (1u << W_Knife) | (1u << W_Katana) | (1u << W_Butterfly) | (1u << W_Pistol) | (1u << W_AK47);
    if (!cfg_) return;
    auto& c = *cfg_;
    owned_ |= uint32_t(c.GetInt("game.owned", 0)); coins_ = c.GetInt("game.coins", 0); best_ = c.GetInt("game.best", 0);
    for (int i = 0; i < 5; ++i) top_[i] = c.GetInt("game.top" + std::to_string(i), 0);
    const int defs[3] = {W_Knife, W_Pistol, W_AK47};
    for (int s = 0; s < 3; ++s) { int w = c.GetInt("game.loadout" + std::to_string(s), defs[s]); loadout_[s] = (w >= 0 && w < W_Count && Wpn(w).slot == s && Owns(w)) ? w : defs[s]; }
    for (int s = 0; s < 3; ++s) matchW_[s] = RollBanana(loadout_[s]); curSlot_ = 2; curW_ = matchW_[2];
}

void GameSystem::ResetProgress() {
    owned_ = 0; coins_ = best_ = score_ = 0; for (int i = 0; i < 5; ++i) top_[i] = 0;
    owned_ = (1u << W_Knife) | (1u << W_Katana) | (1u << W_Butterfly) | (1u << W_Pistol) | (1u << W_AK47);
    loadout_[0] = W_Knife; loadout_[1] = W_Pistol; loadout_[2] = W_AK47;
    for (int w = 0; w < W_Count; ++w) skin_[w] = 0;
    for (int s = 0; s < 3; ++s) matchW_[s] = loadout_[s];
    curSlot_ = 2; curW_ = matchW_[2]; SaveProgress(); SaveSettings();
}

void GameSystem::SaveProgress() {
    if (!cfg_) return;
    auto& c = *cfg_;
    c.Set("game.owned", int(owned_)); c.Set("game.coins", coins_); c.Set("game.best", best_);
    for (int i = 0; i < 5; ++i) c.Set("game.top" + std::to_string(i), top_[i]);
    for (int s = 0; s < 3; ++s) c.Set("game.loadout" + std::to_string(s), loadout_[s]);
    if (!cfgPath_.empty()) c.Save(cfgPath_);
}

void GameSystem::CycleLoadout(int slot) {
    int cur = loadout_[slot];
    for (int k = 1; k <= W_Count; ++k) { int w = (cur + k) % W_Count; if (Wpn(w).slot == slot && Owns(w)) { loadout_[slot] = w; break; } }
    matchW_[slot] = loadout_[slot]; if (curSlot_ == slot) curW_ = loadout_[slot];
    SaveProgress();
}

int GameSystem::RollBanana(int w) {
    if (w != W_PistolSil || Rand01() >= kBananaChance) return w;
    mags_[W_Banana] = Wpn(W_Banana).mag; resv_[W_Banana] = Wpn(W_Banana).reserve; toast_ = "Повезло! Пистолет стал БАНАНОМ: урон x2"; toastT_ = 4.0f; return W_Banana;
}

void GameSystem::BuyNext(int slot) {
    int pick = -1;
    for (int w = 0; w < W_Count; ++w) if (Wpn(w).slot == slot && !Owns(w) && Wpn(w).price >= 0) { pick = w; break; }
    if (pick < 0) { loadMsg_ = "В этом слоте всё куплено"; return; }
    if (coins_ < Wpn(pick).price) { loadMsg_ = std::string("Не хватает монет для: ") + Wpn(pick).name; return; }
    coins_ -= Wpn(pick).price; owned_ |= 1u << pick; loadout_[slot] = pick; matchW_[slot] = pick; if (curSlot_ == slot) curW_ = pick;
    loadMsg_ = std::string("Куплено: ") + Wpn(pick).name; SaveProgress();
}

void GameSystem::DropPickup(const vec3& p, int type, float life, int wpn) {
    if (pickups_.size() >= 10) return;
    Pickup pk; pk.type = type; pk.w = wpn; pk.pos = p; pk.life = life; pk.phase = Rand01() * 6.0f;
    ecs::Entity e = SpawnObject(*w_, "primitive:cube", type == 0 ? "Патроны" : type == 1 ? "Аптечка" : "Оружие", p + vec3(0, 0.5f, 0));
    Mat(*w_, e);
    if (auto* t = w_->Reg().Get<Transform>(e)) t->scale = type == 0 ? vec3(0.34f, 0.2f, 0.24f) : type == 1 ? vec3(0.3f, 0.3f, 0.3f) : vec3(0.18f, 0.12f, 0.7f);
    if (auto* mr = w_->Reg().Get<MeshRenderer>(e)) { mr->color = type == 0 ? vec4(0.95f, 0.78f, 0.2f, 1) : type == 1 ? vec4(0.2f, 0.9f, 0.3f, 1) : vec4(Wpn(wpn).color, 1); mr->emissive = type == 0 ? vec3(1.2f, 0.9f, 0.2f) : type == 1 ? vec3(0.2f, 1.3f, 0.3f) : vec3(0.6f, 0.9f, 1.4f); mr->castShadow = false; }
    pk.e = e; pickups_.push_back(pk);
}

void GameSystem::ClearPickups() { for (auto& p : pickups_) if (p.e && w_) w_->Reg().Destroy(p.e); pickups_.clear(); }

void GameSystem::UpdatePickups(float dt) {
    if (me_ < 0 || role_ == Role::Client || screen_ != Screen::Playing) return;
    pickupT_ -= dt;
    if (pickupT_ <= 0 && !map_.waypoints.empty()) {               // раз в минуту: аптечка + патроны на случайной точке
        pickupT_ = 60.0f; vec3 at = map_.waypoints[size_t(std::rand()) % map_.waypoints.size()];
        DropPickup(at + vec3(0.3f, 0, 0), 0, 90.0f); DropPickup(at - vec3(0.3f, 0, 0), 1, 90.0f);
        Feed("На карте появились патроны и аптечка");
    }
    Player& me = pl_[size_t(me_)];
    for (size_t i = 0; i < pickups_.size();) {
        Pickup& pk = pickups_[i]; pk.life -= dt; pk.phase += dt * 2.5f;
        if (auto* t = w_->Reg().Get<Transform>(pk.e)) { t->position = pk.pos + vec3(0, 0.45f + 0.08f * std::sin(pk.phase), 0); t->rotation = vec3(0, pk.phase * 0.8f, 0); }
        bool take = me.alive && glm::length(vec2(me.pos.x - pk.pos.x, me.pos.z - pk.pos.z)) < 1.1f && std::fabs(me.pos.y - pk.pos.y) < 1.5f;
        if (take && pk.type == 1 && medkits_ >= 3) take = false;
        if (take && pk.type == 2 && matchW_[Wpn(pk.w).slot] == pk.w) take = false;
        if (take) {
            if (pk.type == 0) { for (int w = 0; w < W_Count; ++w) if (!Wpn(w).melee) resv_[w] = std::min(Wpn(w).reserve * 2, resv_[w] + Wpn(w).mag); toast_ = "Подобрана обойма"; }
            else if (pk.type == 2) { int sl = Wpn(pk.w).slot; pk.w = RollBanana(pk.w); matchW_[sl] = pk.w; mags_[pk.w] = Wpn(pk.w).mag; resv_[pk.w] = Wpn(pk.w).reserve; if (curSlot_ == sl) { curW_ = pk.w; reload_ = 0; } toast_ = std::string("Подобрано: ") + Wpn(pk.w).name; }
            else { ++medkits_; toast_ = "Подобрана аптечка (H — использовать)"; }
            toastT_ = 1.6f;
        }
        if (take || pk.life <= 0) { if (pk.e) w_->Reg().Destroy(pk.e); pickups_.erase(pickups_.begin() + long(i)); } else ++i;
    }
}

// ============================================================ настройки ============================================================
void GameSystem::LoadSettings() {
    bool android =
#if defined(__ANDROID__)
        true;
#else
        false;
#endif
    if (!cfg_) { set_.quality = android ? 1 : 2; set_.fov = 75; return; }
    auto& c = *cfg_;
    set_.quality = glm::clamp(c.GetInt("game.quality", android ? 1 : 2), 0, 2);
    set_.shadows = glm::clamp(c.GetInt("game.shadows", android ? 1 : 2), 0, 2);
    set_.aa = glm::clamp(c.GetInt("game.aa", android ? 1 : 2), 0, 2);
    set_.bloom = c.GetBool("game.bloom", !android);
    set_.fov = glm::clamp(c.GetInt("game.fov", 75), 60, 110);
    set_.sens = glm::clamp(c.GetInt("game.sens", 5), 1, 10);
    set_.uiScale = glm::clamp(c.GetInt("game.ui_scale", 1), 0, 2);
    set_.showFps = c.GetBool("game.show_fps", false);
    set_.touch = glm::clamp(c.GetInt("game.touch", 0), 0, 2);
    set_.difficulty = glm::clamp(c.GetInt("game.difficulty", 2), 0, 4); set_.volume = glm::clamp(c.GetInt("game.volume", 7), 0, 10);
    set_.charScale = glm::clamp(c.GetInt("game.char_scale", 2), 0, 3);
    set_.stepVol = glm::clamp(c.GetInt("game.step_volume", 5), 0, 10); set_.invertY = c.GetInt("game.invert_y", 0) ? 1 : 0;
    set_.btnSize = glm::clamp(c.GetInt("touch.size", 2), 0, 4); set_.btnAlpha = glm::clamp(c.GetInt("touch.alpha", 2), 0, 3); set_.stickSize = glm::clamp(c.GetInt("touch.stick", 1), 0, 2); set_.leftHand = c.GetInt("touch.left", 0) ? 1 : 0;
    set_.mapDetail = glm::clamp(c.GetInt("game.map_detail", 2), 0, 3); { static const float md[] = {0.15f, 0.35f, 0.65f, 1.0f}; Map::gDetail = md[set_.mapDetail]; } set_.rt = c.GetInt("game.rt", 0) ? 1 : 0; set_.rtShadows = c.GetInt("game.rt_shadows", 1); set_.rtAO = c.GetInt("game.rt_ao", 1); set_.rtRefl = c.GetInt("game.rt_refl", 1); set_.rtSamples = glm::clamp(c.GetInt("game.rt_samples", 1), 0, 3);
    for (int i = 0; i < T_COUNT; ++i) { std::string k = "touch." + std::to_string(i); int px = c.GetInt(k + "x", -1); if (px >= 0) { tl_[i].p = vec2(px / 1000.0f, c.GetInt(k + "y", 500) / 1000.0f); tl_[i].s = c.GetInt(k + "s", 100) / 100.0f; } }
    for (int w = 0; w < W_Count; ++w) skin_[w] = glm::clamp(c.GetInt("game.skin" + std::to_string(w), 0), 0, kSkinCount - 1);
    botCount_ = glm::clamp(c.GetInt("game.bots", 3), 0, 13); mode_ = glm::clamp(c.GetInt("game.mode", 0), 0, int(M_Count) - 1); mapId_ = glm::clamp(c.GetInt("game.map", 0), 0, Map::kCount - 1); myTeam_ = glm::clamp(c.GetInt("game.team", 1), 0, 1); timeLimit_ = glm::clamp(c.GetInt("game.timelimit", 0), 0, 30);
    std::string nm = c.GetString("game.name", ""); if (!nm.empty()) myName_ = nm;
    serverName_ = c.GetString("game.srv_name", ""); password_ = c.GetString("game.srv_pass", ""); maxPlayers_ = glm::clamp(c.GetInt("game.srv_max", 8), 2, kMaxPlayers);
    relayText_ = c.GetString("game.relay", ""); relayOn_ = c.GetInt("game.relay_on", 0) != 0;
}

void GameSystem::SaveSettings() {
    ApplySettings();
    if (!cfg_) return;
    auto& c = *cfg_;
    c.Set("game.quality", set_.quality); c.Set("game.shadows", set_.shadows); c.Set("game.aa", set_.aa); c.Set("game.bloom", set_.bloom);
    c.Set("game.fov", set_.fov); c.Set("game.sens", set_.sens); c.Set("game.ui_scale", set_.uiScale); c.Set("game.show_fps", set_.showFps);
    c.Set("game.touch", set_.touch); c.Set("game.difficulty", set_.difficulty); c.Set("game.volume", set_.volume); c.Set("game.char_scale", set_.charScale); c.Set("game.bots", botCount_); c.Set("game.mode", mode_); c.Set("game.map", mapId_); c.Set("game.team", myTeam_); c.Set("game.timelimit", timeLimit_); c.Set("game.name", myName_); c.Set("game.srv_name", serverName_); c.Set("game.srv_pass", password_); c.Set("game.srv_max", maxPlayers_); c.Set("game.relay", relayText_); c.Set("game.relay_on", relayOn_ ? 1 : 0);
    c.Set("game.step_volume", set_.stepVol); c.Set("game.invert_y", set_.invertY); c.Set("touch.size", set_.btnSize); c.Set("touch.alpha", set_.btnAlpha); c.Set("touch.stick", set_.stickSize); c.Set("touch.left", set_.leftHand);
    c.Set("game.map_detail", set_.mapDetail); c.Set("game.rt", set_.rt); c.Set("game.rt_shadows", set_.rtShadows); c.Set("game.rt_ao", set_.rtAO); c.Set("game.rt_refl", set_.rtRefl); c.Set("game.rt_samples", set_.rtSamples);
    for (int i = 0; i < T_COUNT; ++i) { std::string k = "touch." + std::to_string(i); c.Set(k + "x", int(tl_[i].p.x * 1000)); c.Set(k + "y", int(tl_[i].p.y * 1000)); c.Set(k + "s", int(tl_[i].s * 100)); }
    for (int w = 0; w < W_Count; ++w) c.Set("game.skin" + std::to_string(w), skin_[w]);
    SaveKeys();
    if (!cfgPath_.empty()) c.Save(cfgPath_);
}

void GameSystem::ApplySettings() {
    static const char* shaderDir[] = {"Minimal", "Medium", "High"};
    if (rs_) {
        auto& g = rs_->gfx;
        g.quality = shaderDir[set_.quality];
        g.shadows = set_.shadows > 0;
        g.shadowRes = set_.shadows == 2 ? 2048 : 1024; g.shadowCascades = set_.shadows == 2 ? 3 : 2; g.shadowDistance = set_.shadows == 2 ? 60.0f : 40.0f;
        g.shadowPointLights = set_.quality >= 2 ? 2 : 0;
        g.fxaa = set_.aa == 1; g.taa = set_.aa == 2;
        g.bloom = set_.bloom; g.glow = set_.quality >= 1; g.neon = set_.quality >= 1;
    }
    if (sh_ && sh_->Quality() != shaderDir[set_.quality]) sh_->SetQuality(shaderDir[set_.quality]);
    if (cam_) cam_->fov = float(set_.fov);
    sens_ = 0.03f + 0.016f * float(set_.sens);
    audio_.SetMaster(float(set_.volume) / 10.0f * 0.5f);
    if (rs_) { auto& g = rs_->gfx; g.rt = set_.rt != 0 && set_.quality >= 1; g.rtShadows = set_.rtShadows != 0; g.rtAO = set_.rtAO != 0; g.rtReflections = set_.rtRefl != 0; static const int sm[] = {1, 2, 4, 8}; g.rtSamples = sm[glm::clamp(set_.rtSamples, 0, 3)]; }
    touch_ = set_.touch == 1 || (set_.touch == 0 && touchAuto_);
#if !defined(__ANDROID__)
    if (win_) win_->SetTouchEmulation(touch_);
#endif
}

void GameSystem::CycleSetting(int id, int dir) {
    auto wrap = [&](int v, int n) { return ((v + dir) % n + n) % n; };
    switch (id) {
    case 70: set_.quality = wrap(set_.quality, 3); break;
    case 71: set_.shadows = wrap(set_.shadows, 3); break;
    case 72: set_.aa = wrap(set_.aa, 3); break;
    case 73: set_.bloom = !set_.bloom; break;
    case 74: set_.fov += 5 * dir; if (set_.fov > 110) set_.fov = 60; if (set_.fov < 60) set_.fov = 110; break;
    case 75: set_.sens = set_.sens % 10 + 1; break;
    case 76: set_.uiScale = wrap(set_.uiScale, 3); break;
    case 77: set_.showFps = !set_.showFps; break;
    case 78: set_.touch = wrap(set_.touch, 3); break;
    case 79: set_.difficulty = wrap(set_.difficulty, 5); break;
    case 81: set_.charScale = wrap(set_.charScale, 4); break;
    case 82: set_.volume = (set_.volume + 1) % 11; break;
    case 83: set_.stepVol = (set_.stepVol + 1) % 11; break;
    case 84: set_.invertY = !set_.invertY; break;
    case 85: set_.btnSize = wrap(set_.btnSize, 5); break;
    case 86: set_.btnAlpha = wrap(set_.btnAlpha, 4); break;
    case 87: set_.stickSize = wrap(set_.stickSize, 3); break;
    case 88: set_.leftHand = !set_.leftHand; break;
    case 89: set_.rt = !set_.rt; break;
    case 164: set_.mapDetail = wrap(set_.mapDetail, 4); break;
    case 160: set_.rtShadows = !set_.rtShadows; break;
    case 161: set_.rtAO = !set_.rtAO; break;
    case 162: set_.rtRefl = !set_.rtRefl; break;
    case 163: set_.rtSamples = wrap(set_.rtSamples, 4); break;
    default: break;
    }
    { static const float md[] = {0.15f, 0.35f, 0.65f, 1.0f}; Map::gDetail = md[glm::clamp(set_.mapDetail, 0, 3)]; }
    SaveSettings();
}

void GameSystem::Feed(const std::string& s) { feed_.push_back({s, 6.0f}); if (feed_.size() > 6) feed_.pop_front(); }

// ============================================================ графика игроков ============================================================
void GameSystem::EnsureEntity(int id) {
    Player& p = pl_[size_t(id)]; if (p.ent) return;
    p.ent = SpawnObject(*w_, (modelOk_ || staticModel_) ? "model:Vanguard.fbx" : "primitive:cube", "Игрок" + std::to_string(id), p.pos);
    if (!modelOk_ && !staticModel_) if (auto* t = w_->Reg().Get<Transform>(p.ent)) t->scale = vec3(0.6f, 1.7f, 0.6f);
    p.gun = SpawnObject(*w_, "model:Makarov.fbx", "Пистолет" + std::to_string(id), vec3(0, -50, 0));
    Mat(*w_, p.gun); Mat(*w_, p.ent);
    if (auto* mr = w_->Reg().Get<MeshRenderer>(p.gun)) {
        mr->texture = assets_->Texture("Makarov_BaseColor.png"); mr->maps[0] = assets_->Texture("Makarov_Normal.png");
        mr->maps[1] = assets_->Texture("Makarov_Roughness.png"); mr->maps[2] = assets_->Texture("Makarov_Metallic.png");
        mr->color = vec4(1.0f); mr->roughness = 0.5f; mr->metallic = 0.6f;
    }
    // цвет игрока: лёгкий оттенок по номеру
    static const vec3 tint[] = {{1, 1, 1}, {1.0f, 0.75f, 0.75f}, {0.75f, 0.85f, 1.0f}, {0.8f, 1.0f, 0.8f}, {1.0f, 0.95f, 0.7f}, {0.9f, 0.8f, 1.0f}, {0.8f, 1.0f, 1.0f}, {1.0f, 0.85f, 0.7f}};
    if (auto* mr = w_->Reg().Get<MeshRenderer>(p.ent)) { vec3 base = vec3(0.30f, 0.36f, 0.30f) * tint[id % 8]; mr->color = vec4(base, 1.0f); mr->roughness = 0.8f; mr->metallic = 0.05f; }
}

void GameSystem::RemoveEntity(int id) {
    Player& p = pl_[size_t(id)];
    if (p.ent) w_->Reg().Destroy(p.ent); if (p.gun) w_->Reg().Destroy(p.gun);
    p.ent = 0; p.gun = 0;
}

struct WPart { vec3 off, size; int col; };      // col: 0 основной цвет оружия, 1 тёмный, 2 металл
static int WeaponParts(int w, WPart* o) {
    int n = 0; auto P = [&](float x, float y, float z, float sx, float sy, float sz, int c) { o[n++] = {vec3(x, y, z), vec3(sx, sy, sz), c}; };
    switch (w) {
    case W_Knife: case W_GoldKnife: case W_RainbowKnife:
        P(0, 0, 0.17f, 0.012f, 0.055f, 0.26f, 0); P(0, 0, 0.02f, 0.05f, 0.03f, 0.02f, 2); P(0, -0.004f, -0.07f, 0.032f, 0.04f, 0.14f, 1); break;
    case W_Katana: case W_SuperKatana: case W_GoldKatana:
        P(0, 0, 0.46f, 0.011f, 0.042f, 0.82f, 0); P(0, 0, 0.03f, 0.075f, 0.075f, 0.018f, 2); P(0, 0, -0.12f, 0.03f, 0.03f, 0.27f, 1); P(0, 0, -0.27f, 0.04f, 0.04f, 0.03f, 2); break;
    case W_Butterfly: case W_GoldButterfly:
        P(0, 0, 0.13f, 0.012f, 0.05f, 0.2f, 0); P(-0.022f, 0, -0.06f, 0.022f, 0.03f, 0.2f, 1); P(0.022f, 0, -0.06f, 0.022f, 0.03f, 0.2f, 1); P(0, 0, 0.03f, 0.05f, 0.028f, 0.02f, 2); break;
    case W_PistolSil: case W_Banana:
        P(0, 0.02f, 0.06f, 0.034f, 0.04f, 0.22f, 2); P(0, -0.035f, -0.02f, 0.03f, 0.09f, 0.045f, 1); P(0, 0.02f, 0.29f, 0.03f, 0.03f, 0.2f, 1); P(0, -0.01f, 0.05f, 0.03f, 0.03f, 0.12f, 1); break;
    case W_AK47: case W_AKElite:
        if (w == W_AKElite) { P(0, 0.05f, 0.3f, 0.03f, 0.03f, 0.2f, 1); P(0, 0, 0.9f, 0.03f, 0.03f, 0.25f, 1); }
        P(0, 0, 0.22f, 0.04f, 0.065f, 0.46f, 1); P(0, 0.005f, 0.64f, 0.02f, 0.02f, 0.38f, 2); P(0, -0.012f, 0.5f, 0.048f, 0.05f, 0.24f, 0); P(0, -0.02f, -0.15f, 0.036f, 0.09f, 0.3f, 0);
        P(0, -0.1f, 0.26f, 0.028f, 0.14f, 0.06f, 1); P(0, -0.07f, 0.04f, 0.03f, 0.1f, 0.04f, 1); P(0, 0.045f, 0.56f, 0.012f, 0.03f, 0.012f, 2); break;
    case W_Frag: case W_Flash:
        P(0, 0, 0.1f, 0.075f, 0.075f, 0.1f, w == W_Frag ? 0 : 1); P(0, 0.05f, 0.1f, 0.02f, 0.03f, 0.02f, 2); break;
    case W_Shotgun:
        P(0, 0.02f, 0.5f, 0.032f, 0.032f, 0.85f, 1); P(0, -0.012f, 0.42f, 0.046f, 0.04f, 0.3f, 0); P(0, 0, 0.0f, 0.04f, 0.07f, 0.28f, 2); P(0, -0.02f, -0.22f, 0.04f, 0.09f, 0.28f, 0); P(0, -0.07f, 0.0f, 0.03f, 0.09f, 0.04f, 1); break;
    case W_AWP: case W_AWPSil:
        P(0, 0, 0.3f, 0.05f, 0.07f, 0.7f, 0); P(0, 0.008f, 0.95f, 0.02f, 0.02f, 0.5f, 1); P(0, 0.07f, 0.3f, 0.042f, 0.042f, 0.32f, 1); P(0, -0.02f, -0.18f, 0.046f, 0.1f, 0.3f, 0);
        P(0, -0.07f, 0.22f, 0.03f, 0.08f, 0.1f, 1); P(0, -0.07f, 0.02f, 0.03f, 0.09f, 0.04f, 1); if (w == W_AWPSil) P(0, 0.008f, 1.28f, 0.032f, 0.032f, 0.28f, 1); break;
    default: P(0, 0, 0.2f, 0.04f, 0.06f, 0.4f, 0); break;
    }
    return n;
}

void GameSystem::UpdateVisuals(float dt) {
    auto& reg = w_->Reg();
    for (auto it = fx_.begin(); it != fx_.end();) { it->life -= dt; if (it->life <= 0) { reg.Destroy(it->e); it = fx_.erase(it); } else ++it; }
    if (mode_ != M_Classic) UpdateObjectiveVisuals(dt);
    const bool inGame = screen_ == Screen::Playing || screen_ == Screen::Paused;
    for (int i = 0; i < kMaxPlayers; ++i) {
        Player& p = pl_[size_t(i)];
        if (!p.active || !inGame) { if (p.ent) { if (auto* mr = reg.Get<MeshRenderer>(p.ent)) mr->visible = false; if (auto* mg = reg.Get<MeshRenderer>(p.gun)) mg->visible = false; } continue; }
        EnsureEntity(i);
        const bool local = i == me_;
        if (!local) { float k = std::min(1.0f, dt * 14.0f); p.shownPos += (p.pos - p.shownPos) * k; p.shownYaw += WrapDeg(p.yaw - p.shownYaw) * k; if (glm::length(p.pos - p.shownPos) > 5.0f) p.shownPos = p.pos; }
        else { p.shownPos = p.pos; p.shownYaw = p.yaw; }
        p.shotT = std::max(0.0f, p.shotT - (local || role_ == Role::Client ? dt : 0.0f));
        auto* mr = reg.Get<MeshRenderer>(p.ent); auto* gr = reg.Get<MeshRenderer>(p.gun);
        if (mr && mode_ != M_Classic) { vec3 tc = p.team == 0 ? vec3(0.55f, 0.30f, 0.20f) : vec3(0.22f, 0.32f, 0.55f); mr->color = vec4(tc, 1.0f); }
        if (p.alive) { if (p.deadT >= 0.0f) p.shownAnim = -1; p.deadT = -1.0f; p.wasAlive = true; } else { if (p.wasAlive) { p.wasAlive = false; p.deadT = 0.0f; } else if (p.deadT >= 0) p.deadT += dt; }
        const bool ragdoll = !p.alive && !local && p.deadT >= 0.0f && p.deadT < (mode_ == M_Bomb ? 40.0f : 6.0f);
        bool show = (p.alive || ragdoll) && (!local
#if defined(GAME_DEBUG)
        || std::getenv("ARENA_THIRD")
#endif
        ); if (mr) mr->visible = show; if (gr) gr->visible = show && !ragdoll;
        auto* t = reg.Get<Transform>(p.ent); if (!t) continue;
        float yawRad = glm::radians(90.0f - p.shownYaw);
        t->position = p.shownPos; if (modelOk_ || staticModel_) { t->rotation = vec3(0, yawRad, 0); t->scale = vec3(staticModel_ ? CharScale() : 1.0f);
            p.crouchK += (((p.anim & 4) ? 0.74f : 1.0f) - p.crouchK) * std::min(1.0f, dt * 12.0f);       // плавное приседание
            t->scale.y *= p.crouchK;
            if (ragdoll) {                                                                              // физика упавшего тела
                if (!p.ragOn) {                                                                         // момент смерти: толчок от попадания + кувырок
                    p.ragOn = true; p.ragPos = p.shownPos;
                    vec3 d = glm::length(p.hitDir) > 0.1f ? vec3(p.hitDir.x, 0, p.hitDir.z) : -Dir(p.shownYaw, 0.0f);
                    if (glm::length(d) < 0.05f) d = -Dir(p.shownYaw, 0.0f);
                    d.y = 0; d = glm::normalize(d);
                    float f = p.hitForce > 0 ? p.hitForce : 0.8f;
                    p.ragVel = d * (1.5f + 1.5f * f) + vec3(p.vel.x, 0, p.vel.z) * 0.6f + vec3(0, 2.2f + 1.2f * f, 0);
                    p.ragAxis = glm::normalize(glm::cross(vec3(0, 1, 0), d));
                    p.ragTilt = 0.0f; p.ragSpin = 5.0f + 3.0f * f; p.hitDir = vec3(0.0f); p.hitForce = 0.0f;
                }
                bool og = false; float vy = p.ragVel.y;
                p.ragVel.y -= 17.0f * dt;
                vy = p.ragVel.y;
                map_.Move(p.ragPos, p.ragVel, 0.28f, 0.4f, dt, og);
                if (og) {
                    if (vy < -3.0f) { p.ragVel.y = -vy * 0.28f; og = false; }                           // отскок от пола
                    const float fr = std::exp(-6.0f * dt); p.ragVel.x *= fr; p.ragVel.z *= fr;
                }
                if (!og) p.ragTilt = std::min(p.ragTilt + p.ragSpin * dt, 3.2f);
                else { const float tgt = (std::floor(p.ragTilt / 3.14159f - 0.0f) + 0.5f) * 3.14159f; p.ragTilt += (tgt - p.ragTilt) * std::min(1.0f, dt * 9.0f); p.ragSpin *= std::exp(-4.0f * dt); }
                glm::quat q = glm::angleAxis(p.ragTilt, p.ragAxis) * glm::angleAxis(yawRad, vec3(0, 1, 0));
                t->rotation = glm::eulerAngles(q); t->position = p.ragPos + vec3(0, 0.14f * std::min(1.0f, std::fabs(std::sin(p.ragTilt))), 0);
                if (auto* sa0 = reg.Get<SkeletalAnimator>(p.ent)) sa0->speed = 0.0f;
                continue;
            }
            p.ragOn = false;
            if (p.hp < p.shownHp && p.alive) p.flinchT = 0.22f;                                           // реакция на попадание
            p.shownHp = p.hp; p.flinchT = std::max(0.0f, p.flinchT - dt);
            if (p.flinchT > 0.0f) { const float k = p.flinchT / 0.22f; t->rotation.x += 0.22f * std::sin(k * 3.14159f); t->position.y -= 0.04f * k; }
        }
        if (!show) continue;
        if (staticModel_) {
            // без скелета: покачивание при ходьбе + пистолет перед корпусом
            float hs = local ? 0.0f : glm::length(p.pos - p.shownPos) * 14.0f;
            bool moving = (p.anim & 3) == 1 || hs > 0.8f;
            if (moving) p.walkPhase += dt * 9.0f;
            t->position.y += moving ? std::fabs(std::sin(p.walkPhase)) * 0.05f : 0.0f;
            t->rotation.z = moving ? std::sin(p.walkPhase) * 0.04f : 0.0f;
            vec3 fw = Dir(p.shownYaw, 0.0f), up(0, 1, 0), rt = glm::normalize(glm::cross(fw, up));
            if (auto* gt2 = reg.Get<Transform>(p.gun)) {
                gt2->position = p.shownPos + vec3(0, 1.2f, 0) + fw * (0.42f - (p.shotT > 0 ? 0.06f : 0.0f)) + rt * 0.2f;
                gt2->scale = vec3(1.15f); gt2->rotation = EulerFromBasis(-fw, up);
            }
        }
        if (modelOk_) {
            auto* sa = reg.Get<SkeletalAnimator>(p.ent);
            if (sa) {
                float hs = i == me_ ? 0 : glm::length(p.pos - p.shownPos) * 14.0f;
                int want = p.shotT > 0 ? 2 : (((p.anim & 3) == 1 || hs > 0.8f) ? 1 : 0);
                if (want != p.shownAnim) {
                    p.shownAnim = want;
                    if (want == 1) { sa->Play(clipWalk_, 0.2f); sa->loop = true; sa->speed = 1.5f; sa->playing = true; }
                    else if (want == 2) { sa->Play(clipFire_, 0.08f); sa->time = 0; sa->loop = false; sa->speed = 1.0f; sa->playing = true; }
                    else { sa->Play(clipFire_, 0.2f); sa->loop = true; sa->speed = 0.0f; sa->time = 0; }
                }
                if (want == 2 && !sa->playing) { sa->time = 0; sa->playing = true; }
                // пистолет в руке: матрица кисти из скелета
                auto* sk = reg.Get<Skinned>(p.ent);
                if (sk && handBone_ >= 0 && size_t(handBone_) < sk->bones.size() && sa->asset) {
                    mat4 g = sk->bones[size_t(handBone_)] * glm::inverse(sa->asset->bones[size_t(handBone_)].inverseBind);
                    mat4 model = t->Matrix() * g;
                    mat4 off = glm::translate(mat4(1.0f), vec3(2.0f, 9.0f, 3.5f)) * glm::mat4_cast(glm::quat(glm::radians(vec3(0.0f, 0.0f, -90.0f)))) * glm::scale(mat4(1.0f), vec3(100.0f));
                    mat4 gw = model * off;
                    if (auto* gt = reg.Get<Transform>(p.gun)) {
                        gt->position = vec3(gw[3]); float s = glm::length(vec3(gw[0])); gt->scale = vec3(s);
                        gt->rotation = glm::eulerAngles(glm::quat_cast(glm::mat3(vec3(gw[0]) / s, vec3(gw[1]) / s, vec3(gw[2]) / s)));
                    }
                }
            }
        }
    }
    // оружие от первого лица
    auto* gt = reg.Get<Transform>(gunView_); auto* gm = reg.Get<MeshRenderer>(gunView_);
    if (gt && gm && gunParts_.size() == 8) {
        const WeaponDef& wd = Wpn(curW_);
        bool show = screen_ == Screen::Playing && me_ >= 0 && pl_[size_t(me_)].alive && !aim_;
        const bool makarov = curW_ == W_Pistol;
        gm->visible = show && makarov;
        WPart parts[8]; int np = makarov ? 0 : WeaponParts(curW_, parts);
        vec3 f = cam_->Forward(), r = cam_->Right(), up = glm::normalize(glm::cross(r, f));
        float rl = reload_ > 0 ? std::sin(glm::clamp(1.0f - reload_ / std::max(wd.reload, 0.1f), 0.0f, 1.0f) * 3.14159f) : 0.0f;
        float sway = std::sin(bob_) * 0.006f;
        if (show && makarov) {
            vec3 pos = cam_->position + r * (0.17f + sway) + f * (0.40f - recoil_ * 0.05f) + up * (-0.16f - rl * 0.12f + std::fabs(std::sin(bob_)) * 0.004f);
            vec3 fw = glm::normalize(f + up * (recoil_ * 0.10f + rl * 0.6f) - r * 0.015f);
            vec3 u2 = glm::normalize(glm::cross(glm::cross(fw, up), fw) * -1.0f); if (glm::dot(u2, up) < 0) u2 = -u2;
            gt->position = pos; gt->scale = vec3(1.15f); gt->rotation = EulerFromBasis(-fw, u2);
        }
        vec3 base(0.0f), fw(0.0f), rr(1, 0, 0), uu(0, 1, 0);
        if (show && !makarov) {
            float sw = wd.melee ? std::sin((1.0f - recoil_) * 3.14159f) : 0.0f;      // взмах
            fw = glm::normalize(f + (wd.melee ? (r * (0.9f - 1.8f * (1.0f - recoil_)) * (recoil_ > 0 ? 1.0f : 0.0f)) + up * 0.35f : up * (recoil_ * 0.06f + rl * 0.5f)));
            rr = glm::normalize(glm::cross(fw, up)); uu = glm::cross(rr, fw);
            base = cam_->position + r * (wd.melee ? 0.28f : 0.20f + sway) + f * (wd.melee ? 0.45f + sw * 0.25f : 0.38f - recoil_ * 0.05f) + up * (-0.20f - rl * 0.12f);
        }
        const int mi = ModelIndex(curW_);
        const bool useModel = mi >= 0 && !wm_[mi].e.empty();
        const SkinDef& sk = kSkins[glm::clamp(skin_[curW_], 0, kSkinCount - 1)];
        for (int k = 0; k < kModelCount; ++k) {
            const bool on = show && !makarov && useModel && k == mi;
            const ModelDef& md = kModels[k];
            for (auto e : wm_[k].e) {
                auto* t3 = reg.Get<Transform>(e); auto* m3 = reg.Get<MeshRenderer>(e); if (!t3 || !m3) continue;
                m3->visible = on; if (!on) continue;
                vec3 ix, iy;
                if (md.orient == 1) { ix = uu; iy = -fw; } else { ix = md.orient == 2 ? rr : -rr; iy = uu; }
                const float s = md.scale;
                t3->rotation = EulerFromBasis(ix, iy); t3->scale = vec3(s);
                vec3 iz = glm::cross(ix, iy);
                t3->position = base + ix * (-md.center.x * s) + iy * (-md.center.y * s) + iz * (-md.center.z * s);
                vec3 tint = md.tint, em(0.0f); float met = md.metallic;
                if (wd.gold && skin_[curW_] == 0) { tint = vec3(1.0f, 0.8f, 0.2f); em = vec3(0.35f, 0.25f, 0.05f); met = 1.0f; }
                if (wd.rainbow && skin_[curW_] == 0) { float h = now_ * 1.5f; tint = vec3(0.5f + 0.5f * std::sin(h), 0.5f + 0.5f * std::sin(h + 2.1f), 0.5f + 0.5f * std::sin(h + 4.2f)); em = tint * 0.5f; }
                if (skin_[curW_] > 0) {
                    tint = sk.tint; em = sk.tint * sk.glow; if (sk.metallic >= 0) met = sk.metallic;
                    if (sk.rainbow) { float h = now_ * 1.5f; tint = vec3(0.5f + 0.5f * std::sin(h), 0.5f + 0.5f * std::sin(h + 2.1f), 0.5f + 0.5f * std::sin(h + 4.2f)); em = tint * sk.glow; }
                }
                m3->color = vec4(tint, 1.0f); m3->emissive = em; m3->metallic = met;
            }
        }
        for (int i = 0; i < 8; ++i) {
            auto* t2 = reg.Get<Transform>(gunParts_[size_t(i)]); auto* m2 = reg.Get<MeshRenderer>(gunParts_[size_t(i)]);
            if (!t2 || !m2) continue;
            bool vis = show && !makarov && i < np && !useModel; m2->visible = vis; if (!vis) continue;
            const WPart& pt = parts[i];
            t2->position = base + rr * pt.off.x + uu * pt.off.y + fw * pt.off.z; t2->scale = pt.size; t2->rotation = EulerFromBasis(rr, uu);
            vec3 col = pt.col == 0 ? wd.color : pt.col == 1 ? vec3(0.07f, 0.07f, 0.08f) : vec3(0.45f, 0.46f, 0.50f);
            if (pt.col == 0 && skin_[curW_] > 0) col = kSkins[glm::clamp(skin_[curW_], 0, kSkinCount - 1)].tint;
            if (pt.col == 0 && wd.rainbow) { float h = now_ * 1.5f; col = vec3(0.5f + 0.5f * std::sin(h), 0.5f + 0.5f * std::sin(h + 2.1f), 0.5f + 0.5f * std::sin(h + 4.2f)); }
            m2->color = vec4(col, 1.0f); m2->emissive = (pt.col == 0 && (wd.gold || wd.rainbow)) ? col * 0.7f : vec3(0.0f);
            m2->metallic = pt.col == 2 || wd.gold ? 0.95f : 0.4f;
        }
    }
}

} // namespace shooter
