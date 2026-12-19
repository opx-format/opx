cmake_minimum_required(VERSION 3.16)

project(OPXPackageConsumer LANGUAGES CXX)

find_package(OPX CONFIG REQUIRED)

add_executable(opx-package-consumer main.cpp)
target_link_libraries(opx-package-consumer PRIVATE OPX::opx)
target_compile_features(opx-package-consumer PRIVATE cxx_std_20)
set_target_properties(opx-package-consumer PROPERTIES CXX_EXTENSIONS OFF)
