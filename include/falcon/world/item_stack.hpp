#pragma once

#include "falcon/text/styled_text.hpp"
#include "falcon/world/item_registry.hpp"

#include <algorithm>
#include <string>

namespace falcon {

// The lodestone a compass is bound to (the game's LodestoneTracker component): the dimension and the block. A compass without
// one points at the world spawn.
struct LodestoneTracker {
    bool present = false;
    int dimension = 0;  // 0 the Overworld, 1 the Nether, 2 the End
    int x = 0, y = 0, z = 0;
};

// A pile of one kind of item, like the game's ItemStack: the item, how many, its wear, and the few "components" Falcon
// keeps (a custom name, the lodestone a compass tracks, and the raw text of any other components, which only decides whether
// two stacks are alike). An empty stack is Air or a count of 0 or less; any operation may leave one behind, like the game's.
struct ItemStack {
    Item item = Item::Air;
    int count = 0;
    int damage = 0;           // wear (the damage component), 0..maxDamage
    StyledText customName;    // an anvil name or a server's custom_name: shown in italics, with the colours it was sent with
    std::string components;   // other components as the game wrote them (SNBT); "" for none
    std::string variantName;  // the name those components give it ("Potion of Healing"); not part of what makes stacks alike
    bool charged = false;     // a crossbow with something loaded (the charged_projectiles component is there and not empty); not part of what makes stacks alike
    int tintColor = -1;       // 0xRRGGBB from the stack's own components (dyed leather, a potion with a colour of its own), or -1: the item model's own colour then
    LodestoneTracker lodestone;  // a compass bound to a lodestone: what its needle points at

    ItemStack() = default;
    explicit ItemStack(Item i, int n = 1) : item(i), count(n) {}

    [[nodiscard]] bool isEmpty() const { return item == Item::Air || count <= 0; }
    [[nodiscard]] const ItemType& type() const { return itemRegistry().item(item); }
    [[nodiscard]] int maxStackSize() const { return type().maxStack; }
    [[nodiscard]] int maxDamage() const { return type().maxDamage; }
    [[nodiscard]] bool isDamageable() const { return !isEmpty() && maxDamage() > 0; }
    [[nodiscard]] bool isDamaged() const { return isDamageable() && damage > 0; }
    // More than one fits in a slot, and a worn item never stacks.
    [[nodiscard]] bool isStackable() const { return maxStackSize() > 1 && (!isDamageable() || !isDamaged()); }
    [[nodiscard]] bool is(Item other) const { return item == other; }

    void grow(int n) { count += n; }
    void shrink(int n) { count -= n; }
    void setCount(int n) { count = n; }
    [[nodiscard]] ItemStack copy() const { return *this; }
    [[nodiscard]] ItemStack copyWithCount(int n) const {
        if (isEmpty()) return ItemStack();
        ItemStack c = *this;
        c.count = n;
        return c;
    }
    // Takes up to n items off this stack and returns them.
    ItemStack split(int n) {
        const int taken = std::min(n, count);
        ItemStack out = copyWithCount(taken);
        shrink(taken);
        return out;
    }

    // The bar under a worn item: its width in pixels (0..13) and its colour (0xRRGGBB, green to red).
    [[nodiscard]] int barWidth() const;
    [[nodiscard]] std::uint32_t barColor() const;
    // The name the item shows ("Diamond Pickaxe") needs the language: see itemDisplayName() in item_names.hpp.
};

// The same kind of item whatever the count and components.
[[nodiscard]] inline bool isSameItem(const ItemStack& a, const ItemStack& b) { return a.item == b.item; }
// The same kind of item with the same wear, name and components; two empty
// stacks are alike.
[[nodiscard]] inline bool isSameItemSameComponents(const ItemStack& a, const ItemStack& b) {
    if (a.item != b.item) return false;
    if (a.isEmpty() && b.isEmpty()) return true;
    if (a.damage != b.damage || a.customName != b.customName || a.components != b.components) return false;
    if (a.lodestone.present != b.lodestone.present) return false;
    return !a.lodestone.present || (a.lodestone.dimension == b.lodestone.dimension && a.lodestone.x == b.lodestone.x &&
                                    a.lodestone.y == b.lodestone.y && a.lodestone.z == b.lodestone.z);
}

}  // namespace falcon
