# Compiler warning flags for OUR targets.
#
# Purpose: one function, agent_set_project_warnings(<target>), that turns on a strict warning set.
# Why it exists: warnings catch real bugs (shadowed names, missing virtual destructors, implicit
# fallthrough, C-style casts) early. They are applied per target, never globally, so third-party
# code fetched by cmake/Dependencies.cmake is not affected.
# How it fits: CMakeLists.txt calls the function for agent_core, the example and the tests.
# The WARNINGS_AS_ERRORS option (ON in CI) adds -Werror so new warnings fail the build.

function(agent_set_project_warnings target)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set(warnings
      -Wall
      -Wextra
      -Wpedantic
      -Wshadow
      -Wnon-virtual-dtor
      -Wold-style-cast
      -Wcast-align
      -Wunused
      -Woverloaded-virtual
      -Wnull-dereference
      -Wimplicit-fallthrough
    )
    if(WARNINGS_AS_ERRORS)
      list(APPEND warnings -Werror)
    endif()
  elseif(MSVC)
    set(warnings /W4 /permissive-)
    if(WARNINGS_AS_ERRORS)
      list(APPEND warnings /WX)
    endif()
  endif()
  target_compile_options(${target} PRIVATE ${warnings})
endfunction()
