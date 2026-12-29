# Build the helper which parses bash scripts with mvdan.cc/sh
# (https://github.com/mvdan/sh). It's a separate program since that is written
# in Go, and gets embedded into the kcov binary.
#
# KCOV_BASH_LINE_PARSER_MODE selects if it's built:
#
#   AUTO   If Go is available and can fetch the dependencies (the default)
#   ON     Fail if it can't be built
#   OFF    Never. kcov then uses its built-in, line-based bash parser.
#
# Go fetches mvdan.cc/sh (pinned in go.mod and go.sum) and, if it's too old
# itself, a newer Go toolchain. To build offline, fill the Go module cache or
# run "go mod vendor" in src/engines/bash-line-parser beforehand.
#
# It's built for the target of the C compiler, including flags like -m32. GOOS,
# GOARCH, GOARM and GOTOOLCHAIN from the environment have precedence. They are
# taken when configuring and kept in the CMake cache.
#
# KCOV_BASH_LINE_PARSER_PREBUILT can be set to an already built helper, e.g., if
# Go isn't available for the target. It can be cross-compiled anywhere, with
#
#   CGO_ENABLED=0 GOOS=linux GOARCH=riscv64 go build -o <file> .
#
# in src/engines/bash-line-parser. The mode is then ignored, unless it's OFF.
#
# Sets KCOV_BASH_LINE_PARSER to the file to embed, which is empty without it.

set (KCOV_BASH_LINE_PARSER_MODE "AUTO" CACHE STRING "Parse bash scripts with mvdan.cc/sh (needs Go): AUTO, ON or OFF")
set_property (CACHE KCOV_BASH_LINE_PARSER_MODE PROPERTY STRINGS AUTO ON OFF)
set (KCOV_BASH_LINE_PARSER_PREBUILT "" CACHE FILEPATH "Use this already built bash parser helper instead of building it")

string (TOUPPER "${KCOV_BASH_LINE_PARSER_MODE}" _blp_mode)
if (NOT _blp_mode MATCHES "^(AUTO|ON|OFF)$")
	message (FATAL_ERROR "KCOV_BASH_LINE_PARSER_MODE must be AUTO, ON or OFF, not '${KCOV_BASH_LINE_PARSER_MODE}'")
endif ()

set (_blp_dir "${CMAKE_CURRENT_SOURCE_DIR}/engines/bash-line-parser")
set (_blp_error "")

# The build might be run in another environment than CMake
foreach (_blp_var GOOS GOARCH GOARM GOTOOLCHAIN)
	if (NOT "$ENV{${_blp_var}}" STREQUAL "")
		set (_KCOV_BASH_LINE_PARSER_${_blp_var} "$ENV{${_blp_var}}" CACHE INTERNAL "${_blp_var} for the bash parser")
	endif ()
	set (_blp_${_blp_var} "${_KCOV_BASH_LINE_PARSER_${_blp_var}}")
endforeach ()

if (NOT _blp_GOTOOLCHAIN)
	# Some distributions disable fetching a newer toolchain by default
	set (_blp_GOTOOLCHAIN auto)
endif ()
if (NOT _blp_GOOS)
	string (TOLOWER "${CMAKE_SYSTEM_NAME}" _blp_GOOS)
endif ()

# Go doesn't know what the compiler builds for, and would use the host
if (NOT _blp_GOARCH AND NOT _blp_mode STREQUAL "OFF" AND NOT KCOV_BASH_LINE_PARSER_PREBUILT)
	list (LENGTH CMAKE_OSX_ARCHITECTURES _blp_architectures)
	if (APPLE AND _blp_architectures GREATER 1)
		set (_blp_error "Can't build it for multiple architectures (${CMAKE_OSX_ARCHITECTURES})")
	else ()
		# Never compiles, but the error message has the architecture
		file (WRITE "${CMAKE_CURRENT_BINARY_DIR}/bash-line-parser-arch.c" "
#if defined(__x86_64__)
	#error kcov_goarch amd64 0
#elif defined(__i386__)
	#error kcov_goarch 386 0
#elif defined(__aarch64__)
	#error kcov_goarch arm64 0
#elif defined(__arm__) && (defined(__SOFTFP__) || __ARM_ARCH < 6)
	#error kcov_goarch arm 5
#elif defined(__arm__) && __ARM_ARCH == 6
	#error kcov_goarch arm 6
#elif defined(__arm__)
	#error kcov_goarch arm 7
#elif defined(__riscv) && __riscv_xlen == 64
	#error kcov_goarch riscv64 0
#elif defined(__powerpc64__) && defined(__LITTLE_ENDIAN__)
	#error kcov_goarch ppc64le 0
#elif defined(__powerpc64__)
	#error kcov_goarch ppc64 0
#elif defined(__s390x__)
	#error kcov_goarch s390x 0
#elif defined(__loongarch__) && __loongarch_grlen == 64
	#error kcov_goarch loong64 0
#else
	#error unknown architecture
#endif
")
		try_compile (_blp_compiled "${CMAKE_CURRENT_BINARY_DIR}/bash-line-parser-arch"
			"${CMAKE_CURRENT_BINARY_DIR}/bash-line-parser-arch.c" OUTPUT_VARIABLE _blp_output)
		if (_blp_output MATCHES "kcov_goarch ([a-z0-9]+) ([0-9])")
			set (_blp_GOARCH "${CMAKE_MATCH_1}")
			if (_blp_GOARCH STREQUAL "arm" AND NOT _blp_GOARM)
				set (_blp_GOARM "${CMAKE_MATCH_2}")
			endif ()
		elseif (CMAKE_CROSSCOMPILING)
			set (_blp_error "Don't know the GOARCH for ${CMAKE_SYSTEM_PROCESSOR}, set it in the environment")
		endif ()
	endif ()
endif ()

# Without cgo, it's a static binary which works with any libc
set (_blp_env CGO_ENABLED=0)
foreach (_blp_var GOOS GOARCH GOARM GOTOOLCHAIN)
	if (_blp_${_blp_var})
		list (APPEND _blp_env "${_blp_var}=${_blp_${_blp_var}}")
	endif ()
endforeach ()

if (_blp_mode STREQUAL "OFF")
	# Nothing to build
elseif (KCOV_BASH_LINE_PARSER_PREBUILT)
	# Catch one for another architecture
	if (NOT CMAKE_CROSSCOMPILING)
		execute_process (COMMAND "${KCOV_BASH_LINE_PARSER_PREBUILT}"
			RESULT_VARIABLE _blp_result OUTPUT_QUIET ERROR_VARIABLE _blp_stderr)
		if (NOT _blp_stderr MATCHES "^Usage: bash-line-parser")
			message (FATAL_ERROR "Can't run the bash parser ${KCOV_BASH_LINE_PARSER_PREBUILT}: ${_blp_result}")
		endif ()
	endif ()
else ()
	find_program (GO_EXECUTABLE NAMES go)
	if (NOT GO_EXECUTABLE)
		set (_blp_error "Go wasn't found")
	elseif (NOT _blp_error)
		# Fetches what's missing, and fails if it can't or if Go is too old
		execute_process (COMMAND "${CMAKE_COMMAND}" -E env ${_blp_env} "${GO_EXECUTABLE}" list -buildvcs=false -deps .
			WORKING_DIRECTORY "${_blp_dir}"
			RESULT_VARIABLE _blp_result OUTPUT_QUIET ERROR_VARIABLE _blp_stderr)
		if (NOT _blp_result EQUAL 0)
			set (_blp_error "${_blp_stderr}")
		endif ()
	endif ()

	if (_blp_error AND _blp_mode STREQUAL "ON")
		message (FATAL_ERROR "Can't build the bash parser: ${_blp_error}")
	endif ()
endif ()

if (_blp_mode STREQUAL "OFF" OR _blp_error)
	message (STATUS "Not using mvdan.cc/sh, bash scripts are parsed with the built-in parser ${_blp_error}")
	set (KCOV_BASH_LINE_PARSER "${CMAKE_CURRENT_BINARY_DIR}/no-bash-line-parser")
	file (WRITE "${KCOV_BASH_LINE_PARSER}" "")
elseif (KCOV_BASH_LINE_PARSER_PREBUILT)
	message (STATUS "Parsing bash scripts with mvdan.cc/sh, using ${KCOV_BASH_LINE_PARSER_PREBUILT}")
	get_filename_component (KCOV_BASH_LINE_PARSER "${KCOV_BASH_LINE_PARSER_PREBUILT}" ABSOLUTE)
else ()
	message (STATUS "Parsing bash scripts with mvdan.cc/sh (for ${_blp_GOOS}/${_blp_GOARCH})")
	set (KCOV_BASH_LINE_PARSER "${CMAKE_CURRENT_BINARY_DIR}/bash-line-parser")
	file (GLOB _blp_sources "${_blp_dir}/*.go" "${_blp_dir}/go.mod" "${_blp_dir}/go.sum")
	add_custom_command (
		OUTPUT "${KCOV_BASH_LINE_PARSER}"
		COMMAND "${CMAKE_COMMAND}" -E env ${_blp_env}
			"${GO_EXECUTABLE}" build -trimpath -buildvcs=false "-ldflags=-s -w" -o "${KCOV_BASH_LINE_PARSER}" .
		WORKING_DIRECTORY "${_blp_dir}"
		DEPENDS ${_blp_sources}
		VERBATIM
	)
endif ()
