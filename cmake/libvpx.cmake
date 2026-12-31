# VP9 decoding for movies (a movie cooked to NMOV with VP9 frames, codec 2, galaxy/render/movie_playback.h): the Switch
# version's HD cutscenes, which Nebula's Switch import cooks without transcoding where Windows' own decoder is not there.
# libvpx 1.15.2 from third_party/libvpx (BSD-3-Clause with the WebM patent grant, see THIRD-PARTY-NOTICES.md), its VP9
# decoder only (no VP8, no encoder, 8 bits), built in-tree as the static library `nebula_libvpx` with its own kernels:
# the x86-64 ones (NASM and SSE2 to AVX2 intrinsics, chosen at run time) and the aarch64 NEON ones. Other CPUs, and an
# x86-64 build without NASM, use its C functions. The configuration libvpx's configure writes (vpx_config.h, the
# rtcd headers) is kept under third_party/libvpx/config/<x86_64|arm64|generic>, made with:
#   configure --target=<x86_64-linux-gcc|arm64-linux-gcc|generic-gnu> --disable-vp8 --disable-vp9-encoder
#     --enable-vp9-decoder --disable-vp9-highbitdepth --disable-postproc --disable-vp9-postproc --enable-pic
#     --disable-examples --disable-tools --disable-docs --disable-unit-tests --disable-webm-io --disable-libyuv
#     (x86-64: --disable-avx512 --as=nasm; arm64: --disable-neon-dotprod --disable-neon-i8mm --disable-sve --disable-sve2)
# and the source lists below are the objects that build compiles. Include after cmake/dav1d.cmake, whose NASM it uses.

include_guard(GLOBAL)

set(nebula_libvpx_root "${CMAKE_CURRENT_LIST_DIR}/../third_party/libvpx")

string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" nebula_libvpx_cpu)
if(APPLE AND CMAKE_OSX_ARCHITECTURES)
    string(TOLOWER "${CMAKE_OSX_ARCHITECTURES}" nebula_libvpx_cpu)
endif()
if(ANDROID AND ANDROID_ABI)
    string(TOLOWER "${ANDROID_ABI}" nebula_libvpx_cpu)
endif()
set(nebula_libvpx_config generic)
if(nebula_libvpx_cpu MATCHES "^(x86_64|amd64|x64)$" AND NOT MSVC)
    if(nebula_dav1d_nasm_ok)
        set(nebula_libvpx_config x86_64)
    else()
        message(WARNING "libvpx's x86-64 kernels are not built (no NASM 2.14 or later): its C functions decode VP9 movies.")
    endif()
elseif(nebula_libvpx_cpu MATCHES "^(aarch64|arm64|arm64-v8a)$" AND NOT MSVC)
    set(nebula_libvpx_config arm64)
endif()

set(nebula_libvpx_sources
    vp9/common/vp9_alloccommon.c vp9/common/vp9_blockd.c vp9/common/vp9_common_data.c vp9/common/vp9_entropy.c
    vp9/common/vp9_entropymode.c vp9/common/vp9_entropymv.c vp9/common/vp9_filter.c vp9/common/vp9_frame_buffers.c
    vp9/common/vp9_idct.c vp9/common/vp9_loopfilter.c vp9/common/vp9_mvref_common.c vp9/common/vp9_pred_common.c
    vp9/common/vp9_quant_common.c vp9/common/vp9_reconinter.c vp9/common/vp9_reconintra.c vp9/common/vp9_rtcd.c
    vp9/common/vp9_scale.c vp9/common/vp9_scan.c vp9/common/vp9_seg_common.c vp9/common/vp9_thread_common.c
    vp9/common/vp9_tile_common.c
    vp9/decoder/vp9_decodeframe.c vp9/decoder/vp9_decodemv.c vp9/decoder/vp9_decoder.c vp9/decoder/vp9_detokenize.c
    vp9/decoder/vp9_dsubexp.c vp9/decoder/vp9_job_queue.c
    vp9/vp9_dx_iface.c vp9/vp9_iface_common.c
    vpx/src/vpx_codec.c vpx/src/vpx_decoder.c vpx/src/vpx_encoder.c vpx/src/vpx_image.c
    vpx_dsp/bitreader.c vpx_dsp/bitreader_buffer.c vpx_dsp/intrapred.c vpx_dsp/inv_txfm.c vpx_dsp/loopfilter.c
    vpx_dsp/prob.c vpx_dsp/skin_detection.c vpx_dsp/vpx_convolve.c vpx_dsp/vpx_dsp_rtcd.c
    vpx_mem/vpx_mem.c
    vpx_scale/generic/gen_scalers.c vpx_scale/generic/vpx_scale.c vpx_scale/generic/yv12config.c
    vpx_scale/generic/yv12extend.c vpx_scale/vpx_scale_rtcd.c
    vpx_util/vpx_thread.c vpx_util/vpx_write_yuv_frame.c
    config/${nebula_libvpx_config}/vpx_config.c)

if(nebula_libvpx_config STREQUAL "x86_64")
    list(APPEND nebula_libvpx_sources
        vpx_dsp/x86/intrapred_sse2.asm vpx_dsp/x86/intrapred_ssse3.asm vpx_dsp/x86/inv_wht_sse2.asm
        vpx_dsp/x86/vpx_convolve_copy_sse2.asm vpx_dsp/x86/vpx_subpixel_8t_sse2.asm vpx_dsp/x86/vpx_subpixel_8t_ssse3.asm
        vpx_dsp/x86/vpx_subpixel_bilinear_sse2.asm vpx_dsp/x86/vpx_subpixel_bilinear_ssse3.asm vpx_ports/emms_mmx.asm
        vp9/common/x86/vp9_idct_intrin_sse2.c vpx_dsp/x86/inv_txfm_sse2.c vpx_dsp/x86/loopfilter_sse2.c
        vpx_dsp/x86/vpx_subpixel_4t_intrin_sse2.c)
    set(nebula_libvpx_ssse3 vpx_dsp/x86/inv_txfm_ssse3.c vpx_dsp/x86/vpx_subpixel_8t_intrin_ssse3.c)
    set(nebula_libvpx_avx2 vpx_dsp/x86/inv_txfm_avx2.c vpx_dsp/x86/loopfilter_avx2.c vpx_dsp/x86/vpx_subpixel_8t_intrin_avx2.c)
    list(APPEND nebula_libvpx_sources ${nebula_libvpx_ssse3} ${nebula_libvpx_avx2})
    # Each kernel file is built for its own instructions; the rtcd tables call it only on a CPU that has them.
    foreach(file ${nebula_libvpx_ssse3})
        set_source_files_properties("${nebula_libvpx_root}/${file}" PROPERTIES COMPILE_OPTIONS "-mssse3")
    endforeach()
    foreach(file ${nebula_libvpx_avx2})
        set_source_files_properties("${nebula_libvpx_root}/${file}" PROPERTIES COMPILE_OPTIONS "-mavx2")
    endforeach()
elseif(nebula_libvpx_config STREQUAL "arm64")
    list(APPEND nebula_libvpx_sources
        vp9/common/arm/neon/vp9_iht16x16_add_neon.c vp9/common/arm/neon/vp9_iht4x4_add_neon.c
        vp9/common/arm/neon/vp9_iht8x8_add_neon.c
        vpx_dsp/arm/idct16x16_1_add_neon.c vpx_dsp/arm/idct16x16_add_neon.c vpx_dsp/arm/idct32x32_135_add_neon.c
        vpx_dsp/arm/idct32x32_1_add_neon.c vpx_dsp/arm/idct32x32_34_add_neon.c vpx_dsp/arm/idct32x32_add_neon.c
        vpx_dsp/arm/idct4x4_1_add_neon.c vpx_dsp/arm/idct4x4_add_neon.c vpx_dsp/arm/idct8x8_1_add_neon.c
        vpx_dsp/arm/idct8x8_add_neon.c vpx_dsp/arm/intrapred_neon.c vpx_dsp/arm/loopfilter_neon.c
        vpx_dsp/arm/vpx_convolve8_neon.c vpx_dsp/arm/vpx_convolve_avg_neon.c vpx_dsp/arm/vpx_convolve_copy_neon.c
        vpx_dsp/arm/vpx_convolve_neon.c vpx_dsp/arm/vpx_scaled_convolve8_neon.c
        vpx_ports/aarch64_cpudetect.c)
endif()
list(TRANSFORM nebula_libvpx_sources PREPEND "${nebula_libvpx_root}/")

find_package(Threads REQUIRED)
add_library(nebula_libvpx STATIC ${nebula_libvpx_sources})
target_include_directories(nebula_libvpx PRIVATE "${nebula_libvpx_root}/config/${nebula_libvpx_config}"
                                                 "${nebula_libvpx_root}/config" "${nebula_libvpx_root}")
target_include_directories(nebula_libvpx SYSTEM INTERFACE "${nebula_libvpx_root}")
target_compile_definitions(nebula_libvpx PRIVATE $<$<COMPILE_LANGUAGE:C>:_FILE_OFFSET_BITS=64>)
target_compile_options(nebula_libvpx PRIVATE $<$<COMPILE_LANGUAGE:C>:-w -O2 -fvisibility=hidden -std=gnu99>)
if(nebula_libvpx_config STREQUAL "x86_64")
    # NASM's include paths end in a separator: the configuration's folder (vpx_config.asm) and libvpx's root.
    target_compile_options(nebula_libvpx PRIVATE
        "$<$<COMPILE_LANGUAGE:ASM_NASM>:-I${nebula_libvpx_root}/config/x86_64/;-I${nebula_libvpx_root}/>")
endif()
set_target_properties(nebula_libvpx PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(nebula_libvpx PRIVATE Threads::Threads)
target_link_libraries(nebula_libvpx INTERFACE Threads::Threads)
