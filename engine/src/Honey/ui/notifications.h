#pragma once
#include <deque>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Honey::UI {
    enum class ToastType { Info, Success, Warning, Error };

    struct Toast {
        ToastType type = ToastType::Info;
        std::string title;
        std::string message;
        float time_remaining = 3.0f;
        float height = 0.0f;        // window height from the last frame it was drawn; 0 until known
    };

    enum class ConfirmResult { None, Accepted, Rejected };

    struct ConfirmDialog {
        bool open = false;
        std::string popup_id;   // must be stable while open
        std::string title;
        std::string message;

        std::string accept_button_text;
        std::string reject_button_text;

        bool danger = false;

        ConfirmResult result = ConfirmResult::None;

        std::function<void()> on_accept;
        std::function<void()> on_reject;
    };

    class NotificationCenter {
    public:
        void push_toast(ToastType type, std::string title, std::string message, float seconds = 3.0f);
        void open_confirm(std::string popup_id, std::string title, std::string message, bool danger = false);

        void open_confirm(std::string popup_id,
                          std::string title,
                          std::string message,
                          bool danger,
                          std::function<void()> on_accept,
                          std::function<void()> on_reject = {},
                          std::string accept_button_text = "OK",
                          std::string reject_button_text = "Cancel");

        // Scrollable report modal (e.g. scene load issues) with a copy-to-clipboard button.
        void open_report(std::string popup_id, std::string title, std::vector<std::string> lines);

        // Draws toasts, dialogs, reports; drains Honey::Notify first.
        void render(float dt);

        void show_history_window(bool* open);

        ConfirmResult consume_confirm_result(const std::string& popup_id);

    private:
        struct Report {
            bool open = false;
            std::string title;
            std::vector<std::string> lines;
        };

        void pump_notifications();

        std::vector<Toast> m_toasts;
        std::deque<Toast> m_history;
        std::unordered_map<std::string, Report> m_reports;
        std::unordered_map<std::string, ConfirmDialog> m_confirms;
    };
}
