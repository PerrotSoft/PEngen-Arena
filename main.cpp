// Pengine — ЧИСТЫЙ шаблон игры: движок запущен, сцена пустая. Полная версия с демо-сценами: templates/pc или templates/android.
#include <cstdlib>
// ===========================================================================
// Pengine — тестовое приложение (единственный main). Движок построен на ECS:
// Window/Camera/Config — ресурсы мира, всё остальное — системы:
//   ShaderSystem (автокомпиляция + кэш + ShaderInfo), AssetSystem, AnimationSystem, CameraSystem,
//   InfoPointSystem, DevMenuSystem, RenderSystem (HDR, TAA/FXAA/SSAA, bloom), UISystem.
//
// Управление: WASD + Q/E — движение, Shift — быстрее, ПКМ — осмотр, колесо — FOV,
//   ~ — меню разработчика, ЛКМ по синему знаку «i» — информация, F5 — перезагрузить шейдеры, Esc — выход.
//
// Ресурсы: ./main --pengine-compile [--root Pengine] [--out game.ped] [--embed-cpp pengine_embedded.cpp]
// ===========================================================================
#include <cstdio>
#include <string>

#include "assets/ImageLoader.h"
#include "core/Config.h"
#include "core/Log.h"
#include "core/Parallel.h"
#include "ecs/ECS.h"
#include "engine/Maps.h"
#include "engine/Physics.h"
#include "engine/Fluids.h"
#include "engine/Collision.h"
#include "engine/Mode.h"
#include "engine/UiSystems.h"
#include "engine/LuaScripting.h"
#include "engine/LodSystem.h"
#include "core/Features.h"
#include "engine/CameraRig.h"
#include "engine/RenderTech.h"
#include "engine/ObjectComponents.h"
#include "engine/NativeComponents.h"
#if defined(PENGINE_3D)
    #include "engine/EditorSystem.h"
  #include "engine/PeObjects.h"
  #include "engine/RenderSystem.h"
#endif
#if defined(PENGINE_2D)
  #include "engine2d/Render2D.h"
  #include "engine2d/Editor2D.h"
  #include "engine2d/Scene2D.h"
#endif
#include "pengine/Compiler.h"
#include "pengine/FileSystem.h"
#include "scene/Primitives.h"

#include "engine/Controls.h"
#include "Game.h"

using namespace engine;

int main(int argc, char** argv) {
    // --- Компилятор ресурсов: одна строка в main любой игры на Pengine ---
#if !defined(PENGINE_RELEASE)                 // Release: компилятор ресурсов и PE-инструменты вырезаны (движок легче)
    int compilerExit = 0;
    if (pengine::Compiler::HandleCommandLine(argc, argv, &compilerExit)) return compilerExit;
#endif

    auto& vfs = pengine::FileSystem::Get();
    vfs.Init(std::getenv("PENGINE_FOLDER") ? std::getenv("PENGINE_FOLDER") : "Pengine");
    vfs.RestoreMissingBase();
    logging::OpenFile(vfs.Dir(pengine::AssetType::Logs) + "/engine.log");

    // --- Настройки ---
    const std::string cfgPath = vfs.Dir(pengine::AssetType::Config) + "/engine.cfg";
    pengine::Config cfg;
    cfg.Load(cfgPath);
    cfg.SetDefault("window.width", 1280);
    cfg.SetDefault("window.height", 720);
    cfg.SetDefault("window.vsync", true);
    cfg.SetDefault("camera.fov", 60.0f);
    cfg.SetDefault("camera.sensitivity", 0.1f);
    cfg.SetDefault("graphics.api_fallback", true);         // если выбранный API не запустился — пробовать второй (off: только выбранный)
    cfg.SetDefault("graphics.api", "auto");                // auto (Vulkan, если поддерживается, иначе OpenGL) | vulkan | opengl
    #if defined(PENGINE_RELEASE)
    cfg.SetDefault("controls.developer_panel", false);     // Release: кнопки Developer Panel нет
#else
    cfg.SetDefault("controls.developer_panel", true);
#endif
    //      // Developer Panel On: кнопка меню разработчика на экране (и START на геймпаде)
    cfg.SetDefault("controls.virtual_pad", "auto");        // auto (на телефоне) | on (и на ПК, мышь = палец) | off
    cfg.SetDefault("controls.gamepad", true);
    cfg.SetDefault("controls.deadzone", 0.18f);
    cfg.SetDefault("controls.pad_look_speed", 1400.0f);
    cfg.SetDefault("controls.touch_look", 1.0f);
    cfg.SetDefault("engine.start_dimension", kHas3D ? "3D" : "2D");   // с какой карты стартовать в режиме 3D+2D
    GraphicsSettings gfx;
    gfx.Defaults(cfg);
    { PhysicsSystem tmp; tmp.DefaultsConfig(cfg); }     // physics.* и performance.threads
    ErrorSettings errCfg;
    errCfg.Defaults(cfg);
    cfg.Save(cfgPath);
    gfx.Load(cfg);
    errCfg.Load(cfg);

    // --- Окно и рендер ---
    // API: graphics.api = auto | vulkan | opengl. auto — Vulkan, если устройство его поддерживает, иначе OpenGL (на Android — OpenGL ES).
    // Если выбранный API не запустился, пробуем второй (окно пересоздаётся под него).
    Window::SetArgs(argc, argv);
    Window win;
    render::Api want = render::Api::Auto;
    { std::string a = cfg.GetString("graphics.api", "auto");
      if (a == "vulkan") want = render::Api::Vulkan; else if (a == "opengl") want = render::Api::OpenGL; }
    if (want == render::Api::Auto) want = render::ApiAvailableDefault();
    const render::Api other = want == render::Api::Vulkan ? render::Api::OpenGL : render::Api::Vulkan;
    static std::string spvCache = vfs.Dir(pengine::AssetType::Config) + "/SpirvCache";
    auto startApi = [&](render::Api api) -> bool {
        if (!render::ApiCompiled(api)) return false;
        const char* nm = api == render::Api::Vulkan ? "Vulkan" : "OpenGL";
        if (!win.Create(cfg.GetInt("window.width", 1280), cfg.GetInt("window.height", 720), "Pengine Arena", cfg.GetBool("window.vsync", true), api)) {
            LOG_WARN("main: окно под %s не создалось", nm); return false;
        }
        LOG_INFO("main: окно создано %dx%d (%s)", win.FramebufferSize().x, win.FramebufferSize().y, nm);
        render::InitDesc rd;
        rd.api = api;
        rd.loaderProc = Window::LoaderProc();
        rd.window = win.NativeHandle();
        rd.instanceExtensions = Window::VulkanInstanceExtensions(rd.instanceExtensionCount);
        rd.createSurface = &Window::CreateVulkanSurface;
        rd.vsync = cfg.GetBool("window.vsync", true);
        rd.preferRayTracing = cfg.GetBool("graphics.rt", true);
        rd.cacheDir = spvCache.c_str();       // готовый SPIR-V на диске: чёрный экран с компиляцией шейдеров только при самом первом запуске
        if (render::Init(rd)) return true;
        LOG_WARN("main: %s не запустился", nm);
        win.Destroy();
        return false;
    };
    if (want == render::Api::Vulkan && render::ApiCompiled(render::Api::OpenGL) && !render::VulkanUsable()) {
        LOG_WARN("main: Vulkan на этом устройстве не подходит — сразу OpenGL");
        render::SetApiSupport(render::Api::Vulkan, false);
        want = render::Api::OpenGL;
    }
    const render::Api other2 = want == render::Api::Vulkan ? render::Api::OpenGL : render::Api::Vulkan;
    if (!startApi(want)) {
        render::SetApiSupport(want, false);
        if (!cfg.GetBool("graphics.api_fallback", true)) { LOG_ERROR("main: выбранный API не запустился, а запасной отключён (graphics.api_fallback=off) — выход"); return 1; }
        LOG_WARN("main: пробуем запасной API");
        if (!startApi(other2)) { LOG_ERROR("main: ни один графический API не запустился — выход"); return 1; }
    }
    if (render::ActiveApi() == render::Api::OpenGL && render::ApiCompiled(render::Api::Vulkan)) render::SetApiSupport(render::Api::Vulkan, Window::VulkanLikelySupported());
    LOG_INFO("main: рендер запущен (%s)", render::BackendName());
    win.SetIcon(assets::LoadImageOrError("KeepEngineTextures/Icon_Engine.png"));

    // --- Мир (ECS) ---
    ecs::World world;
    scene::Camera cam;
    cam.fov = cfg.GetFloat("camera.fov", 60.0f);
    world.SetResource(&win);
    world.SetResource(&cam);
    world.SetResource(&cfg);
    RenderTechSettings renderTech; renderTech.Load(cfg);   // технологии отражений/теней (render.reflection / render.shadows)
    world.SetResource(&renderTech);
    ActiveDimension dimension;
    {
        std::string sd = cfg.GetString("engine.start_dimension", kHas3D ? "3D" : "2D");
        bool want2D = (sd == "2D" || sd == "2d");
        if (want2D && !kHas2D) { LOG_WARN("start_dimension=2D, но сборка без 2D — стартуем в 3D"); want2D = false; }
        if (!want2D && !kHas3D) want2D = true;
        dimension.dim = want2D ? Dimension::D2 : Dimension::D3;
    }
    world.SetResource(&dimension);
#if defined(PENGINE_2D)
    Camera2D cam2d;
    world.SetResource(&cam2d);
#endif
    LOG_INFO("Pengine: режим сборки %s%s, старт в %s", kHas3D ? "3D" : "", kHas3D && kHas2D ? "+" : (kHas2D ? "2D" : ""), DimensionName(dimension.dim));

    auto* shaders = world.AddSystem<ShaderSystem>(gfx.quality); // автокомпиляция шейдеров / кэш
    if (!shaders->Get("ui").valid() || (kHas3D && (!shaders->Get("base").valid() || !shaders->Get("post").valid()))) {
        LOG_ERROR("Шейдеры не загружены — нет Pengine/Shaders и game.ped");
        return 1;
    }
    LOG_INFO("main: шейдеры загружены");
    world.AddSystem<AssetSystem>();
    pengine::Parallel::SetThreads(cfg.GetInt("performance.threads", 0));   // 0 — авто (ядер − 1); например 5
    auto* physSys = world.AddSystem<PhysicsSystem>();      // физика: BasePhysics (гравитация + столкновения), можно переключать/выключать
    physSys->LoadConfig(cfg);                              // градация физики, показ векторов/шлейфов
#if PENGINE_HAS_FLUIDS
    world.AddSystem<FluidSystem>();         // жидкость (Высокая градация и выше), частицы SPH на всех ядрах
#endif
#if PENGINE_HAS_ANIM
    world.AddSystem<AnimationSystem>();
#endif
#if PENGINE_HAS_COLLISION
    world.AddSystem<CollisionSystem>();    // коллизия отдельно от физики (компонент Collider)
#endif
    LOG_INFO("main: физика готова");
#if PENGINE_HAS_PEDL
    world.AddSystem<NativeComponentSystem>();   // PE DL: компоненты-библиотеки (Pengine/Components/*.pedl)
#endif
#if PENGINE_HAS_LUA
    world.AddSystem<LuaSystem>();          // Lua-скрипты (Pengine/Scripts), горячая перезагрузка в режиме отладчика
#endif
    // игра сама ставит камеру: CameraSystem / CameraRigSystem не нужны
#if defined(PENGINE_3D)
    world.AddSystem<HierarchySystem>();           // подобъекты (копии компонентов) следуют за родителем
    world.AddSystem<ObjectComponentSystem>();   // Mesh Canvas, компонентные скрипты
    world.AddSystem<InfoPointSystem>();
    auto* rs = world.AddSystem<RenderSystem>();
    rs->gfx = gfx;
    rs->err = errCfg;
#endif
#if defined(PENGINE_2D)
    world.AddSystem<Camera2DSystem>();
    auto* r2 = world.AddSystem<Render2DSystem>();
    (void)r2;
#endif
    LOG_INFO("main: системы рендера готовы");
    auto* uis = world.AddSystem<UISystem>();
#if !defined(PENGINE_RELEASE)                 // Release: редактор, меню разработчика и отладочные панели не создаются
#if defined(PENGINE_3D)
    world.AddSystem<EditorSystem>();      // раньше DevMenu: у меню есть кнопка Edit
#endif
#if defined(PENGINE_2D)
    world.AddSystem<Editor2DSystem>();
#endif
    world.AddSystem<DevMenuSystem>();
#endif

    auto* game = world.AddSystem<shooter::GameSystem>();
    game->SetConfigPath(cfgPath);
    static ui::TtfFont fontSmall, fontBig;
    {
        float k = std::max(0.6f, std::min(win.FramebufferSize().x / 1280.0f, win.FramebufferSize().y / 720.0f));
        fontSmall.Load("KeepEngineFonts/DejaVuSans.ttf", 26.0f * k); fontBig.Load("KeepEngineFonts/DejaVuSans.ttf", 62.0f * k);
        game->SetFonts(&fontSmall, &fontBig);
        uis->AddOverlay([game](ui::Renderer& r) { game->Draw(r); });
    }
    LOG_INFO("main: интерфейс готов");
    uis->SetScreenSize(win.FramebufferSize().x, win.FramebufferSize().y);
#if !defined(__ANDROID__)
    uis->ShowSplash(win, 1.6f);         // на Android заставка отключена: игра сразу показывает меню
#endif
    LOG_INFO("main: заставка показана");

    // ============================ ВАША СЦЕНА ============================
    // Чистый шаблон: пустой мир. Создавайте объекты здесь или загрузите карту из Pengine/Maps.
    //   SpawnObject(world, "primitive:cube", "Куб", vec3(0, 1, 0));      // примитив: cube | sphere | plane | tube
    //   SpawnObject(world, "model:hero.obj", "Герой", vec3(0, 0, 0));    // модель из Pengine/Models
    //   SpawnObject(world, "object:Tree.peobj", "Дерево", vec3(3, 0, 0)); // PE Object
    //   LoadMap(world, "MyMap");                                         // карта Pengine/Maps/MyMap.pemap
    // Редактор: кнопка Edit в меню разработчика (F1 / «Developer Panel» на телефоне).

    LOG_INFO("main: сцена готова, начинается главный цикл");
    // --- Главный цикл ---
    double last = glfwGetTime(), titleTimer = 0;
    int frames = 0;
    while (!win.ShouldClose()) {
        double now = glfwGetTime();
        float dt = static_cast<float>(now - last);
        last = now;

        win.PollEvents();
        auto fb = win.FramebufferSize();
        if (fb.x == 0 || fb.y == 0) continue;
#if defined(PENGINE_3D)
        rs->SetScreenSize(fb.x, fb.y);
        rs->SetTime(static_cast<float>(now));
#endif
        uis->SetScreenSize(fb.x, fb.y);

        if (win.KeyPressed(GLFW_KEY_F5)) shaders->Reload();

        world.Update(dt);

        render::BeginFrame(vec4(0, 0, 0, 1));
        world.Render();
        render::EndFrame();
        win.SwapBuffers();

        ++frames;
        titleTimer += dt;
        if (titleTimer >= 1.0) {
            char t[160];
#if defined(PENGINE_3D)
            if (dimension.Is3D())
                std::snprintf(t, sizeof(t), "Pengine 3D | %d fps | AA: %s | %s", int(frames / titleTimer), rs->gfx.AAName().c_str(),
                              shaders->Quality().c_str());
            else
#endif
                std::snprintf(t, sizeof(t), "Pengine %s | %d fps", DimensionName(dimension.dim), int(frames / titleTimer));
            win.SetTitle(t);
            frames = 0; titleTimer = 0;
        }
    }

    // --- Сохранение настроек и завершение ---
    cfg.Set("camera.fov", cam.fov);
    cfg.Set("graphics.quality", shaders->Quality());
#if defined(PENGINE_3D)
    cfg.Set("graphics.aa", rs->gfx.AAName());
    cfg.Set("graphics.ssaa_scale", rs->gfx.ssaaScale);
    cfg.Set("graphics.bloom_strength", rs->gfx.bloomStrength);
    cfg.Set("graphics.bloom_threshold", rs->gfx.bloomThreshold);
    cfg.Set("graphics.exposure", rs->gfx.exposure);
#endif
    cfg.Save(cfgPath);

    world.Shutdown();
    pengine::Parallel::Shutdown();                 // остановить рабочие потоки до выхода (иначе abort() при завершении)
    render::ShaderManager::Get().Clear();
    render::Shutdown();
    win.Destroy();
    logging::Close();
    if (Window::RestartRequested()) Window::RestartApp();
    return 0;
}
