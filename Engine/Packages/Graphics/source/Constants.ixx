export module CR.Engine.Graphics.Constants;

import std;
import std.compat;

export namespace CR::Engine::Graphics::Constants {
	inline constexpr uint32_t c_maxTextureSets = 4;
	// can be larger if needed. just have to have some max.
	inline constexpr uint32_t c_maxTexturesInASet = 256;
	inline constexpr int32_t c_maxTextures        = c_maxTexturesInASet * c_maxTextureSets;
	// can handle up to 64K if needed, some things(bitset, ect) probably need some work though. This is total
	// number created in "world", not number rendered, nor the number of "templates" in sprites.json.
	inline constexpr int32_t c_maxSprites = 4096;
	// most common monitor refresh rates are evenly divisable by this.
	inline constexpr uint32_t c_designRefreshRate = 720;
	// if need many more than this, do an optimization pass. right now we copy all to gpu every frame.
	inline constexpr uint32_t c_maxScissors = 16;
}    // namespace CR::Engine::Graphics::Constants
