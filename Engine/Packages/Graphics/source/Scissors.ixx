module;

#include "Core.h"

#include <core/Log.h>

export module CR.Engine.Graphics.Scissors;

import CR.Engine.Graphics.Constants;
import CR.Engine.Graphics.Handles;

import CR.Engine.Core;

import std;
import std.compat;

export namespace CR::Engine::Graphics::Scissors {
	extern "C++" void Create(Core::SpanArg<const glm::ivec4> a_rects,
	                         Core::SpanArg<Handles::Scissor> a_scissors);
	extern "C++" void Delete(Core::SpanArg<const Handles::Scissor> a_scissors);

	// temporary
	glm::ivec4 GetScissor(Handles::Scissor a_scissor);
	void WriteScissors(std::span<glm::ivec4> a_outRects);
}    // namespace CR::Engine::Graphics::Scissors

module :private;

namespace cecore  = CR::Engine::Core;
namespace cegraph = CR::Engine::Graphics;

namespace {
	cecore::HandlePool<cegraph::Handles::Scissor, cegraph::Constants::c_maxScissors> m_handlePool;
	std::array<glm::ivec4, cegraph::Constants::c_maxScissors> m_rects;
}    // namespace

void cegraph::Scissors::Create(Core::SpanArg<const glm::ivec4> a_rects,
                               Core::SpanArg<Handles::Scissor> a_scissors) {
	CR_ASSERT(a_rects.size() == a_scissors.size(), "bad arguments");
	CR_ASSERT(m_handlePool.available() >= a_rects.size(), "ran out of Scissors");

	m_handlePool.acquire(a_scissors);

	for(uint32_t i = 0; i < a_scissors.size(); ++i) { m_rects[a_scissors[i]] = a_rects[i]; }
}

void cegraph::Scissors::Delete(cecore::SpanArg<const Handles::Scissor> a_scissors) {
	m_handlePool.release(a_scissors);
}

glm::ivec4 cegraph::Scissors::GetScissor(Handles::Scissor a_scissor) {
	CR_ASSERT(m_handlePool.isValid(a_scissor), "Scissor doesn't exist");
	return m_rects[a_scissor];
}

void cegraph::Scissors::WriteScissors(std::span<glm::ivec4> a_outRects) {
	CR_ASSERT(a_outRects.size() == Constants::c_maxScissors, "Output span is wrong size");
	memcpy(a_outRects.data(), m_rects.data(), sizeof(glm::ivec4) * Constants::c_maxScissors);
}