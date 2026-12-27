# JARVIS: the UI is ui/, this glue is main.c (no REQUIRES: main sees every component)
file(GLOB THEME_FONTS ${CMAKE_CURRENT_LIST_DIR}/../../ui/fonts/font_*_*.c)
idf_component_register(SRCS main.c net.c
                            ../../ui/reactor.c ../../ui/heart.c ../../ui/shell.c ../../ui/apps.c
                            ../../ui/theme.c ../../ui/imu.c ../../ui/mic.c ../../ui/voice.c
                            ../../ui/maze.c ../../ui/doodle.c ../../ui/chat.c ${THEME_FONTS}
                       EMBED_FILES page.html
                       INCLUDE_DIRS . ../../ui)
# the reactor's per-pixel loops: fast math, no errno
set_source_files_properties(../../ui/reactor.c PROPERTIES COMPILE_OPTIONS "-fno-math-errno;-O2")
