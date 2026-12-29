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
# When cross-compiling, it's built for CMAKE_SYSTEM_NAME and
# CMAKE_SYSTEM_PROCESSOR, or GOOS and GOARCH from the environment if set.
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

# Without cgo, it's a static binary which works with any libc
set (_blp_env CGO_ENABLED=0)
if (NOT DEFINED ENV{GOTOOLCHAIN})
	# Some distributions disable fetching a newer toolchain by default
	list (APPEND _blp_env GOTOOLCHAIN=auto)
endif ()

# Go doesn't know about the CMake toolchain file, and would build for the host
if (CMAKE_CROSSCOMPILING AND NOT KCOV_BASH_LINE_PARSER_PREBUILT)
	if (NOT DEFINED ENV{GOOS})
		string (TOLOWER "${CMAKE_SYSTEM_NAME}" _blp_goos)
		list (APPEND _blp_env "GOOS=${_blp_goos}")
	endif ()
	if (NOT DEFINED ENV{GOARCH})
		string (TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _blp_processor)
		if (_blp_processor MATCHES "^(x86_64|amd64)$")
			list (APPEND _blp_env GOARCH=amd64)
		elseif (_blp_processor MATCHES "^(i[3-6]86|x86)$")
			list (APPEND _blp_env GOARCH=386)
		elseif (_blp_processor MATCHES "^(aarch64|arm64)$")
			list (APPEND _blp_env GOARCH=arm64)
		elseif (_blp_processor MATCHES "^armv?([567])")
			list (APPEND _blp_env GOARCH=arm "GOARM=${CMAKE_MATCH_1}")
		elseif (_blp_processor MATCHES "^(riscv64|ppc64|ppc64le|s390x)$")
			list (APPEND _blp_env "GOARCH=${_blp_processor}")
		else ()
			set (_blp_error "Don't know the GOARCH for ${CMAKE_SYSTEM_PROCESSOR}, set it in the environment")
		endif ()
	endif ()
endif ()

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
	message (STATUS "Parsing bash scripts with mvdan.cc/sh")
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
