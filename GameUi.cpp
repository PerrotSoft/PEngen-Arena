#include "core/Log.h"
// Управление, меню и HUD игры.
#include "Game.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <GLFW/glfw3.h>
#include "engine/Components.h"

using namespace engine;
namespace shooter {
const char* ActionName(int a); const char* TouchName(int i);

static bool InCircle(vec2 p, vec2 c, float r) { return glm::length(p - c) <= r; }

// ============================================================ ввод ============================================================
void GameSystem::ReadControls(float dt) {
    Ctl c;
    if (!touch_ || win_->MouseDown(GLFW_MOUSE_BUTTON_LEFT) == false) {}
    // клавиатура и мышь
    if (!touch_) {
        c.move.y += KDown(keys_[A_FWD]) - KDown(keys_[A_BACK]); c.move.x += KDown(keys_[A_RIGHT]) - KDown(keys_[A_LEFT]);
        c.jump = KDown(keys_[A_JUMP]); c.sprint = KDown(keys_[A_SPRINT]);
        c.reload = KPressed(keys_[A_RELOAD]); c.fire = KDown(keys_[A_FIRE]);
        c.board = KDown(keys_[A_BOARD]);
        c.look = win_->MouseDelta(); if (set_.invertY) c.look.y = -c.look.y;
        c.crouch = KDown(keys_[A_CROUCH]);
        c.aim = KDown(keys_[A_AIM]);
        c.use = KDown(keys_[A_USE]); c.swap = KPressed(keys_[A_SWAP]); c.heal = KPressed(keys_[A_HEAL]);
        for (int s = 0; s < 3; ++s) if (KPressed(keys_[A_SLOT1 + s])) c.slot = s + 1;
        c.wheel = win_->ScrollDelta();
    }
    // геймпад
    const PadState& pad = win_->Pad();
    if (pad.connected) {
        c.move += vec2(pad.lx, -pad.ly);
        c.look += vec2(pad.rx, pad.ry) * 900.0f * dt;
        if (pad.rt > 0.4f) c.fire = true;
        if (pad.buttons & PAD_A) c.jump = true;
        if (win_->PadPressed(PAD_X)) c.reload = true;
        if (pad.buttons & (PAD_LS | PAD_LB)) c.sprint = true;
        if (pad.buttons & PAD_BACK) c.board = true;
        if (win_->PadPressed(PAD_START)) pauseTap_ = true;
    }
    // сенсорный экран: левый стик, зона взгляда справа, кнопки
    if (touch_) {
        const float W = screen_px_.x, H = screen_px_.y, u = u_;
        static const float stickR[] = {75.0f, 95.0f, 120.0f}; const float sr = stickR[set_.stickSize] * u;
        auto& ts = win_->Touches();
        auto find = [&](int id) -> const TouchPoint* { for (auto& t : ts) if (t.id == id) return &t; return nullptr; };
        if (stickId_ >= 0 && !find(stickId_)) stickId_ = -1;
        if (lookId_ >= 0 && !find(lookId_)) lookId_ = -1;
        if (fireId_ >= 0 && !find(fireId_)) fireId_ = -1;
        if (jumpId_ >= 0 && !find(jumpId_)) jumpId_ = -1;
        if (tapId_ >= 0 && !find(tapId_)) tapId_ = -1;
        if (useLatch_ && UseContext() == 0) useLatch_ = false;
        for (auto& t : ts) {
            win_->ClaimTouch(t.id);
            if (t.id == stickId_ || t.id == lookId_ || t.id == fireId_ || t.id == jumpId_ || t.id == reloadId_ || t.id == sprintId_ || t.id == tapId_) continue;
            auto hit = [&](int i) { return TouchVisible(i) && InCircle(t.pos, TPos(i), TRad(i)); };
            const float bx = W * 0.5f - 270 * u;
            if (hit(T_FIRE)) { fireId_ = t.id; }
            else if (hit(T_JUMP)) { jumpId_ = t.id; }
            else if (hit(T_RELOAD)) { reloadId_ = t.id; c.reload = true; }
            else if (hit(T_SPRINT)) { sprintId_ = t.id; sprintLatch_ = !sprintLatch_; }
            else if (hit(T_PAUSE)) { pauseTap_ = true; }
            else if (hit(T_BOARD)) { boardHeld_ = !boardHeld_; }
            else if (hit(T_CROUCH)) { tapId_ = t.id; crouchLatch_ = !crouchLatch_; }
            else if (hit(T_SWAP)) { tapId_ = t.id; c.swap = true; }
            else if (hit(T_HEAL)) { tapId_ = t.id; c.heal = true; }
            else if (hit(T_USE)) { tapId_ = t.id; useLatch_ = !useLatch_; }
            else if (hit(T_AIM)) { tapId_ = t.id; aimLatch_ = !aimLatch_; }
            else if (t.pos.y > H - 48 * u && t.pos.x > bx && t.pos.x < bx + 552 * u) { tapId_ = t.id; c.slot = int((t.pos.x - bx) / (184 * u)) + 1; }       // нажатие на панель оружия
            else if ((set_.leftHand ? t.pos.x > W * 0.55f : t.pos.x < W * 0.45f) && stickId_ < 0) { stickId_ = t.id; stickO_ = t.pos; stickP_ = t.pos; }
            else if (lookId_ < 0) { lookId_ = t.id; lookLast_ = t.pos; }
        }
        if (reloadId_ >= 0 && !find(reloadId_)) reloadId_ = -1;
        if (sprintId_ >= 0 && !find(sprintId_)) sprintId_ = -1;
        if (const TouchPoint* t = find(stickId_)) {
            stickP_ = t->pos; vec2 d = (stickP_ - stickO_) / sr;
            float l = glm::length(d); if (l > 1.0f) { d /= l; stickO_ = stickP_ - d * sr; }
            c.move = vec2(d.x, -d.y);
            if (l > 0.9f) c.sprint = true;
        }
        if (const TouchPoint* t = find(lookId_)) { c.look += (t->pos - lookLast_) * (2.2f / std::max(u, 0.5f)) * 0.6f * (set_.invertY ? vec2(1, -1) : vec2(1, 1)); lookLast_ = t->pos; }
        c.fire = c.fire || fireId_ >= 0; c.jump = c.jump || jumpId_ >= 0; c.sprint = c.sprint || sprintLatch_; c.board = c.board || boardHeld_; c.use = c.use || useLatch_; c.crouch = c.crouch || crouchLatch_; c.aim = c.aim || aimLatch_;
    }
    ctl_ = c;
    win_->TakeText();
}

// ============================================================ меню ============================================================
void GameSystem::AddBtn(float x, float y, float w, float h, const char* label, int id, bool enabled) {
    UiBtn b; b.r = vec4(x, y, w, h); b.label = label; b.id = id; b.enabled = enabled; btns_.push_back(b);
}

void GameSystem::BuildMenu() {
    btns_.clear();
    const float W = screen_px_.x, H = screen_px_.y, u = u_;
    const float bw = 520 * u, bh = 62 * u, gap = 14 * u, x = (W - bw) * 0.5f;
    float y = H * 0.30f;
    if (screen_ == Screen::Menu) {
        y = H * 0.19f;
        AddBtn(x, y, bw, bh, "Играть против ботов", 1); y += bh + gap;
        AddBtn(x, y, bw, bh, "Создать сетевую игру (вы - хост)", 2); y += bh + gap;
        AddBtn(x, y, bw, bh, "Найти игру в локальной сети", 3); y += bh + gap;
        AddBtn(x, y, bw, bh, "Подключиться по IP", 4); y += bh + gap;
        AddBtn(x, y, bw * 0.62f, bh * 0.8f, ("Имя: " + myName_ + (focus_ == 1 && std::fmod(now_, 1.0f) < 0.5f ? "|" : "")).c_str(), 10);
        AddBtn(x + bw * 0.66f, y, bw * 0.34f, bh * 0.8f, ("Боты: " + std::to_string(botCount_)).c_str(), 12);
        y += bh * 0.8f + gap;
        AddBtn(x, y, bw, bh * 0.8f, "Снаряжение, магазин и рекорды", 90); y += bh * 0.8f + gap;
#if !defined(__ANDROID__)
        AddBtn(x + (touch_ ? 0 : bw * 0.52f), y, touch_ ? bw : bw * 0.48f, bh * 0.8f, "Настройки", 60);
        if (!touch_) AddBtn(x, y, bw * 0.48f, bh * 0.8f, "Выход", 5);
#else
        AddBtn(x, y, bw, bh * 0.8f, "Настройки", 60);
#endif
    } else if (screen_ == Screen::Settings) {
        const float us = u / (set_.uiScale == 0 ? 0.85f : set_.uiScale == 2 ? 1.2f : 1.0f);
        const float sw = 760 * us, sx = (W - sw) * 0.5f, sh = 33 * us, sg = 5 * us; float sy = H * 0.19f;
        static const char* TN[] = {"Графика", "Звук", "Управление", "Сенсор", "Игра"};
        { float tw = (sw - 4 * sg) / 5; for (int t = 0; t < TAB_COUNT; ++t) AddBtn(sx + t * (tw + sg), sy, tw, 38 * us, TN[t], 120 + t); sy += 38 * us + 12 * us; }
        static const char* Q[] = {"Минимальное", "Среднее", "Высокое"}; static const char* S3[] = {"Выкл", "Средние", "Высокие"};
        static const char* AA[] = {"Выкл", "FXAA", "TAA"}; static const char* UIS[] = {"Мелкий", "Обычный", "Крупный"};
        static const char* TM[] = {"Авто", "Вкл", "Выкл"}; static const char* DF[] = {"Ультра-лёгкая", "Лёгкая", "Средняя", "Сложная", "Сложная + X-Ray"};
        static const char* ON[] = {"Выкл", "Вкл"}; static const char* BS[] = {"Мелкие", "Малые", "Обычные", "Крупные", "Огромные"}; static const char* AL[] = {"Очень прозрачные", "Прозрачные", "Обычные", "Плотные"};
        static const char* SS[] = {"Малый", "Обычный", "Большой"}; static const char* RS[] = {"1", "2", "4", "8"};
        auto row = [&](const std::string& t, int id) { AddBtn(sx, sy, sw, sh, t.c_str(), id); sy += sh + sg; };
        auto half = [&](const std::string& a, int ia, const std::string& b, int ib) { float hw = (sw - sg) * 0.5f; AddBtn(sx, sy, hw, sh, a.c_str(), ia); AddBtn(sx + hw + sg, sy, hw, sh, b.c_str(), ib); sy += sh + sg; };
        if (tab_ == TAB_GFX) {
            row(std::string("Качество графики: ") + Q[set_.quality], 70);
            row(std::string("Тени: ") + S3[set_.shadows], 71);
            row(std::string("Сглаживание: ") + AA[set_.aa], 72);
            row(std::string("Свечение (bloom): ") + ON[set_.bloom], 73);
            row("Поле зрения: " + std::to_string(set_.fov), 74);
            row(std::string("Размер интерфейса: ") + UIS[set_.uiScale], 76);
            { static const char* MD[] = {"Минимум (15%)", "Низкая (35%)", "Средняя (65%)", "Максимум"}; row(std::string("Детализация карт: ") + MD[glm::clamp(set_.mapDetail, 0, 3)] + "  (со следующей карты)", 164); }
            row(std::string("Показывать FPS: ") + ON[set_.showFps], 77);
            row(std::string("Трассировка лучей (RTX): ") + ON[set_.rt], 89);
            if (set_.rt) {
                half(std::string("Лучевые тени: ") + ON[set_.rtShadows], 160, std::string("Лучевое затенение (AO): ") + ON[set_.rtAO], 161);
                half(std::string("Отражения: ") + ON[set_.rtRefl], 162, std::string("Лучей на пиксель: ") + RS[set_.rtSamples], 163);
            }
        } else if (tab_ == TAB_SOUND) {
            row("Общая громкость: " + std::to_string(set_.volume) + " / 10", 82);
            row("Громкость шагов: " + std::to_string(set_.stepVol) + " / 10", 83);
        } else if (tab_ == TAB_CTRL) {
            half("Чувствительность: " + std::to_string(set_.sens), 75, std::string("Инверсия взгляда по Y: ") + ON[set_.invertY], 84);
            for (int a = 0; a < A_COUNT; a += 2) {
                auto lab = [&](int k) { return std::string(ActionName(k)) + ": " + (rebind_ == k ? std::string("нажмите...") : KeyName(keys_[k])); };
                if (a + 1 < A_COUNT) half(lab(a), 200 + a, lab(a + 1), 201 + a); else row(lab(a), 200 + a);
            }
        } else if (tab_ == TAB_TOUCH) {
            row(std::string("Сенсорное управление: ") + TM[set_.touch], 78);
            half(std::string("Размер кнопок: ") + BS[set_.btnSize], 85, std::string("Прозрачность: ") + AL[set_.btnAlpha], 86);
            half(std::string("Размер стика: ") + SS[set_.stickSize], 87, std::string("Режим левши: ") + ON[set_.leftHand], 88);
            row("Изменить расположение и размер кнопок", 140);
            row("Сбросить расположение кнопок", 141);
        } else {
            AddBtn(sx, sy, sw, sh, ("Ник: " + myName_ + (focus_ == 1 && std::fmod(now_, 1.0f) < 0.5f ? "|" : "")).c_str(), 10); sy += sh + sg;
            row(std::string("Сложность ботов: ") + DF[set_.difficulty], 79);
            row("Боты в игре: " + std::to_string(botCount_), 12);
            { static const char* CS[] = {"x1", "x0.1", "x0.01 (по умолч.)", "x0.5"}; row(std::string("Размер персонажа: ") + CS[set_.charScale], 81); }
            row(resetArm_ > 0 ? "Точно? Нажмите ещё раз - всё будет стёрто" : "Обнулить прогресс (монеты, рекорды, оружие)", 170);
        }
        AddBtn(sx, H - 62 * us, sw, 44 * us, "Назад", 80);
    } else if (screen_ == Screen::TouchEdit) {
        const float bw = 190 * u, bh = 40 * u; float bx = W * 0.5f - 2 * bw - 15 * u;
        AddBtn(bx, H * 0.40f, bw, bh, "Размер +", 142); AddBtn(bx + bw + 10 * u, H * 0.40f, bw, bh, "Размер -", 143);
        AddBtn(bx + 2 * (bw + 10 * u), H * 0.40f, bw, bh, "Сброс", 141); AddBtn(bx + 3 * (bw + 10 * u), H * 0.40f, bw, bh, "Готово", 144);
    } else if (screen_ == Screen::Setup) {
        static const char* DF[] = {"Ультра-лёгкая", "Лёгкая", "Средняя", "Сложная", "Сложная + X-Ray"};
        const float sw = 720 * u, sx = (W - sw) * 0.5f, sh = (setupHost_ ? 31 : 46) * u, sg = (setupHost_ ? 4 : 8) * u; float sy = H * (setupHost_ ? 0.185f : 0.18f);
        auto row = [&](const std::string& t, int id) { AddBtn(sx, sy, sw, sh, t.c_str(), id); sy += sh + sg; };
        if (setupHost_) row(setupDedicated_ ? "Тип: ВЫДЕЛЕННЫЙ сервер (без вашего игрока)" : "Тип: обычная игра (вы тоже играете)", 110);
        row(std::string("Режим: ") + ModeName(mode_), 100);
        row(std::string("Карта: ") + Map::Name(mapId_), 101);
        if (mode_ != M_Classic) row(std::string("Ваша команда: ") + TeamName(myTeam_), 102);
        row(timeLimit_ > 0 ? "Лимит времени: " + std::to_string(timeLimit_) + " мин (меньше время — больше очков)" : std::string("Лимит времени: нет"), 104);
        row("Ботов: " + std::to_string(botCount_) + (setupHost_ ? "  (в сетевой игре до 5)" : ""), 12);
        if (setupHost_) {
            AddBtn(sx, sy, sw, sh, ("Название сервера: " + (serverName_.empty() ? std::string("(по умолчанию)") : serverName_) + (focus_ == 4 && std::fmod(now_, 1.0f) < 0.5f ? "|" : "")).c_str(), 107); sy += sh + sg;
            { float hw = (sw - sg) * 0.5f; AddBtn(sx, sy, hw, sh, ("Макс. игроков: " + std::to_string(maxPlayers_)).c_str(), 108);
              AddBtn(sx + hw + sg, sy, hw, sh, ("Пароль: " + (password_.empty() && focus_ != 5 ? std::string("нет") : password_) + (focus_ == 5 && std::fmod(now_, 1.0f) < 0.5f ? "|" : "")).c_str(), 109); sy += sh + sg; }
            row(std::string("Через сервер связи (без проброса портов): ") + (relayOn_ ? "Вкл" : "Выкл"), 105);
            if (relayOn_) AddBtn(sx, sy, sw, sh, ("Сервер: " + (relayText_.empty() ? std::string("введите домен, напр. game.example.com") : relayText_) + (focus_ == 3 && std::fmod(now_, 1.0f) < 0.5f ? "|" : "")).c_str(), 106), sy += sh + sg;
        }
        row(std::string("Сложность ботов: ") + DF[glm::clamp(set_.difficulty, 0, 4)], 79);
        AddBtn(sx, sy + 8 * u, sw, sh * 1.2f, setupHost_ ? (setupDedicated_ ? "Запустить сервер" : "Создать игру") : "Начать игру", 103); sy += sh * 1.2f + sg + 8 * u;
        AddBtn(sx, sy, sw, sh, "Назад", 22);
    } else if (screen_ == Screen::Loadout) {
        static const char* SL[] = {"Ближний бой", "Пистолет", "Основное"};
        const float lw = 760 * u, lx = (W - lw) * 0.5f, lh = 44 * u; float ly = H * 0.31f;
        for (int s = 0; s < 3; ++s) {
            std::string t = std::string(SL[s]) + ": " + Wpn(loadout_[s]).name;
            AddBtn(lx, ly, lw * 0.40f, lh, t.c_str(), 92 + s);
            int pick = -1; for (int w = 0; w < W_Count; ++w) if (Wpn(w).slot == s && !Owns(w) && Wpn(w).price >= 0) { pick = w; break; }
            std::string b = pick < 0 ? std::string("Всё куплено") : std::string("Купить: ") + Wpn(pick).name + " (" + std::to_string(Wpn(pick).price) + ")";
            AddBtn(lx + lw * 0.42f, ly, lw * 0.58f, lh, b.c_str(), 95 + s, pick >= 0);
            ly += lh + 10 * u;
        }
        for (int s = 0; s < 3; ++s) { AddBtn(lx, ly + 4 * u, lw, lh * 0.85f, (std::string("Скин: ") + Wpn(loadout_[s]).name + " - " + kSkins[skin_[loadout_[s]]].name).c_str(), 130 + s); ly += lh * 0.85f + 8 * u; }
        AddBtn(lx, ly + 10 * u, lw, lh, "Назад", 91);
    } else if (screen_ == Screen::ConnectIp) {
        AddBtn(x, y, bw, bh, ("IP или адрес хоста: " + ipText_ + (focus_ == 2 && std::fmod(now_, 1.0f) < 0.5f ? "|" : "")).c_str(), 20); y += bh + gap;
        AddBtn(x, y, bw, bh, ("Пароль сервера: " + (joinPass_.empty() && focus_ != 6 ? std::string("нет") : joinPass_) + (focus_ == 6 && std::fmod(now_, 1.0f) < 0.5f ? "|" : "")).c_str(), 24); y += bh + gap;
        AddBtn(x, y, bw, bh, "Подключиться", 21); y += bh + gap;
        AddBtn(x, y, bw, bh, "Назад", 22);
    } else if (screen_ == Screen::Browse) {
        for (size_t i = 0; i < lan_.size() && i < 6; ++i) {
            char t[96]; std::snprintf(t, sizeof t, "%s%s  [%d/%d]  %s", lan_[i].name.c_str(), lan_[i].locked ? " (пароль)" : "", lan_[i].players, lan_[i].max, net::ToString(lan_[i].addr).c_str());
            AddBtn(x, y, bw, bh * 0.85f, t, 50 + int(i)); y += bh * 0.85f + gap;
        }
        y = H * 0.30f + 6 * (bh * 0.85f + gap);
        AddBtn(x, y, bw, bh, "Назад", 22);
    } else if (screen_ == Screen::Paused) {
        AddBtn(x, y, bw, bh, "Продолжить", 30); y += bh + gap;
        AddBtn(x, y, bw, bh, "Настройки", 60); y += bh + gap;
        AddBtn(x, y, bw, bh, "Выйти в меню", 31); y += bh + gap;
#if !defined(__ANDROID__)
        AddBtn(x, y, bw, bh, "Выйти из игры", 5);
#endif
    } else if (screen_ == Screen::Server) {
        AddBtn(W * 0.5f - 190 * u, H - 80 * u, 380 * u, 50 * u, "Остановить сервер", 111);
    } else if (screen_ == Screen::Connecting) {
        AddBtn(x, y + bh * 2, bw, bh, "Отмена", 22);
    } else if (screen_ == Screen::Notice) {
        { int nl = 1; for (char ch : notice_) if (ch == '\n') ++nl; AddBtn(x, y + bh * std::max(1.0f, 0.55f * float(nl) + 0.5f), bw, bh, "OK", 40); }
    }
}

void GameSystem::Click(int id) {
    switch (id) {
    case 1: setupHost_ = false; screen_ = Screen::Setup; break;
    case 2: setupHost_ = true; screen_ = Screen::Setup; break;
    case 100: mode_ = (mode_ + 1) % M_Count; SaveSettings(); break;
    case 101: mapId_ = (mapId_ + 1) % Map::kCount; SaveSettings(); break;
    case 102: myTeam_ = 1 - myTeam_; SaveSettings(); break;
    case 104: { static const int tl[] = {0, 2, 3, 5, 10}; int nx = tl[0]; for (int v : tl) if (v > timeLimit_) { nx = v; break; } timeLimit_ = nx; SaveSettings(); } break;
    case 105: relayOn_ = !relayOn_; break;
    case 110: setupDedicated_ = !setupDedicated_; break;
    case 111: StopGame(""); dedicated_ = false; break;
    case 107: FocusField(4); break;
    case 108: { static const int opts[] = {2, 3, 4, 6, 8, 10, 14}; int k = 0; for (int i = 0; i < 7; ++i) if (opts[i] == maxPlayers_) k = i; maxPlayers_ = opts[(k + 1) % 7]; } break;
    case 109: FocusField(5); break;
    case 24: FocusField(6); break;
    case 106: FocusField(3); break;
    case 103: SaveSettings(); if (setupHost_) { if (setupDedicated_) StartDedicated(); else StartHost(); } else StartOffline(); break;
    case 3: ResetMatch(); sock_.Close(); if (sock_.Open(0, true)) { screen_ = Screen::Browse; discoverT_ = 0; lan_.clear(); role_ = Role::Offline; } else Notice("Не удалось открыть сетевой порт"); break;
    case 4: screen_ = Screen::ConnectIp; focus_ = 2; break;
    case 5: win_->Close(); break;
    case 10: FocusField(1); break;
    case 90: screen_ = Screen::Loadout; loadMsg_.clear(); break;
    case 91: SaveProgress(); screen_ = Screen::Menu; break;
    case 92: case 93: case 94: CycleLoadout(id - 92); break;
    case 95: case 96: case 97: BuyNext(id - 95); break;
    case 12: { static const int st[] = {0, 1, 2, 3, 5, 7, 9, 11, 13}; int nx = st[0]; for (int v : st) if (v > botCount_) { nx = v; break; } botCount_ = nx; } if (screen_ == Screen::Settings || screen_ == Screen::Setup) SaveSettings(); break;
    case 60: settingsBack_ = screen_; screen_ = Screen::Settings; focus_ = 0; break;
    case 80: SaveSettings(); screen_ = settingsBack_; break;
    case 70: case 71: case 72: case 73: case 74: case 75: case 76: case 77: case 78: case 79: case 81: case 82: case 83: case 84: case 85: case 86: case 87: case 88: case 89: case 160: case 161: case 162: case 163: case 164: CycleSetting(id, 1); break;
    case 120: case 121: case 122: case 123: case 124: tab_ = id - 120; rebind_ = -1; focus_ = 0; break;
    case 130: case 131: case 132: { int w = loadout_[id - 130]; skin_[w] = (skin_[w] + 1) % kSkinCount; SaveSettings(); } break;
    case 170: if (resetArm_ > 0) { ResetProgress(); resetArm_ = 0; Notice("Прогресс обнулён"); } else resetArm_ = 4.0f; break;
    case 140: screen_ = Screen::TouchEdit; editSel_ = 0; break;
    case 141: ResetTouchLayout(); SaveSettings(); break;
    case 142: tl_[editSel_].s = std::min(2.0f, tl_[editSel_].s + 0.1f); SaveSettings(); break;
    case 143: tl_[editSel_].s = std::max(0.5f, tl_[editSel_].s - 0.1f); SaveSettings(); break;
    case 144: SaveSettings(); screen_ = Screen::Settings; break;
    case 20: FocusField(2); break;
    case 21: { net::Addr a; size_t hs = ipText_.find('#');
        if (hs != std::string::npos) {      // «домен#КОД» — вход через сервер связи
            std::string code = ipText_.substr(hs + 1); for (auto& ch : code) ch = char(std::toupper(static_cast<unsigned char>(ch)));
            if (!code.empty() && net::Parse(ipText_.substr(0, hs), a, 27020)) { focus_ = 0; StartClientRelay(a, code); } else Notice("Формат: домен#КОД\nнапример game.example.com#AB12C");
        } else if (net::Parse(ipText_, a, kPort)) {
            focus_ = 0;
            if (a.port == 27020) StartClientRelay(a, "");      // порт сервера связи без кода: войти в единственную комнату
            else StartClient(a);
        } else Notice("Адрес не найден. Примеры:\n192.168.0.5   192.168.0.5:27015\nmy-server.ru   my-server.ru:27015"); } break;
    case 22: if (role_ == Role::Client) StopGame(); else { sock_.Close(); screen_ = Screen::Menu; focus_ = 0; } break;
    case 30: screen_ = Screen::Playing; break;
    case 31: StopGame(); break;
    case 40: screen_ = Screen::Menu; break;
    default:
        if (id >= 200 && id < 200 + A_COUNT) { rebind_ = id - 200; rebindT_ = 0.3f; break; }
        if (id >= 50 && id < 56 && size_t(id - 50) < lan_.size()) {
            const LanHost& lh = lan_[size_t(id - 50)];
            if (lh.locked && joinPass_.empty()) { ipText_ = net::ToString(lh.addr); sock_.Close(); screen_ = Screen::ConnectIp; focus_ = 6; }
            else { net::Addr a = lh.addr; sock_.Close(); StartClient(a); }
        }
    }
}

void GameSystem::FocusField(int f) {
    focus_ = f; kbT_ = 0.3f; kbShift_ = false; kbLay_ = (f == 2 || f == 3) ? 2 : 0;
    if (!touch_) win_->ShowKeyboard(true);       // на телефоне — своя экранная клавиатура (системная закрывалась сама)
}

// Собственная экранная клавиатура (не зависит от системной): кнопки добавляются в btns_ с id >= 3000
static std::vector<std::string> KbSplit(const char* s) {
    std::vector<std::string> v; std::string cur;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p; ++p) { if ((*p & 0xC0) != 0x80 && !cur.empty()) { v.push_back(cur); cur.clear(); } cur.push_back(char(*p)); }
    if (!cur.empty()) v.push_back(cur); return v;
}

void GameSystem::AddScreenKeyboard() {
    static const char* LO[3][3] = {{"qwertyuiop", "asdfghjkl", "zxcvbnm"}, {"йцукенгшщзхъ", "фывапролджэ", "ячсмитьбюё"}, {"1234567890", "-_.:#@/&", "()+=,;!?"}};
    static const char* UP[3][3] = {{"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"}, {"ЙЦУКЕНГШЩЗХЪ", "ФЫВАПРОЛДЖЭ", "ЯЧСМИТЬБЮЁ"}, {"1234567890", "-_.:#@/&", "()+=,;!?"}};
    const float W = screen_px_.x, H = screen_px_.y, g = 5 * u_;
    const float kbH = H * 0.46f, top = H - kbH, rh = (kbH - 5 * g) / 4;
    int lay = std::clamp(kbLay_, 0, 2);
    for (int r = 0; r < 3; ++r) {
        auto keys = KbSplit((kbShift_ ? UP : LO)[lay][r]);
        const float kw = std::min((W - 12 * g) / 12.0f, 90 * u_); const float tw = keys.size() * (kw + g) - g; float x = (W - tw) * 0.5f;
        for (size_t k = 0; k < keys.size(); ++k) {
            AddBtn(x + k * (kw + g), top + g + r * (rh + g), kw, rh, keys[k].c_str(), 3000 + r * 20 + int(k));
        }
    }
    const float y = top + g + 3 * (rh + g), uw = (W - 8 * g) / 7.0f;
    AddBtn(g, y, uw, rh, kbShift_ ? "ABC" : "abc", 3100);
    AddBtn(g * 2 + uw, y, uw, rh, lay == 0 ? "EN" : lay == 1 ? "РУ" : "123", 3101);
    AddBtn(g * 3 + uw * 2, y, uw * 2.0f, rh, "пробел", 3102);
    AddBtn(g * 4 + uw * 4, y, uw, rh, "<-", 3103);
    AddBtn(g * 5 + uw * 5, y, uw * 2.0f + g, rh, "OK", 3104);
}

void GameSystem::UiUpdate(float dt) {
    if (resetArm_ > 0) resetArm_ -= dt;
    if (rebind_ >= 0 && screen_ == Screen::Settings) {        // ждём нажатие клавиши/кнопки мыши для назначения
        rebindT_ -= dt;
        if (win_->KeyPressed(GLFW_KEY_ESCAPE)) { rebind_ = -1; return; }
        for (int k = 32; k <= GLFW_KEY_LAST; ++k) if (k != GLFW_KEY_ESCAPE && win_->KeyPressed(k)) { keys_[rebind_] = k; rebind_ = -1; SaveSettings(); return; }
        if (rebindT_ <= 0) for (int b = 0; b < 5; ++b) if (win_->MousePressed(b)) { keys_[rebind_] = 1000 + b; rebind_ = -1; SaveSettings(); return; }
        BuildMenu(); return;
    }
    // ввод текста для полей
    if (screen_ != Screen::Playing) {
        std::string typed = win_->TakeText() + kbPending_; kbPending_.clear();
        std::string* f = focus_ == 1 ? &myName_ : (focus_ == 2 ? &ipText_ : (focus_ == 3 ? &relayText_ : (focus_ == 4 ? &serverName_ : (focus_ == 5 ? &password_ : (focus_ == 6 ? &joinPass_ : nullptr)))));
        if (f) {
            for (char ch : typed) {
                if ((focus_ == 2 || focus_ == 3) && !(std::isalnum(static_cast<unsigned char>(ch)) || ch == '.' || ch == ':' || ch == '-' || ch == '_' || (focus_ == 2 && ch == '#'))) continue;
                if (static_cast<unsigned char>(ch) < 32 && ch != 0) continue;
                if (f->size() < (focus_ == 1 || focus_ == 4 ? 22u : focus_ >= 5 ? 16u : 64u)) f->push_back(ch);
            }
            if ((win_->KeyRepeat(GLFW_KEY_BACKSPACE) || kbBack_) && !f->empty()) { while (!f->empty() && (static_cast<unsigned char>(f->back()) & 0xC0) == 0x80) f->pop_back(); if (!f->empty()) f->pop_back(); }
            if (win_->KeyPressed(GLFW_KEY_ENTER) || kbEnter_) { if (focus_ == 2 && screen_ == Screen::ConnectIp) Click(21); focus_ = 0; win_->ShowKeyboard(false); }
        }
        kbBack_ = kbEnter_ = false;
    }
    if (screen_ == Screen::Playing) { btns_.clear(); return; }
    BuildMenu();
    kbT_ = std::max(0.0f, kbT_ - dt);
    if (focus_ != 0) {                    // экранная клавиатура не должна закрывать поле ввода: сдвигаем меню вверх
        int fid = focus_ == 1 ? 10 : focus_ == 2 ? 20 : focus_ == 3 ? 106 : focus_ == 4 ? 107 : focus_ == 5 ? 109 : 24;
        float kb = touch_ ? screen_px_.y * 0.46f : float(win_->KeyboardHeight());
        for (auto& b : btns_) if (b.id == fid && kb > 0.0f) {
            float over = b.r.y + b.r.w + 16 * u_ - (screen_px_.y - kb);
            if (over > 0) for (auto& x : btns_) x.r.y -= over;
        }
        if (touch_) AddScreenKeyboard();
    }
    vec2 m = win_->MousePos(); bool click = win_->MousePressed(GLFW_MOUSE_BUTTON_LEFT);
    int hit = -1;
    for (auto& b : btns_) { b.hover = m.x >= b.r.x && m.x < b.r.x + b.r.z && m.y >= b.r.y && m.y < b.r.y + b.r.w; if (b.hover && b.enabled) hit = b.id; }
    if (click) { bool onField = hit >= 3000 || hit == 10 || hit == 20 || hit == 24 || hit == 106 || hit == 107 || hit == 109; if (!onField && focus_ && kbT_ <= 0.0f) { focus_ = 0; win_->ShowKeyboard(false); } if (hit >= 3000) {
            if (hit < 3100) { for (auto& b : btns_) if (b.id == hit) { kbPending_ += b.label; if (kbShift_) kbShift_ = false; } }
            else if (hit == 3100) kbShift_ = !kbShift_;
            else if (hit == 3101) { kbLay_ = (kbLay_ + 1) % 3; kbShift_ = false; }
            else if (hit == 3102) kbPending_ += " ";
            else if (hit == 3103) kbBack_ = true;
            else if (hit == 3104) kbEnter_ = true;
        } else if (hit >= 0) Click(hit); }
    if (kbBack_ && touch_ && focus_ == 0) kbBack_ = false;
    if (screen_ == Screen::TouchEdit) {       // перетаскивание кнопок
        if (click && hit < 0) { float best = 1e9f; int bi = -1; for (int i = 0; i < T_COUNT; ++i) { float d = glm::length(m - TPos(i)); if (d < TRad(i) + 12 * u_ && d < best) { best = d; bi = i; } } if (bi >= 0) { editSel_ = bi; editDrag_ = bi; } }
        if (editDrag_ >= 0) {
            if (win_->MouseDown(GLFW_MOUSE_BUTTON_LEFT)) { float nx = glm::clamp(m.x / screen_px_.x, 0.03f, 0.97f); tl_[editDrag_].p = vec2(set_.leftHand ? 1.0f - nx : nx, glm::clamp(m.y / screen_px_.y, 0.05f, 0.95f)); }
            else { editDrag_ = -1; SaveSettings(); }
        }
    }
    if (screen_ == Screen::Notice && win_->KeyPressed(GLFW_KEY_ENTER)) Click(40);
}

// ============================================================ рисование ============================================================
void GameSystem::Text(ui::Renderer& r, ui::TtfFont* f, vec2 p, const std::string& s, const vec4& c, bool centerX, bool shadow) {
    if (!f || !f->Valid()) return;
    if (centerX) p.x -= f->Measure(s).x * 0.5f;
    if (shadow) r.TextTtf(*f, p + vec2(2.0f * u_, 2.0f * u_), s, vec4(0, 0, 0, c.a * 0.7f));
    r.TextTtf(*f, p, s, c);
}

bool GameSystem::Project(const vec3& p, vec2& out) const {
    mat4 vp = cam_->Projection(screen_px_.x / std::max(screen_px_.y, 1.0f)) * cam_->View();
    glm::vec4 c = vp * glm::vec4(p, 1.0f); if (c.w <= 0.05f) return false;
    out = vec2((c.x / c.w * 0.5f + 0.5f) * screen_px_.x, (1.0f - (c.y / c.w * 0.5f + 0.5f)) * screen_px_.y);
    return true;
}

void GameSystem::Draw(ui::Renderer& r) {
    { static bool first = true; if (first) { first = false; LOG_INFO("Игра: первый кадр Draw"); } }
    if (!w_) return;
    if (screen_ == Screen::Playing || screen_ == Screen::Paused) DrawHud(r);
    if (set_.showFps && fs_) Text(r, fs_, vec2(10 * u_, 8 * u_), std::to_string(fps_) + " FPS", vec4(0.7f, 1, 0.7f, 1));
    if (screen_ != Screen::Playing) DrawMenu(r);
    else if (touch_) DrawTouch(r);
#if defined(GAME_DEBUG)
    if (showDebug_ && fs_) {
        const Player& me = pl_[size_t(std::max(me_, 0))];
        char t[256]; std::snprintf(t, sizeof t, "DEBUG  fps %d  роль %s  me %d  poз (%.1f %.1f %.1f)  hp %d  пакеты in/out %d/%d  [F3 скрыть, F6 god, F7 +бот, F8 -боты]",
            fps_, role_ == Role::Offline ? "offline" : role_ == Role::Host ? "host" : "client", me_, me.pos.x, me.pos.y, me.pos.z, me.hp, pktIn_, pktOut_);
        Text(r, fs_, vec2(10 * u_, screen_px_.y - 34 * u_), t, vec4(0.6f, 1, 0.6f, 1));
    }
#endif
}

void GameSystem::DrawMenu(ui::Renderer& r) {
    const float W = screen_px_.x, H = screen_px_.y, u = u_;
    r.FillRect({0, 0, W, H}, vec4(0.03f, 0.04f, 0.07f, screen_ == Screen::Paused ? 0.55f : 0.45f));
    Text(r, fb_, vec2(W * 0.5f, H * 0.08f), screen_ == Screen::Server ? "ВЫДЕЛЕННЫЙ СЕРВЕР" : screen_ == Screen::Setup ? "НОВАЯ ИГРА" : screen_ == Screen::Loadout ? "СНАРЯЖЕНИЕ" : screen_ == Screen::TouchEdit ? "РАСПОЛОЖЕНИЕ КНОПОК" : screen_ == Screen::Settings ? "НАСТРОЙКИ" : (screen_ == Screen::Paused ? "ПАУЗА" : "PENGINE ARENA"), vec4(1, 0.93f, 0.7f, 1), true);
    bool kbPanel = false;
    for (auto& b : btns_) {
        if (b.id >= 3000 && !kbPanel) { kbPanel = true; r.FillRect({0, H * 0.54f - 2 * u, W, H * 0.46f + 2 * u}, vec4(0.05f, 0.06f, 0.10f, 1.0f)); }
        vec4 col = b.hover ? vec4(0.30f, 0.38f, 0.55f, 0.95f) : vec4(0.13f, 0.16f, 0.24f, 0.92f);
        if (screen_ == Screen::Settings && b.id == 120 + tab_) col = vec4(0.55f, 0.40f, 0.12f, 0.97f);
        if (screen_ == Screen::Settings && rebind_ >= 0 && b.id == 200 + rebind_) col = vec4(0.55f, 0.30f, 0.12f, 0.97f);
        if (b.id == 10 && focus_ == 1) col = vec4(0.20f, 0.30f, 0.50f, 0.95f);
        if (b.id == 20 && focus_ == 2) col = vec4(0.20f, 0.30f, 0.50f, 0.95f);
        r.FillRect({b.r.x, b.r.y, b.r.z, b.r.w}, col);
        r.FillRect({b.r.x, b.r.y, 5 * u, b.r.w}, vec4(1.0f, 0.75f, 0.25f, 1));
        if (fs_) Text(r, fs_, vec2(b.r.x + b.r.z * 0.5f, b.r.y + (b.r.w - fs_->LineHeight()) * 0.5f), b.label, vec4(1), true);
    }
    if (screen_ == Screen::TouchEdit) {
        DrawTouch(r);
        Text(r, fs_, vec2(W * 0.5f, H * 0.26f), "Перетащите кнопку пальцем/мышью. Выбрана: " + std::string(TouchName(editSel_)) + " - размер кнопками ниже", vec4(1, 0.9f, 0.6f, 1), true);
    }
    if (screen_ == Screen::Settings && tab_ == TAB_GFX && set_.rt) Text(r, fs_, vec2(W * 0.5f, H - 92 * u), "Трассировка лучей работает только если устройство её поддерживает (Vulkan + RTX)", vec4(0.8f, 0.85f, 0.95f, 1), true);
    if (screen_ == Screen::Settings && tab_ == TAB_CTRL) Text(r, fs_, vec2(W * 0.5f, H - 92 * u), "Нажмите на действие, затем клавишу или кнопку мыши. Esc - отмена", vec4(0.8f, 0.85f, 0.95f, 1), true);
    float y = H * 0.30f - 40 * u;
    if (screen_ == Screen::Menu) {
        if (!(focus_ && touch_)) { Text(r, fs_, vec2(W * 0.5f, H - 72 * u), "Ваш адрес в сети: " + net::LocalIp() + "  (порт " + std::to_string(kPort) + ")", vec4(0.8f, 0.85f, 0.95f, 1), true);
        Text(r, fs_, vec2(W * 0.5f, H - 40 * u), touch_ ? "Левый стик - движение, правая часть экрана - прицел" : "ЛКМ - огонь, ПКМ - прицел, 1-2-3 - оружие, C - присесть, R, H - аптечка", vec4(0.8f, 0.85f, 0.95f, 1), true); }
    }
    if (screen_ == Screen::Loadout) {
        Text(r, fs_, vec2(W * 0.5f, H * 0.17f), "Монеты: " + std::to_string(coins_) + "     Рекорд: " + std::to_string(best_), vec4(1, 0.9f, 0.5f, 1), true);
        std::string tp = "Топ игрока:"; for (int i = 0; i < 5; ++i) if (top_[i] > 0) tp += "  " + std::to_string(i + 1) + ") " + std::to_string(top_[i]);
        Text(r, fs_, vec2(W * 0.5f, H * 0.17f + 36 * u), tp, vec4(0.85f, 0.9f, 1, 1), true);
        Text(r, fs_, vec2(W * 0.5f, H * 0.17f + 72 * u), "Очки и монеты даются за убийства, больше на высокой сложности", vec4(0.75f, 0.8f, 0.9f, 1), true);
        if (!loadMsg_.empty()) Text(r, fs_, vec2(W * 0.5f, H * 0.80f), loadMsg_, vec4(1, 0.85f, 0.5f, 1), true);
    }
    if (screen_ == Screen::Browse) Text(r, fs_, vec2(W * 0.5f, y), lan_.empty() ? "Ищем игры в локальной сети..." : "Найденные игры (нажмите, чтобы войти):", vec4(1), true);
    if (screen_ == Screen::ConnectIp) Text(r, fs_, vec2(W * 0.5f, y), "Введите IP или имя хоста, например game.example.com (порт по умолчанию 27015)", vec4(1), true);
    if (screen_ == Screen::Server && fs_) {
        float yy = H * 0.18f; const float lh = fs_->LineHeight() + 4 * u;
        auto line = [&](const std::string& t, vec4 c = vec4(1)) { Text(r, fs_, vec2(W * 0.5f, yy), t, c, true); yy += lh; };
        int up = int(uptime_); char tb[32]; std::snprintf(tb, sizeof tb, "%02d:%02d:%02d", up / 3600, (up / 60) % 60, up % 60);
        line(serverName_ + (password_.empty() ? "" : "  (пароль)"), vec4(1, 0.9f, 0.55f, 1));
        line(std::string(ModeName(mode_)) + " | " + Map::Name(mapId_) + " | работает " + tb);
        line("Игроков: " + std::to_string(HumanCount()) + " / " + std::to_string(maxPlayers_), vec4(0.7f, 1, 0.7f, 1));
        if (sock_.RelayOn()) line(sock_.RelayReady() ? "Через сервер связи: " + relayText_ + "#" + sock_.RelayCode() : std::string("Подключаемся к серверу связи..."), vec4(1, 0.95f, 0.5f, 1));
        else line("Адрес: " + net::LocalIp() + ":" + std::to_string(sock_.Port()), vec4(0.8f, 0.9f, 1, 1));
        yy += lh * 0.5f;
        for (int i = 0; i < kMaxPlayers; ++i) { const Player& p = pl_[size_t(i)]; if (!p.active || p.bot) continue; line(p.name + "   убийств " + std::to_string(p.kills) + "   смертей " + std::to_string(p.deaths)); }
        int bots = 0; for (auto& p : pl_) if (p.active && p.bot) ++bots;
        if (bots) line("Ботов: " + std::to_string(bots), vec4(0.8f));
    }
    if (screen_ == Screen::Connecting) Text(r, fs_, vec2(W * 0.5f, H * 0.35f), "Подключение к " + net::ToString(hostAddr_) + " ...", vec4(1), true);
    if (screen_ == Screen::Notice) {
        float yy = H * 0.30f - 20 * u; size_t s = 0;
        while (s <= notice_.size()) { size_t e = notice_.find('\n', s); if (e == std::string::npos) e = notice_.size(); Text(r, fs_, vec2(W * 0.5f, yy), notice_.substr(s, e - s), vec4(1, 0.85f, 0.6f, 1), true); yy += (fs_ ? fs_->LineHeight() : 24) * 1.2f; s = e + 1; }
    }
}

void GameSystem::DrawHud(ui::Renderer& r) {
    const float W = screen_px_.x, H = screen_px_.y, u = u_;
    if (me_ < 0) return;
    const Player& me = pl_[size_t(me_)];
    // урон: красная рамка
    if (hurt_ > 0) { float a = 0.35f * hurt_; r.FillRect({0, 0, W, 40 * u}, vec4(0.8f, 0, 0, a)); r.FillRect({0, H - 40 * u, W, 40 * u}, vec4(0.8f, 0, 0, a)); r.FillRect({0, 0, 40 * u, H}, vec4(0.8f, 0, 0, a)); r.FillRect({W - 40 * u, 0, 40 * u, H}, vec4(0.8f, 0, 0, a)); }
    if (flash_ > 0) r.FillRect({0, 0, W, H}, vec4(1, 1, 1, std::min(1.0f, flash_ * 0.9f)));
    // имена над головами
    for (int i = 0; i < kMaxPlayers; ++i) {
        if (i == me_ || !pl_[size_t(i)].active || !pl_[size_t(i)].alive) continue;
        const Player& p = pl_[size_t(i)]; vec2 sp;
        vec3 head = p.shownPos + vec3(0, 2.05f, 0);
        if (glm::length(head - cam_->position) < 45.0f && Project(head, sp) && map_.Visible(cam_->position, head)) {
            Text(r, fs_, sp + vec2(0, -(fs_ ? fs_->LineHeight() : 20) * 0.5f), p.name, mode_ == M_Classic ? vec4(1, 1, 1, 0.9f) : (p.team == 0 ? vec4(1, 0.65f, 0.45f, 0.95f) : vec4(0.55f, 0.75f, 1, 0.95f)), true);
            r.FillRect({sp.x - 30 * u, sp.y + 14 * u, 60 * u, 6 * u}, vec4(0, 0, 0, 0.6f));
            r.FillRect({sp.x - 30 * u, sp.y + 14 * u, 60 * u * glm::clamp(p.hp / 100.0f, 0.0f, 1.0f), 6 * u}, vec4(0.3f, 0.9f, 0.3f, 0.95f));
        }
    }
    if (me.alive) {
        // прицел
        float cx = W * 0.5f, cy = H * 0.5f, g = (6 + recoil_ * 8 + Wpn(curW_).spread * 300.0f * (crouch_ ? 0.45f : 1.0f)) * u, l = 9 * u, th = 2 * u; vec4 cc(1, 1, 1, 0.9f);
        r.FillRect({cx - g - l, cy - th * 0.5f, l, th}, cc); r.FillRect({cx + g, cy - th * 0.5f, l, th}, cc);
        r.FillRect({cx - th * 0.5f, cy - g - l, th, l}, cc); r.FillRect({cx - th * 0.5f, cy + g, th, l}, cc);
        if (hitMark_ > 0) { vec4 hc(1, 0.3f, 0.3f, hitMark_ * 4); for (int k = -1; k <= 1; k += 2) { r.FillRect({cx + k * 14 * u - 2 * u, cy - 14 * u, 4 * u, 10 * u}, hc); r.FillRect({cx + k * 14 * u - 2 * u, cy + 4 * u, 4 * u, 10 * u}, hc); } }
        // здоровье и патроны
        r.FillRect({20 * u, H - 78 * u, 270 * u, 56 * u}, vec4(0, 0, 0, 0.45f));
        r.FillRect({26 * u, H - 40 * u, 258 * u * glm::clamp(me.hp / 100.0f, 0.0f, 1.0f), 12 * u}, me.hp > 35 ? vec4(0.35f, 0.9f, 0.4f, 0.95f) : vec4(0.95f, 0.3f, 0.25f, 0.95f));
        Text(r, fb_, vec2(30 * u, H - 78 * u), std::to_string(me.hp), vec4(1), false);
        const WeaponDef& wd = Wpn(curW_);
        if (!wd.melee) {
            std::string at = reload_ > 0 ? std::string("...") : std::to_string(mags_[curW_]) + " / " + std::to_string(resv_[curW_]);
            Text(r, fb_, vec2(touch_ ? W * 0.5f : W - 40 * u - (fb_ ? fb_->Measure("30 / 150").x : 0), H - 78 * u), at, mags_[curW_] <= std::max(1, wd.mag / 4) ? vec4(1, 0.4f, 0.3f, 1) : vec4(1), touch_);
            if (reload_ > 0) Text(r, fs_, vec2(W * 0.5f, H * 0.58f), "Перезарядка", vec4(1, 0.9f, 0.5f, 1), true);
            else if (mags_[curW_] == 0) Text(r, fs_, vec2(W * 0.5f, H * 0.58f), resv_[curW_] > 0 ? "Нет патронов - перезарядите" : "Патроны кончились!", vec4(1, 0.5f, 0.4f, 1), true);
            else if (mags_[curW_] < wd.mag / 2 && resv_[curW_] > 0) Text(r, fs_, vec2(W * 0.5f, H * 0.58f), touch_ ? "Перезарядить: кнопка R" : "Перезарядить: " + KeyName(keys_[A_RELOAD]), vec4(1, 0.9f, 0.5f, 0.9f), true);
        }
        // панель оружия
        { float sx = W * 0.5f - 270 * u, sy = H - 40 * u;
          for (int s = 0; s < 3; ++s) { bool cur = s == curSlot_; r.FillRect({sx + s * 184 * u, sy, 176 * u, 30 * u}, cur ? vec4(0.9f, 0.7f, 0.2f, 0.75f) : vec4(0, 0, 0, 0.4f));
            Text(r, fs_, vec2(sx + s * 184 * u + 88 * u, sy + 1 * u), std::to_string(s + 1) + " " + Wpn(matchW_[s]).name, cur ? vec4(0, 0, 0, 1) : (Usable(matchW_[s]) ? vec4(1) : vec4(1, 0.4f, 0.4f, 0.6f)), true, false); } }
        // очки, аптечки
        Text(r, fs_, vec2(20 * u, 8 * u + (set_.showFps ? 30 * u : 0)), "Счёт " + std::to_string(score_) + "   Рекорд " + std::to_string(best_) + "   Монеты " + std::to_string(coins_), vec4(1, 0.95f, 0.7f, 1));
        if (medkits_ > 0) Text(r, fs_, vec2(20 * u, H - 112 * u), "Аптечки: " + std::to_string(medkits_) + (touch_ ? "" : "  [H]"), vec4(0.5f, 1, 0.55f, 1));
        if (aim_) {   // прицел снайперки
            r.FillRect({0, 0, W, H * 0.18f}, vec4(0, 0, 0, 0.9f)); r.FillRect({0, H * 0.82f, W, H * 0.18f}, vec4(0, 0, 0, 0.9f));
            r.FillRect({0, 0, W * 0.22f, H}, vec4(0, 0, 0, 0.9f)); r.FillRect({W * 0.78f, 0, W * 0.22f, H}, vec4(0, 0, 0, 0.9f));
            r.FillRect({cx - 1, H * 0.18f, 2, H * 0.64f}, vec4(0, 0, 0, 0.8f)); r.FillRect({W * 0.22f, cy - 1, W * 0.56f, 2}, vec4(0, 0, 0, 0.8f));
        }
    } else {
        r.FillRect({0, 0, W, H}, vec4(0.4f, 0, 0, 0.25f));
        Text(r, fb_, vec2(W * 0.5f, H * 0.35f), "Вы погибли", vec4(1, 0.5f, 0.45f, 1), true);
        Text(r, fs_, vec2(W * 0.5f, H * 0.35f + (fb_ ? fb_->LineHeight() : 50)), "Возрождение...", vec4(1), true);
    }
    DrawModeHud(r);
    if (timeLimit_ > 0) { int s = int(std::max(matchT_, 0.0f)); char tb[32]; std::snprintf(tb, sizeof tb, "%d:%02d", s / 60, s % 60); Text(r, fs_, vec2(W * 0.5f, 4 * u), tb, s < 30 ? vec4(1, 0.4f, 0.3f, 1) : vec4(1), true); }
    // подписи лута
    for (auto& pk : pickups_) { vec2 sp; vec3 pp = pk.pos + vec3(0, 1.0f, 0); if (glm::length(pp - cam_->position) < 9.0f && Project(pp, sp)) Text(r, fs_, sp, pk.type == 0 ? "Патроны" : pk.type == 1 ? "Аптечка" : Wpn(pk.w).name, vec4(1, 1, 0.7f, 0.95f), true); }
    // убийства
    float y = 20 * u + (touch_ ? 90 * u : 0);
    for (auto& f : feed_) { vec2 m = fs_ ? fs_->Measure(f.text) : vec2(100, 20); r.FillRect({W - m.x - 36 * u - (touch_ ? 100 * u : 0), y - 2 * u, m.x + 20 * u, m.y + 6 * u}, vec4(0, 0, 0, 0.45f)); Text(r, fs_, vec2(W - m.x - 26 * u - (touch_ ? 100 * u : 0), y), f.text, vec4(1, 1, 1, std::min(1.0f, f.t)), false, false); y += m.y + 10 * u; }
    if (toastT_ > 0) Text(r, fs_, vec2(W * 0.5f, 60 * u), toast_, vec4(1, 0.9f, 0.5f, 1), true);
    if (role_ == Role::Host && sock_.RelayOn()) Text(r, fs_, vec2(W * 0.5f, 40 * u), sock_.RelayReady() ? "Код для друзей: " + relayText_ + "#" + sock_.RelayCode() : std::string("Подключаемся к серверу связи (") + relayText_ + ")...", vec4(1, 0.95f, 0.5f, 1), true);
    else if (role_ == Role::Host) Text(r, fs_, vec2(W * 0.5f, 12 * u), "Вы хост: друзья подключаются по " + net::LocalIp() + ":" + std::to_string(sock_.Port()), vec4(1, 1, 1, 0.75f), true);
    // таблица очков
    if (ctl_.board && screen_ == Screen::Playing) {
        float bw = 560 * u, x = (W - bw) * 0.5f, yy = H * 0.2f; int rows = 0; for (auto& p : pl_) if (p.active) ++rows;
        r.FillRect({x, yy, bw, (60 + rows * 40) * u}, vec4(0.03f, 0.04f, 0.07f, 0.8f));
        Text(r, fs_, vec2(x + 16 * u, yy + 8 * u), "Игрок", vec4(1, 0.85f, 0.4f, 1)); Text(r, fs_, vec2(x + bw - 210 * u, yy + 8 * u), "Убийства", vec4(1, 0.85f, 0.4f, 1)); Text(r, fs_, vec2(x + bw - 90 * u, yy + 8 * u), "Смерти", vec4(1, 0.85f, 0.4f, 1));
        std::vector<int> order; for (int i = 0; i < kMaxPlayers; ++i) if (pl_[size_t(i)].active) order.push_back(i);
        std::sort(order.begin(), order.end(), [&](int a, int b) { return pl_[size_t(a)].kills > pl_[size_t(b)].kills; });
        float ry = yy + 48 * u;
        for (int i : order) { const Player& p = pl_[size_t(i)]; vec4 c = i == me_ ? vec4(1, 0.95f, 0.6f, 1) : vec4(1); Text(r, fs_, vec2(x + 16 * u, ry), p.name, c); Text(r, fs_, vec2(x + bw - 190 * u, ry), std::to_string(p.kills), c); Text(r, fs_, vec2(x + bw - 70 * u, ry), std::to_string(p.deaths), c); ry += 40 * u; }
    }
}

void GameSystem::DrawTouch(ui::Renderer& r) {
    const float W = screen_px_.x, H = screen_px_.y, u = u_; (void)W; (void)H;
    static const float AL[] = {0.25f, 0.40f, 0.55f, 0.75f}; const float al = AL[set_.btnAlpha];
    auto disc = [&](vec2 c, float rad, vec4 col) { for (float dy = -rad; dy <= rad; dy += 3.0f * u) { float hw = std::sqrt(std::max(0.0f, rad * rad - dy * dy)); r.FillRect({c.x - hw, c.y + dy, hw * 2, 3.0f * u}, col); } };
    const bool edit = screen_ == Screen::TouchEdit;
    for (int i = 0; i < T_COUNT; ++i) {
        if (!TouchVisible(i)) continue;
        bool on = (i == T_FIRE && fireId_ >= 0) || (i == T_JUMP && jumpId_ >= 0) || (i == T_RELOAD && reloadId_ >= 0) || (i == T_SPRINT && sprintLatch_) || (i == T_CROUCH && crouchLatch_) || (i == T_AIM && aimLatch_) || (i == T_USE && useLatch_) || (i == T_BOARD && boardHeld_);
        vec2 c = TPos(i);
        vec4 col = vec4(0.05f, 0.07f, 0.1f, on ? std::min(1.0f, al + 0.25f) : al);
        if (edit && i == editSel_) col = vec4(0.45f, 0.32f, 0.08f, 0.85f);
        if (i == T_RELOAD && !edit && !Wpn(curW_).melee && mags_[curW_] < Wpn(curW_).mag / 2 && resv_[curW_] > 0) col = vec4(0.55f, 0.40f, 0.08f, std::min(1.0f, al + 0.2f));   // пора перезаряжать
        disc(c, TRad(i), col);
        std::string t = i == T_USE ? (UseContext() == 2 ? "ОБЕЗВРЕД." : UseContext() == 1 ? "ЗАЛОЖИТЬ" : "E") : TouchName(i);
        if (fs_) Text(r, fs_, vec2(c.x, c.y - fs_->LineHeight() * 0.5f), t, vec4(1, 1, 1, 0.95f), true, false);
    }
    if (!edit && stickId_ >= 0) { static const float stickR[] = {75.0f, 95.0f, 120.0f}; float sr = stickR[set_.stickSize] * u; disc(stickO_, sr, vec4(1, 1, 1, 0.12f)); disc(stickP_, sr * 0.42f, vec4(1, 1, 1, 0.35f)); }
}

} // namespace shooter
