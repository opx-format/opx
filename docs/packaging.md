# OPX Packaging And CMake Install

OPX installs as a conventional CMake package. The installed library target is
`OPX::opx`.

## Install

```sh
cmake -S . -B build
cmake --build build
cmake --install build --prefix build/install
```

The install tree contains:

- `include/opx/*`
- `lib/libopx.a` or the platform-equivalent library path
- `lib/cmake/OPX/OPXConfig.cmake`
- `lib/cmake/OPX/OPXConfigVersion.cmake`
- `lib/cmake/OPX/OPXTargets.cmake`
- `bin/opx-*` command-line tools when `OPX_BUILD_TOOLS=ON`

## Consume From Another Project

```cmake
find_package(OPX CONFIG REQUIRED)

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE OPX::opx)
```

Configure the consuming project with `CMAKE_PREFIX_PATH` pointing at the OPX
install prefix:

```sh
cmake -S consumer -B consumer-build -DCMAKE_PREFIX_PATH=/path/to/opx/install
cmake --build consumer-build
```

## Build Options

- `BUILD_TESTING`: standard CTest option, defaults to `ON`
- `OPX_BUILD_TESTS`: builds OPX tests, defaults to the value of
  `BUILD_TESTING`
- `OPX_BUILD_TOOLS`: builds command-line tools, defaults to `ON`
- `OPX_BUILD_EXAMPLES`: reserved for future examples, defaults to `OFF`
- `OPX_ENABLE_HTTP`: reserves optional HTTP RangeReader backend support,
  defaults to `OFF`
- `OPX_ENABLE_PDAL`: builds the optional PDAL reader/writer plugin skeleton
  when PDAL development files are available, defaults to `OFF`

## Packages

CPack is configured with `TGZ` and `ZIP` generators:

```sh
cmake --build build --target package
```

This produces archive packages containing the installable library, headers,
CMake package files, and tools when tools are enabled.

On Windows MinGW builds, OPX installs the compiler runtime DLLs and optional
backend DLLs that are visible at configure time. The test suite includes an
installed-tool smoke test that runs the installed `opx-* --help` commands from
the install `bin` directory with a narrow `PATH`, so missing runtime DLLs are
caught before archive packages are handed to users.
