# Writes the version and the current commit into the header OUTPUT. Runs on every build, because a commit
# does not trigger a configure.
if (NOT VERSION OR NOT SOURCE_DIR OR NOT OUTPUT)
    message(FATAL_ERROR "BuildInfo.cmake requires -DVERSION=..., -DSOURCE_DIR=... and -DOUTPUT=...")
endif()

# safe.directory: in a CI container the checkout belongs to another user.
execute_process(COMMAND git -c safe.directory=* describe --always --dirty --exclude=*
    WORKING_DIRECTORY "${SOURCE_DIR}" OUTPUT_VARIABLE _commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if (NOT _commit)
    set(_commit "unknown commit")
endif()

# Leaves an unchanged file alone, so nothing is recompiled.
file(CONFIGURE OUTPUT "${OUTPUT}" @ONLY CONTENT [[
#pragma once

namespace livim::build {

inline constexpr char kVersion[] = "@VERSION@";
inline constexpr char kCommit[] = "@_commit@";

} // namespace livim::build
]])
