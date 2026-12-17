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

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

// ------------------------------------------------------------------ image

struct Image {
    int w = 0, h = 0, channels = 0;
    std::vector<float> px;  // row-major, 0..255 range
    Image() = default;
    Image(int w_, int h_, int c) : w(w_), h(h_), channels(c), px((size_t)w_ * h_ * c, 0.0f) {}
    float& at(int x, int y, int c) { return px[((size_t)y * w + x) * channels + c]; }
    float at(int x, int y, int c) const { return px[((size_t)y * w + x) * channels + c]; }
};

struct Animation {
    std::vector<Image> frames;       // RGBA, straight alpha
    std::vector<int> durationsMs;    // per frame; 0 for stills
    int loopCount = 0;               // 0 = forever
};

static std::vector<unsigned char> toBytes(const Image& img) {
    std::vector<unsigned char> bytes(img.px.size());
    for (size_t i = 0; i < img.px.size(); ++i)
        bytes[i] = (unsigned char)std::lround(std::clamp(img.px[i], 0.0f, 255.0f));
    return bytes;
}

static bool readFile(const fs::path& path, std::vector<unsigned char>& out) {
    FILE* f = std::fopen(path.string().c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    out.resize(size > 0 ? (size_t)size : 0);
    bool ok = size == 0 || std::fread(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    return ok;
}

static bool writeFile(const fs::path& path, const unsigned char* data, size_t size) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    FILE* f = std::fopen(path.string().c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(data, 1, size, f) == size;
    std::fclose(f);
    return ok;
}

// --------------------------------------------------------------- WebP I/O

static bool loadWebP(const fs::path& path, Animation& out) {
    std::vector<unsigned char> data;
    if (!readFile(path, data)) return false;
    WebPData webpData{data.data(), data.size()};

    WebPAnimDecoderOptions options;
    WebPAnimDecoderOptionsInit(&options);
    options.use_threads = 1;
    options.color_mode = MODE_RGBA;  // straight alpha; we premultiply
    WebPAnimDecoder* decoder = WebPAnimDecoderNew(&webpData, &options);
    if (!decoder) return false;

    WebPAnimInfo info;
    if (!WebPAnimDecoderGetInfo(decoder, &info)) {
        WebPAnimDecoderDelete(decoder);
        return false;
    }

    // Loop count is not in WebPAnimInfo; ask the demuxer.
    if (WebPDemuxer* demux = WebPDemux(&webpData)) {
        out.loopCount = (int)WebPDemuxGetI(demux, WEBP_FF_LOOP_COUNT);
        WebPDemuxDelete(demux);
    }

    int prevTimestamp = 0;
    while (WebPAnimDecoderHasMoreFrames(decoder)) {
        unsigned char* buf = nullptr;
        int timestamp = 0;
        if (!WebPAnimDecoderGetNext(decoder, &buf, &timestamp)) {
            WebPAnimDecoderDelete(decoder);
            return false;
        }
        Image frame((int)info.canvas_width, (int)info.canvas_height, 4);
        for (size_t i = 0; i < frame.px.size(); ++i) frame.px[i] = buf[i];
        out.frames.push_back(std::move(frame));
        out.durationsMs.push_back(timestamp - prevTimestamp);
        prevTimestamp = timestamp;
    }
    WebPAnimDecoderDelete(decoder);
    return !out.frames.empty();
}

// Encode one RGBA frame as a lossless WebP bitstream (exact=1 keeps RGB
// under transparent pixels). Caller frees with WebPFree.
static bool encodeFrameLossless(const Image& rgba, WebPData& out) {
    std::vector<unsigned char> bytes = toBytes(rgba);
    WebPConfig config;
    if (!WebPConfigInit(&config)) return false;
    config.lossless = 1;
    config.exact = 1;
    config.method = 6;  // smallest file; these are tiny sprites
    if (!WebPValidateConfig(&config)) return false;

    WebPPicture picture;
    if (!WebPPictureInit(&picture)) return false;
    picture.width = rgba.w;
    picture.height = rgba.h;
    picture.use_argb = 1;
    WebPMemoryWriter writer;
    WebPMemoryWriterInit(&writer);
    picture.writer = WebPMemoryWrite;
    picture.custom_ptr = &writer;
    bool ok = WebPPictureImportRGBA(&picture, bytes.data(), rgba.w * 4) &&
              WebPEncode(&config, &picture);
    WebPPictureFree(&picture);
    if (!ok) {
        WebPMemoryWriterClear(&writer);
        return false;
    }
    out.bytes = writer.mem;
    out.size = writer.size;
    return true;
}

static bool saveWebP(const fs::path& path, const Animation& anim) {
    if (anim.frames.size() == 1) {
        WebPData data;
        if (!encodeFrameLossless(anim.frames[0], data)) return false;
        bool ok = writeFile(path, data.bytes, data.size);
        WebPFree((void*)data.bytes);
        return ok;
    }
    WebPMux* mux = WebPMuxNew();
    if (!mux) return false;
    WebPMuxAnimParams params{};
    params.loop_count = anim.loopCount;
    params.bgcolor = 0x00000000;
    bool ok = WebPMuxSetAnimationParams(mux, &params) == WEBP_MUX_OK;
    for (size_t i = 0; ok && i < anim.frames.size(); ++i) {
        WebPData frameData;
        if (!encodeFrameLossless(anim.frames[i], frameData)) { ok = false; break; }
        WebPMuxFrameInfo frameInfo{};
        frameInfo.bitstream = frameData;
        frameInfo.duration = anim.durationsMs[i];
        frameInfo.id = WEBP_CHUNK_ANMF;
        frameInfo.x_offset = 0;
        frameInfo.y_offset = 0;
        frameInfo.dispose_method = WEBP_MUX_DISPOSE_BACKGROUND;
        frameInfo.blend_method = WEBP_MUX_NO_BLEND;
        ok = WebPMuxPushFrame(mux, &frameInfo, 1) == WEBP_MUX_OK;
        WebPFree((void*)frameData.bytes);
    }
    WebPData assembled{nullptr, 0};
    if (ok) ok = WebPMuxAssemble(mux, &assembled) == WEBP_MUX_OK;
    if (ok) ok = writeFile(path, assembled.bytes, assembled.size);
    WebPDataClear(&assembled);
    WebPMuxDelete(mux);
    return ok;
}

// ---------------------------------------------------------------- PNG I/O

static bool loadPNG(const fs::path& path, Animation& out) {
    int w, h, comp;
    unsigned char* data = stbi_load(path.string().c_str(), &w, &h, &comp, 4);
    if (!data) return false;
    Image frame(w, h, 4);
    for (size_t i = 0; i < frame.px.size(); ++i) frame.px[i] = data[i];
    stbi_image_free(data);
    out.frames.push_back(std::move(frame));
    out.durationsMs.push_back(0);
    return true;
}

static bool savePNG(const fs::path& path, const Image& img) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::vector<unsigned char> bytes = toBytes(img);
    return stbi_write_png(path.string().c_str(), img.w, img.h, img.channels,
                          bytes.data(), img.w * img.channels) != 0;
}

static bool loadRGB(const fs::path& path, Image& out) {
    int w, h, comp;
    unsigned char* data = stbi_load(path.string().c_str(), &w, &h, &comp, 3);
    if (!data) return false;
    out = Image(w, h, 3);
    for (size_t i = 0; i < out.px.size(); ++i) out.px[i] = data[i];
    stbi_image_free(data);
    return true;
}

// ------------------------------------------------------- alpha split/join

static void splitPremultiplied(const Image& rgba, int border,
                               Image& premul, Image& alpha) {
    premul = Image(rgba.w + 2 * border, rgba.h + 2 * border, 3);
    alpha = Image(rgba.w + 2 * border, rgba.h + 2 * border, 3);
    for (int y = 0; y < rgba.h; ++y) {
        for (int x = 0; x < rgba.w; ++x) {
            float a = rgba.at(x, y, 3);
            float af = a / 255.0f;
            for (int c = 0; c < 3; ++c) {
                premul.at(x + border, y + border, c) = rgba.at(x, y, c) * af;
                alpha.at(x + border, y + border, c) = a;
            }
        }
    }
}

// Inverse of splitPremultiplied, cropping the (scaled) border. RGB under
// near-zero alpha is zeroed rather than un-premultiplied, which would
// amplify quantization noise into speckles.
static Image joinPremultiplied(const Image& premul, const Image& alpha, int border) {
    Image out(premul.w - 2 * border, premul.h - 2 * border, 4);
    for (int y = 0; y < out.h; ++y) {
        for (int x = 0; x < out.w; ++x) {
            int sx = x + border, sy = y + border;
            float a = (alpha.at(sx, sy, 0) + alpha.at(sx, sy, 1) + alpha.at(sx, sy, 2)) / 3.0f;
            out.at(x, y, 3) = a;
            if (a > 8.0f) {
                float af = a / 255.0f;
                for (int c = 0; c < 3; ++c)
                    out.at(x, y, c) = premul.at(sx, sy, c) / af;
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
static stbir_filter parseFilter(const std::string& name, bool& ok) {
    ok = true;
    if (name == "mitchell") return STBIR_FILTER_MITCHELL;
    if (name == "mitchell-quarter") return STBIR_FILTER_MITCHELL_QUARTER;
    if (name == "catmullrom") return STBIR_FILTER_CATMULLROM;
    if (name == "bspline") return STBIR_FILTER_CUBICBSPLINE;
    if (name == "box") return STBIR_FILTER_BOX;
    if (name == "triangle") return STBIR_FILTER_TRIANGLE;
    if (name == "lanczos2") return STBIR_FILTER_LANCZOS4;
    ok = false;
    return STBIR_FILTER_MITCHELL;
}

static Image resizeDown(const Image& in, int wantW, int wantH, stbir_filter filter) {
    Image out(wantW, wantH, in.channels);
    stbir_pixel_layout layout = in.channels == 4 ? STBIR_RGBA_PM
                              : in.channels == 3 ? STBIR_RGB
                                                 : STBIR_1CHANNEL;
    void* r = stbir_resize(in.px.data(), in.w, in.h,
                           (stbir_int64)in.w * in.channels * sizeof(float),
                           out.px.data(), wantW, wantH,
                           (stbir_int64)wantW * in.channels * sizeof(float),
                           layout, STBIR_TYPE_FLOAT, STBIR_EDGE_CLAMP, filter);
    if (!r) std::fprintf(stderr, "  stbir_resize failed\n");
    return out;
}

// ------------------------------------------------------------- engine run

static std::string quote(const std::string& s) {
    return "\"" + s + "\"";
}

static bool runEngine(const fs::path& exe, const fs::path& inDir,
                      const fs::path& outDir, int engineScale,
                      const std::string& model, const std::string& gpu) {
    std::error_code ec;
    fs::create_directories(outDir, ec);
    std::string cmd = quote(fs::absolute(exe).string()) +
                      " -i " + quote(fs::absolute(inDir).string()) +
                      " -o " + quote(fs::absolute(outDir).string()) +
                      " -s " + std::to_string(engineScale) +
                      " -n " + quote(model) + " -f png";
    if (!gpu.empty()) cmd += " -g " + gpu;
#ifdef _WIN32
    cmd = "\"" + cmd + "\"";  // cmd.exe outermost-quote stripping
#endif
    std::printf("  $ %s\n", cmd.c_str());
    // The ncnn tools look for models/ relative to the exe; run from there.
    fs::path oldCwd = fs::current_path();
    if (exe.has_parent_path()) fs::current_path(fs::absolute(exe).parent_path(), ec);
    int rc = std::system(cmd.c_str());
    fs::current_path(oldCwd, ec);
    if (rc != 0) std::fprintf(stderr, "  engine failed (rc=%d)\n", rc);
    return rc == 0;
}

// ------------------------------------------------------------------ misc

static std::string lowerExt(const fs::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    return ext;
}

static int selfTest() {
    Image flat(16, 16, 3);
    std::fill(flat.px.begin(), flat.px.end(), 100.0f);
    Image down = resizeDown(flat, 8, 8, STBIR_FILTER_MITCHELL);
    for (float v : down.px) {
        if (std::abs(v - 100.0f) > 0.01f) {
            std::fprintf(stderr, "self-test: constant image drifted to %f\n", v);
            return 1;
        }
    }
    Image step(64, 4, 3);
    for (int y = 0; y < 4; ++y)
        for (int x = 32; x < 64; ++x)
            for (int c = 0; c < 3; ++c) step.at(x, y, c) = 255.0f;
    Image stepDown = resizeDown(step, 32, 2, STBIR_FILTER_MITCHELL);
    float lo = 0.0f, hi = 255.0f;
    for (float v : stepDown.px) { lo = std::min(lo, v); hi = std::max(hi, v); }
    std::printf("self-test: constant ok, Mitchell step overshoot %.1f..%.1f\n", lo, hi);
    if (lo < -8.0f || hi > 263.0f) return 1;

    Image one(1, 1, 4);
    one.px = {200.0f, 100.0f, 50.0f, 128.0f};
    Image premul, alpha;
    splitPremultiplied(one, 0, premul, alpha);
    Image back = joinPremultiplied(premul, alpha, 0);
    if (std::abs(back.at(0, 0, 0) - 200.0f) > 0.5f ||
        std::abs(back.at(0, 0, 3) - 128.0f) > 0.5f) {
        std::fprintf(stderr, "self-test: premultiply round-trip failed\n");
        return 1;
    }
    // Lossless WebP round-trip, animated, durations and loop preserved.
    Animation anim;
    anim.loopCount = 3;
    for (int i = 0; i < 3; ++i) {
        Image f(8, 8, 4);
        for (size_t k = 0; k < f.px.size(); ++k) f.px[k] = (float)((k * 37 + i * 61) % 256);
        anim.frames.push_back(f);
        anim.durationsMs.push_back(67);
    }
    fs::path tmp = fs::temp_directory_path() / "ImageUpscaler_selftest.webp";
    Animation backAnim;
    if (!saveWebP(tmp, anim) || !loadWebP(tmp, backAnim) ||
        backAnim.frames.size() != 3 || backAnim.loopCount != 3 ||
        backAnim.durationsMs[0] != 67 ||
        std::abs(backAnim.frames[1].at(3, 3, 0) - anim.frames[1].at(3, 3, 0)) > 0.5f) {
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
    int scale = 2, engineScale = 0, border = 16;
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
    if (selfTestFlag) return selfTest();
    if (inRootStr.empty() || outRootStr.empty() || engineStr.empty()) {
        std::fprintf(stderr, "input, output and --engine are required\n");
        return 1;
    }
    bool filterOk;
    stbir_filter filter = parseFilter(filterName, filterOk);
    if (!filterOk) {
        std::fprintf(stderr, "unknown --filter: %s\n", filterName.c_str());
        return 1;
    }
    if (engineScale == 0) engineScale = (model == "realesr-animevideov3") ? scale : 4;
    if (engineScale < scale) {
        std::fprintf(stderr, "engine-scale %d < scale %d\n", engineScale, scale);
        return 1;
    }
    fs::path inRoot = inRootStr, outRoot = outRootStr, engine = engineStr;

    std::vector<fs::path> files;
    for (auto& e : fs::recursive_directory_iterator(inRoot)) {
        if (!e.is_regular_file()) continue;
        std::string ext = lowerExt(e.path());
        if (ext == ".webp" || ext == ".png") files.push_back(e.path());
    }
    std::sort(files.begin(), files.end());
    if (files.empty()) {
        std::fprintf(stderr, "no WebP/PNG under %s\n", inRoot.string().c_str());
        return 1;
    }

    struct Job {
        fs::path src;
        Animation anim;
        std::vector<size_t> frameIndices;  // into the flat batch
    };
    std::vector<Job> jobs;
    size_t totalFrames = 0;
    for (auto& file : files) {
        Job job;
        job.src = file;
        bool ok = lowerExt(file) == ".webp" ? loadWebP(file, job.anim)
                                            : loadPNG(file, job.anim);
        if (!ok) {
            std::fprintf(stderr, "load failed: %s\n", file.string().c_str());
            return 1;
        }
        for (size_t i = 0; i < job.anim.frames.size(); ++i)
            job.frameIndices.push_back(totalFrames++);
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
    for (auto& d : {rgbIn, aIn, rgbOut, aOut}) fs::create_directories(d, ec);

    char name[32];
    for (auto& job : jobs) {
        for (size_t i = 0; i < job.anim.frames.size(); ++i) {
            Image premul, alpha;
            splitPremultiplied(job.anim.frames[i], border, premul, alpha);
            std::snprintf(name, sizeof(name), "%05zu.png", job.frameIndices[i]);
            if (!savePNG(rgbIn / name, premul) || !savePNG(aIn / name, alpha)) {
                std::fprintf(stderr, "temp write failed for %s\n", job.src.string().c_str());
                return 1;
            }
        }
    }

    bool ok = runEngine(engine, rgbIn, rgbOut, engineScale, model, gpu) &&
              runEngine(engine, aIn, aOut, engineScale, model, gpu);
    if (!ok) { fs::remove_all(tmp, ec); return 1; }

    for (auto& job : jobs) {
        Animation outAnim;
        outAnim.durationsMs = job.anim.durationsMs;
        outAnim.loopCount = job.anim.loopCount;
        for (size_t i = 0; i < job.anim.frames.size(); ++i) {
            std::snprintf(name, sizeof(name), "%05zu.png", job.frameIndices[i]);
            Image premul, alpha;
            if (!loadRGB(rgbOut / name, premul) || !loadRGB(aOut / name, alpha))
                return 1;
            int wantW = (job.anim.frames[i].w + 2 * border) * scale;
            int wantH = (job.anim.frames[i].h + 2 * border) * scale;
            if (engineScale != scale) {
                premul = resizeDown(premul, wantW, wantH, filter);
                alpha = resizeDown(alpha, wantW, wantH, filter);
            }
            if (premul.w != wantW || premul.h != wantH) {
                std::fprintf(stderr, "unexpected engine output %dx%d, wanted %dx%d\n",
                             premul.w, premul.h, wantW, wantH);
                return 1;
            }
            outAnim.frames.push_back(joinPremultiplied(premul, alpha, border * scale));
        }
        fs::path dest = outRoot / fs::relative(job.src, inRoot);
        dest.replace_extension(outFormat == "png" ? ".png" : ".webp");
        bool saved = outFormat == "png"
                         ? (outAnim.frames.size() == 1 && savePNG(dest, outAnim.frames[0]))
                         : saveWebP(dest, outAnim);
        if (!saved) {
            std::fprintf(stderr, "write failed: %s\n", dest.string().c_str());
            return 1;
        }
        std::printf("  %s -> %dx%d, %zu frame(s)\n", dest.string().c_str(),
                    outAnim.frames[0].w, outAnim.frames[0].h, outAnim.frames.size());
    }

    fs::remove_all(tmp, ec);
    std::printf("done -> %s\n", outRoot.string().c_str());
    return 0;
}
