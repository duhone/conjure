module;

#include "core/Log.h"

// needed for windows only
#include <malloc.h>

export module CR.Engine.Core.Buffer;

import CR.Engine.Core.Literals;
import CR.Engine.Core.Log;

import std;
import std.compat;

export namespace CR::Engine::Core {
	// A raw buffer. Mostly to get around std::vector oddness for buffers, its insistence to default
	// initialize data, its weird growth rate especially at small sizes, ect. Actual buffer will always be a
	// multiple of 64 bytes regardless of its reported size. Intended for medium to large buffers. for small
	// ones just use the stack.
	// TODO: maybe add a "small" buffer optimization? 4KB? Also, for large buffers maybe consider taking
	// advantage of ability to reserve memory seperatly from commiting it. reserve address space aggressivly,
	// commit pages conservativly.
	class Buffer final {
	  public:
		Buffer() = default;
		~Buffer();

		Buffer(const Buffer&)            = delete;
		Buffer& operator=(const Buffer&) = delete;
		Buffer(Buffer&& a_other) noexcept { *this = std::move(a_other); }
		explicit Buffer(std::span<const std::byte> a_other) { *this = a_other; }
		Buffer& operator=(Buffer&& a_other) noexcept {
			if(this == &a_other) { return *this; }
			if(m_capacity > 0) {
				// std::free(m_data);
				_aligned_free(m_data);
			}

			m_data     = a_other.m_data;
			m_size     = a_other.m_size;
			m_capacity = a_other.m_capacity;

			a_other.m_data     = nullptr;
			a_other.m_size     = 0;
			a_other.m_capacity = 0;

			return *this;
		}
		Buffer& operator=(std::span<const std::byte> a_other) noexcept {
			CR_ASSERT(a_other.size() <= std::numeric_limits<uint32_t>::max(),
			          "Buffer can't be larger than 4gb");
			resize((uint32_t)a_other.size());
			if(m_size != 0) { std::memcpy(m_data, a_other.data(), a_other.size()); }

			return *this;
		}

		operator std::span<const std::byte>() const noexcept { return {m_data, m_size}; }

		const std::byte* data() const noexcept { return m_data; }
		std::byte* data() noexcept { return m_data; }
		uint32_t size() const noexcept { return m_size; }

		template<typename T>
		    requires std::is_standard_layout_v<T>
		const T* data() const noexcept {
			return (const T*)m_data;
		}

		template<typename T>
		    requires std::is_standard_layout_v<T>
		T* data() noexcept {
			return (T*)m_data;
		}

		template<typename T>
		    requires std::is_standard_layout_v<T>
		uint32_t size() const noexcept {
			return m_size / sizeof(T);
		}

		// If shrinking, actual buffer won't be shrunk, and resize is "free". use shrinkToFit if you want
		// to actually shrink in that case.
		// Use this if you know what size you need, this is preferred. Use grow instead if you don't know the
		// final size.
		void resize(uint32_t a_newSize) {
			if(a_newSize > m_capacity) [[unlikely]] { reallocate(a_newSize); }
			m_size = a_newSize;
		}

		// resize in number of T's, not bytes.
		template<typename T>
		    requires std::is_standard_layout_v<T>
		void resize(uint32_t a_newSize) {
			CR_ASSERT(a_newSize <= std::numeric_limits<uint32_t>::max() / sizeof(T),
			          "Buffer can't be larger than 4gb");
			return resize(a_newSize * sizeof(T));
		}

		// Basically resize, but you don't know what the final size is going to be. so this will resize, but
		// will grow the capacity in anticipation of more resizing soon.
		void grow(uint32_t a_newSize) {
			if(a_newSize > m_capacity) [[unlikely]] { reallocate(calcGrowth(a_newSize)); }
			m_size = a_newSize;
		}

		// grow in number of T's, not bytes.
		template<typename T>
		    requires std::is_standard_layout_v<T>
		void grow(uint32_t a_newSize) {
			CR_ASSERT(a_newSize <= std::numeric_limits<uint32_t>::max() / sizeof(T),
			          "Buffer can't be larger than 4gb");
			return grow(a_newSize * sizeof(T));
		}

		void reserve(uint32_t a_newCapacity) {
			if(a_newCapacity > m_capacity) { reallocate(a_newCapacity); }
		}

		void reserve(std::integral auto a_newCapacity) {
			CR_ASSERT(std::cmp_greater_equal(a_newCapacity, 0), "Buffer can't be negative size");
			CR_ASSERT(std::cmp_less_equal(a_newCapacity, std::numeric_limits<uint32_t>::max()),
			          "Buffer can't be larger than 4gb");
			reserve((uint32_t)a_newCapacity);
		}

		void shrinkToFit() { reallocate(m_size); }

	  private:
		uint32_t calcGrowth(uint32_t a_newSize) const noexcept;
		void reallocate(uint32_t a_newRequiredCapacity);

		std::byte* m_data{};
		uint32_t m_size{};
		uint32_t m_capacity{};
	};
}    // namespace CR::Engine::Core

module :private;

namespace crcore = CR::Engine::Core;

namespace {
	constexpr uint64_t c_maxCapacity = 0xffffffc0;
}

crcore::Buffer::~Buffer() {
	// std::free(m_data);
	// visual studio doesn't support std::aligned_alloc(and std::free with an aligned pointer)
	_aligned_free(m_data);
}

// handles growth
uint32_t crcore::Buffer::calcGrowth(uint32_t a_newSize) const noexcept {
	using namespace crcore::Literals;
	// will double in size until this size, then will grow by 50%.
	constexpr uint64_t c_doubleThreshold = (uint32_t)(128_KB);
	// once past this, start growing at 25%.
	constexpr uint64_t c_hugeThreshold = (uint32_t)(4_MB);

	uint64_t newCapacity = a_newSize;
	if(newCapacity < c_doubleThreshold) {
		newCapacity += newCapacity;
	} else if(newCapacity < c_hugeThreshold) {
		newCapacity += newCapacity / 2;
	} else {
		newCapacity += newCapacity / 4;
	}
	return (uint32_t)(std::min(newCapacity, c_maxCapacity));
}

// callers responsibility for updating m_size, we only make sure buffer is large enough for the new
// minimum needed capacity, and make sure all the old values are still there. size isn't changed. no growth
// here either, capacity will be padded to an even number of cache lines though.
void crcore::Buffer::reallocate(uint32_t a_newRequiredCapacity) {
	CR_ASSERT(a_newRequiredCapacity <= c_maxCapacity, "Buffer can't be larger than just under 4gb");
	// always an even number of cache lines as well.
	uint32_t newCapacity = (uint32_t)(((uint64_t)a_newRequiredCapacity + 63) & 0xffffffc0);
	if(m_capacity == newCapacity) {
		// nothing to do
		return;
	}
	if(newCapacity == 0) {
		// std::free(m_data);
		// visual studio doesn't support std::aligned_alloc(and std::free with an aligned pointer)
		_aligned_free(m_data);
		m_data     = nullptr;
		m_capacity = newCapacity;
		return;
	}

	// windows doesn't support std::aligned_alloc(and std::free with an aligned pointer)
	// m_data = std::aligned_alloc(64, roundedSize);
	std::byte* newData = (std::byte*)_aligned_malloc(newCapacity, 64);
	CR_ASSERT_ALWAYS(newData != nullptr, "ran out of memory");
	if(m_size != 0) { memcpy(newData, m_data, std::min(m_size, newCapacity)); }
	_aligned_free(m_data);

	m_data     = newData;
	m_capacity = newCapacity;
}
