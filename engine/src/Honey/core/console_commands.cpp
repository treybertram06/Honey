#include "hnpch.h"
#include "console_commands.h"

#include "console_buffer.h"
#include "log.h"
#include "Honey/utils/string_utils.h"

#include <algorithm>
#include <chrono>
#include <deque>
#include <optional>

namespace Honey {

    namespace {
        using Clock = std::chrono::steady_clock;

        struct Submission {
            std::string line;
            ConsoleCommands::Callback on_done;
        };

        struct ActiveCommand {
            Submission submission;
            ConsoleResult::Poll poll;
            float timeout_seconds = 0.0f;
            Clock::time_point started;
        };

        struct Token {
            std::string text;
            bool quoted = false; // a quoted "--x" is a plain argument, not an option
        };

        std::map<std::string, ConsoleCommand, std::less<>> s_commands;
        std::deque<Submission> s_queue;
        std::optional<ActiveCommand> s_active;

        // Splits on whitespace; double quotes group. No escapes, so Windows paths work unquoted.
        bool tokenize(std::string_view line, std::vector<Token>& out) {
            Token current;
            bool in_token = false;
            bool in_quotes = false;
            for (char c : line) {
                if (c == '"') {
                    in_quotes = !in_quotes;
                    in_token = true;
                    current.quoted = true;
                } else if (!in_quotes && std::isspace(static_cast<unsigned char>(c))) {
                    if (in_token)
                        out.push_back(std::move(current));
                    current = {};
                    in_token = false;
                } else {
                    current.text += c;
                    in_token = true;
                }
            }
            if (in_token)
                out.push_back(std::move(current));
            return !in_quotes;
        }

        std::string usage_line(const ConsoleCommand& command) {
            return command.usage.empty() ? command.name : command.name + " " + command.usage;
        }

        // Returns an error message, empty if the arguments fit the command's declaration.
        std::string parse_args(const ConsoleCommand& command, const std::vector<Token>& tokens, ConsoleArgs& args) {
            for (size_t i = 1; i < tokens.size(); ++i) {
                const Token& token = tokens[i];
                if (token.quoted || !token.text.starts_with("--")) {
                    args.positional.push_back(token.text);
                    continue;
                }
                const std::string name = token.text.substr(2);
                if (std::ranges::find(command.flags, name) != command.flags.end()) {
                    args.options[name] = "";
                } else if (std::ranges::find(command.options, name) != command.options.end()) {
                    if (i + 1 >= tokens.size())
                        return token.text + " needs a value";
                    args.options[name] = tokens[++i].text;
                } else {
                    return "unknown option " + token.text;
                }
            }
            if (args.positional.size() < command.min_args)
                return "missing argument";
            if (args.positional.size() > command.max_args)
                return "too many arguments";
            return {};
        }

        ConsoleResult run(const std::string& line) {
            std::vector<Token> tokens;
            if (!tokenize(line, tokens))
                return ConsoleResult::error("Unterminated quote: " + line);
            if (tokens.empty())
                return ConsoleResult::error("Empty command");

            const auto it = s_commands.find(tokens.front().text);
            if (it == s_commands.end())
                return ConsoleResult::error("Unknown command: " + tokens.front().text + " (try \"help\")");

            const ConsoleCommand& command = it->second;
            ConsoleArgs args;
            if (const std::string problem = parse_args(command, tokens, args); !problem.empty())
                return ConsoleResult::error(command.name + ": " + problem + ". Usage: " + usage_line(command));
            return command.handler(args);
        }

        // Client logger, so results still show in release builds. One log entry per line: the console panel
        // draws fixed-height rows.
        void log_result(const ConsoleResult& result) {
            std::istringstream lines(result.text);
            for (std::string line; std::getline(lines, line);) {
                if (result.status == ConsoleResult::Status::error)
                    HN_ERROR("{}", line);
                else
                    HN_INFO("{}", line);
            }
        }

        void finish(const Submission& submission, const ConsoleResult& result) {
            log_result(result);
            if (submission.on_done)
                submission.on_done(result);
        }

        ConsoleResult help(const ConsoleArgs& args) {
            if (!args.positional.empty()) {
                const auto it = s_commands.find(args.positional.front());
                if (it == s_commands.end())
                    return ConsoleResult::error("Unknown command: " + args.positional.front());
                return ConsoleResult::success(usage_line(it->second) + "\n    " + it->second.help);
            }
            std::string text;
            for (const auto& [name, command] : s_commands)
                text += usage_line(command) + "  -  " + command.help + "\n";
            return ConsoleResult::success(std::move(text));
        }

        ConsoleResult wait_frames(const ConsoleArgs& args) {
            constexpr int max_frames = 100000;
            const std::optional<int> count = StringUtils::parse_int(args.positional.front());
            if (!count || *count < 1 || *count > max_frames)
                return ConsoleResult::error(fmt::format("wait.frames: expected a whole number from 1 to {}, got \"{}\"",
                                                        max_frames, args.positional.front()));
            // Polls start on the next pump(), so each one means another whole frame was rendered.
            return ConsoleResult::pending([total = *count, rendered = 0]() mutable {
                if (++rendered < total)
                    return ConsoleResult{ .status = ConsoleResult::Status::pending };
                return ConsoleResult::success(fmt::format("Waited {} frame(s)", total));
            }, 0.0f);
        }
    }

    ConsoleResult ConsoleResult::success(std::string text) {
        return { .status = Status::success, .text = std::move(text) };
    }

    ConsoleResult ConsoleResult::error(std::string message) {
        return { .status = Status::error, .text = std::move(message) };
    }

    ConsoleResult ConsoleResult::pending(Poll poll, float timeout_seconds) {
        return { .status = Status::pending, .poll = std::move(poll), .timeout_seconds = timeout_seconds };
    }

    void ConsoleCommands::init() {
        register_command({ .name = "help", .usage = "[command]", .help = "List commands, or show one command's usage",
                           .max_args = 1, .handler = help });
        register_command({ .name = "wait.frames", .usage = "<count>", .help = "Wait until this many frames have rendered",
                           .min_args = 1, .max_args = 1, .handler = wait_frames });
    }

    void ConsoleCommands::shutdown() {
        const ConsoleResult closing = ConsoleResult::error("Cancelled: the application is closing");
        if (s_active) {
            const ActiveCommand active = std::move(*s_active);
            s_active.reset();
            finish(active.submission, closing);
        }
        const std::deque<Submission> queued = std::exchange(s_queue, {});
        for (const Submission& submission : queued)
            finish(submission, closing);
        s_commands.clear();
    }

    void ConsoleCommands::register_command(ConsoleCommand command) {
        HN_CORE_ASSERT(command.handler, "Console command without a handler");
        HN_CORE_ASSERT(!s_commands.contains(command.name), "Console command registered twice");
        std::string name = command.name;
        s_commands.insert_or_assign(std::move(name), std::move(command));
    }

    void ConsoleCommands::submit(std::string line, Callback on_done) {
        ConsoleEntry echo;
        echo.is_command = true;
        echo.text = "> " + line;
        echo.time = std::chrono::system_clock::now();
        ConsoleBuffer::push(std::move(echo));

        s_queue.push_back({ std::move(line), std::move(on_done) });
    }

    void ConsoleCommands::pump() {
        HN_PROFILE_FUNCTION();

        if (s_active) {
            ConsoleResult result = s_active->poll();
            if (result.status == ConsoleResult::Status::pending) {
                const float elapsed = std::chrono::duration<float>(Clock::now() - s_active->started).count();
                if (s_active->timeout_seconds <= 0.0f || elapsed < s_active->timeout_seconds)
                    return;
                result = ConsoleResult::error(fmt::format("Timed out after {:.0f} s: {}", s_active->timeout_seconds,
                                                          s_active->submission.line));
            }
            // Cleared first: on_done may submit more commands.
            const ActiveCommand active = std::move(*s_active);
            s_active.reset();
            finish(active.submission, result);
        }

        // Only what is queued now, so a command that resubmits itself can't stall the frame.
        for (size_t remaining = s_queue.size(); remaining > 0 && !s_queue.empty(); --remaining) {
            Submission submission = std::move(s_queue.front());
            s_queue.pop_front();
            ConsoleResult result = run(submission.line);
            if (result.status == ConsoleResult::Status::pending) {
                HN_CORE_ASSERT(result.poll, "Pending console command without a poll function");
                s_active = ActiveCommand{ std::move(submission), std::move(result.poll), result.timeout_seconds, Clock::now() };
                return;
            }
            finish(submission, result);
        }
    }

} // namespace Honey
