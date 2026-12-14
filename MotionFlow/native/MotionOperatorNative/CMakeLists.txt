cmake_minimum_required(VERSION 3.20)
project(MotionOperatorNative LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(MotionOperatorNative SHARED
    MotionOperatorExport.cpp
    FlowEngine.cpp
    MotionBoard.cpp
    MotionOperators.cpp
    SimpleFlowJson.cpp
)

target_include_directories(MotionOperatorNative PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

if(WIN32)
    target_compile_definitions(MotionOperatorNative PRIVATE MOTIONOPERATOR_EXPORTS)
endif()