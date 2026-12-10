#pragma once
// Простой звук поверх miniaudio (одним файлом, без зависимостей от движка). Звуки лежат в Pengine/Models/Sounds/*.wav|mp3.
// Если звукового устройства нет (или оно не открылось) — всё молча выключается.
#include <string>
#include <vector>
#include <memory>

namespace shooter {
class Audio {
public:
    Audio(); ~Audio();
    bool Init();
    void Shutdown();
    int  Load(const std::string& name);                          // имя относительно Pengine/Models, например "Sounds/step.wav"; -1 при ошибке
    void Play(int id, float volume = 1.0f, float pitch = 1.0f, float pan = 0.0f);
    void SetMaster(float v);
    bool Ok() const { return ok_; }
private:
    struct Impl; std::unique_ptr<Impl> d_;
    bool ok_ = false;
};
} // namespace shooter
