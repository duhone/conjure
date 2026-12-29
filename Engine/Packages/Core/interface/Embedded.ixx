module;

#include "core/Log.h"

export module CR.Engine.Core.Embedded;

import CR.Engine.Core.Log;

import std;

export namespace CR::Engine::Core {
	// For when you need to control when construction/destruction happens, but you want the actual memory to
	// be in-situ. follows std::optional api as appropriate. intended only for member variables.
	template<typename T>
	class Embedded final {
	  public:
		Embedded() = default;
		~Embedded() { CR_ASSERT(!m_initialized, "Forgot to reset an Embedded"); }

		Embedded(const Embedded&) = delete;
		Embedded(Embedded&&)      = delete;

		Embedded& operator=(const Embedded&) = delete;
		Embedded& operator=(Embedded&&)      = delete;

		template<typename... ArgsT>
		T& emplace(ArgsT&&... a_args) {
			CR_ASSERT(!m_initialized, "Embedded already initialized");
			std::construct_at(reinterpret_cast<T*>(m_data), std::forward<ArgsT>(a_args)...);
#if CR_DEBUG || CR_RELEASE
			m_initialized = true;
#endif
			return *std::launder(reinterpret_cast<T*>(m_data));
		}

		void reset() {
			CR_ASSERT(m_initialized, "Embedded not initialized");
			std::destroy_at(reinterpret_cast<T*>(m_data));
#if CR_DEBUG || CR_RELEASE
			m_initialized = false;
#endif
		}

		T* operator->() {
			CR_ASSERT(m_initialized, "Embedded not initialized");
			return std::launder(reinterpret_cast<T*>(m_data));
		}
		const T* operator->() const {
			CR_ASSERT(m_initialized, "Embedded not initialized");
			return std::launder(reinterpret_cast<const T*>(m_data));
		}

		T& operator*() {
			CR_ASSERT(m_initialized, "Embedded not initialized");
			return *std::launder(reinterpret_cast<T*>(m_data));
		}
		const T& operator*() const {
			CR_ASSERT(m_initialized, "Embedded not initialized");
			return *std::launder(reinterpret_cast<const T*>(m_data));
		}

	  private:
#if CR_DEBUG || CR_RELEASE
		bool m_initialized{};
#endif
		alignas(T) std::byte m_data[sizeof(T)];
	};
}    // namespace CR::Engine::Core
