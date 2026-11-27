#pragma once

#include <cstddef>
#include <utility>
#include <vector>

namespace gp {

// Fixed-capacity history buffer: pushing past capacity drops the oldest sample.
// Index 0 is the oldest sample, size() - 1 the newest.
template <class T>
class RingBuffer {
public:
    explicit RingBuffer(std::size_t cap = 500) : cap_(cap == 0 ? 1 : cap) { data_.reserve(cap_); }

    void push(T value) {
        if (data_.size() < cap_) {
            data_.push_back(std::move(value));
        } else {
            data_[head_] = std::move(value);
            head_ = (head_ + 1) % cap_;
        }
    }

    std::size_t size() const { return data_.size(); }

    const T& operator[](std::size_t i) const { return data_[(head_ + i) % data_.size()]; }

    // Up to n newest samples, ordered oldest -> newest.
    std::vector<T> last(std::size_t n) const {
        const std::size_t count = n < data_.size() ? n : data_.size();
        std::vector<T> out;
        out.reserve(count);
        for (std::size_t i = data_.size() - count; i < data_.size(); ++i) out.push_back((*this)[i]);
        return out;
    }

    T back_or(T def) const { return data_.empty() ? def : (*this)[data_.size() - 1]; }

private:
    std::size_t cap_;
    std::size_t head_ = 0;  // index of the oldest element once full
    std::vector<T> data_;
};

}  // namespace gp
