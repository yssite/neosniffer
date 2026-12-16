#pragma once
#include <algorithm>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace ss {

// A scanner appends to one tree. Once published, only the UI edits it, and
// only after taking its own copy of the page table if a worker holds a snapshot.
// Pages never move. Keep reads const so a traversal cannot detach shared pages.
template<class T, size_t N = 1024>
class TreePages
{
    struct Page { T data[N]; };
    std::vector<std::shared_ptr<Page>> pages_;
    size_t size_ = 0;

public:
    size_t size() const { return size_; }
    size_t capacity() const { return pages_.size() * N; }
    bool empty() const { return !size_; }
    void reserve(size_t count) { pages_.reserve((count + N - 1) / N); }
    void clear() { pages_.clear(); size_ = 0; }
    const T& operator[](size_t i) const { return pages_[i / N]->data[i % N]; }
    T& edit(size_t i)
    {
        auto& page = pages_[i / N];
        if (page.use_count() != 1)
        {
            // The last page may contain uninitialized projection slots.
            auto copy = std::make_shared_for_overwrite<Page>();
            const size_t used = std::min(N, size_ - (i / N) * N);
            std::copy_n(page->data, used, copy->data);
            page = std::move(copy);
        }
        return page->data[i % N];
    }
    void push_back(const T& value)
    {
        if (size_ == capacity()) pages_.push_back(std::make_shared_for_overwrite<Page>());
        edit(size_) = value;
        ++size_;
    }
    void pop_back() { --size_; }
};

// Append-only UTF-16 arena. A name is contiguous even when it would straddle
// pages. An edit appending a virtual node never reallocates a reader's strings.
class NamePool
{
    static constexpr size_t kUnits = 65536;
    std::vector<std::shared_ptr<wchar_t[]>> pages_;
    size_t end_ = 0;

public:
    size_t size() const { return end_; }
    size_t capacity() const { return pages_.size() * kUnits; }
    void clear() { pages_.clear(); end_ = 0; }
    uint32_t Append(std::wstring_view name)
    {
        if (name.size() > capacity() - end_ || (!pages_.empty() && pages_.back().use_count() > 1))
        {
            end_ = capacity();
            pages_.push_back(std::make_shared_for_overwrite<wchar_t[]>(kUnits));
        }
        const auto offset = end_;
        if (!name.empty()) std::copy(name.begin(), name.end(), pages_.back().get() + offset % kUnits);
        end_ += name.size();
        return static_cast<uint32_t>(offset);
    }
    std::wstring_view View(uint32_t offset, uint16_t len) const
    {
        if (!len || size_t(offset) + len > end_ || offset % kUnits + len > kUnits) return {};
        return {pages_[offset / kUnits].get() + offset % kUnits, len};
    }
};

} // namespace ss
