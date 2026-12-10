// Управление: переназначаемые клавиши, раскладка экранных кнопок, смена оружия.
#include "core/Log.h"
#include "Game.h"
#include <algorithm>
#include <GLFW/glfw3.h>
#include "engine/Components.h"

using namespace engine;
namespace shooter {

static const int kDefKeys[A_COUNT] = {GLFW_KEY_W, GLFW_KEY_S, GLFW_KEY_A, GLFW_KEY_D, GLFW_KEY_SPACE, GLFW_KEY_LEFT_SHIFT, GLFW_KEY_C, GLFW_KEY_R, GLFW_KEY_E, GLFW_KEY_Q, GLFW_KEY_H,
                                      GLFW_KEY_1, GLFW_KEY_2, GLFW_KEY_3, GLFW_KEY_TAB, 1000 + GLFW_MOUSE_BUTTON_LEFT, 1000 + GLFW_MOUSE_BUTTON_RIGHT};
static const char* kActName[A_COUNT] = {"Вперёд", "Назад", "Влево", "Вправо", "Прыжок", "Бег", "Присесть", "Перезарядка", "Действие (бомба)", "Сменить оружие", "Лечиться",
                                        "Слот 1 (нож)", "Слот 2 (пистолет)", "Слот 3 (основное)", "Таблица очков", "Огонь", "Прицел"};
const char* ActionName(int a) { return kActName[a]; }

bool GameSystem::KDown(int code) const { return code >= 1000 ? win_->MouseDown(code - 1000) : win_->KeyDown(code); }
bool GameSystem::KPressed(int code) const { return code >= 1000 ? win_->MousePressed(code - 1000) : win_->KeyPressed(code); }

std::string GameSystem::KeyName(int code) {
    if (code >= 1000) { static const char* m[] = {"Мышь: левая", "Мышь: правая", "Мышь: средняя", "Мышь 4", "Мышь 5"}; int b = code - 1000; return b >= 0 && b < 5 ? m[b] : "Мышь"; }
    switch (code) {
    case GLFW_KEY_SPACE: return "Пробел"; case GLFW_KEY_LEFT_SHIFT: return "Shift (лев.)"; case GLFW_KEY_RIGHT_SHIFT: return "Shift (прав.)";
    case GLFW_KEY_LEFT_CONTROL: return "Ctrl (лев.)"; case GLFW_KEY_RIGHT_CONTROL: return "Ctrl (прав.)"; case GLFW_KEY_LEFT_ALT: return "Alt (лев.)"; case GLFW_KEY_RIGHT_ALT: return "Alt (прав.)";
    case GLFW_KEY_TAB: return "Tab"; case GLFW_KEY_ENTER: return "Enter"; case GLFW_KEY_BACKSPACE: return "Backspace"; case GLFW_KEY_CAPS_LOCK: return "Caps Lock";
    case GLFW_KEY_UP: return "Стрелка вверх"; case GLFW_KEY_DOWN: return "Стрелка вниз"; case GLFW_KEY_LEFT: return "Стрелка влево"; case GLFW_KEY_RIGHT: return "Стрелка вправо";
    default: break;
    }
    if (code >= GLFW_KEY_F1 && code <= GLFW_KEY_F12) return "F" + std::to_string(code - GLFW_KEY_F1 + 1);
    if (code >= GLFW_KEY_0 && code <= GLFW_KEY_9) return std::string(1, char('0' + code - GLFW_KEY_0));
    if (code >= GLFW_KEY_A && code <= GLFW_KEY_Z) return std::string(1, char('A' + code - GLFW_KEY_A));
    if (code >= GLFW_KEY_KP_0 && code <= GLFW_KEY_KP_9) return "Num " + std::to_string(code - GLFW_KEY_KP_0);
    return "Клавиша " + std::to_string(code);
}

void GameSystem::LoadKeys() {
    for (int a = 0; a < A_COUNT; ++a) keys_[a] = cfg_ ? cfg_->GetInt("key." + std::to_string(a), kDefKeys[a]) : kDefKeys[a];
}
void GameSystem::SaveKeys() { if (cfg_) for (int a = 0; a < A_COUNT; ++a) cfg_->Set("key." + std::to_string(a), keys_[a]); }

// ---------------------------------------------------------------- сенсорные кнопки
// Опорные размеры/положения заданы для экрана 1280x720 (доля от ширины/высоты), радиус — в «u».
struct TDef { const char* name; float x, y, r; };
static const TDef kTDef[T_COUNT] = {
    {"ОГОНЬ", 1130, 535, 95}, {"ПРИЦЕЛ", 940, 575, 58}, {"СМЕНА", 1130, 330, 58}, {"R", 940, 430, 58},
    {"ПРЫЖОК", 120, 470, 62}, {"ПРИС", 262, 545, 56}, {"ЛЕЧИТЬ", 120, 318, 52}, {"БЕГ", 800, 620, 48}, {"E", 262, 395, 58}, {"II", 1225, 55, 38}, {"ТАБ", 55, 55, 38}};
const char* TouchName(int i) { return kTDef[i].name; }

void GameSystem::ResetTouchLayout() { for (int i = 0; i < T_COUNT; ++i) { tl_[i].p = vec2(kTDef[i].x / 1280.0f, kTDef[i].y / 720.0f); tl_[i].s = 1.0f; } }

vec2 GameSystem::TPos(int i) const {
    float x = set_.leftHand ? 1.0f - tl_[i].p.x : tl_[i].p.x;
    return vec2(x * screen_px_.x, tl_[i].p.y * screen_px_.y);
}
float GameSystem::TRad(int i) const {
    static const float k[] = {0.8f, 0.9f, 1.0f, 1.15f, 1.3f};
    return kTDef[i].r * u_ * tl_[i].s * k[glm::clamp(set_.btnSize, 0, 4)];
}

bool GameSystem::TouchVisible(int i) const {      // в бою лишние кнопки скрыты; в редакторе видны все
    if (screen_ == Screen::TouchEdit) return true;
    switch (i) {
    case T_AIM: return Wpn(curW_).scope;
    case T_USE: return UseContext() != 0;
    case T_HEAL: return medkits_ > 0;
    case T_RELOAD: return !Wpn(curW_).melee;
    default: return true;
    }
}

// ---------------------------------------------------------------- оружие
void GameSystem::SwapWeapon(int dir) {
    for (int k = 1; k <= 3; ++k) {
        int s = ((curSlot_ + dir * k) % 3 + 3) % 3;
        if (s != curSlot_ && Usable(matchW_[s])) { SelectSlot(s); return; }
    }
}
void GameSystem::AutoSwitchEmpty() {          // у оружия кончились патроны — убрать его, взять следующее
    if (Usable(curW_) || reload_ > 0) return;
    for (int k = 1; k < 3; ++k) { int s = (curSlot_ + 3 - k) % 3; if (Usable(matchW_[s])) { SelectSlot(s); toast_ = "Патроны кончились - оружие убрано"; toastT_ = 2.0f; return; } }
}

} // namespace shooter
