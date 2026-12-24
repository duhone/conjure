// This is all AI written. just intended to be run once to upscale all the
// old iphone 1 art using realesrgan. run once and then done. keeping it around
// in case ai improves and i can re-upscale again and get better results.
// Biggest issue I see with it is the text in CharTales. Its way better than
// the old lanczos3 upscaler I used back in the day for the Iphone 4 upscale.
// Its not 100% AI upscale, issues with transparency and hue. its a blend.
// Rest of this comment section is from AI.
//
// ImageUpscaler: one-shot tool that AI-upscales the WebP/PNG sprites listed
// in a JSON config (2x per side by default) with realesrgan-ncnn-vulkan or
// realcugan-ncnn-vulkan, and writes lossless WebP (or PNG) to an output
// folder under the same relative paths. Animated WebP keeps its frame
// durations and loop count.
//
//   ImageUpscaler <config.json> <output folder> [--engines <folder>] [--gpu 0]
//
// --engines is the folder holding realesrgan-ncnn-vulkan.exe with its
// models folder and/or realcugan-ncnn-vulkan.exe with its models-se,
// models-pro and models-nose folders. Only the engines the config uses
// have to be there. Defaults to the folder ImageUpscaler.exe is in.
//
// Config: one entry per image, paths relative to the config's folder.
// "defaults" is optional, and every image entry can override any of its
// fields. Unknown fields are an error, to catch typos.
//
//   {
//       "defaults": {"engine": "realesrgan", "model": "realesrgan-x4plus-anime"},
//       "images": [
//           {"path": "Menu/MenuBG.webp"},
//           {"path": "Scrapbook/TrophyNames.webp", "engine": "realcugan", "model": "pro",
//            "color_blend": 0.5, "alpha_blend": 0.5}
//       ]
//   }
//
// Fields, with defaults:
//   engine         "realesrgan" or "realcugan" ("realesrgan")
//   model          realesrgan: model name in models/ ("realesrgan-x4plus-anime")
//                  realcugan: "se", "pro" or "nose" ("se")
//   noise          realcugan only: -1 conservative, 0 none, 1..3 denoise (-1)
//   scale          target scale per side, 1..4 (2)
//   engine_scale   scale the model runs at, 2..4, or 0 to pick one (0)
//   filter         downscale filter when engine_scale > scale ("mitchell")
//   color_blend    AI weight for color vs a bicubic upscale, 0..1 (1)
//   alpha_blend    AI weight for alpha vs a bicubic upscale, 0..1 (1)
//   keep_ai_color  keep the model's hue and saturation (false)
//   border         transparent pad before upscaling, 0..256 (16)
//   format         "webp" or "png", png is stills only ("webp")
//   webp_level     lossless effort, 0 fastest .. 9 smallest (8)
// Setting engine without model or engine_scale resets those to the new
// engine's defaults, so a realesrgan default model doesn't leak into a
// realcugan entry. noise is ignored for realesrgan.
//
// Why not run the engine on the art directly? The ncnn engines are RGB
// tools, and RGB hidden under transparent pixels (usually black) bleeds
// into visible edges as dark halos. So each frame is split into
// premultiplied RGB + alpha-as-RGB, and the pair is un-premultiplied
// afterwards. Images that share an engine setup (engine, model, noise,
// engine_scale) go through the engine together in one directory-mode
// batch, color and alpha frames alike.
// A transparent border is padded on before upscaling (models behave
// badly right at the image edge) and cropped back off.
//
// Premultiply precision: the split is float until the 8-bit PNG the
// engine eats. Straight-alpha color at low alpha loses resolution
// (alpha 32 -> 33 distinct premultiplied values), so un-premultiplied
// color there is noisy. The game premultiplies again on load, which
// brings the composited error back to the rounding, about half a level.
// Color is only zeroed where alpha rounds to 0; zeroing faint but
// visible pixels would draw the dark fringe this split exists to avoid.
// Fine for final art; do not re-upscale the output as if it were a
// master.
//
// Scale handling: realesrgan-x4plus-anime only has 4x weights, so for a
// 2x target the engine runs at 4x and stb_image_resize2 downscales to
// 2x (Mitchell by default, filter can also be box/triangle/bspline/
// catmullrom/mitchell-quarter/lanczos2). realesr-animevideov3 has
// native 2x/3x/4x weights, and realcugan has 2x/3x/4x (se), 2x/3x (pro)
// or 2x (nose, no-denoise only), so those run at the target scale.
//
// Color: the models shift hue and boost saturation, most visibly on
// small text. So by default only the AI result's luma (BT.601 Y, where
// the added detail lives) is kept, and chroma (Cb/Cr) comes from a
// Catmull-Rom upscale of the source. keep_ai_color turns that off.
//
// Blend: no model handles small text well, and letter shapes that live
// in alpha come out mangled. color_blend and alpha_blend mix the result
// with a plain Catmull-Rom (bicubic) upscale of the source, in
// premultiplied space. The two weights are independent: color is
// normalized by alpha mixed with the color weight, so unequal weights
// don't skew colors at soft edges.
//
// WebP notes: decode is straight alpha (MODE_RGBA) because the split
// premultiplies itself. Encode goes through WebPAnimEncoder, lossless
// with exact=1, so animations store only changed sub-rectangles and RGB
// under transparent pixels isn't rewritten. libwebp always stores a
// single-frame animation as a still image. Encoding is the slow part, so
// files are written on one worker thread per core, and --webp-level
// trades file size for speed. Level 9 is roughly 18x slower than the
// default 8 for files about 2% smaller.

#include <core/Core.h>

// Must come before CLI11, or its textual <ranges> include collides with the std module (C2374).
#include <simdjson.h>

#include <cli11/CLI11.hpp>

#include <stb/stb_image.h>
#include <stb/stb_image_write.h>
#include <stb_image_resize/stb_image_resize2.h>

#include <webp/decode.h>
#include <webp/demux.h>
#include <webp/encode.h>
#include <webp/mux.h>

import CR.Engine;

import std;
import std.compat;

using namespace std::chrono_literals;
namespace fs     = std::filesystem;
namespace cecore = CR::Engine::Core;
namespace ceplat = CR::Engine::Platform;

// Alpha below this rounds to 0 in the 8-bit output, so color there is meaningless.
constexpr float c_transparentAlpha = 0.5f;
constexpr auto c_engineTimeout     = 24h;

struct Image {
	int32_t Width{0};
	int32_t Height{0};
	int32_t Channels{0};
	std::vector<float> Pixels;    // row-major, 0..255 range

	Image() = default;
	Image(int32_t a_width, int32_t a_height, int32_t a_channels) :
	    Width(a_width), Height(a_height), Channels(a_channels),
	    Pixels((size_t)a_width * a_height * a_channels, 0.0f) {}

	float& At(int32_t a_x, int32_t a_y, int32_t a_channel) {
		return Pixels[((size_t)a_y * Width + a_x) * Channels + a_channel];
	}
	float At(int32_t a_x, int32_t a_y, int32_t a_channel) const {
		return Pixels[((size_t)a_y * Width + a_x) * Channels + a_channel];
	}
};

struct Animation {
	std::vector<Image> Frames;           // RGBA, straight alpha
	std::vector<int32_t> DurationsMs;    // per frame; 0 for stills
	int32_t LoopCount{0};                // 0 = forever
};

struct FrameSize {
	int32_t Width{0};
	int32_t Height{0};
};

enum class EngineType { RealESRGAN, RealCUGAN };

// Images with the same setup go through the engine in one batch.
struct EngineSetup {
	EngineType Engine{EngineType::RealESRGAN};
	std::string Model;    // empty = the engine's default
	int32_t Noise{-1};    // realcugan only
	int32_t Scale{0};     // 0 = pick from the model and target scale

	auto operator<=>(const EngineSetup&) const = default;
};

// One image entry of the config, with defaults applied.
struct ImageSettings {
	fs::path Path;    // relative to the config's folder
	EngineSetup Engine;
	int32_t Scale{2};
	int32_t Border{16};
	stbir_filter Filter{STBIR_FILTER_MITCHELL};
	float ColorBlend{1.0f};
	float AlphaBlend{1.0f};
	bool KeepAIColor{false};
	bool WritePNG{false};
	int32_t WebPLevel{8};
};

// Everything needed to rebuild one output file once the engine has run. Source pixels are dropped
// after they are written to the engine's input folder, so only one file per worker is in memory.
struct Job {
	ImageSettings Settings;
	fs::path Source;
	fs::path Dest;
	fs::path EngineOutput;    // folder the engine wrote this image's frames to
	size_t FirstFrame{0};     // index into the engine batch
	std::vector<FrameSize> FrameSizes;
	std::vector<int32_t> DurationsMs;
	int32_t LoopCount{0};
};

static std::vector<uint8_t> ToBytes(const Image& a_image) {
	std::vector<uint8_t> bytes(a_image.Pixels.size());
	for(size_t i = 0; i < a_image.Pixels.size(); ++i) {
		bytes[i] = (uint8_t)std::lround(std::clamp(a_image.Pixels[i], 0.0f, 255.0f));
	}
	return bytes;
}

static Image FromBytes(const uint8_t* a_bytes, int32_t a_width, int32_t a_height, int32_t a_channels) {
	Image image(a_width, a_height, a_channels);
	for(size_t i = 0; i < image.Pixels.size(); ++i) { image.Pixels[i] = (float)a_bytes[i]; }
	return image;
}

static std::string RgbFrameName(size_t a_frame) {
	return std::format("{:05}_rgb.png", a_frame);
}

static std::string AlphaFrameName(size_t a_frame) {
	return std::format("{:05}_a.png", a_frame);
}

static std::string Quote(const std::string& a_string) {
	return std::format("\"{}\"", a_string);
}

static std::string ToLower(std::string a_string) {
	std::ranges::transform(a_string, a_string.begin(),
	                       [](unsigned char a_char) { return (char)std::tolower(a_char); });
	return a_string;
}

static std::string LowerExt(const fs::path& a_path) {
	return ToLower(a_path.extension().string());
}

static bool WriteFile(const fs::path& a_path, std::span<const uint8_t> a_data) {
	std::error_code ec;
	if(a_path.has_parent_path()) { fs::create_directories(a_path.parent_path(), ec); }
	cecore::FileHandle file(a_path, true);
	if(!file.asFile() || std::fwrite(a_data.data(), 1, a_data.size(), file.asFile()) != a_data.size()) {
		CR_WARN("Failed to write {}", a_path.string());
		return false;
	}
	return true;
}

// ---------------------------------------------------------------- WebP I/O

static bool LoadWebP(const fs::path& a_path, Animation& a_out) {
	ceplat::MemoryMappedFile file(a_path);
	if(file.empty()) {
		CR_WARN("Failed to read {}", a_path.string());
		return false;
	}

	WebPData webpData;
	WebPDataInit(&webpData);
	webpData.bytes = (const uint8_t*)file.data();
	webpData.size  = file.size();

	WebPAnimDecoderOptions options;
	if(!WebPAnimDecoderOptionsInit(&options)) {
		CR_WARN("libwebp decoder version mismatch");
		return false;
	}
	options.use_threads = 1;
	options.color_mode  = MODE_RGBA;    // straight alpha; the split premultiplies itself

	WebPAnimDecoder* decoder = WebPAnimDecoderNew(&webpData, &options);
	if(!decoder) {
		CR_WARN("{} is not a valid WebP file", a_path.string());
		return false;
	}
	defer({ WebPAnimDecoderDelete(decoder); });

	WebPAnimInfo info;
	if(!WebPAnimDecoderGetInfo(decoder, &info)) {
		CR_WARN("{} is not a valid WebP file", a_path.string());
		return false;
	}
	a_out.LoopCount = (int32_t)info.loop_count;

	int32_t prevTimestamp = 0;
	while(WebPAnimDecoderHasMoreFrames(decoder)) {
		uint8_t* buffer   = nullptr;
		int32_t timestamp = 0;
		if(!WebPAnimDecoderGetNext(decoder, &buffer, &timestamp)) {
			CR_WARN("Failed to decode frame {} of {}", a_out.Frames.size(), a_path.string());
			return false;
		}
		// Decoded frames are always the full canvas, already composited with earlier frames.
		a_out.Frames.push_back(FromBytes(buffer, (int32_t)info.canvas_width, (int32_t)info.canvas_height, 4));
		// timestamp is the end time of the frame just decoded.
		a_out.DurationsMs.push_back(timestamp - prevTimestamp);
		prevTimestamp = timestamp;
	}

	if(a_out.Frames.empty()) {
		CR_WARN("{} has no frames", a_path.string());
		return false;
	}
	return true;
}

static bool SaveWebP(const fs::path& a_path, const Animation& a_anim, int32_t a_level) {
	const Image& first = a_anim.Frames.front();

	WebPAnimEncoderOptions options;
	if(!WebPAnimEncoderOptionsInit(&options)) {
		CR_WARN("libwebp encoder version mismatch");
		return false;
	}
	options.anim_params.loop_count = a_anim.LoopCount;
	options.anim_params.bgcolor    = 0x00000000;
	options.minimize_size          = 1;

	WebPAnimEncoder* encoder = WebPAnimEncoderNew(first.Width, first.Height, &options);
	if(!encoder) {
		CR_WARN("Failed to create WebP encoder for {}", a_path.string());
		return false;
	}
	defer({ WebPAnimEncoderDelete(encoder); });

	WebPConfig config;
	if(!WebPConfigInit(&config) || !WebPConfigLosslessPreset(&config, a_level)) {
		CR_WARN("libwebp encoder version mismatch");
		return false;
	}
	config.exact = 1;
	if(!WebPValidateConfig(&config)) {
		CR_WARN("Invalid WebP encoder config");
		return false;
	}

	int32_t timestamp = 0;
	for(size_t i = 0; i < a_anim.Frames.size(); ++i) {
		const Image& frame         = a_anim.Frames[i];
		std::vector<uint8_t> bytes = ToBytes(frame);

		WebPPicture picture;
		if(!WebPPictureInit(&picture)) {
			CR_WARN("libwebp encoder version mismatch");
			return false;
		}
		picture.width    = frame.Width;
		picture.height   = frame.Height;
		picture.use_argb = 1;
		defer({ WebPPictureFree(&picture); });

		if(!WebPPictureImportRGBA(&picture, bytes.data(), frame.Width * 4) ||
		   !WebPAnimEncoderAdd(encoder, &picture, timestamp, &config)) {
			CR_WARN("Failed to encode frame {} of {}: {}", i, a_path.string(),
			        WebPAnimEncoderGetError(encoder));
			return false;
		}
		timestamp += a_anim.DurationsMs[i];
	}
	// A final null frame sets the duration of the last real frame.
	if(!WebPAnimEncoderAdd(encoder, nullptr, timestamp, nullptr)) {
		CR_WARN("Failed to finish encoding {}: {}", a_path.string(), WebPAnimEncoderGetError(encoder));
		return false;
	}

	WebPData assembled;
	WebPDataInit(&assembled);
	if(!WebPAnimEncoderAssemble(encoder, &assembled)) {
		CR_WARN("Failed to assemble {}: {}", a_path.string(), WebPAnimEncoderGetError(encoder));
		return false;
	}
	defer({ WebPDataClear(&assembled); });

	return WriteFile(a_path, {assembled.bytes, assembled.size});
}

// ---------------------------------------------------------------- PNG I/O

static bool LoadPNG(const fs::path& a_path, int32_t a_channels, Image& a_out) {
	if(!fs::is_regular_file(a_path)) {
		CR_WARN("{} does not exist", a_path.string());
		return false;
	}
	ceplat::MemoryMappedFile file(a_path);
	if(file.empty()) {
		CR_WARN("Failed to read {}", a_path.string());
		return false;
	}

	int32_t width        = 0;
	int32_t height       = 0;
	int32_t fileChannels = 0;
	uint8_t* data = stbi_load_from_memory((const stbi_uc*)file.data(), (int32_t)file.size(), &width, &height,
	                                      &fileChannels, a_channels);
	if(!data) {
		CR_WARN("Failed to decode {}: {}", a_path.string(), stbi_failure_reason());
		return false;
	}
	defer({ stbi_image_free(data); });

	a_out = FromBytes(data, width, height, a_channels);
	return true;
}

static bool SavePNG(const fs::path& a_path, const Image& a_image) {
	std::vector<uint8_t> bytes = ToBytes(a_image);
	std::vector<uint8_t> encoded;
	auto append = [](void* a_context, void* a_data, int32_t a_size) {
		auto* out   = (std::vector<uint8_t>*)a_context;
		auto* begin = (const uint8_t*)a_data;
		out->insert(out->end(), begin, begin + a_size);
	};
	if(!stbi_write_png_to_func(append, &encoded, a_image.Width, a_image.Height, a_image.Channels,
	                           bytes.data(), a_image.Width * a_image.Channels)) {
		CR_WARN("Failed to encode {}", a_path.string());
		return false;
	}
	return WriteFile(a_path, encoded);
}

static bool LoadSource(const fs::path& a_path, Animation& a_out) {
	if(LowerExt(a_path) == ".webp") { return LoadWebP(a_path, a_out); }
	Image still;
	if(!LoadPNG(a_path, 4, still)) { return false; }
	a_out.Frames.push_back(std::move(still));
	a_out.DurationsMs.push_back(0);
	return true;
}

// ------------------------------------------------------- alpha split/join

static void SplitPremultiplied(const Image& a_rgba, int32_t a_border, Image& a_premul, Image& a_alpha) {
	a_premul = Image(a_rgba.Width + 2 * a_border, a_rgba.Height + 2 * a_border, 3);
	a_alpha  = Image(a_rgba.Width + 2 * a_border, a_rgba.Height + 2 * a_border, 3);
	for(int32_t y = 0; y < a_rgba.Height; ++y) {
		for(int32_t x = 0; x < a_rgba.Width; ++x) {
			float alpha = a_rgba.At(x, y, 3);
			for(int32_t c = 0; c < 3; ++c) {
				a_premul.At(x + a_border, y + a_border, c) = a_rgba.At(x, y, c) * alpha / 255.0f;
				a_alpha.At(x + a_border, y + a_border, c)  = alpha;
			}
		}
	}
}

// Inverse of SplitPremultiplied, cropping the (scaled) border.
static Image JoinPremultiplied(const Image& a_premul, const Image& a_alpha, int32_t a_border) {
	Image out(a_premul.Width - 2 * a_border, a_premul.Height - 2 * a_border, 4);
	for(int32_t y = 0; y < out.Height; ++y) {
		for(int32_t x = 0; x < out.Width; ++x) {
			int32_t sx = x + a_border;
			int32_t sy = y + a_border;
			// The engine and the downscale filter can both push alpha slightly outside 0..255.
			float alpha = std::clamp(
			    (a_alpha.At(sx, sy, 0) + a_alpha.At(sx, sy, 1) + a_alpha.At(sx, sy, 2)) / 3.0f, 0.0f, 255.0f);
			out.At(x, y, 3) = alpha;
			if(alpha < c_transparentAlpha) { continue; }
			for(int32_t c = 0; c < 3; ++c) {
				out.At(x, y, c) = std::clamp(a_premul.At(sx, sy, c) * 255.0f / alpha, 0.0f, 255.0f);
			}
		}
	}
	return out;
}

// ------------------------------------------------------- downscale (stb)

// Mitchell (B=C=1/3) is stb's own downsample default and rings much less
// than Catmull-Rom or Lanczos-2 while staying sharper than B-spline/box.
// Note stb's naming: STBIR_FILTER_LANCZOS4 is Lanczos with 2 lobes,
// i.e. Lanczos-2 in a= terminology.
static const std::map<std::string, stbir_filter> c_filters{
    {"mitchell", STBIR_FILTER_MITCHELL},
    {"mitchell-quarter", STBIR_FILTER_MITCHELL_QUARTER},
    {"catmullrom", STBIR_FILTER_CATMULLROM},
    {"bspline", STBIR_FILTER_CUBICBSPLINE},
    {"box", STBIR_FILTER_BOX},
    {"triangle", STBIR_FILTER_TRIANGLE},
    {"lanczos2", STBIR_FILTER_LANCZOS4},
};

static bool Resize(const Image& a_in, int32_t a_width, int32_t a_height, stbir_filter a_filter,
                   Image& a_out) {
	a_out                     = Image(a_width, a_height, a_in.Channels);
	stbir_pixel_layout layout = a_in.Channels == 4 ? STBIR_RGBA_PM :
	                            a_in.Channels == 3 ? STBIR_RGB :
	                                                 STBIR_1CHANNEL;
	void* result = stbir_resize(a_in.Pixels.data(), a_in.Width, a_in.Height,
	                            (stbir_int64)a_in.Width * a_in.Channels * sizeof(float), a_out.Pixels.data(),
	                            a_width, a_height, (stbir_int64)a_width * a_in.Channels * sizeof(float),
	                            layout, STBIR_TYPE_FLOAT, STBIR_EDGE_CLAMP, a_filter);
	if(!result) {
		CR_WARN("Failed to resize {}x{} to {}x{}", a_in.Width, a_in.Height, a_width, a_height);
		return false;
	}
	return true;
}

// Plain Catmull-Rom (bicubic) upscale of a straight RGBA source, premultiplied. The AI result is color
// corrected against it and blended with it. Clamped to valid premultiplied values: alpha 0..255, color
// 0..alpha.
static bool UpscaleSource(const Image& a_source, int32_t a_width, int32_t a_height, Image& a_out) {
	Image premul(a_source.Width, a_source.Height, 4);
	for(size_t i = 0; i < premul.Pixels.size(); i += 4) {
		float alpha = a_source.Pixels[i + 3];
		for(size_t c = 0; c < 3; ++c) { premul.Pixels[i + c] = a_source.Pixels[i + c] * alpha / 255.0f; }
		premul.Pixels[i + 3] = alpha;
	}
	if(!Resize(premul, a_width, a_height, STBIR_FILTER_CATMULLROM, a_out)) { return false; }
	for(size_t i = 0; i < a_out.Pixels.size(); i += 4) {
		float alpha         = std::clamp(a_out.Pixels[i + 3], 0.0f, 255.0f);
		a_out.Pixels[i + 3] = alpha;
		for(size_t c = 0; c < 3; ++c) { a_out.Pixels[i + c] = std::clamp(a_out.Pixels[i + c], 0.0f, alpha); }
	}
	return true;
}

// Replaces the chroma of a_upscaled (straight RGBA) with that of a_reference (UpscaleSource), keeping
// the AI luma.
static void KeepSourceColor(const Image& a_reference, Image& a_upscaled) {
	for(size_t i = 0; i < a_upscaled.Pixels.size(); i += 4) {
		float refAlpha = a_reference.Pixels[i + 3];
		if(refAlpha < c_transparentAlpha || a_upscaled.Pixels[i + 3] < c_transparentAlpha) { continue; }
		float refR = a_reference.Pixels[i + 0] * 255.0f / refAlpha;
		float refG = a_reference.Pixels[i + 1] * 255.0f / refAlpha;
		float refB = a_reference.Pixels[i + 2] * 255.0f / refAlpha;

		float* rgb = &a_upscaled.Pixels[i];
		float y    = 0.299f * rgb[0] + 0.587f * rgb[1] + 0.114f * rgb[2];
		float cb   = -0.168736f * refR - 0.331264f * refG + 0.5f * refB;
		float cr   = 0.5f * refR - 0.418688f * refG - 0.081312f * refB;
		rgb[0]     = std::clamp(y + 1.402f * cr, 0.0f, 255.0f);
		rgb[1]     = std::clamp(y - 0.344136f * cb - 0.714136f * cr, 0.0f, 255.0f);
		rgb[2]     = std::clamp(y + 1.772f * cb, 0.0f, 255.0f);
	}
}

// Mixes a_upscaled (straight RGBA) with a_reference (UpscaleSource) in premultiplied space, so color under
// transparent pixels can't leak in. Color is normalized by alpha mixed with the color weight rather than
// the final alpha, so unequal color and alpha weights don't skew colors at soft edges.
static void BlendWithReference(const Image& a_reference, float a_colorBlend, float a_alphaBlend,
                               Image& a_upscaled) {
	if(a_colorBlend >= 1.0f && a_alphaBlend >= 1.0f) { return; }
	for(size_t i = 0; i < a_upscaled.Pixels.size(); i += 4) {
		float* pixel     = &a_upscaled.Pixels[i];
		const float* ref = &a_reference.Pixels[i];
		float aiAlpha    = pixel[3];
		float colorAlpha = a_colorBlend * aiAlpha + (1.0f - a_colorBlend) * ref[3];
		float alpha      = a_alphaBlend * aiAlpha + (1.0f - a_alphaBlend) * ref[3];
		pixel[3]         = alpha;
		if(alpha < c_transparentAlpha) {
			std::fill_n(pixel, 3, 0.0f);
		} else if(colorAlpha >= c_transparentAlpha) {
			for(size_t c = 0; c < 3; ++c) {
				float premul = a_colorBlend * pixel[c] * aiAlpha / 255.0f + (1.0f - a_colorBlend) * ref[c];
				pixel[c]     = std::clamp(premul * 255.0f / colorAlpha, 0.0f, 255.0f);
			}
		} else if(ref[3] > aiAlpha) {
			// The color weight is all on a side that's transparent here. alpha lies between the two
			// sides, so the other side is visible; take its color. The AI side's is already in place.
			for(size_t c = 0; c < 3; ++c) { pixel[c] = ref[c] * 255.0f / ref[3]; }
		}
	}
}

// ------------------------------------------------------------- engine run

static std::string_view EngineName(EngineType a_engine) {
	return a_engine == EngineType::RealESRGAN ? "realesrgan" : "realcugan";
}

static fs::path EngineExe(const fs::path& a_enginesFolder, EngineType a_engine) {
	return a_enginesFolder / std::format("{}-ncnn-vulkan.exe", EngineName(a_engine));
}

static fs::path ModelsFolder(const fs::path& a_enginesFolder, const EngineSetup& a_setup) {
	if(a_setup.Engine == EngineType::RealESRGAN) { return a_enginesFolder / "models"; }
	return a_enginesFolder / std::format("models-{}", a_setup.Model);
}

static std::string CuganNoiseName(int32_t a_noise) {
	if(a_noise < 0) { return "conservative"; }
	if(a_noise == 0) { return "no-denoise"; }
	return std::format("denoise{}x", a_noise);
}

// Mirrors how the engines name their weight files.
static fs::path ModelParamFile(const fs::path& a_enginesFolder, const EngineSetup& a_setup) {
	fs::path folder = ModelsFolder(a_enginesFolder, a_setup);
	if(a_setup.Engine == EngineType::RealCUGAN) {
		return folder / std::format("up{}x-{}.param", a_setup.Scale, CuganNoiseName(a_setup.Noise));
	}
	if(a_setup.Model.contains("realesr-animevideov3")) {
		return folder / std::format("{}-x{}.param", a_setup.Model, a_setup.Scale);
	}
	return folder / std::format("{}.param", a_setup.Model);
}

static std::string Describe(const EngineSetup& a_setup) {
	if(a_setup.Engine == EngineType::RealCUGAN) {
		return std::format("realcugan {} {} at {}x", a_setup.Model, CuganNoiseName(a_setup.Noise),
		                   a_setup.Scale);
	}
	return std::format("realesrgan {} at {}x", a_setup.Model, a_setup.Scale);
}

static bool RunEngine(const fs::path& a_enginesFolder, const std::string& a_gpu, const EngineSetup& a_setup,
                      const fs::path& a_inFolder, const fs::path& a_outFolder) {
	std::error_code ec;
	fs::create_directories(a_outFolder, ec);

	// -n is the model name for realesrgan, and the denoise level for realcugan.
	std::string modelArg =
	    a_setup.Engine == EngineType::RealESRGAN ? Quote(a_setup.Model) : std::to_string(a_setup.Noise);
	std::string args = std::format(
	    "-i {} -o {} -m {} -n {} -s {} -f png", Quote(a_inFolder.string()), Quote(a_outFolder.string()),
	    Quote(ModelsFolder(a_enginesFolder, a_setup).string()), modelArg, a_setup.Scale);
	if(!a_gpu.empty()) { args += std::format(" -g {}", a_gpu); }

	fs::path exePath = EngineExe(a_enginesFolder, a_setup.Engine);
	std::string exe  = Quote(exePath.string());
	std::println("  $ {} {}", exe, args);

	ceplat::Process process(exe.c_str(), args.c_str());
	if(!process.WaitForClose(c_engineTimeout)) {
		CR_WARN("{} did not finish", exePath.string());
		return false;
	}
	std::optional<int32_t> exitCode = process.GetExitCode();
	if(!exitCode || *exitCode != 0) {
		CR_WARN("{} failed with exit code {}", exePath.string(), exitCode.value_or(-1));
		return false;
	}
	return true;
}

// ------------------------------------------------------------------ config

namespace sj = simdjson::dom;

// Applies the fields of one config object on top of a_settings.
static bool ParseSettings(sj::object a_object, bool a_isImage, std::string_view a_context,
                          ImageSettings& a_settings) {
	bool engineSet      = false;
	bool modelSet       = false;
	bool engineScaleSet = false;
	for(auto [key, value] : a_object) {
		auto invalid = [&](std::string_view a_expected) {
			CR_WARN("{}: \"{}\" must be {}", a_context, key, a_expected);
			return false;
		};
		auto getInt = [&](int64_t a_min, int64_t a_max, int32_t& a_out) {
			int64_t number = 0;
			if(value.get(number) || number < a_min || number > a_max) {
				return invalid(std::format("an integer {}..{}", a_min, a_max));
			}
			a_out = (int32_t)number;
			return true;
		};
		auto getBlend = [&](float& a_out) {
			double number = 0.0;
			if(value.get(number) || number < 0.0 || number > 1.0) { return invalid("a number 0..1"); }
			a_out = (float)number;
			return true;
		};

		std::string_view text;
		if(key == "path" && a_isImage) {
			if(value.get(text) || text.empty()) { return invalid("a non-empty string"); }
			a_settings.Path = fs::path(text).make_preferred();
		} else if(key == "engine") {
			if(value.get(text) || (text != "realesrgan" && text != "realcugan")) {
				return invalid("\"realesrgan\" or \"realcugan\"");
			}
			a_settings.Engine.Engine = text == "realesrgan" ? EngineType::RealESRGAN : EngineType::RealCUGAN;
			engineSet                = true;
		} else if(key == "model") {
			if(value.get(text) || text.empty()) { return invalid("a non-empty string"); }
			a_settings.Engine.Model = text;
			modelSet                = true;
		} else if(key == "noise") {
			if(!getInt(-1, 3, a_settings.Engine.Noise)) { return false; }
		} else if(key == "scale") {
			if(!getInt(1, 4, a_settings.Scale)) { return false; }
		} else if(key == "engine_scale") {
			if(!getInt(0, 4, a_settings.Engine.Scale)) { return false; }
			if(a_settings.Engine.Scale == 1) { return invalid("0, 2, 3 or 4"); }
			engineScaleSet = true;
		} else if(key == "filter") {
			auto filter = value.get(text) ? c_filters.end() : c_filters.find(std::string(text));
			if(filter == c_filters.end()) {
				return invalid(std::format("one of {}", c_filters | std::views::keys));
			}
			a_settings.Filter = filter->second;
		} else if(key == "color_blend") {
			if(!getBlend(a_settings.ColorBlend)) { return false; }
		} else if(key == "alpha_blend") {
			if(!getBlend(a_settings.AlphaBlend)) { return false; }
		} else if(key == "keep_ai_color") {
			if(value.get(a_settings.KeepAIColor)) { return invalid("true or false"); }
		} else if(key == "border") {
			if(!getInt(0, 256, a_settings.Border)) { return false; }
		} else if(key == "format") {
			if(value.get(text) || (text != "webp" && text != "png")) {
				return invalid("\"webp\" or \"png\"");
			}
			a_settings.WritePNG = text == "png";
		} else if(key == "webp_level") {
			if(!getInt(0, 9, a_settings.WebPLevel)) { return false; }
		} else {
			CR_WARN("{}: unknown field \"{}\"", a_context, key);
			return false;
		}
	}
	if(engineSet && !modelSet) { a_settings.Engine.Model.clear(); }
	if(engineSet && !engineScaleSet) { a_settings.Engine.Scale = 0; }
	return true;
}

// Fills in the engine defaults the config left open, and checks rules that span fields.
static bool ResolveSettings(ImageSettings& a_settings, std::string_view a_context) {
	EngineSetup& engine = a_settings.Engine;
	if(engine.Engine == EngineType::RealESRGAN) {
		if(engine.Model.empty()) { engine.Model = "realesrgan-x4plus-anime"; }
		if(engine.Scale == 0) {
			engine.Scale = engine.Model.contains("realesr-animevideov3") ? std::max(a_settings.Scale, 2) : 4;
		}
		// Unused by realesrgan; one value keeps it from splitting images into separate engine runs.
		engine.Noise = -1;
	} else {
		if(engine.Model.empty()) { engine.Model = "se"; }
		if(engine.Model != "se" && engine.Model != "pro" && engine.Model != "nose") {
			CR_WARN("{}: realcugan model must be \"se\", \"pro\" or \"nose\"", a_context);
			return false;
		}
		if(engine.Scale == 0) { engine.Scale = std::max(a_settings.Scale, 2); }
	}
	if(engine.Scale < a_settings.Scale) {
		CR_WARN("{}: engine_scale {} is less than scale {}", a_context, engine.Scale, a_settings.Scale);
		return false;
	}
	return true;
}

static bool ParseConfig(sj::element a_root, std::vector<ImageSettings>& a_images) {
	sj::object root;
	if(a_root.get(root)) {
		CR_WARN("config must be a JSON object");
		return false;
	}
	ImageSettings defaults;
	sj::array images;
	bool hasImages = false;
	for(auto [key, value] : root) {
		if(key == "defaults") {
			sj::object object;
			if(value.get(object)) {
				CR_WARN("config: \"defaults\" must be an object");
				return false;
			}
			if(!ParseSettings(object, false, "defaults", defaults)) { return false; }
		} else if(key == "images") {
			if(value.get(images)) {
				CR_WARN("config: \"images\" must be an array");
				return false;
			}
			hasImages = true;
		} else {
			CR_WARN("config: unknown field \"{}\"", key);
			return false;
		}
	}
	if(!hasImages || images.size() == 0) {
		CR_WARN("config has no images");
		return false;
	}

	for(sj::element entry : images) {
		std::string context = std::format("images[{}]", a_images.size());
		sj::object object;
		if(entry.get(object)) {
			CR_WARN("{} must be an object", context);
			return false;
		}
		ImageSettings& image = a_images.emplace_back(defaults);
		if(!ParseSettings(object, true, context, image)) { return false; }
		if(image.Path.empty()) {
			CR_WARN("{} has no \"path\"", context);
			return false;
		}
		if(!ResolveSettings(image, std::format("{} ({})", context, image.Path.generic_string()))) {
			return false;
		}
	}
	return true;
}

static bool LoadConfig(const fs::path& a_path, std::vector<ImageSettings>& a_images) {
	sj::parser parser;
	sj::element root;
	if(simdjson::error_code error = parser.load(a_path.string()).get(root)) {
		CR_WARN("Failed to parse {}: {}", a_path.string(), simdjson::error_message(error));
		return false;
	}
	return ParseConfig(root, a_images);
}

// True for a relative path that stays inside the folder it's relative to.
static bool IsContainedRelative(const fs::path& a_path) {
	if(a_path.has_root_path()) { return false; }
	for(const fs::path& part : a_path) {
		if(part == "..") { return false; }
	}
	return true;
}

// ---------------------------------------------------------------- write out

static bool WriteJob(const Job& a_job) {
	const ImageSettings& settings = a_job.Settings;
	bool needReference = !settings.KeepAIColor || settings.ColorBlend < 1.0f || settings.AlphaBlend < 1.0f;

	Animation outAnim;
	outAnim.DurationsMs = a_job.DurationsMs;
	outAnim.LoopCount   = a_job.LoopCount;
	// Reloaded rather than kept from the split pass, to keep memory to one file per worker.
	Animation source;
	if(needReference && !LoadSource(a_job.Source, source)) { return false; }
	for(size_t i = 0; i < a_job.FrameSizes.size(); ++i) {
		Image premul;
		Image alpha;
		if(!LoadPNG(a_job.EngineOutput / RgbFrameName(a_job.FirstFrame + i), 3, premul) ||
		   !LoadPNG(a_job.EngineOutput / AlphaFrameName(a_job.FirstFrame + i), 3, alpha)) {
			CR_WARN("Engine output for frame {} of {} is missing or unreadable", i, a_job.Source.string());
			return false;
		}

		int32_t wantWidth  = (a_job.FrameSizes[i].Width + 2 * settings.Border) * settings.Scale;
		int32_t wantHeight = (a_job.FrameSizes[i].Height + 2 * settings.Border) * settings.Scale;
		if(settings.Engine.Scale != settings.Scale) {
			Image resized;
			if(!Resize(premul, wantWidth, wantHeight, settings.Filter, resized)) { return false; }
			premul = std::move(resized);
			if(!Resize(alpha, wantWidth, wantHeight, settings.Filter, resized)) { return false; }
			alpha = std::move(resized);
		}
		if(premul.Width != wantWidth || premul.Height != wantHeight || alpha.Width != wantWidth ||
		   alpha.Height != wantHeight) {
			CR_WARN("Engine output for frame {} of {} is {}x{}, expected {}x{}", i, a_job.Source.string(),
			        premul.Width, premul.Height, wantWidth, wantHeight);
			return false;
		}
		Image& frame =
		    outAnim.Frames.emplace_back(JoinPremultiplied(premul, alpha, settings.Border * settings.Scale));
		if(needReference) {
			if(i >= source.Frames.size()) {
				CR_WARN("{} changed during the run, frame {} is gone", a_job.Source.string(), i);
				return false;
			}
			Image reference;
			if(!UpscaleSource(source.Frames[i], frame.Width, frame.Height, reference)) { return false; }
			if(!settings.KeepAIColor) { KeepSourceColor(reference, frame); }
			BlendWithReference(reference, settings.ColorBlend, settings.AlphaBlend, frame);
		}
	}

	bool saved = settings.WritePNG ? SavePNG(a_job.Dest, outAnim.Frames.front()) :
	                                 SaveWebP(a_job.Dest, outAnim, settings.WebPLevel);
	if(!saved) { return false; }
	std::println("  {} -> {}x{}, {} frame(s)", a_job.Dest.string(), outAnim.Frames.front().Width,
	             outAnim.Frames.front().Height, outAnim.Frames.size());
	return true;
}

// ---------------------------------------------------------------- self test

static int32_t SelfTest() {
	Image flat(16, 16, 3);
	std::ranges::fill(flat.Pixels, 100.0f);
	Image down;
	if(!Resize(flat, 8, 8, STBIR_FILTER_MITCHELL, down)) { return 1; }
	for(float value : down.Pixels) {
		if(std::abs(value - 100.0f) > 0.01f) {
			CR_WARN("self-test: constant image drifted to {}", value);
			return 1;
		}
	}

	Image step(64, 4, 3);
	for(int32_t y = 0; y < 4; ++y) {
		for(int32_t x = 32; x < 64; ++x) {
			for(int32_t c = 0; c < 3; ++c) { step.At(x, y, c) = 255.0f; }
		}
	}
	Image stepDown;
	if(!Resize(step, 32, 2, STBIR_FILTER_MITCHELL, stepDown)) { return 1; }
	auto [low, high] = std::ranges::minmax(stepDown.Pixels);
	if(low < -8.0f || high > 263.0f) {
		CR_WARN("self-test: Mitchell step overshoot {:.1f}..{:.1f}", low, high);
		return 1;
	}
	std::println("self-test: constant ok, Mitchell step overshoot {:.1f}..{:.1f}", low, high);

	// A faint pixel must keep its color, or soft edges get a dark fringe.
	for(float alpha : {128.0f, 4.0f}) {
		Image one(1, 1, 4);
		one.Pixels = {200.0f, 100.0f, 50.0f, alpha};
		Image premul;
		Image alphaImage;
		SplitPremultiplied(one, 0, premul, alphaImage);
		Image back = JoinPremultiplied(premul, alphaImage, 0);
		if(std::abs(back.At(0, 0, 0) - 200.0f) > 0.5f || std::abs(back.At(0, 0, 3) - alpha) > 0.5f) {
			CR_WARN("self-test: premultiply round-trip failed at alpha {}", alpha);
			return 1;
		}
	}

	// A brighter, more saturated AI pixel keeps its luma but gets the source's chroma back.
	{
		Image source(1, 1, 4);
		source.Pixels = {200.0f, 100.0f, 50.0f, 255.0f};
		Image upscaled(2, 2, 4);
		for(size_t i = 0; i < upscaled.Pixels.size(); i += 4) {
			std::ranges::copy(std::array{230.0f, 90.0f, 20.0f, 255.0f}, upscaled.Pixels.begin() + i);
		}
		Image reference;
		if(!UpscaleSource(source, 2, 2, reference)) { return 1; }
		KeepSourceColor(reference, upscaled);
		const float* rgb = upscaled.Pixels.data();
		float y          = 0.299f * rgb[0] + 0.587f * rgb[1] + 0.114f * rgb[2];
		float wantY      = 0.299f * 230.0f + 0.587f * 90.0f + 0.114f * 20.0f;
		float offset     = y - (0.299f * 200.0f + 0.587f * 100.0f + 0.114f * 50.0f);
		if(std::abs(y - wantY) > 0.5f || std::abs(rgb[0] - (200.0f + offset)) > 0.5f ||
		   std::abs(rgb[2] - (50.0f + offset)) > 0.5f) {
			CR_WARN("self-test: source color not kept, got {:.1f} {:.1f} {:.1f}", rgb[0], rgb[1], rgb[2]);
			return 1;
		}
	}

	// Equal weights match a plain premultiplied mix. All color weight on the AI side and all alpha weight
	// on the reference keeps the AI color at the reference's alpha.
	{
		Image reference(1, 1, 4);
		reference.Pixels = {0.0f, 0.0f, 100.0f, 100.0f};    // blue at alpha 100, premultiplied
		auto blend       = [&](float a_colorBlend, float a_alphaBlend) {
			Image upscaled(1, 1, 4);
			upscaled.Pixels = {200.0f, 0.0f, 0.0f, 255.0f};
			BlendWithReference(reference, a_colorBlend, a_alphaBlend, upscaled);
			return upscaled.Pixels;
		};
		auto closeTo = [](std::span<const float> a_got, std::span<const float> a_want) {
			return std::ranges::equal(a_got, a_want,
			                          [](float a_a, float a_b) { return std::abs(a_a - a_b) < 0.01f; });
		};
		std::vector<float> half = blend(0.5f, 0.5f);
		std::array halfPremul{half[0] * half[3] / 255.0f, half[1] * half[3] / 255.0f,
		                      half[2] * half[3] / 255.0f, half[3]};
		std::vector<float> colorOnly = blend(1.0f, 0.0f);
		if(!closeTo(halfPremul, std::array{100.0f, 0.0f, 50.0f, 177.5f}) ||
		   !closeTo(colorOnly, std::array{200.0f, 0.0f, 0.0f, 100.0f})) {
			CR_WARN("self-test: blend wrong, got {} and {}", half, colorOnly);
			return 1;
		}
	}

	// Config: defaults, per-image overrides, and engine defaults filled in.
	{
		simdjson::padded_string json(std::string_view(R"({
			"defaults": {"engine": "realcugan", "model": "pro", "color_blend": 0.5},
			"images": [
				{"path": "a/b.webp"},
				{"path": "c.png", "engine": "realesrgan", "alpha_blend": 0, "format": "png", "scale": 1}
			]
		})"));
		sj::parser parser;
		sj::element root;
		std::vector<ImageSettings> images;
		if(parser.parse(json).get(root) || !ParseConfig(root, images) || images.size() != 2) {
			CR_WARN("self-test: config parse failed");
			return 1;
		}
		const ImageSettings& cugan  = images[0];
		const ImageSettings& esrgan = images[1];
		if(cugan.Path != fs::path("a/b.webp") ||
		   cugan.Engine != EngineSetup{EngineType::RealCUGAN, "pro", -1, 2} || cugan.ColorBlend != 0.5f ||
		   cugan.AlphaBlend != 1.0f || cugan.WritePNG ||
		   esrgan.Engine != EngineSetup{EngineType::RealESRGAN, "realesrgan-x4plus-anime", -1, 4} ||
		   esrgan.ColorBlend != 0.5f || esrgan.AlphaBlend != 0.0f || !esrgan.WritePNG || esrgan.Scale != 1) {
			CR_WARN("self-test: config values wrong");
			return 1;
		}
	}

	// Lossless animated WebP round-trip, durations and loop count preserved.
	Animation anim;
	anim.LoopCount = 3;
	for(int32_t i = 0; i < 3; ++i) {
		Image frame(8, 8, 4);
		for(size_t k = 0; k < frame.Pixels.size(); ++k) {
			frame.Pixels[k] = (float)((k * 37 + i * 61) % 256);
		}
		anim.Frames.push_back(std::move(frame));
		anim.DurationsMs.push_back(67);
	}
	fs::path tempFile = fs::temp_directory_path() / "ImageUpscaler_selftest.webp";
	defer({
		std::error_code cleanupEc;
		fs::remove(tempFile, cleanupEc);
	});
	Animation backAnim;
	if(!SaveWebP(tempFile, anim, 9) || !LoadWebP(tempFile, backAnim)) { return 1; }
	if(backAnim.Frames.size() != 3 || backAnim.LoopCount != 3 || backAnim.DurationsMs[2] != 67 ||
	   backAnim.Frames[1].Pixels != anim.Frames[1].Pixels) {
		CR_WARN("self-test: WebP round-trip failed");
		return 1;
	}
	std::println("self-test: premultiply, source color, blend, config and WebP round-trips ok");
	return 0;
}

// ---------------------------------------------------------------- main

int main(int argc, char** argv) {
	cecore::Initialize();
	ceplat::Initialize();
	defer({
		ceplat::Shutdown();
		cecore::Shutdown();
	});

	CLI::App app{"ImageUpscaler: AI-upscale the WebP/PNG sprites listed in a JSON config"};
	std::string configName;
	std::string outputFolderName;
	std::string enginesFolderName;
	std::string gpu;
	bool selfTest = false;

	app.add_option("config", configName, "JSON config listing the images, paths relative to its folder")
	    ->check(CLI::ExistingFile);
	app.add_option("output", outputFolderName, "Output folder, gets the same relative paths");
	app.add_option("--engines", enginesFolderName,
	               "Folder with realesrgan-ncnn-vulkan and/or realcugan-ncnn-vulkan and their models, "
	               "defaults to this exe's folder")
	    ->check(CLI::ExistingDirectory);
	app.add_option("--gpu", gpu, "GPU id(s) for the engine, e.g. 0 or 0,1 or -1 for CPU")
	    ->check(
	        [](const std::string& a_value) -> std::string {
		        if(a_value.find_first_not_of("-0123456789,") != std::string::npos) {
			        return "GPU must be a number or a comma separated list of numbers";
		        }
		        return {};
	        },
	        "GPU");
	app.add_flag("--self-test", selfTest, "Run self-tests and exit");

	CLI11_PARSE(app, argc, argv);

	if(selfTest) { return SelfTest(); }

	if(configName.empty()) { return app.exit(CLI::RequiredError("config")); }
	if(outputFolderName.empty()) { return app.exit(CLI::RequiredError("output")); }

	std::error_code ec;
	fs::path configPath = fs::absolute(configName, ec);
	fs::path inputRoot  = configPath.parent_path();
	fs::path outputRoot = outputFolderName;
	fs::path enginesFolder =
	    enginesFolderName.empty() ? ceplat::GetCurrentProcessPath() : fs::path(enginesFolderName);

	std::vector<ImageSettings> images;
	if(!LoadConfig(configPath, images)) { return 1; }

	// Lowercased, since Windows paths are case insensitive.
	std::set<std::string> outputs;
	for(const ImageSettings& image : images) {
		std::string name = image.Path.generic_string();
		if(!IsContainedRelative(image.Path)) {
			CR_WARN("{} must be relative to the config's folder, and inside it", name);
			return 1;
		}
		std::string ext = LowerExt(image.Path);
		if(ext != ".webp" && ext != ".png") {
			CR_WARN("{} is not a WebP or PNG file", name);
			return 1;
		}
		if(!fs::is_regular_file(inputRoot / image.Path, ec)) {
			CR_WARN("{} does not exist", (inputRoot / image.Path).string());
			return 1;
		}
		fs::path output = image.Path;
		output.replace_extension(image.WritePNG ? ".png" : ".webp");
		if(!outputs.insert(ToLower(output.generic_string())).second) {
			CR_WARN("{} is listed twice, or its output collides with another image's", name);
			return 1;
		}
	}

	std::map<EngineSetup, std::vector<size_t>> groups;
	for(size_t i = 0; i < images.size(); ++i) { groups[images[i].Engine].push_back(i); }
	for(const EngineSetup& setup : groups | std::views::keys) {
		fs::path exe = EngineExe(enginesFolder, setup.Engine);
		if(!fs::is_regular_file(exe, ec)) {
			CR_WARN("{} not found, needed for {}", exe.string(), Describe(setup));
			return 1;
		}
		fs::path model = ModelParamFile(enginesFolder, setup);
		if(!fs::is_regular_file(model, ec)) {
			CR_WARN("Model file {} not found, needed for {}", model.string(), Describe(setup));
			return 1;
		}
	}

	// Fixed name, so a run that stopped early (CR_WARN is fatal in Debug and RelWithDebInfo) gets
	// cleaned up by the next one.
	fs::path tempRoot = fs::temp_directory_path() / "ImageUpscaler";
	fs::remove_all(tempRoot, ec);
	defer({
		std::error_code cleanupEc;
		fs::remove_all(tempRoot, cleanupEc);
	});

	struct EngineRun {
		EngineSetup Setup;
		fs::path InFolder;
		fs::path OutFolder;
	};
	std::vector<EngineRun> runs;
	std::vector<Job> jobs;
	for(const auto& [setup, members] : groups) {
		fs::path runFolder   = tempRoot / std::to_string(runs.size());
		const EngineRun& run = runs.emplace_back(EngineRun{setup, runFolder / "in", runFolder / "out"});
		fs::create_directories(run.InFolder, ec);

		size_t runFrames = 0;
		for(size_t index : members) {
			const ImageSettings& image = images[index];
			fs::path source            = inputRoot / image.Path;
			Animation anim;
			if(!LoadSource(source, anim)) { return 1; }
			if(image.WritePNG && anim.Frames.size() > 1) {
				CR_WARN("{} is animated, it can only be written as WebP", source.string());
				return 1;
			}

			Job& job     = jobs.emplace_back();
			job.Settings = image;
			job.Source   = source;
			job.Dest     = outputRoot / image.Path;
			job.Dest.replace_extension(image.WritePNG ? ".png" : ".webp");
			job.EngineOutput = run.OutFolder;
			job.FirstFrame   = runFrames;
			job.DurationsMs  = anim.DurationsMs;
			job.LoopCount    = anim.LoopCount;
			for(const Image& frame : anim.Frames) {
				Image premul;
				Image alpha;
				SplitPremultiplied(frame, image.Border, premul, alpha);
				if(!SavePNG(run.InFolder / RgbFrameName(runFrames), premul) ||
				   !SavePNG(run.InFolder / AlphaFrameName(runFrames), alpha)) {
					return 1;
				}
				job.FrameSizes.push_back({frame.Width, frame.Height});
				++runFrames;
			}
		}
		std::println("{}: {} files, {} frames", Describe(setup), members.size(), runFrames);
	}

	for(const EngineRun& run : runs) {
		if(!RunEngine(enginesFolder, gpu, run.Setup, run.InFolder, run.OutFolder)) { return 1; }
	}

	auto writeStart      = std::chrono::steady_clock::now();
	uint32_t threadCount = std::clamp(std::thread::hardware_concurrency(), 1u, (uint32_t)jobs.size());
	std::atomic<size_t> nextJob{0};
	std::atomic<bool> failed{false};
	{
		std::vector<std::jthread> workers;
		for(uint32_t t = 0; t < threadCount; ++t) {
			workers.emplace_back([&] {
				for(size_t i = nextJob++; i < jobs.size() && !failed; i = nextJob++) {
					if(!WriteJob(jobs[i])) { failed = true; }
				}
			});
		}
	}
	if(failed) { return 1; }

	std::chrono::duration<double> writeTime = std::chrono::steady_clock::now() - writeStart;
	std::println("wrote {} files in {:.1f}s on {} threads", jobs.size(), writeTime.count(), threadCount);
	std::println("done -> {}", outputRoot.string());
	return 0;
}
