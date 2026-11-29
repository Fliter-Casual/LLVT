// ============================================================
// 文件：KeyframeRequestPolicy.h
// 模块：sclient::playback
// 功能：断档后请求关键帧的冷却策略：RTT 未知时用固定冷却，已知时按
//       2×RTT+200ms 自适应并夹在上下限之间。
// 知识点：冷却窗口防刷屏、RTT 驱动的自适应、纯逻辑可单测
// ============================================================

#ifndef SCLIENT_PLAYBACK_KEYFRAME_REQUEST_POLICY_H
#define SCLIENT_PLAYBACK_KEYFRAME_REQUEST_POLICY_H

#include <cstdint>

namespace sclient {
namespace playback {

class KeyframeRequestPolicy {
public:
    struct Limits {
        std::uint64_t m_minCooldownNs = 300ULL * 1000ULL * 1000ULL;
        std::uint64_t m_maxCooldownNs = 1500ULL * 1000ULL * 1000ULL;
        std::uint64_t m_unknownRttCooldownNs = 1500ULL * 1000ULL * 1000ULL;
    };

    KeyframeRequestPolicy() = default;
    explicit KeyframeRequestPolicy(const Limits &limits) : m_limits(limits) {}

    // 0 表示未知。
    void setRttNs(std::uint64_t rttNs) { m_rttNs = rttNs; }

    std::uint64_t cooldownNs() const;

    bool shouldRequest(std::uint64_t nowNs) const;

    void markRequested(std::uint64_t nowNs);

    std::uint64_t requestCount() const { return m_requestCount; }

private:
    Limits m_limits;
    std::uint64_t m_rttNs = 0;
    std::uint64_t m_lastRequestNs = 0;
    bool m_hasRequested = false;
    std::uint64_t m_requestCount = 0;
};

}  // namespace playback
}  // namespace sclient

#endif  // SCLIENT_PLAYBACK_KEYFRAME_REQUEST_POLICY_H
