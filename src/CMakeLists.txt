# src_lib contains sources that can be unit-tested without linking the
# rest of xsystem35. They may reference sys_* and other small hooks;
# tests provide stub definitions for those.
add_library(src_lib STATIC
  ald_manager.c
  alpha_plane.c
  audio_meta.c
  bmp.c
  cache.c
  cali.c
  dri.c
  filecheck.c
  font.c
  gameresource.c
  hankaku.c
  mmap.c
  msgqueue.c
  pms.c
  profile.c
  qnt.c
  retrom_text_hook.cpp
  scenario.c
  scheduler.c
  sdl_compat.c
  utfsjis.c
  variable.c
  vsp.c
  )
target_compile_options(src_lib PRIVATE -Wno-pointer-sign -Wall)
target_include_directories(src_lib PRIVATE .)

if (ANDROID)
  add_library(xsystem35 SHARED)
else()
  add_executable(xsystem35)
  if (WIN32)
    target_link_options(xsystem35 PRIVATE -static)
  endif()
endif()

target_compile_options(xsystem35 PRIVATE -Wno-pointer-sign $<$<CONFIG:Debug>:-Wall>)
target_include_directories(xsystem35 PRIVATE .)
target_link_libraries(xsystem35 PRIVATE src_lib)

target_sources(xsystem35 PRIVATE
  ags.c
  cdrom.bgm.c
  cg.c
  cmd2F.c
  cmd2F60.c
  cmd_check.c
  cmdb.c
  cmdc.c
  cmdd.c
  cmde.c
  cmdf.c
  cmdg.c
  cmdh.c
  cmdi.c
  cmdj.c
  cmdk.c
  cmdl.c
  cmdm.c
  cmdn.c
  cmdo.c
  cmdp.c
  cmdq.c
  cmds.c
  cmdt.c
  cmdu.c
  cmdv.c
  cmdw.c
  cmdy.c
  cmdz.c
  cursor.c
  ecopy.c
  effect.c
  event.c
  hacks.c
  gfx_draw.c
  gfx_image.c
  gfx_video.c
  image.c
  input.c
  input_modal.c
  jpeg.c
  menu.c
  message.c
  microui/microui.c
  midi.c
  modal.c
  msgskip.c
  mt19937-1.c
  music.c
  music_cdrom.c
  music_midi.c
  nact.c
  network.c
  s39ain.c
  savedata.c
  selection.c
  system.c
  texthook.c
  volume.c
  xsystem35.c
  )

if (EMSCRIPTEN)
  target_sources(xsystem35 PRIVATE pcm.emscripten.c bgm.emscripten.c)
else()
  target_sources(xsystem35 PRIVATE
    pcm.sdlmixer.c bgm.sdlmixer.c mixer.sdl${XSYSTEM35_SDL_VERSION}mixer.c)
endif()

if (EMSCRIPTEN)
  target_sources(xsystem35 PRIVATE cdrom.emscripten.c)
else()
  target_sources(xsystem35 PRIVATE cdrom.mp3.c)
endif()

if (EMSCRIPTEN)
  target_sources(xsystem35 PRIVATE midi.emscripten.c)
elseif (ANDROID)
  target_sources(xsystem35 PRIVATE midi.android.c)
else()
  target_sources(xsystem35 PRIVATE midi.sdlmixer.c)
  if (ENABLE_MIDI_PORTMIDI)
    target_sources(xsystem35 PRIVATE midi.portmidi.c midifile.c)
  endif()
endif()

if (HAVE_WEBP)
  target_sources(xsystem35 PRIVATE webp.c)
  target_link_libraries(xsystem35 PRIVATE WebP)
endif()

if (ENABLE_DEBUGGER)
  target_sources(xsystem35 PRIVATE
    debug_symbol.c debugger.c debugger_cui.c debugger_dap.c)
endif()

if (WIN32)
  target_sources(src_lib PRIVATE win/resources.c)
  target_sources(xsystem35 PRIVATE
    win/dialog.c win/resources.rc win/menubar.c win/console.c)
endif()

if (NOT HAVE_LIBINTL)
  target_sources(xsystem35 PRIVATE nls.c)
endif()

target_link_libraries(src_lib PRIVATE sdl freetype2 zlib)
target_link_libraries(xsystem35 PRIVATE m zlib sdl)
if (TARGET sdl_mixer)
  target_link_libraries(xsystem35 PRIVATE sdl_mixer)
endif()

if (EMSCRIPTEN)
  target_sources(xsystem35 PRIVATE
    retrom_host.c
    retrom_wasmfs.cpp
    )
  set(EMSDK_WASMFS_INCLUDE "${EMSCRIPTEN_ROOT_PATH}/system/lib/wasmfs")
  if (NOT EXISTS "${EMSDK_WASMFS_INCLUDE}/wasmfs.h" AND DEFINED ENV{EMSDK})
    set(EMSDK_WASMFS_INCLUDE "$ENV{EMSDK}/upstream/emscripten/system/lib/wasmfs")
  endif()
  target_include_directories(xsystem35 PRIVATE "${EMSDK_WASMFS_INCLUDE}")

  target_link_options(xsystem35 PRIVATE
    -pthread
    -sENVIRONMENT=web,worker
    -sMODULARIZE=1
    -sEXPORT_ES6=1
    -sMIN_SAFARI_VERSION=170000
    -sMIN_CHROME_VERSION=117
    -sMIN_FIREFOX_VERSION=118
    -sALLOW_MEMORY_GROWTH=1
    -sINITIAL_MEMORY=134217728
    -sMAXIMUM_MEMORY=1073741824
    -sWASM_WORKERS=1
    -sAUDIO_WORKLET=1
    -sPROXY_TO_PTHREAD=1
    -sOFFSCREEN_FRAMEBUFFER=1
    -sWASMFS=1
    -sEXIT_RUNTIME=0
    -sINCOMING_MODULE_JS_API=ENVIRONMENT,arguments,canvas,dynamicLibraries,elementPointerLock,instantiateWasm,locateFile,mainScriptUrlOrBlob,monitorRunDependencies,noExitRuntime,noInitialRun,onAbort,onExit,onRuntimeInitialized,postRun,preInit,preRun,print,printErr,setStatus,statusMessage,stderr,stdin,stdout,thisProgram,wasm,wasmBinary,websocket
    -sEXPORTED_RUNTIME_METHODS=FS,ENV,HEAPU8,HEAP32,UTF8ToString,stringToNewUTF8,stringToUTF8,PThread
    -sEXPORTED_FUNCTIONS=_main,_malloc,_free,_sys_restart,_retrom_set_paused,_retrom_request_shutdown,_retrom_remove_event_listeners,_retrom_get_frame_count,_retrom_dialog_resolve,_retrom_pcm_load_resolve,_retrom_host_request_screenshot,_retrom_host_get_screenshot_status,_retrom_host_get_screenshot_ptr,_retrom_host_get_screenshot_width,_retrom_host_get_screenshot_height,_retrom_host_free_screenshot,_retrom_content_init_shared,_retrom_content_data_ptr,_retrom_content_add_file,_retrom_save_seed_file,_retrom_set_font_bytes,_retrom_set_cjk_font_bytes,_retrom_set_soundfont_bytes,_retrom_set_text_hook_bytes
    --js-library=${CMAKE_SOURCE_DIR}/platform/retrom/retrom_library.js
    )

elseif (ANDROID)
  target_link_libraries(xsystem35 PRIVATE ${ndk_log})

else()  # non-emscripten, non-android
  if (TARGET cJSON)
    target_link_libraries(xsystem35 PRIVATE cJSON)
  endif()
  if (ENABLE_MIDI_PORTMIDI)
    target_link_libraries(xsystem35 PRIVATE ${PORTMIDI})
  endif()

  install(TARGETS xsystem35 RUNTIME DESTINATION bin)

  add_executable(src_tests
    src_tests.c
    cache_test.c
    font_test.c
    gameresource_test.c
    hankaku_test.c
    qnt_test.c
    retrom_text_hook_test.c
    scenario_test.c
    scheduler_test.c
    variable_test.c
    )
  target_compile_options(src_tests PRIVATE -Wno-pointer-sign -Wall)
  target_compile_definitions(src_tests PRIVATE
      TEST_FONT_DIR="${PROJECT_SOURCE_DIR}/fonts")
  target_link_libraries(src_tests PRIVATE src_lib sdl)
  add_test(NAME src_tests COMMAND src_tests)
  file(COPY testdata DESTINATION ${CMAKE_CURRENT_BINARY_DIR})
endif()
