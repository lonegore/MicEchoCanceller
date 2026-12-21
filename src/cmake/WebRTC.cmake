# The standalone extraction defaults to GCC flags and a shared library.
get_target_property(rtc_sources webrtc_aec3 SOURCES)
get_target_property(rtc_includes webrtc_aec3 INCLUDE_DIRECTORIES)
set_target_properties(webrtc_aec3 PROPERTIES EXCLUDE_FROM_ALL TRUE)
# MSVC exposes SIMD lanes via union members instead of operator[].
set(avx "${aec3_SOURCE_DIR}/src/audio_processing/aec3/matched_filter_avx2.cc")
file(READ "${avx}" lanes)
string(REPLACE "s_inst_hadd_256[" "s_inst_hadd_256.m256_f32[" lanes "${lanes}")
string(REPLACE "e_128[" "e_128.m128_f32[" lanes "${lanes}")
string(REPLACE "+= sum[" "+= sum.m128_f32[" lanes "${lanes}")
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/matched_filter_avx2.cc" CONTENT "${lanes}" @ONLY)
list(REMOVE_ITEM rtc_sources "${avx}")
list(APPEND rtc_sources "${CMAKE_BINARY_DIR}/matched_filter_avx2.cc")
# Pass per-instance tuning to WebRTC's existing live suppressor update path.
# Generate local copies so the pinned upstream checkout stays untouched.
set(config_header "api/echo_canceller3_config.h")
file(READ "${aec3_SOURCE_DIR}/src/${config_header}" config_text)
string(REPLACE "} suppressor;" "  float voice_recovery = 0.f;
  } suppressor;
  struct LiveSuppressor { Suppressor settings; unsigned revision = 0; float pause_strength = 0.f; };
  const LiveSuppressor* live_suppressor = nullptr;" config_text "${config_text}")
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/live/${config_header}" CONTENT "${config_text}" @ONLY)
set(remover "${aec3_SOURCE_DIR}/src/audio_processing/aec3/echo_remover.cc")
file(READ "${remover}" remover_text)
string(REPLACE "bool ml_ree_was_active_ = false;" "bool ml_ree_was_active_ = false;
  unsigned live_revision_ = 0;
  PauseGain pause_gain_;
  SpeechOnset onset_;" remover_text "${remover_text}")
string(REPLACE "suppression_gain_.GetGain(active_suppressor_config, config_changed,"
    "const auto* live = config_.live_suppressor;
    const bool changed = live && live_revision_ != live->revision;
    if (changed) live_revision_ = live->revision;
    if (live && num_capture_channels_ == 1) {
      float render = 0.f;
      for (int ch = 0; ch < x.NumChannels(); ++ch)
        for (float sample : x.View(0, ch)) render += sample * sample;
      const bool saturated = aec_state_.SaturatedEcho() || aec_state_.SaturatedCapture();
      onset_.protect(saturated ? 0.f : live->settings.voice_recovery, render, Y2[0],
                     S2_linear[0], cng_.NoiseSpectrum()[0], R2[0]);
    }
    suppression_gain_.GetGain(live ? live->settings : active_suppressor_config, config_changed || changed,"
    remover_text "${remover_text}")
string(REPLACE "high_bands_gain, Y_fft, y);" [=[high_bands_gain, Y_fft, y);
    if (live && num_capture_channels_ == 1) {
      const auto [start, end] = pause_gain_.next(live->pause_strength,
          Y2[0], S2_linear[0], cng_.NoiseSpectrum()[0]);
      if (start != 1.f || end != 1.f) {
        for (int b = 0; b < y->NumBands(); ++b) {
          auto band = y->View(b, 0);
          for (int i = 0; i < kBlockSize; ++i)
            band[i] *= start + (end - start) * ((i + 1.f) / kBlockSize);
        }
      }
    }]=] remover_text "${remover_text}")
if(NOT remover_text MATCHES "onset_.protect" OR NOT remover_text MATCHES "pause_gain_.next")
    message(FATAL_ERROR "AEC3 suppressor hook no longer matches")
endif()
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/echo_remover.cc"
    CONTENT "#include \"${CMAKE_CURRENT_SOURCE_DIR}/src/Recovery.h\"\n${remover_text}" @ONLY)
list(REMOVE_ITEM rtc_sources "${remover}")
list(APPEND rtc_sources "${CMAKE_BINARY_DIR}/echo_remover.cc")
# Recover speech before WebRTC applies its saturation and feedback limits.
set(gain "${aec3_SOURCE_DIR}/src/audio_processing/aec3/suppression_gain.cc")
file(READ "${gain}" gain_text)
string(REPLACE "  *high_bands_gain = UpperBandsGain(" [=[
  auto upper_control = *low_band_gain;
  if (suppressor_config.voice_recovery > 0 && num_capture_channels_ == 1 &&
      !aec_state.SaturatedEcho() && !aec_state.SaturatedCapture()) {
    upper_control = recoverSpeech(suppressor_config.voice_recovery,
        IsDominantNearend(), nearend_spectrum[0], residual_echo_spectrum[0],
        comfort_noise_spectrum[0], *low_band_gain, echo_spectrum[0]);
  }
  *high_bands_gain = UpperBandsGain(]=] gain_text "${gain_text}")
string(REPLACE "render, *low_band_gain);" "render, upper_control);" gain_text "${gain_text}")
if(NOT gain_text MATCHES "recoverSpeech" OR NOT gain_text MATCHES "render, upper_control")
    message(FATAL_ERROR "AEC3 gain hook no longer matches")
endif()
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/suppression_gain.cc"
    CONTENT "#include \"${CMAKE_CURRENT_SOURCE_DIR}/src/Recovery.h\"\n${gain_text}" @ONLY)
list(REMOVE_ITEM rtc_sources "${gain}")
list(APPEND rtc_sources "${CMAKE_BINARY_DIR}/suppression_gain.cc")
add_library(rtc STATIC ${rtc_sources})
set_source_files_properties("${aec3_SOURCE_DIR}/src/audio_processing/audio_buffer.cc"
    PROPERTIES COMPILE_OPTIONS /FIarray)
set_source_files_properties("${aec3_SOURCE_DIR}/src/base/rtc_base/logging.cc"
    PROPERTIES COMPILE_DEFINITIONS WIN32_LEAN_AND_MEAN)
target_compile_definitions(rtc PUBLIC WEBRTC_WIN NOMINMAX _USE_MATH_DEFINES)
target_compile_options(rtc PRIVATE /utf-8 /W0)
target_include_directories(rtc PUBLIC "${CMAKE_BINARY_DIR}/live" ${rtc_includes})
target_link_libraries(rtc PUBLIC winmm)
