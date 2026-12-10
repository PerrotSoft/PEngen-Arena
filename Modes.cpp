// Режимы игры: захват точки, захват флага (CTF), контр-террор (бомба). Логика на хосте/в одиночной игре, клиенты получают состояние пакетом 11.
#include "Game.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include "core/Log.h"
#include "engine/PeObjects.h"

using namespace engine;
namespace shooter {

static float R01() { return float(std::rand()) / float(RAND_MAX); }
static void MatM(ecs::World& w, ecs::Entity e) { if (auto* po = w.Reg().Get<PEObject>(e)) po->hasMaterial = true; }
static vec3 TeamCol(int t) { return t == 0 ? vec3(0.95f, 0.45f, 0.25f) : vec3(0.3f, 0.55f, 1.0f); }

ecs::Entity MakeBox(ecs::World& w, const char* name, const vec3& pos, const vec3& scale, const vec3& col, const vec3& emis = vec3(0.0f)) {
    ecs::Entity e = SpawnObject(w, "primitive:cube", name, pos); MatM(w, e);
    if (auto* t = w.Reg().Get<Transform>(e)) t->scale = scale;
    if (auto* mr = w.Reg().Get<MeshRenderer>(e)) { mr->color = vec4(col, 1.0f); mr->emissive = emis; mr->castShadow = false; mr->roughness = 0.6f; }
    return e;
}

void GameSystem::Banner(const std::string& t, bool net) {
    banner_ = t; bannerT_ = 4.0f;
    if (net && role_ == Role::Host) { net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(7); wr.U8(2); wr.U16(textSeq_++); wr.Str(t, 56); HostBroadcast(wr); HostBroadcast(wr); }
}

void GameSystem::AssignTeam(int id) {
    int c[2] = {0, 0}; for (int i = 0; i < kMaxPlayers; ++i) if (i != id && pl_[size_t(i)].active) ++c[pl_[size_t(i)].team & 1];
    pl_[size_t(id)].team = c[0] <= c[1] ? 0 : 1;
}

void GameSystem::ClearObjectives() {
    if (!w_) return;
    for (auto& e : objEnt_) { if (e) w_->Reg().Destroy(e); e = 0; }
    for (auto& f : flags_) { if (f.pole) w_->Reg().Destroy(f.pole); if (f.cloth) w_->Reg().Destroy(f.cloth); f.pole = f.cloth = 0; }
}

void GameSystem::BuildObjectives() {
    ClearObjectives();
    flags_[0].home = map_.baseT + vec3(0, 0, -1.5f); flags_[1].home = map_.baseCT + vec3(0, 0, 1.5f);
    for (auto& f : flags_) { f.pos = f.home; f.carrier = -1; f.atHome = true; }
    if (mode_ == M_Hold) {
        objEnt_[0] = MakeBox(*w_, "Точка", map_.mid + vec3(0, 0.04f, 0), vec3(9.0f, 0.08f, 9.0f), vec3(0.9f), vec3(0.3f));
        objEnt_[1] = MakeBox(*w_, "Столб", map_.mid + vec3(0, 1.6f, 0), vec3(0.25f, 3.2f, 0.25f), vec3(0.9f), vec3(1.0f));
    } else if (mode_ == M_CTF) {
        for (int t = 0; t < 2; ++t) {
            flags_[t].pole = MakeBox(*w_, "Древко", flags_[t].pos + vec3(0, 1.5f, 0), vec3(0.1f, 3.0f, 0.1f), vec3(0.8f));
            flags_[t].cloth = MakeBox(*w_, "Флаг", flags_[t].pos + vec3(0.45f, 2.5f, 0), vec3(0.9f, 0.55f, 0.04f), TeamCol(t), TeamCol(t) * 1.2f);
            objEnt_[t] = MakeBox(*w_, "База", flags_[t].home + vec3(0, 0.03f, 0), vec3(4.0f, 0.06f, 4.0f), TeamCol(t) * 0.7f, TeamCol(t) * 0.3f);
        }
    } else if (mode_ == M_Bomb) {
        objEnt_[0] = MakeBox(*w_, "Плейс A", map_.siteA + vec3(0, 0.04f, 0), vec3(7.0f, 0.08f, 7.0f), vec3(1.0f, 0.85f, 0.2f), vec3(0.5f, 0.4f, 0.05f));
        objEnt_[1] = MakeBox(*w_, "Плейс B", map_.siteB + vec3(0, 0.04f, 0), vec3(7.0f, 0.08f, 7.0f), vec3(1.0f, 0.85f, 0.2f), vec3(0.5f, 0.4f, 0.05f));
    }
}

void GameSystem::UpdateObjectiveVisuals(float) {
    auto& reg = w_->Reg();
    auto setCol = [&](ecs::Entity e, vec3 c, vec3 em) { if (!e) return; if (auto* mr = reg.Get<MeshRenderer>(e)) { mr->color = vec4(c, 1); mr->emissive = em; } };
    if (mode_ == M_Hold && objEnt_[0]) {
        vec3 c = holdOwner_ < 0 ? vec3(0.9f) : TeamCol(holdOwner_);
        float pulse = 0.5f + 0.5f * std::sin(now_ * 4.0f);
        setCol(objEnt_[0], c, c * (0.25f + 0.2f * pulse)); setCol(objEnt_[1], c, c * 1.2f);
    }
    if (mode_ == M_CTF) for (int t = 0; t < 2; ++t) {
        Flag& f = flags_[t];
        if (f.carrier >= 0 && f.carrier < kMaxPlayers && pl_[size_t(f.carrier)].active) f.pos = pl_[size_t(f.carrier)].shownPos + vec3(0, 0.1f, 0);
        if (auto* tr = reg.Get<Transform>(f.pole)) tr->position = f.pos + vec3(0, 1.5f, 0);
        if (auto* tr = reg.Get<Transform>(f.cloth)) tr->position = f.pos + vec3(0.45f, 2.5f, 0);
    }
    if (mode_ == M_Bomb) {
        if (bombPlanted_ && !objEnt_[2]) objEnt_[2] = MakeBox(*w_, "Бомба", bombPos_ + vec3(0, 0.15f, 0), vec3(0.5f, 0.3f, 0.35f), vec3(0.1f), vec3(0.0f));
        if (!bombPlanted_ && objEnt_[2]) { reg.Destroy(objEnt_[2]); objEnt_[2] = 0; }
        if (objEnt_[2]) { bool on = std::fmod(now_ * (bombT_ < 10 ? 4.0f : 1.6f), 1.0f) < 0.3f; setCol(objEnt_[2], vec3(0.1f), on ? vec3(8, 0.2f, 0.1f) : vec3(0.0f)); if (auto* tr = reg.Get<Transform>(objEnt_[2])) tr->position = bombPos_ + vec3(0, 0.15f, 0); }
    }
}

void GameSystem::ModeInit() {
    teamScore_[0] = teamScore_[1] = 0; holdAcc_[0] = holdAcc_[1] = 0; holdOwner_ = -1; holdProg_ = 0; roundOver_ = 0; winT_ = 0; bombPlanted_ = false; bannerT_ = 0;
    BuildObjectives();
    if (mode_ == M_Bomb) StartRound();
    else if (mode_ != M_Classic) Banner(std::string(ModeName(mode_)) + ": ваша команда — " + TeamName(pl_[size_t(std::max(me_, 0))].team), false);
}

void GameSystem::StartRound() {
    roundOver_ = 0; bombPlanted_ = false; bombDefused_ = false; roundT_ = 100.0f; bombSite_ = std::rand() % 2;
    for (int i = 0; i < kMaxPlayers; ++i) if (pl_[size_t(i)].active) { Respawn(i); pl_[size_t(i)].usePr = 0; pl_[size_t(i)].use = false; pl_[size_t(i)].detour = 0; }
    Banner("Раунд! Террористы закладывают бомбу (E), спецназ защищает плейсы");
}

void GameSystem::EndRound(int win, const char* why) {
    if (roundOver_) return;
    roundOver_ = 1; roundEndT_ = 4.0f; teamScore_[win]++;
    Banner(std::string(TeamName(win)) + " выиграли раунд: " + why);
    if (me_ >= 0 && pl_[size_t(me_)].team == win) { int pts = ScoreMul(30); score_ += pts; coins_ += pts / 5; if (score_ > best_) best_ = score_; SaveProgress(); }
    if (teamScore_[win] >= 6) EndMatch(win);
}

void GameSystem::EndMatch(int win) {
    winT_ = 7.0f; roundOver_ = 1; roundEndT_ = 99.0f;
    Banner(std::string("МАТЧ ОКОНЧЕН: победа — ") + TeamName(win) + "!");
    if (me_ >= 0 && pl_[size_t(me_)].team == win) { int pts = ScoreMul(100); score_ += pts; coins_ += pts / 4; if (score_ > best_) best_ = score_; SaveProgress(); }
}

void GameSystem::ModeUpdate(float dt) {
    if (mode_ == M_Classic) return;
    if (winT_ > 0) {
        winT_ -= dt;
        if (winT_ <= 0) {                                              // новый матч
            teamScore_[0] = teamScore_[1] = 0; holdAcc_[0] = holdAcc_[1] = 0; holdOwner_ = -1; holdProg_ = 0;
            for (auto& f : flags_) { f.pos = f.home; f.carrier = -1; f.atHome = true; }
            if (mode_ == M_Bomb) StartRound(); else for (int i = 0; i < kMaxPlayers; ++i) if (pl_[size_t(i)].active) Respawn(i);
        }
        return;
    }
    if (mode_ == M_Hold) {
        int cnt[2] = {0, 0};
        for (auto& p : pl_) if (p.active && p.alive && glm::length(vec2(p.pos.x - map_.mid.x, p.pos.z - map_.mid.z)) < 4.5f && std::fabs(p.pos.y - map_.mid.y) < 2.0f) ++cnt[p.team & 1];
        for (int t = 0; t < 2; ++t) if (cnt[t] > 0 && cnt[1 - t] == 0 && holdOwner_ != t) { holdProg_ += dt / 3.0f; if (holdProg_ >= 1.0f) { holdOwner_ = t; holdProg_ = 0; Banner(std::string(TeamName(t)) + " захватили точку"); } }
        if (holdOwner_ >= 0) { holdAcc_[holdOwner_] += dt; while (holdAcc_[holdOwner_] >= 1.0f) { holdAcc_[holdOwner_] -= 1.0f; ++teamScore_[holdOwner_]; } if (teamScore_[holdOwner_] >= 100) EndMatch(holdOwner_); }
    } else if (mode_ == M_CTF) {
        for (int t = 0; t < 2; ++t) {
            Flag& f = flags_[t];
            if (f.carrier >= 0 && (!pl_[size_t(f.carrier)].active || !pl_[size_t(f.carrier)].alive)) { f.pos = pl_[size_t(f.carrier)].pos; f.carrier = -1; f.atHome = false; f.dropT = 0; Banner(std::string("Флаг команды «") + TeamName(t) + "» потерян"); }
            if (f.carrier < 0 && !f.atHome) { f.dropT += dt; if (f.dropT > 20.0f) { f.pos = f.home; f.atHome = true; } }
            if (f.carrier >= 0) f.pos = pl_[size_t(f.carrier)].pos;
        }
        for (int i = 0; i < kMaxPlayers; ++i) {
            Player& p = pl_[size_t(i)]; if (!p.active || !p.alive) continue;
            const int own = p.team & 1, en = 1 - own;
            Flag& ef = flags_[en]; Flag& of = flags_[own];
            if (ef.carrier < 0 && glm::length(vec2(p.pos.x - ef.pos.x, p.pos.z - ef.pos.z)) < 1.6f && std::fabs(p.pos.y - ef.pos.y) < 2.0f) { ef.carrier = i; ef.atHome = false; Banner(p.name + " несёт флаг!"); }
            if (of.carrier < 0 && !of.atHome && glm::length(vec2(p.pos.x - of.pos.x, p.pos.z - of.pos.z)) < 1.6f) { of.pos = of.home; of.atHome = true; Banner(p.name + " вернул свой флаг"); }
            if (ef.carrier == i && of.atHome && glm::length(vec2(p.pos.x - of.home.x, p.pos.z - of.home.z)) < 2.5f) {
                ++teamScore_[own]; ef.carrier = -1; ef.atHome = true; ef.pos = ef.home;
                Banner(p.name + " принёс флаг! Счёт " + std::to_string(teamScore_[0]) + " : " + std::to_string(teamScore_[1]));
                if (i == me_) { int pts = ScoreMul(50); score_ += pts; coins_ += pts / 4; if (score_ > best_) best_ = score_; SaveProgress(); }
                if (teamScore_[own] >= 3) EndMatch(own);
            }
        }
    } else if (mode_ == M_Bomb) {
        if (roundOver_) { roundEndT_ -= dt; if (roundEndT_ <= 0) StartRound(); return; }
        roundT_ -= dt;
        for (int i = 0; i < kMaxPlayers; ++i) {
            Player& p = pl_[size_t(i)]; if (!p.active || !p.alive) continue;
            bool progress = false;
            if (p.use && glm::length(vec2(p.vel.x, p.vel.z)) < 1.2f) {
                if (p.team == 0 && !bombPlanted_) {
                    bool inSite = glm::length(vec2(p.pos.x - map_.siteA.x, p.pos.z - map_.siteA.z)) < 4.0f || glm::length(vec2(p.pos.x - map_.siteB.x, p.pos.z - map_.siteB.z)) < 4.0f;
                    if (inSite) { progress = true; p.usePr += dt; if (p.usePr >= 3.0f) { bombPlanted_ = true; bombPos_ = p.pos; bombT_ = 35.0f; p.usePr = 0; Banner("БОМБА ЗАЛОЖЕНА! Спецназ — обезвредьте за 35 секунд (E)");
                        if (i == me_) { int pp = ScoreMul(20); score_ += pp; coins_ += pp / 5; SaveProgress(); } } }
                } else if (p.team == 1 && bombPlanted_ && glm::length(vec2(p.pos.x - bombPos_.x, p.pos.z - bombPos_.z)) < 2.0f) {
                    progress = true; p.usePr += dt; if (p.usePr >= 5.0f) { p.usePr = 0; bombDefused_ = true; bombPlanted_ = false; EndRound(1, "бомба обезврежена"); return; }
                }
            }
            if (!progress) p.usePr = 0;
        }
        if (bombPlanted_) { bombT_ -= dt; if (bombT_ <= 0) { bombPlanted_ = false; EndRound(0, "бомба взорвалась"); return; } }
        else if (roundT_ <= 0) { EndRound(1, "время вышло"); return; }
        const int tc = TeamCount(0), cc = TeamCount(1);
        if (cc > 0 && AliveCount(1) == 0) EndRound(0, "спецназ уничтожен");
        else if (tc > 0 && AliveCount(0) == 0 && !bombPlanted_) EndRound(1, "террористы уничтожены");
    }
}

void GameSystem::ModeSend() {
    net::Writer wr; wr.U8('P'); wr.U8('5'); wr.U8(11);
    wr.U8(uint8_t(mode_)); wr.U8(uint8_t((bombPlanted_ ? 1 : 0) | (roundOver_ ? 2 : 0))); wr.U8(holdOwner_ < 0 ? 255 : uint8_t(holdOwner_)); wr.U8(uint8_t(glm::clamp(holdProg_, 0.0f, 1.0f) * 100));
    wr.U16(uint16_t(teamScore_[0])); wr.U16(uint16_t(teamScore_[1])); wr.F32(roundT_); wr.F32(bombT_);
    for (int k = 0; k < 3; ++k) wr.F32(bombPos_[k]);
    for (auto& f : flags_) { wr.U8(f.carrier < 0 ? 255 : uint8_t(f.carrier)); wr.U8(f.atHome ? 1 : 0); for (int k = 0; k < 3; ++k) wr.F32(f.pos[k]); }
    HostBroadcast(wr);
}

void GameSystem::ModeRecv(net::Reader& r) {
    int md = r.U8(), fl = r.U8(), ho = r.U8(), hp = r.U8(); int s0 = r.U16(), s1 = r.U16(); float rt = r.F32(), bt = r.F32(); vec3 bp; for (int k = 0; k < 3; ++k) bp[k] = r.F32();
    Flag nf[2]; for (auto& f : nf) { int c = r.U8(); f.carrier = c == 255 ? -1 : c; f.atHome = r.U8() != 0; for (int k = 0; k < 3; ++k) f.pos[k] = r.F32(); }
    if (!r.ok || md >= M_Count) return;
    if (md != mode_) { mode_ = md; BuildObjectives(); }
    bombPlanted_ = (fl & 1) != 0; roundOver_ = (fl & 2) ? 1 : 0; holdOwner_ = ho == 255 ? -1 : ho; holdProg_ = hp / 100.0f; teamScore_[0] = s0; teamScore_[1] = s1; roundT_ = rt; bombT_ = bt; bombPos_ = bp;
    for (int t = 0; t < 2; ++t) { flags_[t].carrier = nf[t].carrier; flags_[t].atHome = nf[t].atHome; flags_[t].pos = nf[t].pos; }
}

void GameSystem::BotObjective(int id, Player& b) {
    const vec3 here = b.pos;
    if (mode_ == M_Hold) { b.goal = map_.mid + vec3((R01() - 0.5f) * 4.0f, 0, (R01() - 0.5f) * 4.0f); return; }
    if (mode_ == M_CTF) {
        Flag& ef = flags_[1 - (b.team & 1)]; Flag& of = flags_[b.team & 1];
        if (ef.carrier == id) b.goal = of.home;
        else if (!of.atHome && of.carrier < 0) b.goal = of.pos;
        else if (id % 3 == 0) b.goal = of.home + vec3((R01() - 0.5f) * 8.0f, 0, (R01() - 0.5f) * 8.0f);          // защитники
        else if (ef.carrier < 0) b.goal = ef.pos;
        else if (ef.carrier >= 0 && ef.carrier < kMaxPlayers) b.goal = pl_[size_t(ef.carrier)].pos;
        return;
    }
    if (mode_ == M_Bomb) {
        const vec3 site = bombSite_ == 0 ? map_.siteA : map_.siteB;
        if (b.team == 0) {
            if (!bombPlanted_) { b.goal = site + vec3((R01() - 0.5f) * 2.0f, 0, (R01() - 0.5f) * 2.0f); if (glm::length(vec2(here.x - site.x, here.z - site.z)) < 3.0f) { b.use = true; b.goal = here; } }
            else b.goal = bombPos_ + vec3((R01() - 0.5f) * 8.0f, 0, (R01() - 0.5f) * 8.0f);
        } else {
            if (bombPlanted_) { b.goal = bombPos_; if (glm::length(vec2(here.x - bombPos_.x, here.z - bombPos_.z)) < 1.6f) { b.use = true; b.goal = here; } }
            else b.goal = (id % 2 == 0 ? map_.siteA : map_.siteB) + vec3((R01() - 0.5f) * 8.0f, 0, (R01() - 0.5f) * 8.0f);
        }
    }
}

// ----------------------------------------------------------------- интерфейс режима
void GameSystem::DrawModeHud(ui::Renderer& r) {
    if (mode_ == M_Classic) return;
    const float W = screen_px_.x, H = screen_px_.y, u = u_;
    char buf[160];
    r.FillRect({W * 0.5f - 190 * u, 34 * u, 380 * u, 34 * u}, vec4(0, 0, 0, 0.5f));
    r.FillRect({W * 0.5f - 190 * u, 34 * u, 6 * u, 34 * u}, vec4(TeamCol(0), 1)); r.FillRect({W * 0.5f + 184 * u, 34 * u, 6 * u, 34 * u}, vec4(TeamCol(1), 1));
    std::snprintf(buf, sizeof buf, "Т  %d  :  %d  КТ", teamScore_[0], teamScore_[1]);
    Text(r, fs_, vec2(W * 0.5f, 37 * u), buf, vec4(1), true);
    std::string hint;
    const Player& me = pl_[size_t(std::max(me_, 0))];
    if (mode_ == M_Hold) hint = "Удерживайте точку в центре (до 100 очков)";
    else if (mode_ == M_CTF) hint = "Украдите флаг врага и принесите на свою базу (до 3)";
    else { std::snprintf(buf, sizeof buf, "Раунд %d:%02d  ", int(std::max(roundT_, 0.0f)) / 60, int(std::max(roundT_, 0.0f)) % 60); hint = buf; hint += bombPlanted_ ? "БОМБА ЗАЛОЖЕНА: " + std::to_string(int(bombT_)) + " с" : (me.team == 0 ? "Заложите бомбу на A или B (держите E)" : "Защищайте плейсы A и B"); }
    Text(r, fs_, vec2(W * 0.5f, 72 * u), hint, vec4(1, 0.95f, 0.7f, 1), true);
    Text(r, fs_, vec2(W * 0.5f, 100 * u), std::string("Ваша команда: ") + TeamName(me.team), vec4(TeamCol(me.team), 1), true);
    if (mode_ == M_Hold && holdProg_ > 0) { r.FillRect({W * 0.5f - 100 * u, 130 * u, 200 * u, 8 * u}, vec4(0, 0, 0, 0.5f)); r.FillRect({W * 0.5f - 100 * u, 130 * u, 200 * u * holdProg_, 8 * u}, vec4(1, 1, 1, 0.9f)); }
    // метки на карте
    auto mark = [&](const vec3& p, const std::string& t, const vec4& c) { vec2 sp; if (Project(p, sp)) Text(r, fs_, sp, t, c, true); };
    if (mode_ == M_Hold) mark(map_.mid + vec3(0, 3.6f, 0), "ТОЧКА", vec4(1));
    if (mode_ == M_CTF) for (int t = 0; t < 2; ++t) mark(flags_[t].pos + vec3(0, 3.6f, 0), std::string("Флаг ") + (t == 0 ? "Т" : "КТ"), vec4(TeamCol(t), 1));
    if (mode_ == M_Bomb) { mark(map_.siteA + vec3(0, 3.0f, 0), "A", vec4(1, 0.9f, 0.3f, 1)); mark(map_.siteB + vec3(0, 3.0f, 0), "B", vec4(1, 0.9f, 0.3f, 1)); if (bombPlanted_) mark(bombPos_ + vec3(0, 1.2f, 0), "БОМБА", vec4(1, 0.3f, 0.2f, 1)); }
    // индикатор E
    if (mode_ == M_Bomb && me.alive && !roundOver_) {
        bool nearSite = glm::length(vec2(me.pos.x - map_.siteA.x, me.pos.z - map_.siteA.z)) < 4.0f || glm::length(vec2(me.pos.x - map_.siteB.x, me.pos.z - map_.siteB.z)) < 4.0f;
        bool nearBomb = bombPlanted_ && glm::length(vec2(me.pos.x - bombPos_.x, me.pos.z - bombPos_.z)) < 2.0f;
        (void)nearSite; (void)nearBomb;
        if (UseContext() != 0) {
            Text(r, fs_, vec2(W * 0.5f, H * 0.62f), std::string(touch_ ? "Держите кнопку E" : "Держите E") + (me.team == 0 ? ": заложить бомбу" : ": обезвредить бомбу"), vec4(1, 0.9f, 0.5f, 1), true);
            float need = me.team == 0 ? 3.0f : 5.0f; r.FillRect({W * 0.5f - 90 * u, H * 0.62f + 34 * u, 180 * u, 10 * u}, vec4(0, 0, 0, 0.5f)); r.FillRect({W * 0.5f - 90 * u, H * 0.62f + 34 * u, 180 * u * glm::clamp(me.usePr / need, 0.0f, 1.0f), 10 * u}, vec4(1, 0.8f, 0.2f, 0.95f));
        }
    }
    if (bannerT_ > 0) { r.FillRect({0, H * 0.22f, W, 44 * u}, vec4(0, 0, 0, 0.45f)); Text(r, fs_, vec2(W * 0.5f, H * 0.22f + 8 * u), banner_, vec4(1, 0.92f, 0.6f, std::min(1.0f, bannerT_)), true); }
}

int GameSystem::UseContext() const {
    if (mode_ != M_Bomb || me_ < 0 || roundOver_) return 0;
    const Player& me = pl_[size_t(me_)]; if (!me.alive) return 0;
    const bool nearSite = glm::length(vec2(me.pos.x - map_.siteA.x, me.pos.z - map_.siteA.z)) < 4.0f || glm::length(vec2(me.pos.x - map_.siteB.x, me.pos.z - map_.siteB.z)) < 4.0f;
    if (me.team == 0 && !bombPlanted_ && nearSite) return 1;
    if (me.team == 1 && bombPlanted_ && glm::length(vec2(me.pos.x - bombPos_.x, me.pos.z - bombPos_.z)) < 2.0f) {
        vec3 d = bombPos_ + vec3(0, 0.3f, 0) - cam_->position; float l = glm::length(d);
        if (l < 0.8f || glm::dot(d / l, cam_->Forward()) > 0.5f) return 2;           // обезвредить можно, глядя в сторону бомбы
    }
    return 0;
}

} // namespace shooter
