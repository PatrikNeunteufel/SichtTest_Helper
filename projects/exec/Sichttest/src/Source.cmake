# ==============================================================================
# Source.cmake for executable src/
# CMake Architecture V2 - Source Collection
# ==============================================================================
# Location: projects/exec/Sichttest/src/Source.cmake
# Target:   Sichttest — window for ticking off a list of visual tests
# ==============================================================================

dbg(${DBG_OFTEN}
    "${CMAKE_CURRENT_LIST_DIR}/Source.cmake
          =============================================\n" ID INCLUDE_MSG)

# ==============================================================================
# Local file lists for THIS directory
# ==============================================================================

set(_local_sources
    "${CMAKE_CURRENT_LIST_DIR}/main.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Results.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Indicator.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Channel.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Project.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Protocol.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/AppControl.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Language.cpp"
)

set(_local_headers
    "${CMAKE_CURRENT_LIST_DIR}/Results.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/Indicator.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/Keys.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/ProtocolP1.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/Channel.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/Project.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/Protocol.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/AppControl.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/Language.hpp"
)

# Only the header of the DLL (versions of S and P): the tester never loads the DLL.
set(_local_includes
    "${CMAKE_CURRENT_LIST_DIR}"
    "${CMAKE_SOURCE_DIR}/projects/libs/SichttestControl/include"
)

# English is the language of the source; each .ts becomes part of the program (resource :/i18n).
set(_local_translations
    "${CMAKE_CURRENT_LIST_DIR}/../translations/sichttest_de.ts"
)

set(_local_templates
)

set(_local_inlines
)

set(_local_impl
)

# ==============================================================================
# Aggregate to TARGET variables
# ==============================================================================

list(APPEND ${TARGET_NAME}_SOURCES   ${_local_sources})
list(APPEND ${TARGET_NAME}_HEADERS   ${_local_headers})
list(APPEND ${TARGET_NAME}_TEMPLATES ${_local_templates})
list(APPEND ${TARGET_NAME}_INLINES   ${_local_inlines})
list(APPEND ${TARGET_NAME}_IMPL      ${_local_impl})
list(APPEND ${TARGET_NAME}_INCLUDES  ${_local_includes})
list(APPEND ${TARGET_NAME}_TRANSLATIONS ${_local_translations})

# ==============================================================================
# Cleanup local variables
# ==============================================================================

unset(_local_sources)
unset(_local_headers)
unset(_local_templates)
unset(_local_inlines)
unset(_local_impl)
unset(_local_includes)
unset(_local_translations)
