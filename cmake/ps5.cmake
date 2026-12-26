# The PlayStation 5 homebrew program (included by the root after SilentHillPC exists).
#
# libc's own heap on the console runs out after a few hundred megabytes and a thread that asks for no stack size gets
# 64 KiB of it, so the platform layer of PS5_PayloadSDK (GPL-3.0-or-later, fetched and pinned by
# tools/ps5-deps/fetch.sh) serves both from direct memory, the 12 GiB pool the GPU uses too. The linker's --wrap sends
# every call of the program's own code there; the console's libraries and RADV keep libc's.
if(NOT EXISTS "${SH_PS5_PLATFORM_DIR}/src/heap.c")
    message(FATAL_ERROR "no PS5 platform layer in ${SH_PS5_PLATFORM_DIR}: run tools/ps5-deps/fetch.sh")
endif()
add_library(sh_ps5_platform STATIC
    "${SH_PS5_PLATFORM_DIR}/src/cxa.c"
    "${SH_PS5_PLATFORM_DIR}/src/heap.c"
    "${SH_PS5_PLATFORM_DIR}/src/heap_wrap.c"
    "${SH_PS5_PLATFORM_DIR}/src/placement.c"
    "${SH_PS5_PLATFORM_DIR}/src/threads.c"
    "${SH_PS5_PLATFORM_DIR}/src/dlmalloc/mspace.c")
target_include_directories(sh_ps5_platform PRIVATE "${SH_PS5_PLATFORM_DIR}/include" "${SH_PS5_PLATFORM_DIR}/src")
target_compile_options(sh_ps5_platform PRIVATE -w)
target_link_libraries(SilentHillPC PRIVATE sh_ps5_platform)
foreach(_name IN ITEMS malloc calloc realloc free posix_memalign aligned_alloc memalign malloc_usable_size reallocf
                       reallocarray getline getdelim pthread_create pthread_join pthread_detach)
    target_link_options(SilentHillPC PRIVATE "LINKER:--wrap=${_name}")
endforeach()
# The destructors of thread_local objects run when their thread ends, before its storage goes.
target_link_options(SilentHillPC PRIVATE "LINKER:--defsym=__cxa_thread_atexit_impl=ps5___cxa_thread_atexit_impl")
set_target_properties(SilentHillPC PROPERTIES SUFFIX ".elf")
