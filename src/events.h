#pragma once
#include <array>
#include <functional>
#include <memory>
#include <mutex>
#include <string_view>

namespace unity {
class EventDispatcher final {
public:
    using Handler = std::function<void(std::string_view)>;

    size_t subscribe(Handler handler) {
        auto owned = std::make_shared<const Handler>(std::move(handler));
        const std::scoped_lock lock(mutex_);
        for (auto& entry : handlers_) {
            if (entry.callback) continue;
            entry = {++next_id_, std::move(owned)};
            return entry.id;
        }
        return 0;
    }

    void unsubscribe(size_t id) {
        std::shared_ptr<const Handler> retired;
        {
            const std::scoped_lock lock(mutex_);
            for (auto& entry : handlers_)
                if (entry.id == id) { retired = std::move(entry.callback); entry.id = 0; break; }
        }
    }

    bool publish(std::string_view event) {
        if (event.size() >= 64) return false;
        const std::scoped_lock lock(mutex_);
        if (size_ == queue_.size()) return false;
        auto& slot = queue_[(next_ + size_) % queue_.size()];
        slot.fill('\0');
        event.copy(slot.data(), event.size());
        ++size_;
        return true;
    }

    // Drain only on the owning thread. Already dequeued callbacks retain shared ownership.
    void drain() {
        for (size_t budget = 0; budget < queue_.size(); ++budget) {
            std::array<char, 64> event{};
            std::array<Subscription, 8> handlers;
            {
                const std::scoped_lock lock(mutex_);
                if (!size_) return;
                event = queue_[next_];
                next_ = (next_ + 1) % queue_.size();
                --size_;
                handlers = handlers_;
            }
            for (const auto& entry : handlers) {
                if (!entry.callback) continue;
                try { (*entry.callback)(event.data()); }
                catch (...) { }
            }
        }
    }

private:
    struct Subscription {
        size_t id{};
        std::shared_ptr<const Handler> callback;
    };

    std::mutex mutex_;
    size_t next_{}, size_{}, next_id_{};
    std::array<std::array<char, 64>, 32> queue_{};
    std::array<Subscription, 8> handlers_{};
};
}
