slam_shared_library(QT_LYJ Windows/WindowsMatch2D.cpp)
slam_headers(QT_LYJ Windows/WindowsMatch2D.h)
target_link_libraries(QT_LYJ PUBLIC COMMON_LYJ ImageProcess_LYJ PRIVATE
    SLAM_LYJ_src OPTIMIZE_LYJ PATH_PLAN_LYJ opencv_highgui)
if(TARGET Vulkan_LYJ)
    target_link_libraries(QT_LYJ PRIVATE Vulkan_LYJ)
    target_compile_definitions(QT_LYJ PRIVATE QT_LYJ_WITH_VULKAN=1)
elseif(APPLE AND NOT CMAKE_CROSSCOMPILING)
    message(FATAL_ERROR "QT_LYJ requires Vulkan_LYJ on macOS")
elseif(SLAM_LYJ_ENABLE_VULKAN)
    message(FATAL_ERROR "QT_LYJ requires Vulkan_LYJ when SLAM_LYJ_ENABLE_VULKAN is ON")
endif()
if(TARGET CUDA_LYJ)
    target_link_libraries(QT_LYJ PRIVATE CUDA_LYJ)
endif()

if(SLAM_LYJ_BUILD_UI)
    target_sources(QT_LYJ PRIVATE
        Viewer/QtViewer.cpp Viewer/PointAlignViewer.cpp Viewer/ReconstructionViewer.cpp
        UI/Studio.cpp UI/MainWindow.cpp UI/UiUtils.cpp UI/FeatureView.cpp UI/MapView.cpp
        UI/MatchView.cpp UI/PairMatrixView.cpp UI/PipelineWorker.cpp UI/MultiFishWorker.cpp
        UI/RemoteControlServer.cpp
        OpenGLs/FisheyeTexture.cpp OpenGLs/FisheyeTextureWindow.cpp
        OpenGLs/OpenGLWidgetMesh.cpp OpenGLs/ViewerTheme.cpp)
    if(APPLE AND NOT CMAKE_CROSSCOMPILING)
        if(NOT TARGET glfw)
            find_package(glfw3 CONFIG REQUIRED)
        endif()
        if(NOT TARGET GLEW::glew)
            find_package(glew CONFIG REQUIRED)
        endif()
        find_package(OpenGL REQUIRED)
        target_sources(QT_LYJ PRIVATE
            QT_LYJ.cpp QT_LYJ_Defines.cpp
            OpenGLs/OpenGLProjector.cpp OpenGLs/OpenGLTest.cpp
            OpenGLs/OpenGLWidget.cpp
            Windows/WindowsLyj.cpp Windows/WindowsMatch.cpp Windows/WindowsMatch3D.cpp)
        target_link_libraries(QT_LYJ PRIVATE OpenGL::GL glfw GLEW::glew)
    endif()
    set_target_properties(QT_LYJ PROPERTIES AUTOMOC ON)
    target_compile_definitions(QT_LYJ PRIVATE SHADERPATH="${CMAKE_CURRENT_SOURCE_DIR}/shaders")
    target_compile_definitions(QT_LYJ PRIVATE SLAM_LYJ_USE_QT_VIEWER=1)
    target_link_libraries(QT_LYJ PRIVATE Qt${QT_VERSION_MAJOR}::Widgets
        Qt${QT_VERSION_MAJOR}::OpenGL Qt${QT_VERSION_MAJOR}::Network)
    if(QT_VERSION_MAJOR EQUAL 6)
        target_link_libraries(QT_LYJ PRIVATE Qt6::OpenGLWidgets)
    endif()
    slam_headers(QT_LYJ Viewer UI/Studio.h)
endif()
