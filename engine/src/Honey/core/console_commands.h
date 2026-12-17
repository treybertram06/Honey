#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "base.h"

namespace Honey {

    // Arguments of one command line, already split and checked against the command's declaration.
    struct ConsoleArgs {
        std::vector<std::string> positional;
        std::map<std::string, std::string, std::less<>> options; // without the leading "--"; flags map to ""

        bool has(std::string_view name) const { return options.find(name) != options.end(); }
    };

    // What a command handler returns. A command that needs more frames returns pending() with a poll function.
    struct HONEY_API ConsoleResult {
        enum class Status { success, error, pending };
        using Poll = std::function<ConsoleResult()>;

        Status status = Status::success;
        std::string text;             // output on success, message on error; may span lines
        Poll poll;                    // pending only: called once per pump() until it returns another status
        float timeout_seconds = 0.0f; // pending only: 0 = none, for waits that always end by themselves

        static ConsoleResult success(std::string text = {});
        static ConsoleResult error(std::string message);
        static ConsoleResult pending(Poll poll, float timeout_seconds);
    };

    struct ConsoleCommand {
        std::string name;
        std::string usage; // arguments only, e.g. "[path] [--clean]"
        std::string help;  // one line
        size_t min_args = 0;
        size_t max_args = 0;
        std::vector<std::string> flags;   // "--name"
        std::vector<std::string> options; // "--name <value>"
        std::function<ConsoleResult(const ConsoleArgs&)> handler;
    };

    // Text commands, shared by the console panel, editor menus and automation. Submitted lines are queued and
    // run strictly in order: the next one starts only when the previous one has finished, however many frames
    // that takes. Handlers must never wait for user input (no modals or file dialogs). Main thread only.
    class HONEY_API ConsoleCommands {
    public:
        using Callback = std::function<void(const ConsoleResult&)>; // never receives a pending result

        static void init();     // registers the built-in commands
        static void shutdown(); // fails whatever is still queued and drops every command

        static void register_command(ConsoleCommand command);

        // Echoes the line to the console and queues it. Its result is logged, then passed to on_done.
        static void submit(std::string line, Callback on_done = {});

        // Runs queued commands. Call once per frame, before anything is rendered.
        static void pump();
    };

} // namespace Honey
