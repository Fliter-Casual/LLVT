// ============================================================
// 文件：V4L2FrameSource.h
// 模块：sserver::capture（仅 Linux 编译）
// 功能：V4L2 MMAP 采集实现：打开设备、协商格式、申请并映射缓冲，
//       DQBUF 取帧、帧析构时 QBUF 归还。
// 知识点：VIDIOC 系列 ioctl、mmap 缓冲表、EINTR 重试、poll 等待
// ============================================================

#ifndef SSERVER_CAPTURE_V4L2_FRAME_SOURCE_H
#define SSERVER_CAPTURE_V4L2_FRAME_SOURCE_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "sserver/base/RawVideoFrame.h"
#include "sserver/capture/FrameSource.h"
#include "sserver/capture/FrameSourceFactory.h"

namespace sserver {
namespace capture {

class V4L2FrameSource final : public FrameSource {
public:
    explicit V4L2FrameSource(const FrameSourceRequest &request);
    ~V4L2FrameSource() override;

    V4L2FrameSource(const V4L2FrameSource &) = delete;
    V4L2FrameSource &operator=(const V4L2FrameSource &) = delete;

    bool open() override;
    bool start() override;
    int effectiveWidth() const override { return m_actualWidth; }
    int effectiveHeight() const override { return m_actualHeight; }
    int effectiveFps() const override { return m_actualFps; }
    std::string effectivePixelFormat() const override;
    RawCaptureFramePtr captureRawFrame() override;
    void stop() override;
    void close() override;
    std::string describe() const override;

private:
    struct Buffer {
        void *m_start = nullptr;
        std::size_t m_length = 0;
        bool m_queued = true;  /**< 已交给驱动；出队后置 false，析构归还时置回 */
    };

    // 关闭设备并释放所有资源；可重复调用。
    void releaseResources();
    // 申请并映射缓冲，之后全部入队。
    bool allocateBuffers();
    // 按候选尺寸逐个尝试 S_FMT，返回是否协商成功。
    bool negotiateFormat();
    // 帧析构时把缓冲还给驱动。
    void returnBuffer(std::size_t index);

    FrameSourceRequest m_request;
    int m_fd = -1;
    bool m_streaming = false;
    std::vector<Buffer> m_buffers;

    int m_actualWidth = 0;
    int m_actualHeight = 0;
    int m_actualFps = 0;
    std::size_t m_actualStride = 0;  /**< 驱动报告的行跨距，往往大于宽×2 */
    std::uint32_t m_actualFourcc = 0;
    std::string m_devicePath;
};

}  // namespace capture
}  // namespace sserver

#endif  // SSERVER_CAPTURE_V4L2_FRAME_SOURCE_H
