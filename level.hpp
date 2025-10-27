#ifndef LEVEL_HPP
#define LEVEL_HPP

#include <array>
#include <memory>
#include <optional>
#include <semaphore>
#include <thread>
#include <unordered_map>
#include <vector>

/// @brief A container that is optimised to hold many of the same values.
/// @tparam T The type of the stored elements.
template <typename T> struct PalettedContainer {
    /// @brief Does not initialise any of this `PalettedContainer`'s storage.
    /// @note If you create a `PalettedContainer` this way, you have to `fill` it before you can use it.
    PalettedContainer() = default;

    /// @brief Initialises the storage of this `PalettedContainer` without actually adding any elements.
    /// @param element_bits The number of bits per element.
    /// @param size The number of elements (NOT the size of the internal buffer used to store elements).
    /// @note It's recommended to simply create a new `PalettedContainer` and then `fill` it instead of
    /// creating a `PalettedContainer` this way and then using a loop to insert all of the elements.
    /// Don't use this constructor with `fill` because this function duplicates some of the work of that function.
    PalettedContainer(uint8_t element_bits, std::size_t size) {
        this->reserve_data(element_bits, size);
        this->last_bits_per_entry = element_bits;
        this->size = size;
    }

    /// @brief Directly initialises this `PalettedContainer`.
    /// @param palette The palette.
    /// @param data The data. Elements go from least- to most-significant and are not packed across entries.
    PalettedContainer(const std::vector<T>& palette, const std::optional<std::vector<uint64_t>>& data) : palette(palette), data(data) {}

    /// @brief Fills this `PalettedContainer` with the elements.
    /// @param elements The elements to insert into the `PalettedContainer`.
    void fill(const std::vector<T>& elements) {
        if (elements.size() == 0) return;

        if (this->data) this->data->clear();
        this->palette.clear();

        this->size = elements.size();

        for (const T& element : elements)
            this->try_add_to_palette(element);

        std::size_t bits_per_entry = this->bits_per_entry(true);
        this->last_bits_per_entry = bits_per_entry;
        // only one data type; data should be empty
        if (bits_per_entry == 0) return;

        this->reserve_data(bits_per_entry, elements.size());

        uint64_t cur_long = 0;
        uint8_t cur_pos_in_long = 0;
        uint8_t max_pos_in_long = (64 / bits_per_entry) * bits_per_entry;
        for (const T& element : elements) {
            cur_long |= this->get_palette_idx(element) << cur_pos_in_long;
            cur_pos_in_long += bits_per_entry;
            if (cur_pos_in_long >= max_pos_in_long) {
                // next long
                this->data->push_back(cur_long);
                cur_long = 0;
                cur_pos_in_long = 0;
            }
        }
        if (cur_pos_in_long != 0)
            this->data->push_back(cur_long);
    }

    /// @brief Fills this `PalettedContainer` with the elements.
    /// @tparam S The size of the array.
    /// @param elements The elements to insert into the `PalettedContainer`.
    template <std::size_t S> void fill(const std::array<T, S>& elements) {
        if (this->data) this->data->clear();
        this->palette.clear();

        this->size = S;

        for (const T& element : elements)
            this->try_add_to_palette(element);

        std::size_t bits_per_entry = this->bits_per_entry(true);
        this->last_bits_per_entry = bits_per_entry;
        // only one data type; data should be empty
        if (bits_per_entry == 0) return;

        this->reserve_data(bits_per_entry, S);

        uint64_t cur_long = 0;
        std::size_t data_idx = 0;
        uint8_t cur_pos_in_long = 0;
        uint8_t max_pos_in_long = (64 / bits_per_entry) * bits_per_entry;
        for (const T& element : elements) {
            cur_long |= this->get_palette_idx(element) << cur_pos_in_long;
            cur_pos_in_long += bits_per_entry;
            if (cur_pos_in_long >= max_pos_in_long) {
                // next long
                this->data->push_back(cur_long);
                cur_long = 0;
                cur_pos_in_long = 0;
            }
        }
        if (cur_pos_in_long != 0)
            this->data->push_back(cur_long);
    }

    /// @brief Fills this `PalettedContainer` with the element.
    /// @param element The element to fill the `PalettedContainer` with.
    /// @param size The new size of the `PalettedContainer`. -1 does not change it.
    /// @todo A constructor with the same form and function as this function should be added.
    void fill(const T& element, std::size_t size = -1) {
        this->palette.clear();
        if (this->data) {
            // remove data
            this->data->clear();
            this->data.reset();
        }
        // now the data is empty and the palette only contains `element`
        this->palette.push_back(element);
        if (size != (std::size_t)-1) this->size = size;
    }

    /// @brief Sets an element.
    /// @param index The index of the element to set.
    /// @param value The new element.
    void set(std::size_t index, const T& value) {
        this->set_data_at(index, this->get_palette_idx(value));
    }
    /// @brief Gets an element.
    /// @param index The index of the element to get.
    /// @return The element at the index.
    T get(std::size_t index) const {
        return this->palette.at(this->get_data_at(index));
    }
    /// @brief Swaps an element.
    /// @param index The index of the element to swap.
    /// @param value The value to set the element to.
    /// @return The value of the element before the swap.
    T swap(std::size_t index, const T& value) {
        return this->palette.at(this->swap_data_at(index, this->get_palette_idx(value)));
    }

    /// @brief Downsizes the data array, if possible.
    void shrink_to_fit() {
        uint8_t new_bits_per_entry = this->bits_per_entry(true);

        if (new_bits_per_entry == 0) {
            this->data.reset();
            return;
        }

        if (new_bits_per_entry >= this->last_bits_per_entry) return;

        this->change_data_size(new_bits_per_entry);
    }

    /// @brief Read-only forwards iterator (InputIt) for `PalettedContainer`.
    /// @note Only exists to allow for range-based for loops and should
    /// not be used for any `std::ranges` algorithms.
    struct Iterator {
        Iterator(PalettedContainer<T> * container) : container(container) {}
        Iterator(PalettedContainer<T> * container, std::size_t pos) : container(container) {
            if (pos >= container->size) return;
            this->data_pos = pos / container->bits_per_entry();
            this->cur_pos_in_data = pos % container->bits_per_entry();
            if (container->has_no_data()) {
                this->cur_ptr = &container->palette.at(0);
            } else {
                this->data = container->data->at(this->data_pos);
            }
        }

        const T& operator*() const {return *this->cur_ptr;}
        const T* operator->() {return this->cur_ptr;}

        // prefix
        Iterator& operator++() {
            /// TODO: safety if the iterator overruns the PalettedContainer storage size
            if ((this->data_pos * this->container->bits_per_entry()) >= this->container->size) return *this;
            this->cur_pos_in_data += this->container->bits_per_entry();
            if (this->cur_pos_in_data >= 64) {
                this->cur_pos_in_data = 0;
                if (!this->container->has_no_data())
                    this->data = this->container->data->at(++this->data_pos);
                else ++this->data_pos;
            }
            if (!this->container->has_no_data()) {
                this->data >>= this->container->bits_per_entry();
                this->cur_ptr = &this->container->palette.at(this->data & ((1 << this->container->bits_per_entry()) - 1));
            }
            return *this;
        }
        // postfix
        Iterator operator++(int) {
            Iterator ret = *this;
            ++(*this);
            return ret;
        }

        friend bool operator==(const Iterator& a, const Iterator& b) {
            return a.container == b.container && a.data_pos == b.data_pos && a.cur_pos_in_data == b.cur_pos_in_data;
        }
        friend bool operator!=(const Iterator& a, const Iterator& b) {
            return a.container != b.container || a.data_pos != b.data_pos || a.cur_pos_in_data != b.cur_pos_in_data;
        }
    
    private:
        T * cur_ptr = nullptr;
        PalettedContainer<T> * container;
        std::size_t data_pos = 0;
        uint64_t data;
        uint8_t cur_pos_in_data = 0;
    };

    Iterator begin() {
        return Iterator(this);
    }
    Iterator end() {
        return Iterator(this, this->size);
    }

private:
    std::vector<T> palette;
    // Left-padded: 0000 CCCCC BBBBB AAAAA ...
    // (least-significant to most-significant)
    std::optional<std::vector<uint64_t>> data;
    uint8_t last_bits_per_entry = 0;
    uint8_t last_elems_per_long = 0;
    std::size_t size = 0;

    /// @brief Whether this container has no data (i.e. one element in the palette).
    /// @return See above.
    inline bool has_no_data() const {
        return !this->data || this->data->size() == 0 || this->palette.size() == 1;
    }

    /// @brief Adds the element to the palette, if it isn't already there.
    /// @param element The element to add to the palette.
    void try_add_to_palette(const T& element) {
        for (const T& palette_element : this->palette)
            if (palette_element == element) return;

        this->palette.push_back(element);
        this->on_palette_upsize();
    }

    /// @brief Gets the index of the element. Inserts it if it was not already present.
    /// @param element The element to get the index of.
    /// @return The index of the element in the palette.
    std::size_t get_palette_idx(const T& element) {
        std::size_t element_idx = 0;
        for (; element_idx < palette.size(); ++element_idx)
            if (element == palette.at(element_idx))
                break;
        
        if (element_idx == palette.size()) {
            // element was not already in the palette
            palette.push_back(element);
            this->on_palette_upsize();
        }

        return element_idx;
    }

    /// @brief Gets the number of bits per every entry in the data array.
    /// @param get_most_recent Whether to get the most recent result. Should be `false` most of the time.
    /// @return See above. 0 if there is no data array or no palette.
    /// @note If `get_most_recent` is true, `this->last_bits_per_entry` should be updated immediately after the function call.
    inline uint8_t bits_per_entry(bool get_most_recent = false) const {
        if (this->palette.size() == 0) return 0;
        if (this->has_no_data()) return 0;
        if (get_most_recent) return std::bit_width(this->palette.size() - 1);
        return this->last_bits_per_entry;
    }

    /// @brief Reserves the requested amount of space in the data array.
    /// @param element_bits The number of bits per element.
    /// @param elements The number of elements in the array (NOT the number of longs).
    /// @note Resets the internal data array.
    inline void reserve_data(uint8_t element_bits, std::size_t elements) {
        if (element_bits == 0 || elements == 0) return;
        /// TODO: is this necessary?
        this->data.emplace();
        // ceiling division
        this->data->reserve((elements + element_bits - 1) / element_bits);
    }

    /// @brief Upsizes the data array, if necessary. Potentially a very expensive function due to reallocation.
    /// Should be called every time a new element is added to the palette.
    void on_palette_upsize() {
        std::size_t new_palette_size = this->palette.size();
        uint8_t new_bits_per_entry = std::bit_width(new_palette_size - 1);
        // no need for resizing the data array
        if (new_bits_per_entry == this->last_bits_per_entry) return;

        if (this->has_no_data()) {
            this->last_bits_per_entry = new_bits_per_entry;
            this->last_elems_per_long = 64 / new_bits_per_entry;
            this->reserve_data(1, (this->size + 63) / 64);
            for (std::size_t i = 0; i < (this->size + 63) / 64; ++i)
                this->data->push_back(0);
            return;
        }

        this->change_data_size(new_bits_per_entry);
    }

    /// @brief Changes the size of the data array. Uses and sets `this->last_bits_per_element` and `this->last_elements_per_long`.
    /// @param new_element_bits The new bits per element.
    void change_data_size(uint8_t new_element_bits) {
        std::size_t
            old_longs = this->data->size();
        uint8_t
            old_elems_per_long = this->last_elems_per_long,
            new_elems_per_long = 64 / new_element_bits;
        std::size_t
            elements = old_elems_per_long * old_longs,
            new_longs = elements / new_elems_per_long;
        std::vector<uint64_t> new_data;
        new_data.reserve(new_longs);

        std::size_t old_long_idx = 0, new_long_idx = 0;
        uint64_t
            old_long = this->data->at(0),
            new_long = 0;
        uint64_t mask = (1 << this->last_bits_per_entry) - 1;
        int8_t
            old_long_free_bits = 64,
            new_long_free_bits = 64;
        uint8_t new_long_shift = new_element_bits * (new_elems_per_long - 1);
        for (std::size_t i = 0; i < elements; ++i) {
            if (old_long_free_bits <= 0) {
                old_long = this->data->at(++old_long_idx);
                old_long_free_bits = 64;
            }
            old_long_free_bits -= this->last_bits_per_entry;
            std::size_t element = old_long & mask;
            old_long >>= this->last_bits_per_entry;

            if (new_long_free_bits <= 0) {
                new_data.push_back(new_long);
                new_long = 0;
                new_long_free_bits = 64;
            }
            new_long_free_bits -= new_element_bits;
            new_long >>= new_element_bits;
            new_long |= element << new_long_shift;
        }
        if (new_long_free_bits != 64)
            new_data.push_back(new_long);
        
        this->data = new_data;
        this->last_elems_per_long = new_elems_per_long;
        this->last_bits_per_entry = new_element_bits;
    }

    /// @brief Gets the element at the given index in the data array.
    /// @param index The index of the element (NOT the index of the long in the data array).
    /// @return The palette index of the data array.
    std::size_t get_data_at(std::size_t index) const {
        if (this->has_no_data()) return 0;
        uint8_t bits_per_entry = this->bits_per_entry();
        std::size_t data_idx = index / this->last_elems_per_long;
        uint64_t cur_long = this->data->at(data_idx);
        std::size_t position_in_long = index - data_idx * this->last_elems_per_long;
        return (std::size_t)((cur_long >> (position_in_long * bits_per_entry)) & ((1 << bits_per_entry) - 1));
    }

    /// @brief Sets the value at a given index in the data array.
    /// @param index The index of the element to set the value of (NOT the index of the long in the data array).
    /// @param value The value to set the element to.
    void set_data_at(std::size_t index, std::size_t value) {
        if (this->palette.size() == 1 && value == 0) return;
        if (this->has_no_data()) throw std::runtime_error("Can't set a value in an array that doesn't exist!");
        uint8_t bits_per_entry = this->bits_per_entry();
        std::size_t data_idx = index / this->last_elems_per_long;
        uint64_t& cur_long = this->data->at(data_idx);
        std::size_t position_in_long = index - data_idx * this->last_elems_per_long;
        uint64_t mask = ~(((1 << bits_per_entry) - 1) << position_in_long * bits_per_entry);
        cur_long &= mask;
        cur_long |= value << (position_in_long * bits_per_entry);
    }

    /// @brief Swaps the value at a given index in the data array.
    /// Effectively a more efficient combination of `get_data_at` and `set_data_at`.
    /// @param index The index of the element to swap (NOT the index of the long in the data array).
    /// @param value The value to set the element to.
    /// @return The value before the swap.
    std::size_t swap_data_at(std::size_t index, std::size_t value) {
        if (this->palette.size() == 1 && value == 0) return 0;
        if (this->has_no_data()) throw std::runtime_error("Can't swap a value in an array that doesn't exist!");
        uint8_t bits_per_entry = this->bits_per_entry();
        std::size_t data_idx = index / this->last_elems_per_long;
        uint64_t& cur_long = this->data->at(data_idx);
        std::size_t position_in_long = index % this->last_elems_per_long;
        std::size_t ret = (cur_long >> (position_in_long * bits_per_entry)) & ((1 << bits_per_entry) - 1);
        uint64_t mask = ~(((1 << bits_per_entry) - 1) << position_in_long * bits_per_entry);
        cur_long &= mask;
        cur_long |= value << (position_in_long * bits_per_entry);
        return ret;
    }
};

/// @brief A block position.
struct BlockPos {
    int32_t x, y, z;

    BlockPos() = default;
    BlockPos(int32_t x, int32_t y, int32_t z) : x(x), y(y), z(z) {}

    BlockPos to_chunk_relative() const {
        return BlockPos(this->x & 0xF, this->y, this->z & 0xF);
    }

    bool operator==(const BlockPos&) const = default;
};
template <> struct std::hash<BlockPos> {
    std::size_t operator()(const BlockPos& pos) const noexcept {
        /// TODO: is it fine to not multiply pos.y by a large prime
        /// (seeing as it's bounded in range and also often negative)?
        /// (this also applies to `BiomePos` hash)
        return pos.x * 73856093 ^ pos.y ^ pos.z * 83492791;
    }
};

/// @brief A biome position. 1:4 scaling with `BlockPos`.
struct BiomePos {
    int32_t x, y, z;

    BiomePos() = default;
    BiomePos(int32_t x, int32_t y, int32_t z) : x(x), y(y), z(z) {}

    /// @brief Converts this `BiomePos` to a `BlockPos`, scaling the coordinates appropriately.
    /// @return This `BiomePos` as a `BlockPos`.
    BlockPos to_block() const {
        return BlockPos(x << 2, y << 2, z << 2);
    }

    /// @brief Converts a `BlockPos` to a `BiomePos`, scaling the coordinates appropriately.
    /// @param pos The `BlockPos` to convert to a `BiomePos`.
    /// @return A `BiomePos` with the `BlockPos` represented in biome coordinates.
    /// @note This has to be a static method within `BiomePos` for structural reasons.
    static BiomePos from_block(const BlockPos& pos) {
        return BiomePos(pos.x >> 2, pos.y >> 2, pos.z >> 2);
    }

    bool operator==(const BiomePos&) const = default;
};
template <> struct std::hash<BiomePos> {
    std::size_t operator()(const BiomePos& pos) const noexcept {
        return pos.x * 73856093 ^ pos.y ^ pos.z * 83492791;
    }
};

/// @brief A block state.
struct BlockState {
    std::string name;
    std::unordered_map<std::string, std::string> properties;

    BlockState() = default;
    BlockState(std::string name) : name(name) {}
    BlockState(std::string name, std::unordered_map<std::string, std::string> properties) : name(name), properties(properties) {}

    /// @brief Required for `PalettedContainer`.
    /// @param other The other `BlockState`.
    /// @return Whether these `BlockState`s are equivalent (i.e. have equal names and properties).
    bool operator==(const BlockState& other) const = default;
};

/// @brief A biome.
/// @note Distinct from `std::string` because I may want to do other things with the interface.
struct Biome {
    std::string name;

    Biome() = default;
    Biome(std::string name) : name(name) {}

    /// @brief Required for `PalettedContainer`.
    /// @param other The other `Biome`.
    /// @return Whether these `Biome`s are equivalent.
    bool operator==(const Biome& other) const = default;
};

/// @brief An item.
/// @todo Add properties.
struct Item {
    /// @brief The ID of the item.
    std::string id;
};

/// @brief A section (16x16x16 area) of a chunk.
struct Section {
    /// @brief Computes the index in a hypothetical array of block states.
    /// @param pos The position to compute the index of.
    /// @return The index (a number between 0 and 4096).
    /// @note This function uses XYZ ordering, and the output is stored in binary as XXXXYYYYZZZZ.
    static std::size_t index_block(const BlockPos& pos) {
        return ((pos.x & 0xF) << 8) | ((pos.y & 0xF) << 4) | (pos.z & 0xF);
    }
    /// @brief Computes the index in a hypothetical array of biomes.
    /// @param pos The position to compute the index of.
    /// @return The index (a number between 0 and 64).
    /// @note This function uses XYZ ordering, and the output is stored in binary as XXYYZZ.
    static std::size_t index_biome(const BiomePos& pos) {
        return ((pos.x & 3) << 4) | ((pos.y & 3) << 2) | (pos.z & 3);
    }

    /// @brief Default constructor.
    /// @todo Should empty sections default to AIR for blocks and THE_VOID for biomes?
    Section() = default;
    /// @brief Constructs a `Section` consisting entirely of the given block state and biome.
    /// @param default_state The block state to fill the section with.
    /// @param default_biome The biome to fill the section with.
    Section(const BlockState& default_state, const Biome& default_biome) {
        this->blocks.fill(default_state);
        this->biomes.fill(default_biome);
    }
    /// @brief Constructs a `Section` with the given blocks and biomes.
    /// @param blocks The blocks to fill the section with.
    /// @param biomes The biomes to fill the section with.
    /// @note Blocks and biomes should be ordered in XYZ order.
    /// If unsure, read the docs for `Section::index_block` or `Section::index_biome`.
    Section(const std::array<BlockState, 4096>& blocks, const std::array<Biome, 64>& biomes) {
        this->blocks.fill(blocks);
        this->biomes.fill(biomes);

        this->blocks.shrink_to_fit();
        this->biomes.shrink_to_fit();
    }
    /// @brief Constructs a `Section` with the given blocks and biomes.
    /// @param blocks The blocks to fill the section with.
    /// @param biomes The biomes to fill the section with.
    /// @note Blocks and biomes should be ordered in XYZ order.
    /// If unsure, read the docs for `Section::index_block` or `Section::index_biome`.
    Section(const PalettedContainer<BlockState>& blocks, const PalettedContainer<Biome>& biomes) : blocks(blocks), biomes(biomes) {}

    /// @brief Gets the block state at the given position.
    /// @param pos The position (does not need to be section-relative).
    /// @return The block state at the position.
    BlockState get_block(const BlockPos& pos) const {
        return this->blocks.get(Section::index_block(pos));
    }
    /// @brief Sets the block state at the given position.
    /// @param pos The position (does not need to be section-relative).
    /// @param state The block state to set at the position.
    void set_block(const BlockPos& pos, const BlockState& state) {
        this->blocks.set(Section::index_block(pos), state);
    }
    /// @brief Swaps the block state at the given position.
    /// @param pos The position (does not need to be section-relative).
    /// @param state The block state to set at the position.
    /// @return The block state at the position before the swap.
    BlockState swap_block(const BlockPos& pos, const BlockState& state) {
        return this->blocks.swap(Section::index_block(pos), state);
    }

    /// @brief Gets the biome at the given position.
    /// @param pos The position (does not need to be section-relative).
    /// @return The biome at the position.
    Biome get_biome(const BiomePos& pos) const {
        return this->biomes.get(Section::index_biome(pos));
    }
    /// @brief Sets the biome at the given position.
    /// @param pos The position (does not need to be section-relative).
    /// @param biome The biome to set at the position.
    void set_biome(const BiomePos& pos, const Biome& biome) {
        this->biomes.set(Section::index_biome(pos), biome);
    }
    /// @brief Swaps the biome at the given position.
    /// @param pos The position (does not need to be section-relative).
    /// @param biome The biome to set at the position.
    /// @return The biome at the position before the swap.
    Biome swap_biome(const BiomePos& pos, const Biome& biome) {
        return this->biomes.swap(Section::index_biome(pos), biome);
    }

    PalettedContainer<BlockState>& get_block_container() {
        return this->blocks;
    }
    PalettedContainer<Biome>& get_biome_container() {
        return this->biomes;
    }

private:
    // Constructors are using guess values for `element_bits`.
    /// TODO: this allocation is somewhat redundant.
    PalettedContainer<BlockState> blocks;
    PalettedContainer<Biome> biomes;
};

/// @brief A block entity.
struct BlockEntity {
    virtual ~BlockEntity() = default;

    /// @brief Returns a non-owning pointer to a copy of this `BlockEntity`.
    /// @return See above.
    /// @note See also `BlockEntity::copy_unique`.
    virtual BlockEntity * copy() const = 0;
    /// @brief Returns an owning pointer to a copy of this `BlockEntity`.
    /// @return See above.
    std::unique_ptr<BlockEntity> copy_unique() const {
        return std::unique_ptr<BlockEntity>(this->copy());
    }
};

/// @brief A block entity representing a standard inventory of 27 items.
struct InventoryBlockEntity : public BlockEntity {
    /// @brief The items.
    std::array<Item, 27> items;

    InventoryBlockEntity() = default;
    InventoryBlockEntity(std::array<Item, 27> items) : items(items) {}

    virtual ~InventoryBlockEntity() = default;

    virtual BlockEntity * copy() const {
        return new InventoryBlockEntity(this->items);
    }
};

/// @brief A chunk.
struct Chunk {
    /// @brief Whether this chunk is being used by a thread.
    /// If true, do not operate on this chunk, as that may cause a data race.
    /// @note The preferred way to operate on this variable is `exchange(true)`,
    /// as that function will both return whether this chunk was in use
    /// and ensure that it is in use, which is correct if it was in use
    /// or if it was not and is therefore about to be.
    std::atomic_bool is_in_use{false};

    Chunk() = default;
    explicit Chunk(const std::array<Section, 24>& sections) : sections(sections) {}

    /// @brief Gets the block state at the given position.
    /// @param pos The position. Does not need to be chunk-relative.
    /// @return The block state at the given position.
    BlockState get_block_state(const BlockPos& pos) const {
        return this->get_section_const(pos.y).get_block(pos);
    }
    /// @brief Sets the block state at the given position.
    /// @param pos The position. Does not need to be chunk-relative.
    /// @param state The block state to set.
    void set_block_state(const BlockPos& pos, const BlockState& state) {
        this->get_section(pos.y).set_block(pos, state);
    }
    /// @brief Swaps the block state at the given position.
    /// @param pos The position. Does not need to be chunk-relative.
    /// @param state The block state to set.
    /// @return The block state before the swap.
    BlockState swap_block_state(const BlockPos& pos, const BlockState& state) {
        return this->get_section(pos.y).swap_block(pos, state);
    }

    /// @brief Gets the biome at the given position.
    /// @param pos The position. Does not need to be chunk-relative.
    /// @return The biome at the given position.
    Biome get_biome(const BiomePos& pos) const {
        return this->get_section_const(pos.y).get_biome(pos);
    }
    /// @brief Sets the biome at the given position.
    /// @param pos The position. Does not need to be chunk-relative.
    /// @param biome The biome to set.
    void set_biome(const BiomePos& pos, const Biome& biome) {
        this->get_section(pos.y).swap_biome(pos, biome);
    }
    /// @brief Swaps the biome at the given position.
    /// @param pos The position. Does not need to be chunk-relative.
    /// @param state The biome to set.
    /// @return The biome before the swap.
    Biome swap_biome(const BiomePos& pos, const Biome& biome) {
        return this->get_section(pos.y).swap_biome(pos, biome);
    }

    /// @brief Adds a block entity. Overwrites the block entity at the given position, if there is one.
    /// @param pos The position to add the block entity at.
    /// @param block_entity The block entity.
    void add_block_entity(const BlockPos& pos, const BlockEntity& block_entity) {
        this->block_entities[pos.to_chunk_relative()] = block_entity.copy_unique();
    }
    /// @brief Removes the block entity at the given position, if there is one.
    /// @param pos The position to remove the block entity from.
    void remove_block_entity(const BlockPos& pos) {
        this->block_entities.erase(pos.to_chunk_relative());
    }
    /// @brief Returns the block entity at the given position.
    /// @param pos The position to look for the block entity at.
    /// @return The block entity at the given position.
    /// @exception Throws `std::out_of_range` if there is no block entity at the given position.
    /// @note Use `has_block_entity` before this call for exception safety.
    BlockEntity& get_block_entity(const BlockPos& pos) {
        return *this->block_entities.at(pos.to_chunk_relative());
    }
    /// @brief Determines whether there is a block entity at the given position.
    /// @param pos The position.
    /// @return Whether there is a block entity at a given position.
    bool has_block_entity(const BlockPos& pos) const {
        return this->block_entities.contains(pos);
    }

    /// @brief Get a reference to the section at the given Y.
    /// @param y The block Y coordinate.
    /// @return A reference to the section at the given Y coordinate.
    Section& get_section(int32_t y) {
        return this->sections.at(y / 16 + 64);
    }
    /// @brief Same as `Chunk::get_section`, but returns a const reference instead.
    const Section& get_section_const(int32_t y) const {
        return this->sections.at(y / 16 + 64);
    }

    /// @brief Copies from another chunk into this chunk.
    /// @param other The chunk to copy from.
    void copy_from(const Chunk& other) {
        this->sections = other.sections;
        for (const auto& [k, v] : other.block_entities)
            this->block_entities[k] = v->copy_unique();
    }

private:
    std::array<Section, 24> sections;
    /// @brief Using `std::unique_ptr`s because `std::mutex` can't be copied anyways, so chunks cannot be copied.
    /// @todo Provide interfaces (maybe in `Level`) to copy chunks indirectly.
    std::unordered_map<BlockPos, std::unique_ptr<BlockEntity>> block_entities;
};

/// @brief A chunk position.
struct ChunkPos {
    int32_t x, z;

    ChunkPos() = default;
    ChunkPos(int32_t x, int32_t z) : x(x), z(z) {}

    bool operator==(const ChunkPos& other) const {
        return this->x == other.x && this->z == other.z;
    }
};
template <> struct std::hash<ChunkPos> {
    std::size_t operator()(const ChunkPos& pos) const noexcept {
        return pos.x * 73856093 ^ pos.z * 83492791;
    }
};

/// @brief A level (i.e. a world).
struct Level {
    /// @brief Default constructor with 1 worker thread.
    Level() : Level(1) {}
    /// @brief Constructs a new `Level` with the given number of worker threads.
    /// @param num_workers The number of worker threads to run tasks on.
    /// In most cases, this should either be `1` for a single-threaded `Level`,
    /// or equal to the number of cores on the host CPU for maximum speed.
    Level(std::size_t num_workers) {
        for (int i = 0; i < num_workers; ++i)
            this->add_worker();
    }

    /// @brief Basic dtor.
    /// @note Unfortunately, I could not find a way to forcefully cancel the execution of the worker threads.
    /// Therefore, this dtor may take some time to execute, as it has to wait on all workers to finish their tasks
    /// if they are running any.
    ~Level() {
        this->cancel_all_tasks();
        this->block_end();
    }

    /// @brief Gets the chunk at the given position.
    /// @param pos The position of the chunk.
    /// @return The chunk at the position. Creates it if it did not already exist.
    /// @attention This function ignores `Chunk::is_in_use`. Check that variable for thread-safety.
    /// Alternatively, use `Level::try_get_chunk`, which will not return the chunk if it is in use.
    Chunk& get_chunk(const ChunkPos& pos) {
        return this->chunks[pos];
    }

    /// @brief Sets the chunk at the given position, creating it if it does not exist.
    /// @param pos The position to set the chunk at.
    /// @param chunk The chunk to set.
    /// @note This function does not do anything if `Chunk::is_in_use` is set.
    /// It should ideally not be called on pre-existing chunks.
    void set_chunk(const ChunkPos& pos, const Chunk& chunk) {
        if (this->chunks.contains(pos) && this->chunks.at(pos).is_in_use) return;
        this->chunks[pos].copy_from(chunk);
    }

    /// @brief Schedules a task to be run.
    /// @param pos The position of the chunk passed to this task.
    /// @param task The task to run.
    void add_task(const ChunkPos& pos, std::function<void(Chunk&)> task) {
        std::lock_guard<std::mutex> guard(this->tasks_mutex);
        this->tasks.push_back({.pos=pos,.func=task});
        this->tasks_in_queue.release();
    }
    /// @brief Schedules a task to be run over all chunks.
    /// @param task The task to run.
    void add_task_for_all_chunks(std::function<void(Chunk&)> task) {
        for (const auto& [k, v] : this->chunks)
            this->add_task(k, task);
    }

    /// @brief Cancels all pending tasks. Does not stop running ones.
    void cancel_all_tasks() {
        std::lock_guard<std::mutex> guard(this->tasks_mutex);
        this->tasks.clear();
    }

    /// @brief Blocks until all pending tasks are finished.
    void block() {
        // Run all tasks in queue.
        std::size_t tasks_left = (std::size_t)-1;
        while (tasks_left != 0) {
            if (tasks_left != (std::size_t)-1)
                std::this_thread::sleep_for(std::chrono::seconds(1));
            std::lock_guard<std::mutex> guard(this->tasks_mutex);
            tasks_left = this->tasks.size();
        }
        // Terminate threads.
        this->block_end();
        // Remove stale threads and create new ones.
        std::size_t num_threads = this->workers.size();
        this->workers.clear();
        for (std::size_t i = 0; i < num_threads; ++i)
            this->add_worker();
    }

    /// @brief Blocks until all internal worker threads have finished their tasks.
    /// Afterwards, stops all workers such that they may not be re-used.
    /// @note This function will not wait for all tasks in the queue to finish.
    /// To guarantee that all submitted tasks are run, use `Level::block` instead.
    void block_end() {
        this->workers_should_stop = true;
        this->tasks_in_queue.release(this->workers.size());
        for (std::thread& worker : this->workers)
            worker.join();
    }

    /// @brief Adds a new worker thread.
    void add_worker() {
        this->workers.emplace_back(Level::worker, this);
    }

private:
    struct Task {
        ChunkPos pos;
        std::function<void(Chunk&)> func;
    };

    /// @brief Function for worker threads to execute. Should not be called directly.
    /// @param level `this` level.
    static void worker(Level * level) {
        while (!level->workers_should_stop) {
            level->tasks_in_queue.acquire();
            if (level->workers_should_stop) return;
            Task task;
            Chunk * chunk;
            {
                std::lock_guard<std::mutex> guard(level->tasks_mutex);
                task = level->tasks.front();
                level->tasks.pop_front();
                chunk = &level->chunks[task.pos];
                if (chunk->is_in_use.exchange(true)) {
                    level->tasks_in_queue.release();
                    level->tasks.push_back(task);
                    continue;
                }
            }
            task.func(*chunk);
            chunk->is_in_use = false;
        }
    }

    std::unordered_map<ChunkPos, Chunk> chunks;
    std::deque<Task> tasks;
    std::mutex tasks_mutex;
    std::vector<std::thread> workers;
    std::atomic_bool workers_should_stop{false};
    // Default value should be large enough.
    std::counting_semaphore<> tasks_in_queue{0};
};

#endif