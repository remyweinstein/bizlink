# Speech recognition for Dictation.cpp: whisper.cpp (MIT), linked statically.
# To build without the network, unpack the archive and give
# -DFETCHCONTENT_SOURCE_DIR_WHISPER=<folder>.
include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(whisper
    URL https://github.com/ggml-org/whisper.cpp/archive/refs/tags/v1.9.6.tar.gz
    URL_HASH SHA256=7ab15dc88022d2425ad94dcffd8abbf1b6d7018089b4e48d6b40780738e0b445)

# In a function: these settings are not for the rest of the project.
function(add_whisper)
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(BUILD_SHARED_LIBS OFF)
    set(BUILD_TESTING OFF)
    set(WHISPER_BUILD_TESTS OFF)
    set(WHISPER_BUILD_EXAMPLES OFF)
    set(WHISPER_BUILD_SERVER OFF)
    # Not for the processor of the build machine. Dictation::available() checks
    # for what is used instead: AVX2, FMA and BMI2 on x86-64.
    set(GGML_NATIVE OFF)
    set(GGML_OPENMP OFF)   # one library less in the packages
    set(GGML_CCACHE OFF)
    FetchContent_MakeAvailable(whisper)
    # only what BizLink links, not the other libraries and tools
    set_property(DIRECTORY "${whisper_SOURCE_DIR}" PROPERTY EXCLUDE_FROM_ALL TRUE)
    # Without optimization the recognition takes minutes.
    foreach(lib whisper ggml ggml-base ggml-cpu ggml-metal ggml-blas)
        if(TARGET ${lib})
            target_compile_options(${lib} PRIVATE $<$<CONFIG:Debug,>:-O3> -w)
        endif()
    endforeach()
endfunction()
add_whisper()
