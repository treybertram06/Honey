#pragma once

#include "Honey/scene/entity.h"
#include "Honey/core/timestep.h"
#include <filesystem>
#include <memory>
#include <string>

namespace Honey {
    class Scene;

    class CSharpScriptEngine {
    public:
        static void init();
        static void shutdown();

        static void on_runtime_start(Scene* scene);
        static void on_runtime_stop();

        static bool entity_class_exists(const std::string& class_name);
        static void on_create_entity(Entity entity);
        static void on_update_entity(Entity entity, Timestep ts);
        static void on_gui_entity(Entity entity); // immediate-mode UI; no-op for scripts without an OnGUI override
        static void on_destroy_entity(Entity entity);

        static void on_collision_begin(Entity a, Entity b);
        static void on_collision_end(Entity a, Entity b);

        static Scene* get_scene_context();

        // Unloads and reloads UserScripts.dll without restarting the engine.
        static void reload_scripts();

        // Editor: the open project changed. Re-targets UserScripts.dll at the new project and drops the
        // old project's loaded scripts (stop play mode first).
        static void on_project_changed();

        // True if the project has a script project whose UserScripts.dll is missing or older than its
        // sources or than HoneyEngine.dll. False when there is nothing to build.
        static bool scripts_are_stale();

        // Runs `dotnet build` on the user script project in `scripts_dir` and waits for it. Touches no engine
        // state, so it is safe off the main thread (it takes several seconds: the editor runs it in the
        // background). Does not reload; call reload_scripts() on the main thread afterwards. True on success.
        static bool build_scripts(const std::filesystem::path& scripts_dir, const std::filesystem::path& engine_dll);

        static bool s_quit_requested;

    private:
        struct Data;
        static std::unique_ptr<Data> s_data;
    };
}