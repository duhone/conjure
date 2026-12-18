// ImageUpscaler: recursively walk a folder of WebP/PNG sprites, AI-upscale
// each frame 2x per side (default) by shelling out to
// realesrgan-ncnn-vulkan, and write lossless WebP (or PNG) to a mirrored
// folder tree. Animated WebP keeps its frame durations and loop count.
//
// Why not run the engine on the art directly? The ncnn engines are RGB
// tools, and RGB hidden under transparent pixels (usually black) bleeds
// into visible edges as dark halos. So each frame is split into
// premultiplied RGB + alpha-as-RGB, both go through the engine in one
// directory-mode batch, and the pair is un-premultiplied afterwards.
// A transparent border is padded on before upscaling (models behave
// badly right at the image edge) and cropped back off.
//
// Premultiply precision: the split is float until the 8-bit PNG the
// engine eats. Straight-alpha color at low alpha loses resolution
// (alpha 32 -> 33 distinct premultiplied values, up to ~4 levels of
// error after un-premultiplying), but the composited contribution error
// is bounded by the rounding itself, half a level. The engine's own
// output quantization is the same order. Fine for final art; do not
// re-upscale the output as if it were a master.
//
// Scale handling: realesrgan-x4plus-anime only has 4x weights, so for a
// 2x target the engine runs at 4x and stb_image_resize2 downscales to
// 2x (Mitchell by default, --filter for box/triangle/bspline/
// catmullrom/mitchell-quarter/lanczos2). realesr-animevideov3 has
// native 2x/3x/4x weights and runs directly at the target scale.
//
// WebP notes: decode is straight alpha (MODE_RGBA) because the split
// wants to premultiply itself; the engine runtime's MODE_rgbA load path
// is a separate concern. Encode is lossless with exact=1 so RGB under
// transparent pixels is preserved rather than rewritten for size.
//
// conjure integration: links cli11, stb, stb_image_resize and
// webp_encode. The stb implementations live in their 3rdParty packages'
// source/implementations.cpp, so no IMPLEMENTATION macros here.
// webp_encode (not the decode-only webp target the game links) brings
// in the encoder/mux side for writing lossless animated WebP.

#include <cli11/CLI11.hpp>

#include <stb/stb_image.h>
#include <stb/stb_image_write.h>
#include <stb_image_resize/stb_image_resize2.h>

#include <webp/decode.h>
#include <webp/demux.h>
#include <webp/encode.h>
#include <webp/mux.h>

import std;
import std.compat;

namespace fs = std::filesystem;

// ------------------------------------------------------------------ image

struct Image {
	int32_t Width{0};
	int32_t Height{0};
	int32_t Channels{0};
	std::vector<float> Pixels;    // row-major, 0..255 range

	Image() = default;
	Image(int32_t a_width, int32_t a_height, int32_t a_channels) :
		Width(a_width), Height(a_height), Channels(a_channels),
		Pixels((size_t)a_width * a_height * a_channels, 0.0f) {
	}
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

static std::vector<unsigned char> ToBytes(const Image& a_image) {
	std::vector<unsigned char> bytes(a_image.Pixels.size());
	for(size_t i = 0; i < a_image.Pixels.size(); ++i)
		bytes[i] = (unsigned char)std::lround(std::clamp(a_image.Pixels[i], 0.0f, 255.0f));
	return bytes;
}

static bool ReadFile(const fs::path& a_path, std::vector<unsigned char>& a_out) {
	FILE* f = std::fopen(a_path.string().c_str(), "rb");
	if(!f) return false;
	std::fseek(f, 0, SEEK_END);
	long size = std::ftell(f);
	std::fseek(f, 0, SEEK_SET);
	a_out.resize(size > 0 ? (size_t)size : 0);
	bool ok = size == 0 || std::fread(a_out.data(), 1, a_out.size(), f) == a_out.size();
	std::fclose(f);
	return ok;
}

static bool WriteFile(const fs::path& a_path, const unsigned char* a_data, size_t a_size) {
	std::error_code ec;
	fs::create_directories(a_path.parent_path(), ec);
	FILE* f = std::fopen(a_path.string().c_str(), "wb");
	if(!f) return false;
	bool ok = std::fwrite(a_data, 1, a_size, f) == a_size;
	std::fclose(f);
	return ok;
}

// --------------------------------------------------------------- WebP I/O

static bool LoadWebP(const fs::path& a_path, Animation& a_out) {
	std::vector<unsigned char> data;
	if(!ReadFile(a_path, data)) return false;
	WebPData webpData{data.data(), data.size()};

	WebPAnimDecoderOptions options;
	WebPAnimDecoderOptionsInit(&options);
	options.use_threads = 1;
	options.color_mode = MODE_RGBA;  // straight alpha; we premultiply
	WebPAnimDecoder* decoder = WebPAnimDecoderNew(&webpData, &options);
	if(!decoder) return false;

	WebPAnimInfo info;
	if(!WebPAnimDecoderGetInfo(decoder, &info)) {
		WebPAnimDecoderDelete(decoder);
		return false;
	}

	// Loop count is not in WebPAnimInfo; ask the demuxer.
	if(WebPDemuxer* demux = WebPDemux(&webpData)) {
		a_out.LoopCount = (int32_t)WebPDemuxGetI(demux, WEBP_FF_LOOP_COUNT);
		WebPDemuxDelete(demux);
	}

	int32_t prevTimestamp = 0;
	while(WebPAnimDecoderHasMoreFrames(decoder)) {
		unsigned char* buf = nullptr;
		int32_t timestamp = 0;
		if(!WebPAnimDecoderGetNext(decoder, &buf, &timestamp)) {
			WebPAnimDecoderDelete(decoder);
			return false;
		}
		Image frame((int)info.canvas_width, (int)info.canvas_height, 4);
		for(size_t i = 0; i < frame.Pixels.size(); ++i) frame.Pixels[i] = buf[i];
		a_out.Frames.push_back(std::move(frame));
		a_out.DurationsMs.push_back(timestamp - prevTimestamp);
		prevTimestamp = timestamp;
	}
	WebPAnimDecoderDelete(decoder);
	return !a_out.Frames.empty();
}

// Encode one RGBA frame as a lossless WebP bitstream (exact=1 keeps RGB
// under transparent pixels). Caller frees with WebPFree.
static bool EncodeFrameLossless(const Image& a_rgba, WebPData& a_out) {
	std::vector<unsigned char> bytes = ToBytes(a_rgba);
	WebPConfig config;
	if(!WebPConfigInit(&config)) return false;
	config.lossless = 1;
	config.exact = 1;
	config.method = 6;  // smallest file; these are tiny sprites
	if(!WebPValidateConfig(&config)) return false;

	WebPPicture picture;
	if(!WebPPictureInit(&picture)) return false;
	picture.width = a_rgba.Width;
	picture.height = a_rgba.Height;
	picture.use_argb = 1;
	WebPMemoryWriter writer;
	WebPMemoryWriterInit(&writer);
	picture.writer = WebPMemoryWrite;
	picture.custom_ptr = &writer;
	bool ok = WebPPictureImportRGBA(&picture, bytes.data(), a_rgba.Width * 4) &&
			  WebPEncode(&config, &picture);
	WebPPictureFree(&picture);
	if(!ok) {
		WebPMemoryWriterClear(&writer);
		return false;
	}
	a_out.bytes = writer.mem;
	a_out.size = writer.size;
	return true;
}

static bool SaveWebP(const fs::path& a_path, const Animation& a_anim) {
	if(a_anim.Frames.size() == 1) {
		WebPData data;
		if(!EncodeFrameLossless(a_anim.Frames[0], data)) return false;
		bool ok = WriteFile(a_path, data.bytes, data.size);
		WebPFree((void*)data.bytes);
		return ok;
	}
	WebPMux* mux = WebPMuxNew();
	if(!mux) return false;
	WebPMuxAnimParams params{};
	params.loop_count = a_anim.LoopCount;
	params.bgcolor = 0x00000000;
	bool ok = WebPMuxSetAnimationParams(mux, &params) == WEBP_MUX_OK;
	for(size_t i = 0; ok && i < a_anim.Frames.size(); ++i) {
		WebPData frameData;
		if(!EncodeFrameLossless(a_anim.Frames[i], frameData)) { ok = false; break; }
		WebPMuxFrameInfo frameInfo{};
		frameInfo.bitstream = frameData;
		frameInfo.duration = a_anim.DurationsMs[i];
		frameInfo.id = WEBP_CHUNK_ANMF;
		frameInfo.x_offset = 0;
		frameInfo.y_offset = 0;
		frameInfo.dispose_method = WEBP_MUX_DISPOSE_BACKGROUND;
		frameInfo.blend_method = WEBP_MUX_NO_BLEND;
		ok = WebPMuxPushFrame(mux, &frameInfo, 1) == WEBP_MUX_OK;
		WebPFree((void*)frameData.bytes);
	}
	WebPData assembled{nullptr, 0};
	if(ok) ok = WebPMuxAssemble(mux, &assembled) == WEBP_MUX_OK;
	if(ok) ok = WriteFile(a_path, assembled.bytes, assembled.size);
	WebPDataClear(&assembled);
	WebPMuxDelete(mux);
	return ok;
}

// ---------------------------------------------------------------- PNG I/O

static bool LoadPNG(const fs::path& a_path, Animation& a_out) {
	int32_t w, h, comp;
	unsigned char* data = stbi_load(a_path.string().c_str(), &w, &h, &comp, 4);
	if(!data) return false;
	Image frame(w, h, 4);
	for(size_t i = 0; i < frame.Pixels.size(); ++i) frame.Pixels[i] = data[i];
	stbi_image_free(data);
	a_out.Frames.push_back(std::move(frame));
	a_out.DurationsMs.push_back(0);
	return true;
}

static bool SavePNG(const fs::path& a_path, const Image& a_image) {
	std::error_code ec;
	fs::create_directories(a_path.parent_path(), ec);
	std::vector<unsigned char> bytes = ToBytes(a_image);
	return stbi_write_png(a_path.string().c_str(), a_image.Width, a_image.Height, a_image.Channels,
						  bytes.data(), a_image.Width * a_image.Channels) != 0;
}

static bool LoadRGB(const fs::path& a_path, Image& a_out) {
	int32_t w, h, comp;
	unsigned char* data = stbi_load(a_path.string().c_str(), &w, &h, &comp, 3);
	if(!data) return false;
	a_out = Image(w, h, 3);
	for(size_t i = 0; i < a_out.Pixels.size(); ++i) a_out.Pixels[i] = data[i];
	stbi_image_free(data);
	return true;
}

// ------------------------------------------------------- alpha split/join

static void SplitPremultiplied(const Image& a_rgba, int32_t a_border, Image& a_premul, Image& a_alpha) {
	a_premul = Image(a_rgba.Width + 2 * a_border, a_rgba.Height + 2 * a_border, 3);
	a_alpha = Image(a_rgba.Width + 2 * a_border, a_rgba.Height + 2 * a_border, 3);
	for(int32_t y = 0; y < a_rgba.Height; ++y) {
		for(int32_t x = 0; x < a_rgba.Width; ++x) {
			float a = a_rgba.At(x, y, 3);
			float af = a / 255.0f;
			for(int32_t c = 0; c < 3; ++c) {
				a_premul.At(x + a_border, y + a_border, c) = a_rgba.At(x, y, c) * af;
				a_alpha.At(x + a_border, y + a_border, c) = a;
			}
		}
	}
}

// Inverse of SplitPremultiplied, cropping the (scaled) border. RGB under
// near-zero alpha is zeroed rather than un-premultiplied, which would
// amplify quantization noise into speckles.
static Image JoinPremultiplied(const Image& a_premul, const Image& a_alpha, int32_t a_border) {
	Image out(a_premul.Width - 2 * a_border, a_premul.Height - 2 * a_border, 4);
	for(int32_t y = 0; y < out.Height; ++y) {
		for(int32_t x = 0; x < out.Width; ++x) {
			int32_t sx = x + a_border, sy = y + a_border;
			float a = (a_alpha.At(sx, sy, 0) + a_alpha.At(sx, sy, 1) + a_alpha.At(sx, sy, 2)) / 3.0f;
			out.At(x, y, 3) = a;
			if(a > 8.0f) {
				float af = a / 255.0f;
				for(int32_t c = 0; c < 3; ++c)
					out.At(x, y, c) = a_premul.At(sx, sy, c) / af;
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
static stbir_filter ParseFilter(const std::string& a_name, bool& a_ok) {
	a_ok = true;
	if(a_name == "mitchell") return STBIR_FILTER_MITCHELL;
	if(a_name == "mitchell-quarter") return STBIR_FILTER_MITCHELL_QUARTER;
	if(a_name == "catmullrom") return STBIR_FILTER_CATMULLROM;
	if(a_name == "bspline") return STBIR_FILTER_CUBICBSPLINE;
	if(a_name == "box") return STBIR_FILTER_BOX;
	if(a_name == "triangle") return STBIR_FILTER_TRIANGLE;
	if(a_name == "lanczos2") return STBIR_FILTER_LANCZOS4;
	a_ok = false;
	return STBIR_FILTER_MITCHELL;
}

static Image ResizeDown(const Image& a_in, int32_t a_wantWidth, int32_t a_wantHeight, stbir_filter a_filter) {
	Image out(a_wantWidth, a_wantHeight, a_in.Channels);
	stbir_pixel_layout layout = a_in.Channels == 4 ? STBIR_RGBA_PM
							  : a_in.Channels == 3 ? STBIR_RGB
												 : STBIR_1CHANNEL;
	void* r = stbir_resize(a_in.Pixels.data(), a_in.Width, a_in.Height,
						   (stbir_int64)a_in.Width * a_in.Channels * sizeof(float),
						   out.Pixels.data(), a_wantWidth, a_wantHeight,
						   (stbir_int64)a_wantWidth * a_in.Channels * sizeof(float),
						   layout, STBIR_TYPE_FLOAT, STBIR_EDGE_CLAMP, a_filter);
	if(!r) std::fprintf(stderr, "  stbir_resize failed\n");
	return out;
}

// ------------------------------------------------------------- engine run

static std::string Quote(const std::string& a_string) {
	return "\"" + a_string + "\"";
}

static bool RunEngine(const fs::path& a_exe, const fs::path& a_inDir, const fs::path& a_outDir,
					  int32_t a_engineScale, const std::string& a_model, const std::string& a_gpu) {
	std::error_code ec;
	fs::create_directories(a_outDir, ec);
	std::string cmd = Quote(fs::absolute(a_exe).string()) +
					  " -i " + Quote(fs::absolute(a_inDir).string()) +
					  " -o " + Quote(fs::absolute(a_outDir).string()) +
					  " -s " + std::to_string(a_engineScale) +
					  " -n " + Quote(a_model) + " -f png";
	if(!a_gpu.empty()) cmd += " -g " + a_gpu;
#ifdef _WIN32
	cmd = "\"" + cmd + "\"";  // cmd.a_exe outermost-Quote stripping
#endif
	std::printf("  $ %s\n", cmd.c_str());
	// The ncnn tools look for models/ relative to the a_exe; run from there.
	fs::path oldCwd = fs::current_path();
	if(a_exe.has_parent_path()) fs::current_path(fs::absolute(a_exe).parent_path(), ec);
	int32_t rc = std::system(cmd.c_str());
	fs::current_path(oldCwd, ec);
	if(rc != 0) std::fprintf(stderr, "  engine failed (rc=%d)\n", rc);
	return rc == 0;
}

// ------------------------------------------------------------------ misc

static std::string LowerExt(const fs::path& a_path) {
	std::string ext = a_path.extension().string();
	std::transform(ext.begin(), ext.end(), ext.begin(),
				   [](unsigned char c) { return(char)std::tolower(c); });
	return ext;
}

static int32_t SelfTest() {
	Image flat(16, 16, 3);
	std::fill(flat.Pixels.begin(), flat.Pixels.end(), 100.0f);
	Image down = ResizeDown(flat, 8, 8, STBIR_FILTER_MITCHELL);
	for(float v : down.Pixels) {
		if(std::abs(v - 100.0f) > 0.01f) {
			std::fprintf(stderr, "self-test: constant image drifted to %f\n", v);
			return 1;
		}
	}
	Image step(64, 4, 3);
	for(int32_t y = 0; y < 4; ++y)
		for(int32_t x = 32; x < 64; ++x)
			for(int32_t c = 0; c < 3; ++c) step.At(x, y, c) = 255.0f;
	Image stepDown = ResizeDown(step, 32, 2, STBIR_FILTER_MITCHELL);
	float lo = 0.0f, hi = 255.0f;
	for(float v : stepDown.Pixels) { lo = std::min(lo, v); hi = std::max(hi, v); }
	std::printf("self-test: constant ok, Mitchell step overshoot %.1f..%.1f\n", lo, hi);
	if(lo < -8.0f || hi > 263.0f) return 1;

	Image one(1, 1, 4);
	one.Pixels = {200.0f, 100.0f, 50.0f, 128.0f};
	Image premul, alpha;
	SplitPremultiplied(one, 0, premul, alpha);
	Image back = JoinPremultiplied(premul, alpha, 0);
	if(std::abs(back.At(0, 0, 0) - 200.0f) > 0.5f ||
		std::abs(back.At(0, 0, 3) - 128.0f) > 0.5f) {
		std::fprintf(stderr, "self-test: premultiply round-trip failed\n");
		return 1;
	}
	// Lossless WebP round-trip, animated, durations and loop preserved.
	Animation anim;
	anim.LoopCount = 3;
	for(int32_t i = 0; i < 3; ++i) {
		Image f(8, 8, 4);
		for(size_t k = 0; k < f.Pixels.size(); ++k) f.Pixels[k] = (float)((k * 37 + i * 61) % 256);
		anim.Frames.push_back(f);
		anim.DurationsMs.push_back(67);
	}
	fs::path tmp = fs::temp_directory_path() / "ImageUpscaler_selftest.webp";
	Animation backAnim;
	if(!SaveWebP(tmp, anim) || !LoadWebP(tmp, backAnim) ||
		backAnim.Frames.size() != 3 || backAnim.LoopCount != 3 ||
		backAnim.DurationsMs[0] != 67 ||
		std::abs(backAnim.Frames[1].At(3, 3, 0) - anim.Frames[1].At(3, 3, 0)) > 0.5f) {
		std::fprintf(stderr, "self-test: WebP round-trip failed\n");
		return 1;
	}
	std::printf("self-test: premultiply and WebP round-trips ok\n");
	return 0;
}

int main(int argc, char** argv) {
	CLI::App app{"AI-upscale WebP/PNG sprites via realesrgan-ncnn-vulkan"};
	std::string inRootStr, outRootStr, engineStr;
	std::string model = "realesrgan-x4plus-anime";
	std::string filterName = "mitchell";
	std::string outFormat = "webp";
	std::string gpu;
	int32_t scale = 2, engineScale = 0, border = 16;
	bool selfTestFlag = false;
	app.add_option("input", inRootStr, "input folder")->required(false);
	app.add_option("output", outRootStr, "output folder")->required(false);
	app.add_option("--engine", engineStr, "path to realesrgan-ncnn-vulkan exe");
	app.add_option("--model", model, "model name in the engine's models folder");
	app.add_option("--scale", scale, "target scale per side");
	app.add_option("--engine-scale", engineScale, "model native scale (0 = infer)");
	app.add_option("--border", border, "transparent pad before upscaling");
	app.add_option("--gpu", gpu, "GPU id for the engine");
	app.add_option("--filter", filterName,
				   "downscale filter: mitchell|mitchell-quarter|catmullrom|"
				   "bspline|box|triangle|lanczos2");
	app.add_option("--out-format", outFormat, "webp or png");
	app.add_flag("--self-test", selfTestFlag, "run self-tests and exit");
	CLI11_PARSE(app, argc, argv);
	if(selfTestFlag) return SelfTest();
	if(inRootStr.empty() || outRootStr.empty() || engineStr.empty()) {
		std::fprintf(stderr, "input, output and --engine are required\n");
		return 1;
	}
	bool filterOk;
	stbir_filter filter = ParseFilter(filterName, filterOk);
	if(!filterOk) {
		std::fprintf(stderr, "unknown --filter: %s\n", filterName.c_str());
		return 1;
	}
	if(engineScale == 0) engineScale = (model == "realesr-animevideov3") ? scale : 4;
	if(engineScale < scale) {
		std::fprintf(stderr, "engine-scale %d < scale %d\n", engineScale, scale);
		return 1;
	}
	fs::path inRoot = inRootStr, outRoot = outRootStr, engine = engineStr;

	std::vector<fs::path> files;
	for(auto& e : fs::recursive_directory_iterator(inRoot)) {
		if(!e.is_regular_file()) continue;
		std::string ext = LowerExt(e.path());
		if(ext == ".webp" || ext == ".png") files.push_back(e.path());
	}
	std::sort(files.begin(), files.end());
	if(files.empty()) {
		std::fprintf(stderr, "no WebP/PNG under %s\n", inRoot.string().c_str());
		return 1;
	}

	struct Job {
		fs::path Source;
		Animation Anim;
		std::vector<size_t> FrameIndices;    // into the flat batch
	};
	std::vector<Job> jobs;
	size_t totalFrames = 0;
	for(auto& file : files) {
		Job job;
		job.Source = file;
		bool ok = LowerExt(file) == ".webp" ? LoadWebP(file, job.Anim)
											: LoadPNG(file, job.Anim);
		if(!ok) {
			std::fprintf(stderr, "load failed: %s\n", file.string().c_str());
			return 1;
		}
		for(size_t i = 0; i < job.Anim.Frames.size(); ++i)
			job.FrameIndices.push_back(totalFrames++);
		jobs.push_back(std::move(job));
	}
	std::printf("%zu files, %zu frames, %s at %dx -> %dx target\n",
				jobs.size(), totalFrames, model.c_str(), engineScale, scale);

	auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
	fs::path tmp = fs::temp_directory_path() /
				   ("ImageUpscaler_" + std::to_string((long long)stamp));
	fs::path rgbIn = tmp / "rgb_in", aIn = tmp / "a_in";
	fs::path rgbOut = tmp / "rgb_out", aOut = tmp / "a_out";
	std::error_code ec;
	for(auto& d : {rgbIn, aIn, rgbOut, aOut}) fs::create_directories(d, ec);

	char name[32];
	for(auto& job : jobs) {
		for(size_t i = 0; i < job.Anim.Frames.size(); ++i) {
			Image premul, alpha;
			SplitPremultiplied(job.Anim.Frames[i], border, premul, alpha);
			std::snprintf(name, sizeof(name), "%05zu.png", job.FrameIndices[i]);
			if(!SavePNG(rgbIn / name, premul) || !SavePNG(aIn / name, alpha)) {
				std::fprintf(stderr, "temp write failed for %s\n", job.Source.string().c_str());
				return 1;
			}
		}
	}

	bool ok = RunEngine(engine, rgbIn, rgbOut, engineScale, model, gpu) &&
			  RunEngine(engine, aIn, aOut, engineScale, model, gpu);
	if(!ok) { fs::remove_all(tmp, ec); return 1; }

	for(auto& job : jobs) {
		Animation outAnim;
		outAnim.DurationsMs = job.Anim.DurationsMs;
		outAnim.LoopCount = job.Anim.LoopCount;
		for(size_t i = 0; i < job.Anim.Frames.size(); ++i) {
			std::snprintf(name, sizeof(name), "%05zu.png", job.FrameIndices[i]);
			Image premul, alpha;
			if(!LoadRGB(rgbOut / name, premul) || !LoadRGB(aOut / name, alpha))
				return 1;
			int32_t wantW = (job.Anim.Frames[i].Width + 2 * border) * scale;
			int32_t wantH = (job.Anim.Frames[i].Height + 2 * border) * scale;
			if(engineScale != scale) {
				premul = ResizeDown(premul, wantW, wantH, filter);
				alpha = ResizeDown(alpha, wantW, wantH, filter);
			}
			if(premul.Width != wantW || premul.Height != wantH) {
				std::fprintf(stderr, "unexpected engine output %dx%d, wanted %dx%d\n",
							 premul.Width, premul.Height, wantW, wantH);
				return 1;
			}
			outAnim.Frames.push_back(JoinPremultiplied(premul, alpha, border * scale));
		}
		fs::path dest = outRoot / fs::relative(job.Source, inRoot);
		dest.replace_extension(outFormat == "png" ? ".png" : ".webp");
		bool saved = outFormat == "png"
						 ? (outAnim.Frames.size() == 1 && SavePNG(dest, outAnim.Frames[0]))
						 : SaveWebP(dest, outAnim);
		if(!saved) {
			std::fprintf(stderr, "write failed: %s\n", dest.string().c_str());
			return 1;
		}
		std::printf("  %s -> %dx%d, %zu frame(s)\n", dest.string().c_str(),
					outAnim.Frames[0].Width, outAnim.Frames[0].Height, outAnim.Frames.size());
	}

	fs::remove_all(tmp, ec);
	std::printf("done -> %s\n", outRoot.string().c_str());
	return 0;
}
