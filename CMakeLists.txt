cmake_minimum_required(VERSION 3.20)
project(WOLED_Smooth_Gradation LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(WOLED_Smooth_Gradation WIN32
    main.cpp
    resource.rc
)
set_target_properties(WOLED_Smooth_Gradation PROPERTIES OUTPUT_NAME "WOLED Smooth Gradation")
target_compile_definitions(WOLED_Smooth_Gradation PRIVATE UNICODE _UNICODE)

if(MSVC)
    target_compile_options(WOLED_Smooth_Gradation PRIVATE /O2 /Oi /Ot /GL /W3)
    target_link_options(WOLED_Smooth_Gradation PRIVATE /LTCG /OPT:REF /OPT:ICF)
endif()

target_link_libraries(WOLED_Smooth_Gradation PRIVATE
    d3d11 dxgi dcomp d3dcompiler user32 shell32 gdi32 advapi32
)
