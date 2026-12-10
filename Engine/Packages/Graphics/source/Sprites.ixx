module;

#include "generated/graphics/sprites_generated.h"

#include "flatbuffers/idl.h"

#include <core/Log.h>

#include "Core.h"

#include "ankerl/unordered_dense.h"
#include <glm/glm.hpp>

export module CR.Engine.Graphics.Sprites;

import CR.Engine.Graphics.Constants;
import CR.Engine.Graphics.Context;
import CR.Engine.Graphics.Handles;
import CR.Engine.Graphics.Materials;
import CR.Engine.Graphics.MultiDrawBuffer;
import CR.Engine.Graphics.Scissors;
import CR.Engine.Graphics.Textures;
import CR.Engine.Graphics.VertexLayout;
import CR.Engine.Graphics.InternalHandles;
import CR.Engine.Graphics.VertexBuffers;

import CR.Engine.Assets;
import CR.Engine.Core;

import std;
import std.compat;

export namespace CR::Engine::Graphics::Sprites {
	extern "C++" void Create(Core::SpanArg<const uint64_t> a_hashes, Core::SpanArg<Handles::Sprite> handles);
	extern "C++" void Delete(Core::SpanArg<const Handles::Sprite> a_sprites);
	extern "C++" void GetSizes(Core::SpanArg<const Handles::Sprite> a_sprites,
	                           Core::SpanArg<glm::uvec2> a_sizes);
	extern "C++" void GetSizes(Core::SpanArg<const uint64_t> a_spriteHashes,
	                           Core::SpanArg<glm::uvec2> a_sizes);
	extern "C++" void GetCurrentFrames(Core::SpanArg<const Handles::Sprite> a_sprites,
	                                   Core::SpanArg<uint16_t> a_frames);
	extern "C++" void AreAnimationsDone(Core::SpanArg<const Handles::Sprite> a_sprites,
	                                    Core::SpanArg<bool> a_done);

	extern "C++" void SetPositions(Core::SpanArg<const Handles::Sprite> a_sprites,
	                               Core::SpanArg<const glm::vec2> a_positions);
	extern "C++" void SetZOrders(Core::SpanArg<const Handles::Sprite> a_sprites,
	                             Core::SpanArg<const uint8_t> a_zOrders);
	extern "C++" void SetRotations(Core::SpanArg<const Handles::Sprite> a_sprites,
	                               Core::SpanArg<const float> a_rotations);
	extern "C++" void SetFrames(Core::SpanArg<const Handles::Sprite> a_sprites,
	                            Core::SpanArg<const uint16_t> a_frames);
	extern "C++" void SetColors(Core::SpanArg<const Handles::Sprite> a_sprites,
	                            Core::SpanArg<const glm::u8vec4> a_colors);
	extern "C++" void SetVisibilities(Core::SpanArg<const Handles::Sprite> a_sprites,
	                                  Core::SpanArg<const bool> a_visibilities);
	extern "C++" void SetAnimationPauses(Core::SpanArg<const Handles::Sprite> a_sprites,
	                                     Core::SpanArg<const bool> a_pauses);
	extern "C++" void SyncAnimations(Handles::Sprite a_sourceSprite,
	                                 Core::SpanArg<const Handles::Sprite> a_destSprites);
	extern "C++" void StartAnimations(Core::SpanArg<const Handles::Sprite> a_sprites);
	extern "C++" void SetScissors(Core::SpanArg<const Handles::Sprite> a_sprites,
	                              Core::SpanArg<const Handles::Scissor> a_scissors);

	void Initialize();
	void Shutdown();
	void Update();
	void Render(VkCommandBuffer& a_cmdBuffer);

}    // namespace CR::Engine::Graphics::Sprites

module :private;

namespace ceasset = CR::Engine::Assets;
namespace cecore  = CR::Engine::Core;
namespace cegraph = CR::Engine::Graphics;

namespace {
#pragma pack(push)
#pragma pack(1)
	struct Vertex {
		glm::vec2 Offset;
		glm::u16vec2 TextureFrame;
		glm::u8vec4 Color;
		glm::u16vec2 FrameSize;
		glm::mat2x2 Rotation;
		// x = scissor index
		glm::u8vec4 MaterialIndices;
	};
#pragma pack(pop)
	// Must match the sprite stride and attribute offsets in materials.json.
	static_assert(sizeof(Vertex) == 40);
	static_assert(offsetof(Vertex, MaterialIndices) == 36);
	// Scissor index is passed as a u8.
	static_assert(cegraph::Constants::c_maxScissors <= 256);

	cecore::HandlePool<cegraph::Handles::Sprite, cegraph::Constants::c_maxSprites> m_handlePool;
	std::array<cegraph::Handles::Texture, cegraph::Constants::c_maxSprites> m_textureHandles;
	std::array<glm::vec2, cegraph::Constants::c_maxSprites> m_positions;
	std::array<float, cegraph::Constants::c_maxSprites> m_rotations;
	// these aren't the display frame. its the display frame * fps divisor.
	std::array<uint32_t, cegraph::Constants::c_maxSprites> m_numFrames;
	std::array<uint32_t, cegraph::Constants::c_maxSprites> m_currentFrames;
	// actual display frames. i.e. the traditional sprite frame
	std::array<uint32_t, cegraph::Constants::c_maxSprites> m_displayFrames;
	std::array<glm::uvec2, cegraph::Constants::c_maxSprites> m_dimensions;
	std::array<uint16_t, cegraph::Constants::c_maxSprites> m_templateIndices;
	std::array<glm::u8vec4, cegraph::Constants::c_maxSprites> m_colors;
	cecore::BitSet<cegraph::Constants::c_maxSprites> m_visibilities;
	cecore::BitSet<cegraph::Constants::c_maxSprites> m_animationPauses;
	std::array<cegraph::Handles::Scissor, cegraph::Constants::c_maxSprites> m_scissors;

	// for handling sorting. simple for now. 0 is back. will need something more complex once we need to sort
	// with other systems together. perf probably so-so this way, but we don't have a ton of spritesfor now.
	std::array<uint8_t, cegraph::Constants::c_maxSprites> m_zOrder{};
	std::array<uint16_t, cegraph::Constants::c_maxSprites> m_zOrderIndices{};
	uint32_t m_zOrderCount{};
	uint32_t m_renderedSpriteCount{};

	// templates
	std::vector<std::string> m_templateNames;
	std::vector<uint64_t> m_templateHashes;
	std::vector<uint8_t> m_templateFrameRates;
	std::vector<uint64_t> m_templateTextureHashes;
	std::vector<bool> m_templateLooping;
	ankerl::unordered_dense::map<uint64_t, uint16_t> m_templateLookup;

	// GPU
	cegraph::Handles::VertexBuffer m_vertBuffer;
	cegraph::Handles::Material m_material;
}    // namespace

void cegraph::Sprites::Create(cecore::SpanArg<const uint64_t> a_hashes,
                              cecore::SpanArg<Handles::Sprite> handles) {
	CR_ASSERT(a_hashes.size() == handles.size(), "bad arguments");
	CR_ASSERT(m_handlePool.available() >= a_hashes.size(), "ran out of Sprites");

	m_handlePool.acquire(handles);

	for(uint32_t i = 0; i < a_hashes.size(); ++i) {
		auto spriteTemplate = m_templateLookup.find(a_hashes[i]);
		CR_ASSERT(spriteTemplate != m_templateLookup.end(), "Couldn't find sprite template");
		uint64_t textureHash = m_templateTextureHashes[spriteTemplate->second];

		auto textureHandle = cegraph::Textures::GetHandle(textureHash);
		CR_ASSERT(textureHandle.isValid(), "couldn't find requested texture for sprite");
		m_textureHandles[handles[i]] = textureHandle;

		m_templateIndices[handles[i]] = spriteTemplate->second;
		if(m_templateFrameRates[spriteTemplate->second] == 0) {
			m_numFrames[handles[i]] = ((uint16_t)cegraph::Textures::GetNumFrames(textureHandle) *
			                           cegraph::Constants::c_designRefreshRate);
		} else {
			m_numFrames[handles[i]] = ((uint16_t)cegraph::Textures::GetNumFrames(textureHandle) *
			                           cegraph::Constants::c_designRefreshRate) /
			                          m_templateFrameRates[spriteTemplate->second];
		}

		m_currentFrames[handles[i]] = 0;
		m_dimensions[handles[i]]    = Textures::GetDimensions(textureHandle);
		m_rotations[handles[i]]     = 0.0f;
		m_positions[handles[i]]     = glm::vec2{0.0f, 0.0f};
		m_colors[handles[i]]        = glm::u8vec4{255, 255, 255, 255};
		m_zOrder[handles[i]]        = 0;
		m_visibilities.insert(handles[i]);
		m_scissors[handles[i]] = cegraph::GetContext().DefaultScissor;
	}
}

void cegraph::Sprites::Delete(cecore::SpanArg<const Handles::Sprite> a_sprites) {
	m_handlePool.release(a_sprites);
}

void cegraph::Sprites::Initialize() {
	m_material = cegraph::Materials::GetMaterial("sprite");
	CR_ASSERT(m_material.isValid(), "Failed to get sprite material");

	flatbuffers::Parser parser = ceasset::GetData(cecore::C_Hash64("Graphics/sprites.json"), SCHEMAS_SPRITES);
	auto spritesfb             = Flatbuffers::GetSprites(parser.builder_.GetBufferPointer());

	const auto& sprites = *spritesfb->sprites();

	m_templateNames.reserve(sprites.size());
	m_templateHashes.reserve(sprites.size());
	m_templateFrameRates.reserve(sprites.size());
	m_templateLooping.reserve(sprites.size());
	for(uint16_t i = 0; i < sprites.size(); ++i) {
		m_templateNames.emplace_back(sprites[i]->name()->c_str());
		uint64_t hash = cecore::Hash64(sprites[i]->name()->c_str());
		m_templateHashes.emplace_back(hash);
		switch(sprites[i]->frame_rate()) {
			case cegraph::Flatbuffers::FrameRate::FPS60:
				m_templateFrameRates.emplace_back(60);
				break;
			case cegraph::Flatbuffers::FrameRate::FPS30:
				m_templateFrameRates.emplace_back(30);
				break;
			case cegraph::Flatbuffers::FrameRate::FPS20:
				m_templateFrameRates.emplace_back(20);
				break;
			case cegraph::Flatbuffers::FrameRate::FPS15:
				m_templateFrameRates.emplace_back(15);
				break;
			case cegraph::Flatbuffers::FrameRate::FPS12:
				m_templateFrameRates.emplace_back(12);
				break;
			case cegraph::Flatbuffers::FrameRate::FPS10:
				m_templateFrameRates.emplace_back(10);
				break;
			case cegraph::Flatbuffers::FrameRate::FPS0:
				m_templateFrameRates.emplace_back(0);
				break;
			default:
				CR_ASSERT(false, "Unknown sprite frame rate");
				m_templateFrameRates.emplace_back(0);
				break;
		}
		m_templateTextureHashes.emplace_back(cecore::Hash64(sprites[i]->texture()->c_str()));
		m_templateLooping.emplace_back(sprites[i]->looping());
		m_templateLookup[hash] = i;
	}

	Vertex dummy;
	cegraph::VertexLayout vertLayout;
	vertLayout.AddVariable(dummy.Offset);
	vertLayout.AddVariable(dummy.TextureFrame);
	vertLayout.AddVariable(dummy.Color);
	vertLayout.AddVariable(dummy.FrameSize);
	vertLayout.AddVariable(dummy.Rotation);
	vertLayout.AddVariable(dummy.MaterialIndices);
	m_vertBuffer = VertexBuffers::Create(vertLayout, Constants::c_maxSprites);
}

void cegraph::Sprites::Shutdown() {
	if(!m_handlePool.full()) {
		for(auto handle : m_handlePool) {
			CR_WARN("Sprite not freed: {}", m_templateNames[m_templateIndices[handle]].c_str());
		}
		CR_ERROR("Sprites weren't all freed before shutdown");
	}

	VertexBuffers::Release(m_vertBuffer);
}

void cegraph::Sprites::SetPositions(cecore::SpanArg<const Handles::Sprite> a_sprites,
                                    cecore::SpanArg<const glm::vec2> a_positions) {
	CR_ASSERT(a_sprites.size() == a_positions.size(), "Sprites SetPositions bad arguments");
	for(uint32_t i = 0; i < a_sprites.size(); ++i) {
		CR_ASSERT(m_handlePool.isValid(a_sprites[i]), "Sprite doesn't exist");
		m_positions[a_sprites[i]] = a_positions[i];
	}
}

void cegraph::Sprites::SetZOrders(cecore::SpanArg<const Handles::Sprite> a_sprites,
                                  cecore::SpanArg<const uint8_t> a_zOrders) {
	CR_ASSERT(a_sprites.size() == a_zOrders.size(), "Sprites SetZOrders bad arguments");
	for(uint32_t i = 0; i < a_sprites.size(); ++i) {
		CR_ASSERT(m_handlePool.isValid(a_sprites[i]), "Sprite doesn't exist");
		m_zOrder[a_sprites[i]] = a_zOrders[i];
	}
}

void cegraph::Sprites::SetRotations(cecore::SpanArg<const Handles::Sprite> a_sprites,
                                    cecore::SpanArg<const float> a_rotations) {
	CR_ASSERT(a_sprites.size() == a_rotations.size(), "Sprites SetRotations bad arguments");
	for(uint32_t i = 0; i < a_sprites.size(); ++i) {
		CR_ASSERT(m_handlePool.isValid(a_sprites[i]), "Sprite doesn't exist");
		m_rotations[a_sprites[i]] = a_rotations[i];
	}
}
extern "C++" void cegraph::Sprites::SetFrames(cecore::SpanArg<const Handles::Sprite> a_sprites,
                                              cecore::SpanArg<const uint16_t> a_frames) {
	CR_ASSERT(a_sprites.size() == a_frames.size(), "Sprites SetFrame bad arguments");
	for(uint32_t i = 0; i < a_sprites.size(); ++i) {
		CR_ASSERT(m_handlePool.isValid(a_sprites[i]), "Sprite doesn't exist");
		m_currentFrames[a_sprites[i]] = a_frames[i] * cegraph::GetContext().DisplayTicksPerFrame;
	}
}

extern "C++" void cegraph::Sprites::SetColors(cecore::SpanArg<const Handles::Sprite> a_sprites,
                                              cecore::SpanArg<const glm::u8vec4> a_colors) {
	CR_ASSERT(a_sprites.size() == a_colors.size(), "Sprites SetColors bad arguments");
	for(uint32_t i = 0; i < a_sprites.size(); ++i) {
		CR_ASSERT(m_handlePool.isValid(a_sprites[i]), "Sprite doesn't exist");
		m_colors[a_sprites[i]] = a_colors[i];
	}
}

extern "C++" void cegraph::Sprites::SetVisibilities(cecore::SpanArg<const Handles::Sprite> a_sprites,
                                                    cecore::SpanArg<const bool> a_visibilities) {
	CR_ASSERT(a_sprites.size() == a_visibilities.size(), "Sprites SetVisibilities bad arguments");
	for(uint32_t i = 0; i < a_sprites.size(); ++i) {
		CR_ASSERT(m_handlePool.isValid(a_sprites[i]), "Sprite doesn't exist");
		if(a_visibilities[i]) {
			m_visibilities.insert(a_sprites[i]);
		} else {
			m_visibilities.erase(a_sprites[i]);
		}
	}
}

extern "C++" void cegraph::Sprites::SetAnimationPauses(cecore::SpanArg<const Handles::Sprite> a_sprites,
                                                       cecore::SpanArg<const bool> a_pauses) {
	CR_ASSERT(a_sprites.size() == a_pauses.size(), "Sprites SetAnimationPause bad arguments");
	for(uint32_t i = 0; i < a_sprites.size(); ++i) {
		CR_ASSERT(m_handlePool.isValid(a_sprites[i]), "Sprite doesn't exist");
		if(a_pauses[i]) {
			m_animationPauses.insert(a_sprites[i]);
		} else {
			m_animationPauses.erase(a_sprites[i]);
		}
	}
}

void cegraph::Sprites::Update() {
	auto mapping        = VertexBuffers::Map(m_vertBuffer);
	Vertex* spriteProps = (Vertex*)mapping.Data;

	// figure out our zorder. maybe switch to pdqsort in future. or don't sort maybe, do something else.
	m_zOrderCount = 0;
	for(uint16_t sprite : m_handlePool) { m_zOrderIndices[m_zOrderCount++] = sprite; }
	std::stable_sort(m_zOrderIndices.begin(), m_zOrderIndices.begin() + m_zOrderCount,
	                 [](uint16_t a, uint16_t b) { return m_zOrder[a] < m_zOrder[b]; });

	// Must match the transform in sprite.vert, rotation is applied around the center in unit space, before
	// scaling by frame size.
	auto clipped = [](uint16_t a_sprite, const glm::mat2& a_rot) {
		constexpr std::array<glm::vec2, 4> corners{glm::vec2{0.0f, 0.0f}, glm::vec2{1.0f, 0.0f},
		                                           glm::vec2{0.0f, 1.0f}, glm::vec2{1.0f, 1.0f}};

		glm::vec2 size = glm::vec2(m_dimensions[a_sprite]);
		glm::vec2 min{std::numeric_limits<float>::max()};
		glm::vec2 max{std::numeric_limits<float>::lowest()};
		for(const auto& corner : corners) {
			glm::vec2 pos = (a_rot * (corner - 0.5f) + 0.5f) * size + m_positions[a_sprite];
			min           = glm::min(min, pos);
			max           = glm::max(max, pos);
		}

		glm::vec4 rect = glm::vec4(Scissors::GetScissor(m_scissors[a_sprite]));
		return max.x <= rect.x || min.x >= rect.x + rect.z || max.y <= rect.y || min.y >= rect.y + rect.w;
	};

	m_renderedSpriteCount = 0;
	for(uint16_t i = 0; i < m_zOrderCount; ++i) {
		uint16_t sprite = m_zOrderIndices[i];
		if(!m_visibilities.contains(sprite)) { continue; }
		if(m_templateFrameRates[m_templateIndices[sprite]] != 0) {
			if(!m_animationPauses.contains(sprite)) {
				m_currentFrames[sprite] += cegraph::GetContext().DisplayTicksPerFrame;
				if(m_currentFrames[sprite] >= m_numFrames[sprite]) {
					if(m_templateLooping[m_templateIndices[sprite]]) {
						m_currentFrames[sprite] -= m_numFrames[sprite];
					} else {
						m_currentFrames[sprite] = m_numFrames[sprite] - 1;
					}
				}
			}
			m_displayFrames[sprite] =
			    m_currentFrames[sprite] /
			    (cegraph::Constants::c_designRefreshRate / m_templateFrameRates[m_templateIndices[sprite]]);
		} else {
			m_displayFrames[sprite] = m_currentFrames[sprite] / cegraph::GetContext().DisplayTicksPerFrame;
		}

		float sinAngle = sin(m_rotations[sprite]);
		float cosAngle = cos(m_rotations[sprite]);

		glm::mat2 rot = glm::mat2{cosAngle, -sinAngle, sinAngle, cosAngle};

		if(clipped(sprite, rot)) { continue; }
		++m_renderedSpriteCount;

		spriteProps->Offset          = m_positions[sprite];
		spriteProps->TextureFrame    = {m_textureHandles[sprite], m_displayFrames[sprite]};
		spriteProps->Color           = m_colors[sprite];
		spriteProps->FrameSize       = m_dimensions[sprite];
		spriteProps->Rotation        = rot;
		spriteProps->MaterialIndices = glm::u8vec4{(uint8_t)m_scissors[sprite], 0, 0, 0};

		++spriteProps;
	}
}

void cegraph::Sprites::Render(VkCommandBuffer& a_cmdBuffer) {
	Materials::Bind(m_material, a_cmdBuffer);
	VertexBuffers::Bind(m_vertBuffer, a_cmdBuffer);

	auto drawMap  = MultiDrawBuffer::Map(m_renderedSpriteCount);
	auto commands = drawMap.Data;
	for(uint32_t i = 0; i < m_renderedSpriteCount; ++i) {
		commands->vertexCount   = 4;
		commands->instanceCount = 1;
		commands->firstVertex   = 0;
		commands->firstInstance = i;
		++commands;
	}
	vkCmdDrawIndirect(a_cmdBuffer, drawMap.Buffer, 0, m_renderedSpriteCount, sizeof(VkDrawIndirectCommand));
}

void cegraph::Sprites::GetSizes(cecore::SpanArg<const Handles::Sprite> a_sprites,
                                cecore::SpanArg<glm::uvec2> a_sizes) {
	CR_ASSERT(a_sprites.size() == a_sizes.size(), "Sprites GetSizes bad arguments");
	for(uint32_t i = 0; i < a_sprites.size(); ++i) {
		CR_ASSERT(m_handlePool.isValid(a_sprites[i]), "Sprite doesn't exist");
		a_sizes[i] = m_dimensions[a_sprites[i]];
	}
}

void cegraph::Sprites::GetSizes(cecore::SpanArg<const uint64_t> a_spriteHashes,
                                cecore::SpanArg<glm::uvec2> a_sizes) {
	CR_ASSERT(a_spriteHashes.size() == a_sizes.size(), "Sprites GetSizes bad arguments");
	for(uint32_t i = 0; i < a_spriteHashes.size(); ++i) {
		auto spriteTemplate = m_templateLookup.find(a_spriteHashes[i]);
		CR_ASSERT(spriteTemplate != m_templateLookup.end(), "Couldn't find sprite template");
		uint64_t textureHash = m_templateTextureHashes[spriteTemplate->second];

		auto textureHandle = cegraph::Textures::GetHandle(textureHash);
		CR_ASSERT(textureHandle.isValid(), "couldn't find requested texture for sprite");

		a_sizes[i] = cegraph::Textures::GetDimensions(textureHandle);
	}
}

void cegraph::Sprites::SyncAnimations(Handles::Sprite a_sourceSprite,
                                      cecore::SpanArg<const Handles::Sprite> a_destSprites) {
	CR_ASSERT(m_handlePool.isValid(a_sourceSprite), "Sprite doesn't exist");
	for(uint32_t i = 0; i < a_destSprites.size(); ++i) {
		CR_ASSERT(m_handlePool.isValid(a_destSprites[i]), "Sprite doesn't exist");
		CR_ASSERT(m_templateIndices[a_sourceSprite] == m_templateIndices[a_destSprites[i]],
		          "Can't sync animations between different sprite templates");
		m_currentFrames[a_destSprites[i]] = m_currentFrames[a_sourceSprite];
		m_displayFrames[a_destSprites[i]] = m_displayFrames[a_sourceSprite];
	}
}

void cegraph::Sprites::StartAnimations(cecore::SpanArg<const Handles::Sprite> a_sprites) {
	for(uint32_t i = 0; i < a_sprites.size(); ++i) {
		CR_ASSERT(m_handlePool.isValid(a_sprites[i]), "Sprite doesn't exist");
		auto templateIndex = m_templateIndices[a_sprites[i]];
		if(m_templateLooping[templateIndex]) {
			CR_WARN("StartAnimations called on looping sprite, ignoring");
			continue;
		}
		m_currentFrames[a_sprites[i]] = 0;
		m_displayFrames[a_sprites[i]] = 0;
	}
}

void cegraph::Sprites::GetCurrentFrames(cecore::SpanArg<const Handles::Sprite> a_sprites,
                                        cecore::SpanArg<uint16_t> a_frames) {
	CR_ASSERT(a_sprites.size() == a_frames.size(), "Sprites GetCurrentFrames bad arguments");
	for(uint32_t i = 0; i < a_sprites.size(); ++i) {
		CR_ASSERT(m_handlePool.isValid(a_sprites[i]), "Sprite doesn't exist");
		a_frames[i] = (uint16_t)m_displayFrames[a_sprites[i]];
	}
}

void cegraph::Sprites::AreAnimationsDone(Core::SpanArg<const Handles::Sprite> a_sprites,
                                         Core::SpanArg<bool> a_done) {
	CR_ASSERT(a_sprites.size() == a_done.size(), "Sprites AreAnimationsDone bad arguments");
	for(uint32_t i = 0; i < a_sprites.size(); ++i) {
		CR_ASSERT(m_handlePool.isValid(a_sprites[i]), "Sprite doesn't exist");
		auto templateIndex = m_templateIndices[a_sprites[i]];
		if(m_templateLooping[templateIndex]) {
			a_done[i] = false;
		} else {
			a_done[i] = m_currentFrames[a_sprites[i]] >= (m_numFrames[a_sprites[i]] - 1);
		}
	}
}

void cegraph::Sprites::SetScissors(Core::SpanArg<const Handles::Sprite> a_sprites,
                                   Core::SpanArg<const Handles::Scissor> a_scissors) {
	CR_ASSERT(a_sprites.size() == a_scissors.size(), "Sprites SetScissors bad arguments");
	for(uint32_t i = 0; i < a_sprites.size(); ++i) {
		CR_ASSERT(m_handlePool.isValid(a_sprites[i]), "Sprite doesn't exist");
		if(a_scissors[i].isValid()) {
			m_scissors[a_sprites[i]] = a_scissors[i];
		} else {
			m_scissors[a_sprites[i]] = cegraph::GetContext().DefaultScissor;
		}
	}
}
