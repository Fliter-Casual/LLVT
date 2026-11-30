// ============================================================
// 文件：V4L2FrameSource.cpp
// 模块：sserver::capture（仅 Linux 编译）
// 功能：V4L2 MMAP 采集实现。格式协商复用 FormatSelectionPolicy 的候选
//       排序，取帧后拷贝到自有缓冲，帧析构时把驱动缓冲归还。
// 知识点：VIDIOC 流程（QUERYCAP/S_FMT/REQBUFS/QUERYBUF/mmap/QBUF/
//         STREAMON/DQBUF）、EINTR 重试、poll 限时等待、帧租约归还
// ============================================================

#include "V4L2FrameSource.h"

#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <cstdio>

#include "sserver/base/MonotonicClock.h"
#include "sserver/capture/FormatSelectionPolicy.h"

namespace sserver {
namespace capture {

namespace {

// ioctl 会被信号打断（EINTR），必须重试——否则一次 SIGCHLD 就能让采集失败。
int xioctl(int fd, unsigned long request, void *argument) {
    int result = 0;
    do {
        result = ::ioctl(fd, request, argument);
    } while (result == -1 && errno == EINTR);
    return result;
}

// 扫描 /dev/video0..63，返回第一个支持视频采集且能流式传输的设备。
std::string discoverDevice() {
    for (int index = 0; index < 64; ++index) {
        const std::string path = "/dev/video" + std::to_string(index);
        const int fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK);
        if (fd < 0) {
            continue;
        }
        v4l2_capability capability{};
        const bool usable = xioctl(fd, VIDIOC_QUERYCAP, &capability) == 0
                && (capability.device_caps & V4L2_CAP_VIDEO_CAPTURE) != 0
                && (capability.device_caps & V4L2_CAP_STREAMING) != 0;
        ::close(fd);
        if (usable) {
            return path;
        }
    }
    return std::string();
}

}  // namespace

V4L2FrameSource::V4L2FrameSource(const FrameSourceRequest &request) : m_request(request) {
}

V4L2FrameSource::~V4L2FrameSource() {
    close();
}

bool V4L2FrameSource::open() {
    if (m_fd >= 0) {
        return true;
    }
    const std::string path = (m_request.m_device.empty() || m_request.m_device == "auto")
            ? discoverDevice()
            : m_request.m_device;
    if (path.empty()) {
        return false;
    }
    // O_NONBLOCK：配合 poll 使用，避免 DQBUF 把采集线程卡死在驱动里。
    m_fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK);
    if (m_fd < 0) {
        return false;
    }
    v4l2_capability capability{};
    if (xioctl(m_fd, VIDIOC_QUERYCAP, &capability) != 0
        || (capability.device_caps & V4L2_CAP_VIDEO_CAPTURE) == 0
        || (capability.device_caps & V4L2_CAP_STREAMING) == 0) {
        releaseResources();
        return false;
    }
    m_devicePath = path;

    if (!negotiateFormat() || !allocateBuffers()) {
        releaseResources();
        return false;
    }
    return true;
}

bool V4L2FrameSource::negotiateFormat() {
    // 候选顺序复用已单测过的策略：精确请求优先，其次 720p，再次按面积。
    // 编码器（x264 路径）只吃 YUYV，所以格式固定请求 YUYV；驱动不支持就
    // 整体失败，由上层回退合成源，而不是发一个下游解不了的格式。
    const std::vector<CaptureSize> candidates = rankCaptureSizes(
            preferredCaptureSizes(static_cast<std::uint32_t>(m_request.m_width),
                                  static_cast<std::uint32_t>(m_request.m_height)),
            static_cast<std::uint32_t>(m_request.m_width),
            static_cast<std::uint32_t>(m_request.m_height));
    if (candidates.empty()) {
        return false;
    }

    for (const CaptureSize &size : candidates) {
        v4l2_format format{};
        format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        format.fmt.pix.width = size.m_width;
        format.fmt.pix.height = size.m_height;
        format.fmt.pix.pixelformat = V4L2_PIX_FMT_YUYV;
        format.fmt.pix.field = V4L2_FIELD_ANY;
        if (xioctl(m_fd, VIDIOC_S_FMT, &format) != 0) {
            continue;
        }
        // 驱动可能改写请求：以返回值核对，而不是相信自己的预期。
        if (format.fmt.pix.pixelformat != V4L2_PIX_FMT_YUYV) {
            continue;
        }
        if (!fitsCaptureRequest({format.fmt.pix.width, format.fmt.pix.height},
                                static_cast<std::uint32_t>(m_request.m_width),
                                static_cast<std::uint32_t>(m_request.m_height))) {
            continue;
        }
        m_actualWidth = static_cast<int>(format.fmt.pix.width);
        m_actualHeight = static_cast<int>(format.fmt.pix.height);
        m_actualStride = format.fmt.pix.bytesperline > 0
                ? static_cast<std::size_t>(format.fmt.pix.bytesperline)
                : static_cast<std::size_t>(m_actualWidth) * 2U;
        m_actualFourcc = format.fmt.pix.pixelformat;
        m_actualFps = m_request.m_fps;  // 驱动实际帧率在 start() 后再查
        return true;
    }
    return false;
}

bool V4L2FrameSource::allocateBuffers() {
    v4l2_requestbuffers request{};
    request.count = static_cast<std::uint32_t>(std::max(2, m_request.m_bufferCount));
    request.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    request.memory = V4L2_MEMORY_MMAP;
    if (xioctl(m_fd, VIDIOC_REQBUFS, &request) != 0 || request.count < 1) {
        return false;
    }

    m_buffers.assign(request.count, Buffer{});
    for (std::uint32_t index = 0; index < request.count; ++index) {
        v4l2_buffer buffer{};
        buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buffer.memory = V4L2_MEMORY_MMAP;
        buffer.index = index;
        if (xioctl(m_fd, VIDIOC_QUERYBUF, &buffer) != 0) {
            return false;
        }
        void *start = ::mmap(nullptr, buffer.length, PROT_READ | PROT_WRITE, MAP_SHARED,
                             m_fd, static_cast<off_t>(buffer.m.offset));
        if (start == MAP_FAILED) {
            return false;
        }
        m_buffers[index].m_start = start;
        m_buffers[index].m_length = buffer.length;
        m_buffers[index].m_queued = false;
        // 申请完立刻入队，驱动才有缓冲可以写。
        if (xioctl(m_fd, VIDIOC_QBUF, &buffer) != 0) {
            return false;
        }
        m_buffers[index].m_queued = true;
    }
    return true;
}

bool V4L2FrameSource::start() {
    if (m_fd < 0 || m_streaming) {
        return m_streaming;
    }
    v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(m_fd, VIDIOC_STREAMON, &type) != 0) {
        return false;
    }
    m_streaming = true;

    // 实际帧率要在开流后查：驱动可能给 29 或 25，而码控是按帧率换算每帧
    // 预算的，用请求值会系统性跑偏。
    v4l2_streamparm parameters{};
    parameters.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(m_fd, VIDIOC_G_PARM, &parameters) == 0) {
        const std::uint32_t numerator = parameters.parm.capture.timeperframe.numerator;
        const std::uint32_t denominator = parameters.parm.capture.timeperframe.denominator;
        if (numerator > 0 && denominator > 0) {
            m_actualFps = static_cast<int>(denominator / numerator);
        }
    }
    return true;
}

std::string V4L2FrameSource::effectivePixelFormat() const {
    return m_actualFourcc == V4L2_PIX_FMT_MJPEG ? "mjpeg" : "yuyv";
}

std::string V4L2FrameSource::describe() const {
    if (m_devicePath.empty()) {
        return "v4l2(unopened)";
    }
    return "v4l2:" + m_devicePath + " " + std::to_string(m_actualWidth) + "x"
            + std::to_string(m_actualHeight) + "@" + std::to_string(m_actualFps);
}

void V4L2FrameSource::returnBuffer(std::size_t index) {
    if (m_fd < 0 || index >= m_buffers.size() || m_buffers[index].m_queued) {
        return;
    }
    v4l2_buffer buffer{};
    buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buffer.memory = V4L2_MEMORY_MMAP;
    buffer.index = static_cast<std::uint32_t>(index);
    if (xioctl(m_fd, VIDIOC_QBUF, &buffer) == 0) {
        m_buffers[index].m_queued = true;
    }
}

RawCaptureFramePtr V4L2FrameSource::captureRawFrame() {
    if (!m_streaming || m_fd < 0) {
        return nullptr;
    }

    // 限时等待而不是死等：上层采集泵要能定期检查停止标志。
    pollfd descriptor{};
    descriptor.fd = m_fd;
    descriptor.events = POLLIN;
    const int ready = ::poll(&descriptor, 1, 200);
    if (ready <= 0) {
        return nullptr;  // 超时或被打断，交给调用方重试
    }

    v4l2_buffer buffer{};
    buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buffer.memory = V4L2_MEMORY_MMAP;
    if (xioctl(m_fd, VIDIOC_DQBUF, &buffer) != 0) {
        return nullptr;
    }
    if (buffer.index >= m_buffers.size()) {
        return nullptr;
    }
    m_buffers[buffer.index].m_queued = false;

    auto frame = std::make_shared<RawCaptureFrame>();
    frame->m_width = m_actualWidth;
    frame->m_height = m_actualHeight;
    frame->m_pixelFormat = m_actualFourcc == V4L2_PIX_FMT_MJPEG
            ? RawVideoPixelFormat::Mjpeg
            : RawVideoPixelFormat::Yuyv422;
    frame->m_stride = m_actualStride;
    frame->m_bytesUsed = static_cast<std::size_t>(buffer.bytesused);
    frame->m_captureTimestampNs = base::monotonicNowNs();
    // 拷贝出自有缓冲：零拷贝路径（直接引用 mmap）需要下游全程持帧，
    // 等编码器支持跨距感知入口后再开。
    const auto *source = static_cast<const std::uint8_t *>(m_buffers[buffer.index].m_start);
    frame->m_data.assign(source, source + std::min<std::size_t>(m_buffers[buffer.index].m_length,
                                                              frame->m_bytesUsed));
    // 帧析构时归还驱动缓冲：队列丢帧、管线重启都会走到这里。
    const std::size_t index = buffer.index;
    frame->m_releaseCallback = [this, index]() { returnBuffer(index); };
    return frame;
}

void V4L2FrameSource::stop() {
    if (m_fd < 0 || !m_streaming) {
        return;
    }
    v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    xioctl(m_fd, VIDIOC_STREAMOFF, &type);
    m_streaming = false;
}

void V4L2FrameSource::close() {
    stop();
    releaseResources();
}

void V4L2FrameSource::releaseResources() {
    for (Buffer &buffer : m_buffers) {
        if (buffer.m_start != nullptr) {
            ::munmap(buffer.m_start, buffer.m_length);
            buffer.m_start = nullptr;
            buffer.m_length = 0;
        }
    }
    m_buffers.clear();
    if (m_fd >= 0) {
        ::close(m_fd);
        m_fd = -1;
    }
    m_actualWidth = 0;
    m_actualHeight = 0;
    m_actualFps = m_request.m_fps;
    m_actualFourcc = 0;
}

}  // namespace capture
}  // namespace sserver
