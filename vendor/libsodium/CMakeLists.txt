# libsodium CMake wrapper
# Quellbaum src/ = unveraendertes src/ aus dem Upstream-Tag 1.0.23-RELEASE
# (https://github.com/jedisct1/libsodium, identisch mit m2dev-client-src vendor/libsodium).
# Upstream bringt selbst kein CMake mit; die Konfiguration unten bildet fuer
# Nicht-MSVC-Compiler die Pruefungen von configure.ac bzw. die Makros von
# build.zig nach (Schritt 3b, TODO [3b-06]).

cmake_minimum_required(VERSION 3.21)

# Check if libsodium source exists
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/libsodium/include/sodium.h")
    message(FATAL_ERROR
        "libsodium source not found. Expected the src/ tree of the upstream tag "
        "1.0.23-RELEASE (https://github.com/jedisct1/libsodium) in vendor/libsodium/src"
    )
endif()

project(sodium C)

set(SODIUM_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/libsodium")

# Generate version.h from version.h.in (Werte wie configure.ac 1.0.23-RELEASE)
set(VERSION "1.0.23")
set(SODIUM_LIBRARY_VERSION_MAJOR 26)
set(SODIUM_LIBRARY_VERSION_MINOR 5)
set(SODIUM_LIBRARY_MINIMAL_DEF "")
configure_file(
    "${SODIUM_SRC_DIR}/include/sodium/version.h.in"
    "${SODIUM_SRC_DIR}/include/sodium/version.h"
)

# Collect all source files (C only; die optionalen .S-Dateien fuer
# HAVE_AMD64_ASM/HAVE_AVX_ASM werden bewusst nicht gebaut)
file(GLOB_RECURSE SODIUM_SOURCES
    "${SODIUM_SRC_DIR}/crypto_aead/*.c"
    "${SODIUM_SRC_DIR}/crypto_auth/*.c"
    "${SODIUM_SRC_DIR}/crypto_box/*.c"
    "${SODIUM_SRC_DIR}/crypto_core/*.c"
    "${SODIUM_SRC_DIR}/crypto_generichash/*.c"
    "${SODIUM_SRC_DIR}/crypto_hash/*.c"
    "${SODIUM_SRC_DIR}/crypto_ipcrypt/*.c"
    "${SODIUM_SRC_DIR}/crypto_kdf/*.c"
    "${SODIUM_SRC_DIR}/crypto_kem/*.c"
    "${SODIUM_SRC_DIR}/crypto_kx/*.c"
    "${SODIUM_SRC_DIR}/crypto_onetimeauth/*.c"
    "${SODIUM_SRC_DIR}/crypto_pqsign/*.c"
    "${SODIUM_SRC_DIR}/crypto_pwhash/*.c"
    "${SODIUM_SRC_DIR}/crypto_scalarmult/*.c"
    "${SODIUM_SRC_DIR}/crypto_secretbox/*.c"
    "${SODIUM_SRC_DIR}/crypto_secretstream/*.c"
    "${SODIUM_SRC_DIR}/crypto_shorthash/*.c"
    "${SODIUM_SRC_DIR}/crypto_sign/*.c"
    "${SODIUM_SRC_DIR}/crypto_stream/*.c"
    "${SODIUM_SRC_DIR}/crypto_verify/*.c"
    "${SODIUM_SRC_DIR}/crypto_xof/*.c"
    "${SODIUM_SRC_DIR}/randombytes/*.c"
    "${SODIUM_SRC_DIR}/sodium/*.c"
)

# Create static library
add_library(sodium STATIC ${SODIUM_SOURCES})

# Include directories
target_include_directories(sodium PUBLIC
    "${SODIUM_SRC_DIR}/include"
    "${SODIUM_SRC_DIR}/include/sodium"
)

target_include_directories(sodium PRIVATE
    "${SODIUM_SRC_DIR}"
    "${SODIUM_SRC_DIR}/crypto_onetimeauth/poly1305"
    "${SODIUM_SRC_DIR}/crypto_onetimeauth/poly1305/donna"
    "${SODIUM_SRC_DIR}/crypto_stream/chacha20"
    "${SODIUM_SRC_DIR}/crypto_stream/chacha20/ref"
    "${SODIUM_SRC_DIR}/crypto_stream/salsa20"
    "${SODIUM_SRC_DIR}/crypto_stream/salsa20/ref"
)

# Platform-specific definitions
if(MSVC)
    # Wie builds/msvc/vs2026/libsodium/libsodium.props (Upstream); die
    # SIMD-/CPU-Makros setzt private/common.h fuer _MSC_VER selbst.
    target_compile_definitions(sodium PRIVATE
        SODIUM_STATIC
        SODIUM_EXPORT=
        _CRT_SECURE_NO_WARNINGS
        inline=__inline
        NATIVE_LITTLE_ENDIAN
    )
else()
    # Nachbildung der configure.ac-Pruefungen. Ohne CONFIGURED=1 meldet
    # private/common.h "compiled using an undocumented method" (3x #warning),
    # und Threadsicherheit (HAVE_PTHREAD), TLS-Zufallszustand, 128-Bit-
    # Arithmetik (HAVE_TI_MODE) sowie die SIMD-Varianten mit Laufzeitauswahl
    # (HAVE_CPUID + *INTRIN_H) waren abgeschaltet.
    include(CheckCSourceCompiles)
    include(CheckIncludeFile)
    include(CheckSymbolExists)
    include(CMakePushCheckState)

    set(SODIUM_DEFS SODIUM_STATIC SODIUM_EXPORT= _GNU_SOURCE=1 CONFIGURED=1)

    cmake_push_check_state(RESET)
    set(CMAKE_REQUIRED_DEFINITIONS -D_GNU_SOURCE=1)

    # Byte-Reihenfolge (AC_C_BIGENDIAN)
    if(CMAKE_C_BYTE_ORDER STREQUAL "LITTLE_ENDIAN")
        list(APPEND SODIUM_DEFS NATIVE_LITTLE_ENDIAN=1)
    elseif(CMAKE_C_BYTE_ORDER STREQUAL "BIG_ENDIAN")
        list(APPEND SODIUM_DEFS NATIVE_BIG_ENDIAN=1)
    endif()

    # Threads (AX_PTHREAD) und thread-lokaler Zustand des Zufallsgenerators (AX_TLS)
    find_package(Threads REQUIRED)
    if(CMAKE_USE_PTHREADS_INIT)
        list(APPEND SODIUM_DEFS HAVE_PTHREAD=1)
    endif()
    check_c_source_compiles("_Thread_local int v; int main(void) { return v; }" SODIUM_HAVE_THREAD_LOCAL)
    if(SODIUM_HAVE_THREAD_LOCAL)
        list(APPEND SODIUM_DEFS TLS=_Thread_local)
    endif()

    # Header (AC_CHECK_HEADERS)
    foreach(_h sys/mman.h sys/param.h sys/random.h sys/auxv.h)
        string(TOUPPER "SODIUM_HAVE_${_h}" _var)
        string(REGEX REPLACE "[/.]" "_" _var "${_var}")
        check_include_file(${_h} ${_var})
        if(${_var})
            string(REPLACE "SODIUM_HAVE_" "HAVE_" _def "${_var}")
            list(APPEND SODIUM_DEFS ${_def}=1)
        endif()
    endforeach()

    # Funktionen (AC_CHECK_FUNCS)
    set(_sodium_hdrs "stdlib.h;string.h;unistd.h;time.h;signal.h")
    if(SODIUM_HAVE_SYS_MMAN_H)
        list(APPEND _sodium_hdrs sys/mman.h)
    endif()
    if(SODIUM_HAVE_SYS_RANDOM_H)
        list(APPEND _sodium_hdrs sys/random.h)
    endif()
    if(SODIUM_HAVE_SYS_AUXV_H)
        list(APPEND _sodium_hdrs sys/auxv.h)
    endif()
    foreach(_f arc4random arc4random_buf mmap mlock madvise mprotect raise sysconf
               getrandom getentropy getpid getauxval elf_aux_info
               posix_memalign nanosleep clock_gettime
               memset_s explicit_bzero memset_explicit explicit_memset)
        string(TOUPPER "SODIUM_HAVE_${_f}" _var)
        check_symbol_exists(${_f} "${_sodium_hdrs}" ${_var})
        if(${_var})
            string(TOUPPER "HAVE_${_f}" _def)
            list(APPEND SODIUM_DEFS ${_def}=1)
        endif()
    endforeach()

    # Compiler-Eigenschaften (gleiche Testprogramme wie configure.ac)
    check_c_source_compiles("int main(void) { int a = 42; int *pnt = &a; __asm__ __volatile__ (\"\" : : \"r\"(pnt) : \"memory\"); return 0; }" SODIUM_HAVE_INLINE_ASM)
    check_c_source_compiles("
        #include <stdint.h>
        #if !defined(__clang__) && !defined(__GNUC__) && !defined(__SIZEOF_INT128__)
        # error mode(TI) is a gcc extension, and __int128 is not available
        #endif
        #if defined(__clang__) && !defined(__x86_64__) && !defined(__aarch64__)
        # error clang does not properly handle the 128-bit type on 32-bit systems
        #endif
        #if !defined(__BYTE_ORDER__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
        # error libsodium currently expects a little endian CPU for the 128-bit type
        #endif
        #if defined(__SIZEOF_INT128__)
        typedef unsigned __int128 uint128_t;
        #else
        typedef unsigned uint128_t __attribute__((mode(TI)));
        #endif
        void fcontract(uint128_t *t) { *t += 0x8000000000000 - 1; *t *= *t; *t >>= 84; }
        int main(void) { (void) fcontract; return 0; }" SODIUM_HAVE_TI_MODE)
    check_c_source_compiles("
        __attribute__((weak)) void __dummy(void *x) { (void) x; }
        void f(void *x) { __dummy(x); }
        #if !defined(__ELF__) && !defined(__APPLE_CC__)
        # error Support for weak symbols may not be available
        #endif
        int main(void) { return 0; }" SODIUM_HAVE_WEAK_SYMBOLS)
    check_c_source_compiles("int main(void) { static volatile int l; __sync_lock_test_and_set(&l, 1); __sync_lock_release(&l); return 0; }" SODIUM_HAVE_ATOMIC_OPS)
    check_c_source_compiles("#include <stdatomic.h>\nint main(void) { atomic_thread_fence(memory_order_acquire); return 0; }" SODIUM_HAVE_C11_MEMORY_FENCES)
    check_c_source_compiles("int main(void) { __atomic_thread_fence(__ATOMIC_ACQUIRE); return 0; }" SODIUM_HAVE_GCC_MEMORY_FENCES)

    # Andere Architekturen (z. B. aarch64): keine CPU-Makros -> portable
    # Referenzimplementierungen (HAVE_ARMCRYPTO nicht nachgebildet).
    # Wie configure.ac: Testprogramm jeweils mit dem passenden -m-Schalter
    # uebersetzen (clang ignoriert "#pragma GCC target"). Die Bibliothek selbst
    # wird ohne diese Schalter gebaut; die SIMD-Quelltexte aktivieren die
    # Befehlssaetze je Funktion (pragma clang attribute / GCC target).
    macro(sodium_check_isa _flags _src _var)
        set(_sodium_saved_flags "${CMAKE_REQUIRED_FLAGS}")
        set(CMAKE_REQUIRED_FLAGS "${CMAKE_REQUIRED_FLAGS} ${_flags}")
        check_c_source_compiles("${_src}" ${_var})
        set(CMAKE_REQUIRED_FLAGS "${_sodium_saved_flags}")
    endmacro()

    # x86: cpuid fuer die Laufzeit-Erkennung und Intrinsics-Header. Die
    # SIMD-Quelltexte schalten die Befehlssaetze per pragma/attribute selbst
    # frei (wie im Zig-Build von Upstream); welche Variante laeuft, entscheidet
    # sodium_init() zur Laufzeit anhand von cpuid.
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|i[3-6]86|x86)$")
        check_c_source_compiles("int main(void) { unsigned int cpu_info[4];
            __asm__ __volatile__ (\"xchgl %%ebx, %k1; cpuid; xchgl %%ebx, %k1\" :
                \"=a\" (cpu_info[0]), \"=&r\" (cpu_info[1]), \"=c\" (cpu_info[2]), \"=d\" (cpu_info[3]) :
                \"0\" (0U), \"2\" (0U)); return (int) cpu_info[0]; }" SODIUM_HAVE_CPUID)
        sodium_check_isa("-mmmx" "#pragma GCC target(\"mmx\")\n#include <mmintrin.h>\nint main(void) { __m64 x = _mm_setzero_si64(); (void) x; return 0; }" SODIUM_HAVE_MMINTRIN_H)
        sodium_check_isa("-msse2" "#pragma GCC target(\"sse2\")\n#include <emmintrin.h>\nint main(void) { __m128i z = _mm_srli_epi64(_mm_setzero_si128(), 26); (void) z; return 0; }" SODIUM_HAVE_EMMINTRIN_H)
        sodium_check_isa("-msse3" "#pragma GCC target(\"sse3\")\n#include <pmmintrin.h>\nint main(void) { __m128 x = _mm_addsub_ps(_mm_cvtpd_ps(_mm_setzero_pd()), _mm_cvtpd_ps(_mm_setzero_pd())); (void) x; return 0; }" SODIUM_HAVE_PMMINTRIN_H)
        sodium_check_isa("-mssse3" "#pragma GCC target(\"ssse3\")\n#include <tmmintrin.h>\nint main(void) { __m64 x = _mm_abs_pi32(_m_from_int(0)); (void) x; return 0; }" SODIUM_HAVE_TMMINTRIN_H)
        sodium_check_isa("-msse4.1" "#pragma GCC target(\"sse4.1\")\n#include <smmintrin.h>\nint main(void) { __m128i x = _mm_minpos_epu16(_mm_setzero_si128()); (void) x; return 0; }" SODIUM_HAVE_SMMINTRIN_H)
        sodium_check_isa("-mavx" "#pragma GCC target(\"avx\")\n#include <immintrin.h>\nint main(void) { _mm256_zeroall(); return 0; }" SODIUM_HAVE_AVXINTRIN_H)
        sodium_check_isa("-mavx2" "#pragma GCC target(\"avx2\")\n#include <immintrin.h>\nint main(void) { __m256 x = _mm256_set1_ps(3.14f); __m256 y = _mm256_permutevar8x32_ps(x, _mm256_set1_epi32(42)); return _mm256_movemask_ps(_mm256_cmp_ps(x, y, _CMP_NEQ_OQ)); }" SODIUM_HAVE_AVX2INTRIN_H)
        sodium_check_isa("-mavx512f" "#pragma GCC target(\"avx512f\")\n#include <immintrin.h>\nint main(void) { __m512i x = _mm512_setzero_epi32(); __m512i y = _mm512_permutexvar_epi64(_mm512_setr_epi64(0, 1, 4, 5, 2, 3, 6, 7), x); (void) y; return 0; }" SODIUM_HAVE_AVX512FINTRIN_H)
        sodium_check_isa("-maes -mpclmul" "#pragma GCC target(\"aes,pclmul\")\n#include <wmmintrin.h>\nint main(void) { __m128i x = _mm_aesimc_si128(_mm_setzero_si128()); __m128i y = _mm_clmulepi64_si128(_mm_setzero_si128(), _mm_setzero_si128(), 0); (void) x; (void) y; return 0; }" SODIUM_HAVE_WMMINTRIN_H)
        sodium_check_isa("-mrdrnd" "#pragma GCC target(\"rdrnd\")\n#include <immintrin.h>\nint main(void) { unsigned long long x; return _rdrand64_step(&x); }" SODIUM_HAVE_RDRAND)
        # seit 1.0.23: SHA-256 mit SHA-NI (Auswahl zur Laufzeit) und XGETBV
        sodium_check_isa("-msha" "#pragma GCC target(\"sha\")\n#include <immintrin.h>\nint main(void) { __m128i x = _mm_sha256rnds2_epu32(_mm_setzero_si128(), _mm_setzero_si128(), _mm_setzero_si128()); (void) x; return 0; }" SODIUM_HAVE_SHAINTRIN_H)
        check_c_source_compiles("int main(void) { unsigned int xcr0;
            __asm__ __volatile__(\".byte 0x0f, 0x01, 0xd0\" : \"=a\" (xcr0) : \"c\" ((unsigned int) 0U) : \"%edx\");
            return (int) xcr0; }" SODIUM_HAVE_XGETBV_ASM)
    endif()

    foreach(_p INLINE_ASM TI_MODE WEAK_SYMBOLS ATOMIC_OPS C11_MEMORY_FENCES GCC_MEMORY_FENCES
               CPUID MMINTRIN_H EMMINTRIN_H PMMINTRIN_H TMMINTRIN_H SMMINTRIN_H
               AVXINTRIN_H AVX2INTRIN_H AVX512FINTRIN_H WMMINTRIN_H RDRAND
               SHAINTRIN_H XGETBV_ASM)
        if(SODIUM_HAVE_${_p})
            list(APPEND SODIUM_DEFS HAVE_${_p}=1)
        endif()
    endforeach()
    cmake_pop_check_state()

    target_compile_definitions(sodium PRIVATE ${SODIUM_DEFS})
    target_link_libraries(sodium PUBLIC Threads::Threads)
endif()

# Export for consumers
target_compile_definitions(sodium PUBLIC SODIUM_STATIC)
