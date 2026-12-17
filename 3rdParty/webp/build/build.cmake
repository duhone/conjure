block()

set(root "${CMAKE_CURRENT_LIST_DIR}/..")

set(CR_INTERFACE_HEADERS
    ${root}/libwebp/src/webp/decode.h
    ${root}/libwebp/src/webp/types.h
)

set(CR_INTERFACE_MODULES
)

set(CR_IMPLEMENTATION
    ${root}/libwebp/src/dec/alpha_dec.c
    ${root}/libwebp/src/dec/buffer_dec.c
    ${root}/libwebp/src/dec/frame_dec.c
    ${root}/libwebp/src/dec/idec_dec.c
    ${root}/libwebp/src/dec/io_dec.c
    ${root}/libwebp/src/dec/quant_dec.c
    ${root}/libwebp/src/dec/tree_dec.c
    ${root}/libwebp/src/dec/vp8_dec.c
    ${root}/libwebp/src/dec/vp8l_dec.c
    ${root}/libwebp/src/dec/webp_dec.c
    ${root}/libwebp/src/dsp/alpha_processing.c
    ${root}/libwebp/src/dsp/alpha_processing_sse2.c
    ${root}/libwebp/src/dsp/alpha_processing_sse41.c
    ${root}/libwebp/src/dsp/cpu.c
    ${root}/libwebp/src/dsp/dec.c
    ${root}/libwebp/src/dsp/dec_clip_tables.c
    ${root}/libwebp/src/dsp/dec_sse2.c
    ${root}/libwebp/src/dsp/dec_sse41.c
    ${root}/libwebp/src/dsp/filters.c
    ${root}/libwebp/src/dsp/filters_sse2.c
    ${root}/libwebp/src/dsp/lossless.c
    ${root}/libwebp/src/dsp/lossless_sse2.c
    ${root}/libwebp/src/dsp/lossless_sse41.c
    ${root}/libwebp/src/dsp/lossless_avx2.c
    ${root}/libwebp/src/dsp/rescaler.c
    ${root}/libwebp/src/dsp/rescaler_sse2.c
    ${root}/libwebp/src/dsp/upsampling.c
    ${root}/libwebp/src/dsp/upsampling_sse2.c
    ${root}/libwebp/src/dsp/upsampling_sse41.c
    ${root}/libwebp/src/dsp/yuv.c
    ${root}/libwebp/src/dsp/yuv_sse2.c
    ${root}/libwebp/src/dsp/yuv_sse41.c
    ${root}/libwebp/src/utils/bit_reader_utils.c
    ${root}/libwebp/src/utils/color_cache_utils.c
    ${root}/libwebp/src/utils/filters_utils.c
    ${root}/libwebp/src/utils/huffman_utils.c
    ${root}/libwebp/src/utils/palette.c
    ${root}/libwebp/src/utils/quant_levels_dec_utils.c
    ${root}/libwebp/src/utils/random_utils.c
    ${root}/libwebp/src/utils/rescaler_utils.c
    ${root}/libwebp/src/utils/thread_utils.c
    ${root}/libwebp/src/utils/utils.c
    ${root}/libwebp/src/demux/anim_decode.c
    ${root}/libwebp/src/demux/demux.c
)

set(CR_BUILD_FILES
    ${root}/build/build.cmake
)

add_library(webp)
settings3rdParty(webp)

target_compile_definitions(webp PUBLIC WEBP_HAVE_SSE2=1)
target_compile_definitions(webp PUBLIC WEBP_HAVE_SSE41=1)
target_compile_definitions(webp PUBLIC WEBP_HAVE_AVX2=1)
target_compile_definitions(webp PUBLIC WEBP_USE_THREAD=1)

target_include_directories(webp SYSTEM PRIVATE "${root}/libwebp")
target_include_directories(webp SYSTEM PUBLIC "${root}/libwebp/src")

# Encoder + mux, split into its own target so the game only links the
# decode side above. Tools that write WebP (e.g. ImageUpscaler) link
# webp_encode instead.
set(CR_INTERFACE_HEADERS
    ${root}/libwebp/src/webp/encode.h
    ${root}/libwebp/src/webp/mux.h
    ${root}/libwebp/src/webp/mux_types.h
)

set(CR_INTERFACE_MODULES
)

set(CR_IMPLEMENTATION
    ${root}/libwebp/src/enc/alpha_enc.c
    ${root}/libwebp/src/enc/analysis_enc.c
    ${root}/libwebp/src/enc/backward_references_cost_enc.c
    ${root}/libwebp/src/enc/backward_references_enc.c
    ${root}/libwebp/src/enc/config_enc.c
    ${root}/libwebp/src/enc/cost_enc.c
    ${root}/libwebp/src/enc/filter_enc.c
    ${root}/libwebp/src/enc/frame_enc.c
    ${root}/libwebp/src/enc/histogram_enc.c
    ${root}/libwebp/src/enc/iterator_enc.c
    ${root}/libwebp/src/enc/near_lossless_enc.c
    ${root}/libwebp/src/enc/picture_csp_enc.c
    ${root}/libwebp/src/enc/picture_enc.c
    ${root}/libwebp/src/enc/picture_psnr_enc.c
    ${root}/libwebp/src/enc/picture_rescale_enc.c
    ${root}/libwebp/src/enc/picture_tools_enc.c
    ${root}/libwebp/src/enc/predictor_enc.c
    ${root}/libwebp/src/enc/quant_enc.c
    ${root}/libwebp/src/enc/syntax_enc.c
    ${root}/libwebp/src/enc/token_enc.c
    ${root}/libwebp/src/enc/tree_enc.c
    ${root}/libwebp/src/enc/vp8l_enc.c
    ${root}/libwebp/src/enc/webp_enc.c
    ${root}/libwebp/src/mux/anim_encode.c
    ${root}/libwebp/src/mux/muxedit.c
    ${root}/libwebp/src/mux/muxinternal.c
    ${root}/libwebp/src/mux/muxread.c
    ${root}/libwebp/src/dsp/cost.c
    ${root}/libwebp/src/dsp/cost_sse2.c
    ${root}/libwebp/src/dsp/enc.c
    ${root}/libwebp/src/dsp/enc_sse2.c
    ${root}/libwebp/src/dsp/enc_sse41.c
    ${root}/libwebp/src/dsp/lossless_enc.c
    ${root}/libwebp/src/dsp/lossless_enc_avx2.c
    ${root}/libwebp/src/dsp/lossless_enc_sse2.c
    ${root}/libwebp/src/dsp/lossless_enc_sse41.c
    ${root}/libwebp/src/dsp/ssim.c
    ${root}/libwebp/src/dsp/ssim_sse2.c
    ${root}/libwebp/sharpyuv/sharpyuv.c
    ${root}/libwebp/sharpyuv/sharpyuv_cpu.c
    ${root}/libwebp/sharpyuv/sharpyuv_csp.c
    ${root}/libwebp/sharpyuv/sharpyuv_dsp.c
    ${root}/libwebp/sharpyuv/sharpyuv_gamma.c
    ${root}/libwebp/sharpyuv/sharpyuv_sse2.c
    ${root}/libwebp/src/utils/bit_writer_utils.c
    ${root}/libwebp/src/utils/huffman_encode_utils.c
    ${root}/libwebp/src/utils/quant_levels_utils.c
)

set(CR_BUILD_FILES
)

add_library(webp_encode)
settings3rdParty(webp_encode)

target_link_libraries(webp_encode PUBLIC webp)

# Upstream default; without it near_lossless_enc.c is a stub and
# WebPConfig.near_lossless silently does nothing.
target_compile_definitions(webp_encode PRIVATE WEBP_NEAR_LOSSLESS=1)

target_include_directories(webp_encode SYSTEM PRIVATE "${root}/libwebp")

endblock()
