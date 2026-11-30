// ============================================================
// 文件：FrameSourceFactory.h
// 模块：sserver::capture
// 功能：采集源工厂：按平台返回 V4L2 实现，不支持时返回 nullptr 由上层
//       回退到合成源。调用方不需要任何 #ifdef。
// 知识点：工厂函数 + 平台桩实现（同一接口两套编译单元）
// ============================================================

#ifndef SSERVER_CAPTURE_FRAME_SOURCE_FACTORY_H
#define SSERVER_CAPTURE_FRAME_SOURCE_FACTORY_H

#include <memory>
#include <string>

#include "sserver/base/RawVideoFrame.h"
#include "sserver/capture/FrameSource.h"

namespace sserver {
namespace capture {

struct FrameSourceRequest {
    std::string m_device = "auto";  /**< "auto" 扫描 /dev/video*；"synthetic" 由上层处理 */
    int m_width = 640;
    int m_height = 480;
    int m_fps = 25;
    base::RawVideoPixelFormat m_pixelFormat = base::RawVideoPixelFormat::Yuyv422;
    int m_bufferCount = 4;
};

// 当前构建/平台是否具备真实采集能力。false 时 createFrameSource 必然返回
// nullptr，上层据此回退并给出提示。
bool v4l2Available();

// 创建真实采集源。设备打不开或协商失败时返回 nullptr（失败原因在
// stdout/stderr 之外由调用方统一记录）。
std::unique_ptr<FrameSource> createFrameSource(const FrameSourceRequest &request);

}  // namespace capture
}  // namespace sserver

#endif  // SSERVER_CAPTURE_FRAME_SOURCE_FACTORY_H
