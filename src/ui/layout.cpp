#include "ui/layout.hpp"

#include <cmath>

namespace gp {

namespace {

// JS Math.round for the non-negative values used here (halves round up).
int js_round(double v) { return static_cast<int>(std::floor(v + 0.5)); }

// A stack slot: one panel, or the shared mem|io slot (memio == true).
struct Item {
    PanelId id;
    bool memio;
    int wt;
};

class Builder {
public:
    Builder(int rows, const std::array<bool, 5>& visible) : bh_(rows - 2), vis_(visible) {}

    bool show(PanelId p) const { return vis_[static_cast<int>(p)]; }

    void stack(const std::vector<Item>& items, int x, int w) {
        if (items.empty() || w <= 0) return;
        int tw = 0;
        for (const Item& it : items) tw += it.wt;
        int yy = kY0;
        const int end = kY0 + bh_;
        for (size_t i = 0; i < items.size(); ++i) {
            int hh = i + 1 == items.size() ? end - yy
                                           : js_round(static_cast<double>(bh_) * items[i].wt / tw);
            if (hh > end - yy) hh = end - yy;  // never spill past the body (tiny heights)
            place(items[i], Rect{x, yy, w, hh});
            yy += hh;
        }
    }

    std::map<PanelId, Rect> take() { return std::move(out_); }

private:
    static constexpr int kY0 = 1;

    void put(PanelId id, Rect r) {
        if (r.w > 0 && r.h > 0) out_[id] = r;
    }

    void place(const Item& it, Rect r) {
        if (!it.memio) {
            put(it.id, r);
            return;
        }
        if (show(PanelId::Mem) && show(PanelId::Io)) {
            if (r.w >= 70) {
                const int mw = js_round(r.w * 0.5);
                put(PanelId::Mem, Rect{r.x, r.y, mw, r.h});
                put(PanelId::Io, Rect{r.x + mw, r.y, r.w - mw, r.h});
            } else {
                const int mh = js_round(r.h * 0.5);
                put(PanelId::Mem, Rect{r.x, r.y, r.w, mh});
                put(PanelId::Io, Rect{r.x, r.y + mh, r.w, r.h - mh});
            }
        } else {
            put(show(PanelId::Mem) ? PanelId::Mem : PanelId::Io, r);
        }
    }

    int bh_;
    const std::array<bool, 5>& vis_;
    std::map<PanelId, Rect> out_;
};

}  // namespace

std::map<PanelId, Rect> compute_layout(int cols, int rows, const std::array<bool, 5>& visible,
                                       const std::vector<PanelId>& order) {
    if (rows - 2 < 3 || cols <= 0) return {};
    Builder b(rows, visible);
    const bool memio = b.show(PanelId::Mem) || b.show(PanelId::Io);

    if (cols >= 110) {
        std::vector<Item> left, right;
        if (b.show(PanelId::Cpu)) left.push_back({PanelId::Cpu, false, 5});
        if (memio) left.push_back({PanelId::Mem, true, 4});
        if (b.show(PanelId::Gpu)) right.push_back({PanelId::Gpu, false, 5});
        if (b.show(PanelId::Procs)) right.push_back({PanelId::Procs, false, 4});
        const int lw = !left.empty() && !right.empty() ? js_round(cols * 0.5)
                                                       : (!left.empty() ? cols : 0);
        b.stack(left, 0, lw);
        b.stack(right, lw, cols - lw);
    } else {
        // Normalise order: drop duplicates, append missing ids in default order.
        std::vector<PanelId> ord;
        std::array<bool, 5> seen{};
        auto add = [&](PanelId p) {
            const int i = static_cast<int>(p);
            if (i < 0 || i >= 5 || seen[i]) return;
            seen[i] = true;
            ord.push_back(p);
        };
        for (PanelId p : order) add(p);
        for (PanelId p : kAllPanels) add(p);

        std::vector<Item> all;
        bool memio_placed = false;
        for (PanelId p : ord) {
            if (p == PanelId::Mem || p == PanelId::Io) {
                if (memio && !memio_placed) all.push_back({PanelId::Mem, true, 4});
                memio_placed = true;
            } else if (b.show(p)) {
                all.push_back({p, false, p == PanelId::Procs ? 4 : 5});
            }
        }
        b.stack(all, 0, cols);
    }
    return b.take();
}

}  // namespace gp
