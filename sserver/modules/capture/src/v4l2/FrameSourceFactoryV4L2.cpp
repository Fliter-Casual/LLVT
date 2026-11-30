// ============================================================
// 文件：FrameSourceFactoryV4L2.cpp
// 模块：sserver::capture（仅 Linux 编译）
// 功能：工厂的真实实现：构造 V4L2FrameSource 并尝试打开，失败返回 nullptr。
// 知识点：工厂函数、失败由上层回退而不是抛异常
// ============================================================

#include "sserver/capture/FrameSourceFactory.h"

#include "V4L2FrameSource.h"

namespace sserver {
namespace capture {

bool v4l2Available() {
    return true;
}

std::unique_ptr<FrameSource> createFrameSource(const FrameSourceRequest &request) {
    auto source = std::make_unique<V4L2FrameSource>(request);
    if (!source->open()) {
        // 打不开就把原因留给上层统一提示：这里没有日志依赖，也不该有。
        return nullptr;
    }
    return source;
}

}  // namespace capture
}  // namespace sserver
