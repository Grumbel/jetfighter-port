// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace jf2 {

// Writes the parts of a savestate one after the other, or reads them back. The same
// code does both: io(a, b, c) saves these variables, or gives them their old values.
// A class takes part with a member template state(io). Types have the same size
// everywhere the program runs, and all of these processors are little-endian.
class StateIo {
  public:
    StateIo() = default;
    explicit StateIo(std::vector<std::uint8_t> data) : data_(std::move(data)), loading_(true) {}

    bool loading() const { return loading_; }
    std::vector<std::uint8_t> take() { return std::move(data_); }
    void finish() const {
        if (at_ != data_.size())
            throw std::runtime_error("the savestate is damaged");
    }

    template <class... T> void operator()(T &...values) { (field(values), ...); }

    void bytes(void *values, std::size_t size) {
        if (!loading_) {
            const auto *const from = static_cast<const std::uint8_t *>(values);
            data_.insert(data_.end(), from, from + size);
            return;
        }
        if (size > data_.size() - at_)
            throw std::runtime_error("the savestate is damaged");
        if (size)
            std::memcpy(values, data_.data() + at_, size);
        at_ += size;
    }

  private:
    template <class T>
    static constexpr bool plain =
        (std::is_arithmetic_v<T> || std::is_enum_v<T>) && !std::is_same_v<T, bool>;

    std::size_t count(std::size_t size) {
        auto number = std::uint32_t(size);
        field(number);
        if (loading_ && number > data_.size() - at_) // each takes at least a byte
            throw std::runtime_error("the savestate is damaged");
        return number;
    }

    template <class T> void field(T &value) {
        if constexpr (std::is_same_v<T, bool>) {
            std::uint8_t byte = value;
            bytes(&byte, 1);
            value = byte;
        } else if constexpr (plain<T>)
            bytes(&value, sizeof value);
        else
            value.state(*this);
    }
    template <class T, std::size_t n> void field(T (&values)[n]) {
        for (T &value : values)
            field(value);
    }
    template <class T, std::size_t n> void field(std::array<T, n> &values) {
        if constexpr (plain<T>)
            bytes(values.data(), sizeof values);
        else
            for (T &value : values)
                field(value);
    }
    template <class T> void field(std::vector<T> &values) {
        values.resize(count(values.size()));
        if constexpr (plain<T>)
            bytes(values.data(), values.size() * sizeof(T));
        else
            for (T &value : values)
                field(value);
    }
    void field(std::vector<bool> &values) {
        values.resize(count(values.size()));
        for (std::size_t i = 0; i < values.size(); ++i) {
            bool value = values[i];
            field(value);
            values[i] = value;
        }
    }
    template <class T> void field(std::deque<T> &values) {
        values.resize(count(values.size()));
        for (T &value : values)
            field(value);
    }
    void field(std::string &text) {
        text.resize(count(text.size()));
        bytes(text.data(), text.size());
    }
    template <class A, class B> void field(std::pair<A, B> &both) {
        field(both.first);
        field(both.second);
    }
    template <class T> void field(std::optional<T> &value) {
        bool there = value.has_value();
        field(there);
        if (loading_)
            there ? void(value.emplace()) : value.reset();
        if (there)
            field(*value);
    }
    template <class K, class V> void field(std::map<K, V> &values) {
        std::vector<std::pair<K, V>> list(values.begin(), values.end());
        field(list);
        values = {list.begin(), list.end()};
    }
    template <class K> void field(std::set<K> &values) {
        std::vector<K> list(values.begin(), values.end());
        field(list);
        values = {list.begin(), list.end()};
    }

    std::vector<std::uint8_t> data_;
    std::size_t at_ = 0;
    bool loading_ = false;
};

} // namespace jf2
