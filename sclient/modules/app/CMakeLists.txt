# app：客户端入口。
#
# 命令行模式始终可用；--gui 走 GuiRunner，链接 Qt6 时是真窗口，
# 否则由 GuiRunnerStub 给出明确提示。
add_executable(sclient src/main.cpp)
target_include_directories(sclient PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(sclient PRIVATE
    sclient::control sclient::transport sclient::decoding sclient::playback sclient::base)

# 用 TARGET 判断而不是只看 SCLIENT_HAS_QT：如果 modules/rendering 没有被
# add_subdirectory 进来（例如上层 CMakeLists 漏了一行），这里会明确降级并
# 告警，而不是在生成阶段报"target not found"这种不好定位的错误。
if(TARGET sclient::rendering)
    target_sources(sclient PRIVATE src/GuiRunnerQt.cpp)
    target_link_libraries(sclient PRIVATE sclient::rendering Qt6::Widgets)
else()
    if(SCLIENT_HAS_QT)
    message(WARNING
            "找到了 Qt6，但 sclient::rendering 目标不存在："
            "请确认 sclient/CMakeLists.txt 里有 add_subdirectory(modules/rendering)，"
            "且它排在 add_subdirectory(modules/app) 之前。本次将只构建命令行客户端。")
    endif()
    target_sources(sclient PRIVATE src/GuiRunnerStub.cpp)
endif()

sclient_set_warnings(sclient)