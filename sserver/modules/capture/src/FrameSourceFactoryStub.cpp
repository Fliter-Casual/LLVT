// ============================================================
// 文件：FrameSourceFactoryStub.cpp
// 模块：sserver::capture（非 Linux 平台）
// 功能：没有 V4L2 的平台上的桩实现：报告不可用，工厂返回 nullptr。
// 知识点：平台桩实现，让上层代码不必写 #ifdef
// ============================================================

#include "sserver/capture/FrameSourceFactory.h"

namespace sserver {
namespace capture {

bool v4l2Available() {
    return false;
}

std::unique_ptr<FrameSource> createFrameSource(const FrameSourceRequest &) {
    return nullptr;
}

}  // namespace capture
}  // namespace sserver
