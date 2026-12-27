# Build the original image from the separate lab. All adapted units stay in
# the external build directory and the pinned upstream sources stay unchanged.
set(ONH_LAB "" CACHE PATH "Optional neverhood-pcrecomp-lab checkout")
if(ONH_LAB)
  if(NOT (MINGW OR UNIX) OR NOT BLAST_DIR OR NOT SMACK_SOURCE)
    message(FATAL_ERROR "The game build needs Linux or MinGW, BLAST_DIR and SMACK_SOURCE")
  endif()
  add_library(onh_routines STATIC src/routines.c)
  target_include_directories(onh_routines PRIVATE "${PCRECOMP}/runtime/recomp32")
  target_link_libraries(onh_routines PUBLIC onh_core)
  function(onh_configure_lift)
    set(out "${CMAKE_CURRENT_BINARY_DIR}/private-onh")
    file(MAKE_DIRECTORY "${out}")
    set(orig "${BASELINE}/lift")
    foreach(number IN ITEMS 0015 0025 0048 0049)
      set(file "recomp_${number}.c")
      set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig}/${file}")
      file(READ "${orig}/${file}" source)
      set(renames "")
      set(release_logs "")
      if(number STREQUAL "0015")
        set(release_logs 004306E7 004307DC)
      elseif(number STREQUAL "0025")
        set(renames 00451160 00451180)
        set(release_logs 00450538 00450DA5 00450DE9)
      elseif(number STREQUAL "0048")
        set(renames 00492190)
      else()
        set(renames 00493A60)
      endif()
      if(release_logs)
        string(PREPEND source "extern void onh_surface_count(void);\n")
        foreach(addr IN LISTS release_logs)
          set(marker "RECOMP_CALL(sub_00451910); /* 0x${addr}:")
          string(FIND "${source}" "${marker}" found)
          if(found LESS 0)
            message(FATAL_ERROR "Unexpected release diagnostic in the pinned lab")
          endif()
          string(REPLACE "${marker}" "RECOMP_CALL(onh_surface_count); /* 0x${addr}:" source "${source}")
        endforeach()
      endif()
      foreach(addr IN LISTS renames)
        set(needle "void sub_${addr}(void) {")
        string(FIND "${source}" "${needle}" found)
        if(found LESS 0)
          message(FATAL_ERROR "Unexpected lift layout. Regenerate the pinned lab baseline.")
        endif()
        string(REPLACE "${needle}" "void onh_original_${addr}(void) {" source "${source}")
      endforeach()
      file(CONFIGURE OUTPUT "${out}/${file}" CONTENT "${source}" @ONLY)
      list(REMOVE_ITEM chunks "${orig}/${file}")
      list(APPEND chunks "${out}/${file}")
    endforeach()
    set(chunks "${chunks}" PARENT_SCOPE)
    onh_configure_screen()
    set(screen "${screen}" PARENT_SCOPE)
  endfunction()
  function(onh_configure_screen)
    set(out "${CMAKE_CURRENT_BINARY_DIR}/private-onh")
    file(MAKE_DIRECTORY "${out}")
    # The upstream compositor currently invokes this extension only on 16-bit
    # surfaces. Permit a presenter to opt into indexed surfaces as well.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${screen}")
    file(READ "${screen}" src)
    string(REPLACE "if (!ov && bpp == 16 && hle_screen_compose_hook)"
                   "if (!ov && (bpp == 16 || bpp == 8) && hle_screen_compose_hook)"
                   adjusted "${src}")
    if(adjusted STREQUAL src)
      message(FATAL_ERROR "Unexpected PCRecomp display version")
    endif()
    # Only the default HD mode uses the final RGB scaler. The original
    # player, CRT, nearest, integer and smooth modes stay in the toolkit.
    string(PREPEND adjusted "#include \"${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/scaler.h\"\n")
    set(begin "int sharp = g_mode == 0 || g_mode == 2;")
    set(end "if (ov) {")
    string(FIND "${adjusted}" "${begin}" from)
    string(FIND "${adjusted}" "${end}" until)
    if(from LESS 0 OR until LESS from)
      message(FATAL_ERROR "Unexpected PCRecomp scale modes")
    endif()
    string(SUBSTRING "${adjusted}" 0 ${from} prefix)
    math(EXPR count "${until} - ${from}")
    string(SUBSTRING "${adjusted}" ${from} ${count} toolkit)
    string(SUBSTRING "${adjusted}" ${until} -1 suffix)
    string(CONCAT adjusted "${prefix}" [=[
    static OnhScale *onh_scale;
    static int onh_classic = -1;
    if (onh_classic < 0) onh_classic = getenv("ONH_CLASSIC_SCALE") != NULL;
    if (!hd || g_mode != 0 || onh_classic ||
        !onh_scale_draw(&onh_scale, g_ren, g_hd, tw, th, &g_dst)) {
        ]=] "${toolkit}" "}\n    " "${suffix}")
    string(APPEND adjusted [=[

uint32_t onh_screen_last_ms(void) { return g_last_present; }
uint64_t onh_movie_sample_ns(void) { return hle_mono_ns(); }
]=])
    file(CONFIGURE OUTPUT "${out}/screen.c" CONTENT "${adjusted}" @ONLY)
    set(screen "${out}/screen.c" PARENT_SCOPE)
  endfunction()
  if(ONH_KIT_ONLY)
    include("${CMAKE_CURRENT_LIST_DIR}/kit.cmake")
  else()
    add_subdirectory("${ONH_LAB}" lab)
  endif()
  target_sources(hle PRIVATE src/scaler.c)

  # A script-only callback has no symbol in the pinned catalog. Register
  # it in sorted order in a private copy. Keep the lab's inputs untouched.
  function(onh_platform_dispatch)
    set(original "${BASELINE}/lift/recomp_dispatch.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
    file(READ "${original}" source)
    set(marker "    {0x004424B0u, sub_004424B0},")
    if(NOT source MATCHES "recomp_dispatch_count = 10331u;" OR
       NOT source MATCHES "sub_004424B0" OR source MATCHES "sub_00442460")
      message(FATAL_ERROR "Unexpected dispatch table. Regenerate the pinned lab baseline.")
    endif()
    string(REPLACE "${marker}" "    {0x00442460u, sub_00442460},\n${marker}" table "${source}")
    if(table STREQUAL source)
      message(FATAL_ERROR "Unable to register the platform callback")
    endif()
    string(REPLACE "recomp_dispatch_count = 10331u;"
                   "recomp_dispatch_count = sizeof recomp_dispatch_table / sizeof recomp_dispatch_table[0];"
                   table "${table}")
    set(file "${CMAKE_CURRENT_BINARY_DIR}/private-onh/recomp_dispatch.c")
    file(CONFIGURE OUTPUT "${file}" CONTENT "extern void sub_00442460(void);\n${table}" @ONLY)
    get_target_property(sources lifted SOURCES)
    if(NOT original IN_LIST sources)
      message(FATAL_ERROR "Missing baseline dispatch table in lifted sources")
    endif()
    list(REMOVE_ITEM sources "${original}")
    set_property(TARGET lifted PROPERTY SOURCES "${sources};${file}")
  endfunction()
  if(NOT ONH_KIT_ONLY)
    onh_platform_dispatch()
  endif()

  # Keep the toolkit source unchanged. Reuse the in-memory registry and
  # serializer while substituting the reader and atomic writer for saves.ini.
  function(onh_registry)
    set(original "${PCRECOMP}/runtime/win32hle/advapi32.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
    file(READ "${original}" source)
    string(FIND "${source}" "void hle_reg_load(" loader)
    string(FIND "${source}" "static void save_key(" serializer)
    string(FIND "${source}" "static void reg_save(" writer)
    string(FIND "${source}" "static uint32_t open_key(" rest)
    if(loader LESS 0 OR serializer LESS_EQUAL loader OR writer LESS_EQUAL serializer OR rest LESS_EQUAL writer)
      message(FATAL_ERROR "Unexpected PCRecomp registry version")
    endif()
    math(EXPR span "${writer} - ${serializer}")
    string(SUBSTRING "${source}" 0 ${loader} pre)
    string(SUBSTRING "${source}" ${serializer} ${span} save)
    string(SUBSTRING "${source}" ${rest} -1 post)
    foreach(n IN ITEMS 6 2)
      string(REPLACE "reg_save();\n    RET(ERROR_SUCCESS, ${n});" "RET(reg_save(), ${n});" post "${post}")
    endforeach()
    string(REPLACE "reg_save(); RET(0, 2);" "RET(reg_save(), 2);" post "${post}")
    if(post MATCHES "reg_save\\(\\);")
      message(FATAL_ERROR "Unexpected PCRecomp registry call")
    endif()
    set(out "${CMAKE_CURRENT_BINARY_DIR}/private-onh/advapi32.c")
    set(hdr "#include \"${CMAKE_CURRENT_SOURCE_DIR}/src/savefile.h\"\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/src/registry.inc\"\n")
    file(CONFIGURE OUTPUT "${out}" CONTENT "${pre}${hdr}${save}${post}" @ONLY)
    get_target_property(units hle SOURCES)
    if(NOT original IN_LIST units)
      message(FATAL_ERROR "Missing PCRecomp registry source")
    endif()
    list(REMOVE_ITEM units "${original}")
    set_property(TARGET hle PROPERTY SOURCES "${units};${out};${CMAKE_CURRENT_SOURCE_DIR}/src/savefile.c")
  endfunction()
  onh_registry()
  include("${CMAKE_CURRENT_LIST_DIR}/audio.cmake")

  # Keep the original decoder, audio path and target-frame handling. Restore
  # an earlier indexed image before the silent prefix loop, if available.
  function(onh_movie_seeks)
    set(original "${ONH_LAB}/movies.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
    file(READ "${original}" source)
    foreach(needle IN ITEMS "#include \"smack.c\"" "    smk_DoFrame();" "{ smk_Wait();" "    g->FrameNum = requested - 1;"
            "    smk_Open();" "    smk_Close();" "    for (uint32_t i = 0; i + 1 < requested; i++) {"
            "        if (!size) continue;" "        if (pos < size) decode_video_chunk(s, data + pos, size - pos);")
      string(FIND "${source}" "${needle}" found)
      if(found LESS 0)
        message(FATAL_ERROR "Unexpected movie seek implementation in the lab")
      endif()
    endforeach()
    # Keep the pinned decoder untouched. Attach the original packet buffer
    # to its owning movie so two simultaneous clips cannot share stale bytes.
    set(smk_file "${SMACK_SOURCE}/smack.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${smk_file}")
    file(READ "${smk_file}" decoder)
    foreach(needle IN ITEMS "    uint32_t *frame_sizes;" "    free(s->frame_sizes);"
            "        s->started = 1;" "read_exact_at(s->fd, s->frame_offsets[fidx],")
      string(FIND "${decoder}" "${needle}" found)
      if(found LESS 0)
        message(FATAL_ERROR "Unexpected packet layout in the pinned decoder")
      endif()
    endforeach()
    string(REPLACE "    uint32_t *frame_sizes;"
                   "    onh_packets_t packets;\n    uint32_t *frame_sizes;" decoder "${decoder}")
    string(REPLACE "    free(s->frame_sizes);"
                   "    onh_discard_packets(&s->packets);\n    free(s->frame_sizes);" decoder "${decoder}")
    string(REPLACE "        s->started = 1;" [=[        if (!g->FrameNum && s->frames > 1)
            onh_prepare_packets(&s->packets, s->fd, s->frame_offsets, s->frame_sizes, s->stored_frames);
        s->started = 1;]=] decoder "${decoder}")
    string(REPLACE "read_exact_at(s->fd, s->frame_offsets[fidx],"
                   "onh_read_packet(&s->packets, s->fd, s->frame_offsets[fidx]," decoder "${decoder}")
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/private-onh/onh_smack.c" CONTENT "${decoder}" @ONLY)
    string(REPLACE "#include \"smack.c\""
                   "#include \"movie_packets.h\"\n#include \"onh_smack.c\"\n#include \"movie_clock.h\"\n#include \"presentation.h\""
                   source "${source}")
    string(REPLACE "read_exact_at(s->fd, s->frame_offsets[i],"
                   "onh_read_packet(&s->packets, s->fd, s->frame_offsets[i]," source "${source}")
    string(REPLACE "    smk_DoFrame();" "    smk_DoFrame();\n    onh_movie_decoded(handle);" source "${source}")
    string(REPLACE "{ smk_Wait();" "{ onh_movie_wait();" source "${source}")
    string(REPLACE "    g->FrameNum = requested - 1;" [=[    onh_clocks[g->slot].sought = 1;
    g->FrameNum = requested - 1;]=] source "${source}")
    string(REPLACE "    smk_Open();" [=[    smk_Open();
    if (g_eax) {
        extern void onh_audio_stream_source(int, int64_t);
        smk_guest_t *opened = NULL;
        smk_state_t *state = smk_from_guest(g_eax, &opened);
        if (state) {
            onh_clocks[opened->slot] = (onh_movie_clock_t){0};
            if (nh_presenter && nh_presenter->movie)
                onh_prepare_movie(g_eax, state->base_off, state->frames, state->width, state->height);
        }
        if (state) for (int i = 0; i < 7; ++i)
            if (state->astream[i] >= 0) onh_audio_stream_source(state->astream[i], state->base_off);
    }]=] source "${source}")
    string(REPLACE "    smk_Close();" "    onh_close_prefix(A32(0));\n    smk_Close();" source "${source}")
    string(REPLACE "    for (uint32_t i = 0; i + 1 < requested; i++) {" [=[
    size_t bytes = (size_t)s->width * s->height;
    uint32_t start = onh_restore_prefix(A32(0), requested - 1, s->fb, bytes, s->pal6);
    if (start) memcpy(g->Palette, s->pal6, sizeof g->Palette);
    for (uint32_t i = start; i + 1 < requested; i++) {]=] source "${source}")
    set(remember "onh_store_prefix(A32(0), i + 1, requested - 1, s->fb, bytes, s->pal6);")
    string(REPLACE "        if (!size) continue;" "        if (!size) { ${remember} continue; }"
                   source "${source}")
    set(draw "        if (pos < size) decode_video_chunk(s, data + pos, size - pos);")
    string(REPLACE "${draw}" "${draw}\n        ${remember}" source "${source}")
    set(file "${CMAKE_CURRENT_BINARY_DIR}/private-onh/movies.c")
    string(REPLACE "#include \"nh_lab.h\"" "#include \"nh_lab.h\"\n#include \"seek.h\"" source "${source}")
    file(CONFIGURE OUTPUT "${file}" CONTENT "${source}" @ONLY)
    get_target_property(units nh_host SOURCES)
    if(NOT "movies.c" IN_LIST units AND NOT original IN_LIST units)
      message(FATAL_ERROR "Missing movies.c in nh_host")
    endif()
    list(REMOVE_ITEM units movies.c "${original}")
    set_property(TARGET nh_host PROPERTY SOURCES "${units};${file};${CMAKE_CURRENT_SOURCE_DIR}/src/seek.c")
    target_include_directories(nh_host PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  endfunction()
  onh_movie_seeks()

  add_library(onh_presenter STATIC src/presenter.cpp)
  target_include_directories(onh_presenter PUBLIC src "${ONH_LAB}")
  target_link_libraries(onh_presenter PUBLIC onh_archive nh_platform)
  if(ONH_KIT_ONLY)
    add_library(OpenNeverhood OBJECT src/play.cpp)
  else()
    add_executable(OpenNeverhood src/play.cpp)
    target_link_libraries(OpenNeverhood PRIVATE lifted)
  endif()
  target_link_libraries(OpenNeverhood PRIVATE nh_host onh_presenter)
  if(MINGW)
    target_link_libraries(onh_presenter PUBLIC SDL2_image)
    target_link_libraries(OpenNeverhood PRIVATE bcrypt)
    target_link_options(OpenNeverhood PRIVATE -static-libstdc++)
  else()
    find_package(OpenSSL REQUIRED)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(IMAGE REQUIRED IMPORTED_TARGET SDL2_image)
    target_link_libraries(onh_presenter PUBLIC PkgConfig::IMAGE)
    target_link_libraries(OpenNeverhood PRIVATE OpenSSL::Crypto)
  endif()
  if(BUILD_TESTING)
    add_executable(onh_verify_hd tests/hd.cpp)
    add_executable(onh_compositor tests/compositor.cpp)
    add_executable(onh_scaler tests/scaler.cpp src/scaler.c)
    add_test(NAME display_scaling COMMAND onh_scaler)
    foreach(target IN ITEMS onh_verify_hd onh_compositor onh_scaler)
      target_link_libraries(${target} PRIVATE onh_presenter)
      if(MINGW)
        target_link_options(${target} PRIVATE -static-libstdc++)
      endif()
    endforeach()
    if(NOT CMAKE_CROSSCOMPILING)
      find_package(Python3 COMPONENTS Interpreter)
      if(Python3_Interpreter_FOUND)
        add_test(NAME compositor COMMAND "${Python3_EXECUTABLE}" -B
          "${CMAKE_CURRENT_SOURCE_DIR}/tests/compositor.py"
          "$<TARGET_FILE:onh_compositor>" "${CMAKE_CURRENT_BINARY_DIR}")
      endif()
    endif()
  endif()
endif()

# The optional test player has a private clock. The normal target and the
# baseline lab keep their normal platform and audio calls.
if(TARGET OpenNeverhood AND NOT ONH_KIT_ONLY AND BUILD_TESTING AND (MINGW OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
  add_executable(onh_session EXCLUDE_FROM_ALL
    src/play.cpp tests/session.c tests/session_clock.c)
  get_target_property(player_libraries OpenNeverhood LINK_LIBRARIES)
  target_link_libraries(onh_session PRIVATE ${player_libraries})
  if(MINGW)
    target_link_options(onh_session PRIVATE -static-libstdc++
      "-Wl,--wrap=clock_gettime64" "-Wl,--wrap=nanosleep64")
  endif()
  foreach(symbol IN ITEMS nh_main hle_handle_alloc hle_handle_close
          clock_gettime usleep nanosleep onh_movie_sample_ns SDL_OpenAudioDevice
          SDL_PauseAudioDevice SDL_GetPerformanceCounter SDL_GetPerformanceFrequency)
    target_link_options(onh_session PRIVATE "-Wl,--wrap=${symbol}")
  endforeach()
endif()
