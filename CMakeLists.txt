cmake_minimum_required(VERSION 3.20)
project(FuseViewer VERSION 0.1 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Boost 1.75 CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(EnTT 3.12.2 CONFIG REQUIRED PATHS "$ENV{HOME}/.local")
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
set(default_vsc_python "${Python3_EXECUTABLE}")
if(EXISTS "${CMAKE_BINARY_DIR}/vsc-venv/bin/python")
    set(default_vsc_python "${CMAKE_BINARY_DIR}/vsc-venv/bin/python")
endif()
set(FUSE_VSC_PYTHON "${default_vsc_python}" CACHE FILEPATH "Python interpreter with VSC runtime dependencies")
add_custom_target(check_includes ALL
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_includes.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
    COMMENT "Checking first-party C++ include boundaries"
    VERBATIM)

function(fuse_layer target directory)
    # CMake Tools indexes headers listed on the owning target, including when
    # a header is opened directly rather than through an associated source.
    file(GLOB_RECURSE layer_headers CONFIGURE_DEPENDS
         "${CMAKE_CURRENT_SOURCE_DIR}/src/${directory}/*.hpp")
    # Give each target its own prefix while retaining includes such as "UI/MainUI.hpp".
    set(headers "${CMAKE_CURRENT_BINARY_DIR}/layer-headers/${directory}")
    file(MAKE_DIRECTORY "${headers}")
    file(CREATE_LINK "${CMAKE_CURRENT_SOURCE_DIR}/src/${directory}"
         "${headers}/${directory}" SYMBOLIC)
    target_sources(${target} PRIVATE ${layer_headers})
    get_target_property(kind ${target} TYPE)
    if(kind STREQUAL "INTERFACE_LIBRARY")
        target_include_directories(${target} INTERFACE "${headers}")
    else()
        target_include_directories(${target} PUBLIC "${headers}")
    endif()
    add_dependencies(${target} check_includes)
endfunction()

add_library(fuse_contracts INTERFACE)
fuse_layer(fuse_contracts Contracts)
target_link_libraries(fuse_contracts INTERFACE glm::glm)

add_library(fuse_model src/Model/NodeGraph.cpp src/Model/GraphEngine.cpp src/Model/GraphRuntime.cpp
    src/Model/Plot.cpp src/Model/World.cpp)
fuse_layer(fuse_model Model)
target_link_libraries(fuse_model PUBLIC fuse_contracts EnTT::EnTT)

add_library(fuse_commands src/Command/CommandStack.cpp)
fuse_layer(fuse_commands Command)
target_link_libraries(fuse_commands PUBLIC fuse_model)

add_library(fuse_serialization src/Serialization/GraphJson.cpp)
fuse_layer(fuse_serialization Serialization)
target_link_libraries(fuse_serialization PUBLIC fuse_model Boost::headers)

add_library(fuse_vsc src/VSC/VscSession.cpp)
fuse_layer(fuse_vsc VSC)
target_link_libraries(fuse_vsc PUBLIC fuse_model)
target_compile_definitions(fuse_vsc PRIVATE FUSE_VSC_PYTHON="${FUSE_VSC_PYTHON}"
    FUSE_VSC_WORKER="${CMAKE_CURRENT_SOURCE_DIR}/src/VSC/worker.py")

add_library(fuse_persistence src/Persistence/ProjectFile.cpp)
fuse_layer(fuse_persistence Persistence)
target_link_libraries(fuse_persistence PUBLIC fuse_model PRIVATE fuse_vsc fuse_serialization)

add_library(fuse_bridge src/Bridge/EditorBridge.cpp)
fuse_layer(fuse_bridge Bridge)
target_link_libraries(fuse_bridge PUBLIC fuse_commands fuse_vsc Boost::headers PRIVATE fuse_persistence)

add_library(fuse_ui_proxy src/UIProxy/ActorListUIProxy.cpp src/UIProxy/NodeGraphUIProxy.cpp)
fuse_layer(fuse_ui_proxy UIProxy)
target_link_libraries(fuse_ui_proxy PUBLIC fuse_contracts Boost::headers)

find_package(OpenGL REQUIRED)
find_package(glfw3 3.3 REQUIRED)
set(imgui_dir "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
add_library(fuse_imgui STATIC
    "${imgui_dir}/imgui.cpp"
    "${imgui_dir}/imgui_draw.cpp"
    "${imgui_dir}/imgui_tables.cpp"
    "${imgui_dir}/imgui_widgets.cpp"
    "${imgui_dir}/backends/imgui_impl_glfw.cpp"
    "${imgui_dir}/backends/imgui_impl_opengl3.cpp"
    "${imgui_dir}/misc/cpp/imgui_stdlib.cpp")
target_include_directories(fuse_imgui PUBLIC "${imgui_dir}" "${imgui_dir}/misc/cpp")
target_link_libraries(fuse_imgui PRIVATE glfw OpenGL::GL ${CMAKE_DL_LIBS})

add_library(fuse_implot STATIC third_party/implot/implot.cpp third_party/implot/implot_items.cpp)
target_include_directories(fuse_implot PUBLIC third_party/implot)
target_link_libraries(fuse_implot PUBLIC fuse_imgui)

add_library(fuse_imguizmo STATIC third_party/ImGuizmo/ImGuizmo.cpp)
target_include_directories(fuse_imguizmo PUBLIC third_party/ImGuizmo)
target_link_libraries(fuse_imguizmo PUBLIC fuse_imgui)

set(node_editor_dir "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui-node-editor")
add_library(fuse_node_editor STATIC
    "${node_editor_dir}/crude_json.cpp"
    "${node_editor_dir}/imgui_canvas.cpp"
    "${node_editor_dir}/imgui_node_editor.cpp"
    "${node_editor_dir}/imgui_node_editor_api.cpp")
target_include_directories(fuse_node_editor PUBLIC "${node_editor_dir}")
target_link_libraries(fuse_node_editor PUBLIC fuse_imgui)

set(shader_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS shaders/Actor.vert shaders/Actor.frag)
file(READ shaders/Actor.vert gl_vertex)
file(READ shaders/Actor.frag gl_fragment)
configure_file(shaders/ActorGL.inc.in "${shader_dir}/ActorGL.inc" @ONLY)

add_library(fuse_render
    src/Render/OpenGLWindow.cpp src/Render/Mesh.cpp src/Render/Camera.cpp
    src/Render/Shader.cpp src/Render/MeshFactory.cpp src/Render/OffscreenRenderer.cpp)
fuse_layer(fuse_render Render)
target_include_directories(fuse_render PRIVATE "${shader_dir}")
target_link_libraries(fuse_render PUBLIC fuse_contracts glfw PRIVATE fuse_imgui OpenGL::GL)

add_library(fuse_ui
    src/UI/ProjectUI.cpp src/UI/CreateActorUI.cpp src/UI/ActorListUI.cpp
    src/UI/NodeEditorUI.cpp src/UI/NodeDetailUI.cpp src/UI/PlotUI.cpp src/UI/MainUI.cpp)
fuse_layer(fuse_ui UI)
target_link_libraries(fuse_ui PUBLIC fuse_ui_proxy fuse_node_editor PRIVATE fuse_imguizmo fuse_implot)

add_executable(fuse-viewer src/main.cpp src/App/EditorApp.cpp)
fuse_layer(fuse-viewer App)
target_link_libraries(fuse-viewer PRIVATE fuse_bridge fuse_ui fuse_render fuse_serialization)

include(CTest)
if(BUILD_TESTING)
    add_executable(editor_test tests/EditorWorkflowTest.cpp)
    target_link_libraries(editor_test PRIVATE fuse_bridge fuse_ui_proxy fuse_persistence)
    add_test(NAME editor_workflow COMMAND editor_test)
    add_executable(graph_workflow_test tests/GraphWorkflowTest.cpp)
    target_link_libraries(graph_workflow_test PRIVATE fuse_bridge fuse_ui_proxy fuse_persistence fuse_serialization)
    target_compile_definitions(graph_workflow_test PRIVATE FUSE_EXAMPLE="${CMAKE_CURRENT_SOURCE_DIR}/examples/mirror-window.fuse")
    add_test(NAME graph_workflow COMMAND graph_workflow_test)
    add_executable(node_interaction_test tests/NodeInteractionTest.cpp
        "${imgui_dir}/imgui.cpp" "${imgui_dir}/imgui_widgets.cpp")
    target_compile_definitions(node_interaction_test PRIVATE IMGUI_ENABLE_TEST_ENGINE
        FUSE_REFERENCE="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/vsc-reference.json")
    target_link_libraries(node_interaction_test PRIVATE fuse_bridge fuse_ui fuse_serialization)
    add_test(NAME node_interaction COMMAND node_interaction_test)
    add_test(NAME vsc_numerics COMMAND "${FUSE_VSC_PYTHON}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/VscNumericsTest.py")
    set_tests_properties(vsc_numerics node_interaction graph_workflow PROPERTIES ENVIRONMENT "OPENBLAS_NUM_THREADS=1")
endif()
