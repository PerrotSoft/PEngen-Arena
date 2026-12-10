#pragma once
// ===========================================================================
// Pengine Arena — мини-шутер на движке Pengine: ПК и Android, одиночная игра с ботами и сетевая игра P2P
// (один игрок — хост, остальные подключаются по IP или находят игру в локальной сети).
// Режимы сборки: GAME_DEBUG (ничего не вырезано: отладочные клавиши F3/F6/F7/F8, меню разработчика `~`, редактор)
//                GAME_RELEASE (= PENGINE_RELEASE: редактор, меню разработчика, компилятор ресурсов вырезаны).
// ===========================================================================
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "ecs/ECS.h"
#include "engine/Components.h"
#include "engine/CoreSystems.h"
#include "engine/RenderSystem.h"
#include "platform/Window.h"
#include "scene/Camera.h"
#include "ui/UI.h"
#include "core/Config.h"
#include "Map.h"
#include "Net.h"
#include "Weapons.h"
#include "Audio.h"
#include "BotNames.h"

namespace shooter {
using glm::vec2; using glm::vec3; using glm::mat4;

constexpr int kMaxPlayers = 14;     // 1 игрок + до 13 ботов
constexpr uint16_t kPort = 27015;
constexpr uint8_t kProto = 2;
constexpr float kEye = 1.62f, kHeight = 1.78f, kRadius = 0.35f;

enum class Screen { Menu, ConnectIp, Browse, Connecting, Playing, Paused, Notice, Settings, Loadout, Setup, TouchEdit, Server };
// Действия, которые можно переназначить (клавиатура/мышь): код < 1000 — клавиша GLFW, 1000+N — кнопка мыши N.
enum Act { A_FWD, A_BACK, A_LEFT, A_RIGHT, A_JUMP, A_SPRINT, A_CROUCH, A_RELOAD, A_USE, A_SWAP, A_HEAL, A_SLOT1, A_SLOT2, A_SLOT3, A_BOARD, A_FIRE, A_AIM, A_COUNT };
// Экранные кнопки сенсорного управления (положение и размер настраиваются).
enum TBtn { T_FIRE, T_AIM, T_SWAP, T_RELOAD, T_JUMP, T_CROUCH, T_HEAL, T_SPRINT, T_USE, T_PAUSE, T_BOARD, T_COUNT };
enum Tab { TAB_GFX, TAB_SOUND, TAB_CTRL, TAB_TOUCH, TAB_GAME, TAB_COUNT };
enum Mode { M_Classic, M_Hold, M_CTF, M_Bomb, M_Count };
inline const char* ModeName(int m) { static const char* n[] = {"Классика (бой насмерть)", "Захват точки", "Захват флага (CTF)", "Контр-террор (бомба)"}; return n[m < 0 || m >= M_Count ? 0 : m]; }
inline const char* TeamName(int t) { return t == 0 ? "Террористы" : "Спецназ"; }
struct Flag { vec3 pos{0.0f}, home{0.0f}; int carrier = -1; bool atHome = true; float dropT = 0.0f; ecs::Entity pole = 0, cloth = 0; };
enum class Role { Offline, Host, Client };

struct Player {
    bool active = false, bot = false, alive = false;
    std::string name;
    vec3 pos{0.0f}; float yaw = 0.0f, pitch = 0.0f;            // yaw/pitch в градусах (как scene::Camera)
    vec3 vel{0.0f};
    uint8_t anim = 0;                                           // 0 стоит, 1 идёт, 2 стреляет
    int hp = 100, kills = 0, deaths = 0;
    float deadT = -1.0f, crouchK = 1.0f, idleT = 0.0f; bool wasAlive = true;
    // рэгдолл (физика упавшего тела) и реакция на попадание
    vec3 ragPos{0.0f}, ragVel{0.0f}, ragAxis{1.0f, 0.0f, 0.0f}, hitDir{0.0f}; float ragTilt = 0.0f, ragSpin = 0.0f, hitForce = 0.0f; bool ragOn = false; int shownHp = 100; float flinchT = 0.0f;      // «рэгдолл»: время после смерти, плавное приседание
    uint8_t spawnSeq = 0, ackSeq = 0;
    // хост
    net::Addr addr; float lastSeen = 0.0f, lastShot = 0.0f, respawnT = 0.0f;
    // боты
    float thinkT = 0.0f, fireCd = 0.0f, strafe = 0.0f, stuckT = 0.0f; vec3 goal{0.0f}, lastPos{0.0f}; int enemy = -1;
    // отображение
    ecs::Entity ent = 0, gun = 0; vec3 shownPos{0.0f}; float shownYaw = 0.0f; float shotT = 0.0f; float walkPhase = 0.0f;
    float blind = 0.0f; int prevHp = 100; int shownAnim = -1; int weapon = W_Pistol; int team = 0; bool use = false; float usePr = 0.0f, detour = 0.0f;
};

struct Pickup { int w = 0; int type = 0; vec3 pos{0.0f}; ecs::Entity e = 0; float life = 0.0f, phase = 0.0f; };   // 0 — патроны, 1 — аптечка
struct Gren { vec3 pos{0.0f}, vel{0.0f}; int type = 0, owner = 0; float fuse = 2.0f; ecs::Entity e = 0; };
struct Fx { ecs::Entity e = 0; float life = 0.0f; };
struct FeedLine { std::string text; float t = 0.0f; };
struct LanHost { net::Addr addr; std::string name; int players = 0, max = 0; bool locked = false; float seen = 0.0f; };
struct UiBtn { vec4 r{0.0f}; std::string label; int id = 0; bool hover = false; bool enabled = true; };

class GameSystem : public ecs::System {
public:
    GameSystem() { priority = 8; renderPriority = 150; }
    const char* Name() const override { return "ShooterGame"; }
    void Init(ecs::World& w) override;
    void Update(ecs::World& w, float dt) override;
    void Shutdown(ecs::World& w) override;
    void Draw(ui::Renderer& r);                     // HUD и меню (вызывается из UISystem overlay)
    void SetConfigPath(const std::string& p) { cfgPath_ = p; }
    void SetFonts(ui::TtfFont* small, ui::TtfFont* big) { fs_ = small; fb_ = big; }

private:
    // --- запуск/остановка режимов ---
    void StartOffline(); void StartHost(); void StartClient(const net::Addr& a); void StopGame(const std::string& notice = "");
    void ResetMatch(); void AddBots(int n);
    void Notice(const std::string& t) { notice_ = t; screen_ = Screen::Notice; }
    // --- игровая логика ---
    void ReadControls(float dt);
    void LocalUpdate(float dt);
    void FireLocal(); void SelectSlot(int s); void UseMedkit(); void RefillAll();
    int& Ammo() { return mags_[curW_]; }
    int ScoreMul(int base) const;                 // очки: сложность × лимит времени × число ботов
    void TimeUp();
    void LoadWeaponModels(); void PlayAt(int snd, const vec3& pos, float vol, float pitch); void PlayShotSound(int weapon, const vec3& pos, bool local);
    int ModelIndex(int w) const { return Wpn(w).model; }
    struct WM { std::vector<ecs::Entity> e; } wm_[kModelCount];
    bool Usable(int w) const { return Wpn(w).melee || mags_[w] + resv_[w] > 0; }     // нож — бесконечный; остальное — пока есть патроны
    void SwapWeapon(int dir); void AutoSwitchEmpty();
    std::string serverName_, password_, joinPass_; int maxPlayers_ = 8;     // параметры сервера
    int HumanCount() const { int c = 0; for (auto& p : pl_) if (p.active && !p.bot) ++c; return c; }
    int killId_ = 0; void FocusField(int f); float kbT_ = 0.0f; int kbLay_ = 0; bool kbShift_ = false, kbBack_ = false, kbEnter_ = false; std::string kbPending_; void AddScreenKeyboard();
    bool dedicated_ = false, setupDedicated_ = false; float uptime_ = 0.0f; void StartDedicated(); void ApplyServerEnv();
    std::string relayText_; bool relayOn_ = false; void StartClientRelay(const net::Addr& relay, const std::string& code);
    int RollBanana(int w); void ResetProgress(); float resetArm_ = 0.0f;
    bool TouchVisible(int i) const;
    int UseContext() const;                       // 0 — нет, 1 — можно заложить бомбу, 2 — можно обезвредить
    bool KDown(int code) const; bool KPressed(int code) const; static std::string KeyName(int code);
    vec2 TPos(int i) const; float TRad(int i) const; void ResetTouchLayout(); void LoadKeys(); void SaveKeys();
    int skin_[W_Count] = {}; int keys_[A_COUNT]; int tab_ = 0; int rebind_ = -1; float rebindT_ = 0.0f;
    struct TLay { vec2 p{0.0f}; float s = 1.0f; } tl_[T_COUNT]; int editSel_ = 0, editDrag_ = -1;
    bool wmFlip_ = true; Audio audio_; int sndAK_ = -1, sndGun_ = -1, sndStep_ = -1; float stepT_ = 0.0f, botStepT_[kMaxPlayers] = {};
    void AwardKill(bool head); void SaveProgress(); void LoadProgress();
    void DropPickup(const vec3& p, int type, float life, int wpn = 0); void UpdatePickups(float dt); void ClearPickups();
    void BuyNext(int slot); void CycleLoadout(int slot);
    bool Owns(int w) const { return (owned_ >> w) & 1; }
    void HostUpdate(float dt);
    std::vector<Gren> gren_; float flash_ = 0.0f;
    void ThrowGrenade(int owner, const vec3& pos, const vec3& vel, int type); void UpdateGrenades(float dt); void ExplodeGrenade(const Gren& g); void HostHurt(int shooter, int victim, int dmg, const vec3& dir);
    void BotThink(int id, float dt);
    void HostShot(int shooter, const vec3& o, const vec3& end, int hitId, bool head, int weapon = W_Pistol, bool cont = false);
    void Respawn(int id);
    // --- режимы (Modes.cpp) ---
    void ModeInit(); void ModeUpdate(float dt); void ModeSend(); void ModeRecv(net::Reader& r);
    void AssignTeam(int id); bool Enemy(int a, int b) const { return mode_ == M_Classic || pl_[size_t(a)].team != pl_[size_t(b)].team; }
    void StartRound(); void EndRound(int winTeam, const char* why); void EndMatch(int winTeam); void Banner(const std::string& t, bool net = true);
    void BuildObjectives(); void ClearObjectives(); void UpdateObjectiveVisuals(float dt); void RebuildMap(); void DrawModeHud(ui::Renderer& r);
    void BotObjective(int id, Player& b);
    int  TeamCount(int t) const { int n = 0; for (auto& p : pl_) if (p.active && p.team == t) ++n; return n; }
    int  AliveCount(int t) const { int n = 0; for (auto& p : pl_) if (p.active && p.alive && p.team == t) ++n; return n; }
    int  FreeSlot() const;
    void PlaceCamera();
    // --- сеть ---
    void NetPoll(float dt); void HandlePacket(const uint8_t* d, int n, const net::Addr& from);
    void SendSnapshot(); void SendState(); void SendTo(const net::Addr& a, const net::Writer& w);
    void HostBroadcast(const net::Writer& w, int exceptId = -1);
    void Feed(const std::string& s);
    // --- графика ---
    void BuildWorld(); void EnsureEntity(int id); void RemoveEntity(int id); void UpdateVisuals(float dt);
    void SpawnTracer(const vec3& a, const vec3& b, bool flash, bool beam = true);
    void ClearFx();
    // --- интерфейс ---
    void BuildMenu(); void UiUpdate(float dt); void AddBtn(float x, float y, float w, float h, const char* label, int id, bool enabled = true);
    void DrawHud(ui::Renderer& r); void DrawMenu(ui::Renderer& r); void DrawTouch(ui::Renderer& r);
    void Text(ui::Renderer& r, ui::TtfFont* f, vec2 p, const std::string& s, const vec4& c, bool centerX = false, bool shadow = true);
    bool Project(const vec3& p, vec2& out) const;
    void Click(int id);
    // --- настройки ---
    float CharScale() const { static const float k[] = {1.0f, 0.1f, 0.01f, 0.5f}; return k[set_.charScale]; }
    void LoadSettings(); void SaveSettings(); void ApplySettings(); void CycleSetting(int id, int dir);
    struct Settings {
        int quality = 2;          // 0 низкое, 1 среднее, 2 высокое, 3 ультра
        int shadows = 2;          // 0 выкл, 1 средние, 2 высокие
        int aa = 1;               // 0 выкл, 1 FXAA, 2 TAA
        bool bloom = true;
        int fov = 75;             // 60..110
        int sens = 5;             // 1..10
        int uiScale = 1;          // 0 мелкий, 1 обычный, 2 крупный
        bool showFps = false;
        int touch = 0;            // 0 авто, 1 вкл, 2 выкл
        int volume = 6, stepVol = 5, invertY = 0, btnSize = 2, btnAlpha = 2, stickSize = 1, leftHand = 0; int difficulty = 2; int charScale = 2;
        int mapDetail = 2; int rt = 0, rtShadows = 1, rtAO = 1, rtRefl = 1, rtSamples = 1;   // трассировка лучей (если устройство умеет)
              // 0 ультралёгкая, 1 лёгкая, 2 средняя, 3 сложная, 4 сложная + X-Ray
    } set_;
    pengine::Config* cfg_ = nullptr; engine::RenderSystem* rs_ = nullptr; engine::ShaderSystem* sh_ = nullptr; Screen settingsBack_ = Screen::Menu; bool touchAuto_ = false, staticModel_ = false; float staticScale_ = 1.0f, staticFoot_ = 0.0f; std::string cfgPath_;

    ecs::World* w_ = nullptr; engine::AssetSystem* assets_ = nullptr; Window* win_ = nullptr; scene::Camera* cam_ = nullptr;
    Map map_;
    // режим игры
    int mode_ = M_Classic, mapId_ = 0, myTeam_ = 1; int teamScore_[2] = {0, 0}; float holdAcc_[2] = {0, 0}; int holdOwner_ = -1; float holdProg_ = 0.0f;
    Flag flags_[2]; bool bombPlanted_ = false, bombDefused_ = false; vec3 bombPos_{0.0f}; float bombT_ = 0.0f, roundT_ = 0.0f, roundEndT_ = 0.0f, winT_ = 0.0f, modeSendT_ = 0.0f; int roundOver_ = 0, bombSite_ = 0;
    int timeLimit_ = 0; float matchT_ = 0.0f; std::string banner_; float bannerT_ = 0.0f; uint16_t textSeq_ = 0; ecs::Entity objEnt_[8] = {}; bool setupHost_ = false; int matchW_[3] = {W_Knife, W_Pistol, W_AK47};
    ui::TtfFont *fs_ = nullptr, *fb_ = nullptr;
    vec2 screen_px_{1280.0f, 720.0f}; float u_ = 1.0f;

    Screen screen_ = Screen::Menu; Role role_ = Role::Offline; std::string notice_;
    std::vector<Player> pl_ = std::vector<Player>(kMaxPlayers);
    int me_ = 0; float now_ = 0.0f;
    // локальный игрок
    int mags_[W_Count] = {}, resv_[W_Count] = {}; int loadout_[3] = {W_Knife, W_Pistol, W_AK47}, curSlot_ = 2, curW_ = W_AK47, lastSlot_ = 1, medkits_ = 0;
    uint32_t owned_ = 0; int coins_ = 0, best_ = 0, score_ = 0, top_[5] = {}; bool aim_ = false, crouch_ = false, prevFire_ = false; float eyeCur_ = kEye;
    std::string loadMsg_; std::vector<Pickup> pickups_; float pickupT_ = 30.0f; float reload_ = 0.0f, fireCd_ = 0.0f, recoil_ = 0.0f, hitMark_ = 0.0f, hurt_ = 0.0f, bob_ = 0.0f, kickPitch_ = 0.0f;
    bool onGround_ = true; uint8_t mySpawnSeq_ = 0; bool god_ = false;
    // ввод
    struct Ctl { vec2 move{0.0f}; vec2 look{0.0f}; bool use = false, fire = false, jump = false, reload = false, sprint = false, board = false, crouch = false, aim = false, swap = false, heal = false; int slot = 0; float wheel = 0; } ctl_;
    bool touch_ = false;
    int tapId_ = -1; bool crouchLatch_ = false, aimLatch_ = false, useLatch_ = false;
    int stickId_ = -1, lookId_ = -1, fireId_ = -1, jumpId_ = -1, reloadId_ = -1, sprintId_ = -1; vec2 stickO_{0.0f}, stickP_{0.0f};
    bool sprintLatch_ = false; bool boardTap_ = false, pauseTap_ = false; vec2 lookLast_{0.0f};
    float sens_ = 0.11f;
    // сеть
    net::Socket sock_; net::Addr hostAddr_; float snapT_ = 0.0f, stateT_ = 0.0f, lastRecv_ = 0.0f, joinT_ = 0.0f, joinFor_ = 0.0f; uint32_t tick_ = 0;
    std::string myName_ = "Игрок"; std::string ipText_ = "192.168.0.2"; int focus_ = 0; int botCount_ = 3;
    std::vector<LanHost> lan_; float discoverT_ = 0.0f; uint16_t eventSeq_ = 0; std::deque<uint16_t> seenEvents_;
    int pktIn_ = 0, pktOut_ = 0;
    // интерфейс
    std::vector<UiBtn> btns_; std::deque<FeedLine> feed_; float toastT_ = 0.0f; std::string toast_;
    bool showDebug_ = false; bool boardHeld_ = false;
    // графика
    std::vector<Fx> fx_; ecs::Entity gunView_ = 0, gunView2_ = 0; int clipWalk_ = -1, clipFire_ = -1, handBone_ = -1; bool modelOk_ = false;
    std::vector<ecs::Entity> mapEnts_; std::vector<ecs::Entity> gunParts_;
    float fpsAcc_ = 0.0f; int fpsN_ = 0; int fps_ = 0;
};

} // namespace shooter
