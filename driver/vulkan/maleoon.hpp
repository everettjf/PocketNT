#pragma once

#include "gen/types.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <tuple>
#include <vector>

namespace pntvk::maleoon {

inline bool affected(uint32_t vendor, uint32_t device, uint32_t driver) {
    return vendor == 0x19e5 && device == 0x10011000 && driver == 0x95b44066;
}

// This driver can drop fragment alpha when a color output has a debug
// name. Preserve the interface, decorations and shader instructions.
inline std::vector<uint32_t> unnamed_colors(const uint32_t* code, size_t words) {
    if (!code || words < 5 || code[0] != 0x07230203) return {};
    std::set<uint32_t> fragment, locations, outputs;
    for (size_t at = 5; at < words;) {
        const size_t n = code[at] >> 16;
        if (!n || n > words - at) return {};
        const uint32_t op = code[at] & 0xffff;
        if (op == 15 && n >= 4 && code[at + 1] == 4) {  // OpEntryPoint Fragment
            const char* name = reinterpret_cast<const char*>(code + at + 3);
            const auto* end = static_cast<const char*>(std::memchr(name, 0, (n - 3) * 4));
            if (!end) return {};
            const size_t first = at + 4 + (end - name) / 4;
            fragment.insert(code + first, code + at + n);
        } else if (op == 71 && n >= 4 && code[at + 2] == 30) {  // OpDecorate Location
            locations.insert(code[at + 1]);
        } else if (op == 59 && n >= 4 && code[at + 3] == 3) {  // OpVariable Output
            outputs.insert(code[at + 2]);
        }
        at += n;
    }
    if (fragment.empty()) return {};
    std::vector<uint32_t> result;
    for (size_t at = 5; at < words;) {
        const size_t n = code[at] >> 16;
        const bool remove = (code[at] & 0xffff) == 5 && n >= 3 &&
            fragment.contains(code[at + 1]) && outputs.contains(code[at + 1]) && locations.contains(code[at + 1]);
        if (remove && result.empty()) {
            result.reserve(words);
            result.assign(code, code + at);
        }
        if (!remove && !result.empty()) result.insert(result.end(), code + at, code + at + n);
        at += n;
    }
    return result;
}

class DescriptorLayouts {
    struct Definition {
        uint32_t binding;
        VkDescriptorType type;
        uint32_t count, stages;
        std::vector<VkSampler> samplers;
        bool operator==(const Definition&) const = default;
    };
    struct Set {
        VkDevice device;
        uint32_t flags, dynamic = 0;
        std::vector<Definition> definitions;
        bool same(const Set& other) const { return flags == other.flags && definitions == other.definitions; }
    };
    using Range = std::tuple<uint32_t, uint32_t, uint32_t>;

public:
    static constexpr uint32_t kMaxSets = 32;
    struct Layout {
        VkDevice device;
        std::vector<Range> constants;
        std::vector<std::shared_ptr<const Set>> sets;
        bool compatible(const Layout& other, uint32_t last) const {
            if (this == &other) return true;
            if (last >= sets.size() || last >= other.sets.size() || constants != other.constants) return false;
            for (uint32_t i = 0; i <= last; ++i)
                if (sets[i] != other.sets[i] && !sets[i]->same(*other.sets[i])) return false;
            return true;
        }
    };

    void create_set(VkDevice device, VkDescriptorSetLayout handle, const VkDescriptorSetLayoutCreateInfo& info) {
        if (info.pNext) return;
        auto set = std::make_shared<Set>();
        set->device = device;
        set->flags = info.flags;
        for (uint32_t i = 0; i < info.bindingCount; ++i) {
            const auto& b = info.pBindings[i];
            auto& def = set->definitions.emplace_back(Definition{b.binding, b.descriptorType, b.descriptorCount, b.stageFlags, {}});
            if (b.pImmutableSamplers && (b.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLER || b.descriptorType == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER))
                def.samplers.assign(b.pImmutableSamplers, b.pImmutableSamplers + b.descriptorCount);
            if (b.descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC || b.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC)
                set->dynamic += b.descriptorCount;
        }
        std::sort(set->definitions.begin(), set->definitions.end(), [](const auto& a, const auto& b) { return a.binding < b.binding; });
        std::lock_guard lk(mutex_);
        sets_[handle] = std::move(set);
    }

    void create_layout(VkDevice device, VkPipelineLayout handle, const VkPipelineLayoutCreateInfo& info) {
        if (info.pNext || info.flags || info.setLayoutCount > kMaxSets) return;
        auto layout = std::make_shared<Layout>();
        layout->device = device;
        for (uint32_t i = 0; i < info.pushConstantRangeCount; ++i) {
            const auto& c = info.pPushConstantRanges[i];
            layout->constants.emplace_back(c.stageFlags, c.offset, c.size);
        }
        std::sort(layout->constants.begin(), layout->constants.end());
        std::lock_guard lk(mutex_);
        for (uint32_t i = 0; i < info.setLayoutCount; ++i) {
            const auto set = sets_.find(info.pSetLayouts[i]);
            if (set == sets_.end() || set->second->device != device) return;
            layout->sets.push_back(set->second);
        }
        layouts_[handle] = std::move(layout);
    }

    void drop_set(VkDescriptorSetLayout set) {
        std::lock_guard lk(mutex_);
        sets_.erase(set);
    }
    void drop_layout(VkPipelineLayout layout) {
        std::lock_guard lk(mutex_);
        layouts_.erase(layout);
    }
    void drop_device(VkDevice device) {
        std::lock_guard lk(mutex_);
        std::erase_if(layouts_, [&](const auto& item) { return item.second->device == device; });
        std::erase_if(sets_, [&](const auto& item) { return item.second->device == device; });
    }
    std::shared_ptr<const Layout> find(VkPipelineLayout handle) {
        std::lock_guard lk(mutex_);
        const auto it = layouts_.find(handle);
        return it == layouts_.end() ? nullptr : it->second;
    }

private:
    std::mutex mutex_;
    std::map<VkDescriptorSetLayout, std::shared_ptr<const Set>> sets_;
    std::map<VkPipelineLayout, std::shared_ptr<const Layout>> layouts_;
};

// Preserve the compatible prefix the driver can lose when a later set is
// bound from a different layout. The guest's bindings and offsets still
// follow the ordinary Vulkan prefix-compatibility rules.
class GraphicsBindings {
    using Layout = DescriptorLayouts::Layout;
    struct Binding {
        std::shared_ptr<const Layout> layout;
        VkDescriptorSet set = 0;
        std::vector<uint32_t> offsets;

        void disturb(const std::shared_ptr<const Layout>& next) {
            layout = next;
            set = 0;
            offsets.clear();
        }
    };
    std::array<Binding, DescriptorLayouts::kMaxSets> bound_;
    std::vector<VkDescriptorSet> sets_;
    std::vector<uint32_t> offsets_;

public:
    void clear() { for (auto& b : bound_) b = {}; }

    template <class Bind>
    void bind(const std::shared_ptr<const Layout>& layout, uint32_t first, uint32_t count, const VkDescriptorSet* sets,
              uint32_t offset_count, const uint32_t* offsets, Bind invoke) {
        if (!layout || first > layout->sets.size() || count > layout->sets.size() - first) {
            clear();
            return invoke(first, count, sets, offset_count, offsets);
        }
        std::array<uint32_t, DescriptorLayouts::kMaxSets + 1> starts{};
        for (uint32_t i = 0; i < count; ++i)
            starts[i + 1] = starts[i] + layout->sets[first + i]->dynamic;
        if (starts[count] != offset_count) {
            clear();
            return invoke(first, count, sets, offset_count, offsets);
        }
        uint32_t prefix = first;
        bool changed = false;
        while (prefix) {
            const auto& b = bound_[prefix - 1];
            if (!b.set || !b.layout->compatible(*layout, prefix - 1)) break;
            changed |= b.layout != layout;
            --prefix;
        }
        if (changed && count) {
            sets_.clear();
            offsets_.clear();
            for (uint32_t i = prefix; i < first; ++i) {
                sets_.push_back(bound_[i].set);
                offsets_.insert(offsets_.end(), bound_[i].offsets.begin(), bound_[i].offsets.end());
            }
            sets_.insert(sets_.end(), sets, sets + count);
            if (offset_count) offsets_.insert(offsets_.end(), offsets, offsets + offset_count);
            invoke(prefix, uint32_t(sets_.size()), sets_.data(), uint32_t(offsets_.size()), offsets_.data());
        } else {
            invoke(first, count, sets, offset_count, offsets);
        }
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t at = first + i;
            for (uint32_t lower = 0; lower < at; ++lower) {
                auto& b = bound_[lower];
                if (b.layout && !b.layout->compatible(*layout, lower)) b.disturb(layout);
            }
            if (bound_[at].layout && !bound_[at].layout->compatible(*layout, at))
                for (uint32_t higher = at + 1; higher < bound_.size(); ++higher)
                    if (bound_[higher].layout) bound_[higher].disturb(layout);
            auto& b = bound_[at];
            b.layout = layout;
            b.set = sets[i];
            b.offsets.clear();
            if (starts[i] != starts[i + 1]) b.offsets.assign(offsets + starts[i], offsets + starts[i + 1]);
        }
    }
};

}  // namespace pntvk::maleoon
