// StreamGapDetector / KeyframeRequestPolicy：断档判定与请求冷却的单元测试。
//
// 两个类都是纯逻辑（时间由用例传入），所以"丢 3 帧后只请求一次关键帧"
// 这种时序能精确构造，不必依赖真实网络。
#include <cstdint>
#include <string>

#include "sclient/playback/KeyframeRequestPolicy.h"
#include "sclient/playback/StreamGapDetector.h"
#include "support/Check.h"

namespace {

using sclient::playback::KeyframeRequestPolicy;
using sclient::playback::StreamGapDetector;

constexpr std::uint64_t kMs = 1000000ULL;

// ==================== 断档检测 ====================

void testFirstFrameIsNotAGap() {
    StreamGapDetector detector;
    const auto observation = detector.observe(100);
    CHECK(!observation.m_gap);
    CHECK(observation.m_skippedFrames == 0);
    CHECK(detector.hasHistory());
}

void testConsecutiveFramesAreNotGaps() {
    StreamGapDetector detector;
    detector.observe(1);
    for (std::uint64_t sequence = 2; sequence <= 10; ++sequence) {
        CHECK(!detector.observe(sequence).m_gap);
    }
    CHECK(detector.gapCount() == 0);
}

void testForwardJumpReportsSkippedFrames() {
    StreamGapDetector detector;
    detector.observe(10);
    const auto observation = detector.observe(14);
    CHECK(observation.m_gap);
    // 11、12、13 三帧没收到。跳帧会引起解码器清空参考链，代价很高，
    // 所以这个数字要能报出来供统计与日志使用。
    CHECK(observation.m_skippedFrames == 3);
    CHECK(detector.gapCount() == 1);
    CHECK(detector.skippedFrames() == 3);
}

void testBackwardOrDuplicateSequenceIsResync() {
    StreamGapDetector detector;
    detector.observe(10);
    // 重复或乱序：参考链同样错位，需要重同步，但不算"跳过了帧"。
    const auto duplicate = detector.observe(10);
    CHECK(duplicate.m_gap);
    CHECK(duplicate.m_skippedFrames == 0);
    const auto backward = detector.observe(7);
    CHECK(backward.m_gap);
    CHECK(backward.m_skippedFrames == 0);
    CHECK(detector.skippedFrames() == 0);

    // 重同步后恢复连续，不应再报警。
    CHECK(!detector.observe(8).m_gap);
}

void testResetClearsHistory() {
    StreamGapDetector detector;
    detector.observe(10);
    detector.observe(20);
    CHECK(detector.gapCount() == 1);
    detector.reset();
    CHECK(!detector.hasHistory());
    CHECK(detector.gapCount() == 0);
    // reset 之后的第一帧仍不算断档（重连场景）。
    CHECK(!detector.observe(500).m_gap);
}

// ==================== 请求冷却 ====================

void testFirstRequestAlwaysAllowed() {
    KeyframeRequestPolicy policy;
    CHECK(policy.shouldRequest(0));
}

void testCooldownUsesUpperBoundWhenRttUnknown() {
    KeyframeRequestPolicy policy;
    // RTT 未知：保守取上限 1.5s。
    CHECK(policy.cooldownNs() == 1500 * kMs);
}

void testCooldownAdaptsToRtt() {
    KeyframeRequestPolicy policy;

    // 100ms RTT → 2×100 + 200 = 400ms
    policy.setRttNs(100 * kMs);
    CHECK(policy.cooldownNs() == 400 * kMs);

    // 10ms → 220ms，低于下限，夹到 300ms
    policy.setRttNs(10 * kMs);
    CHECK(policy.cooldownNs() == 300 * kMs);

    // 1000ms → 2200ms，超过上限，夹到 1500ms
    policy.setRttNs(1000 * kMs);
    CHECK(policy.cooldownNs() == 1500 * kMs);

    // 回到未知
    policy.setRttNs(0);
    CHECK(policy.cooldownNs() == 1500 * kMs);
}

void testRequestsAreThrottled() {
    KeyframeRequestPolicy policy;
    CHECK(policy.shouldRequest(0));
    policy.markRequested(0);

    // 冷却期内不再请求：一次丢包风暴里几十帧同时断档，逐个请求会把
    // 控制通道刷爆，而服务端本身也有 500ms 的关键帧冷却。
    CHECK(!policy.shouldRequest(100 * kMs));
    CHECK(!policy.shouldRequest(1499 * kMs));
    CHECK(policy.shouldRequest(1500 * kMs));

    policy.markRequested(1500 * kMs);
    CHECK(policy.requestCount() == 2);
    CHECK(!policy.shouldRequest(2000 * kMs));
}

void testRttChangeAppliesToNextCooldown() {
    KeyframeRequestPolicy policy;
    policy.markRequested(0);
    // RTT 已知后冷却缩短到 400ms，下一次请求在 400ms 就放行。
    policy.setRttNs(100 * kMs);
    CHECK(policy.shouldRequest(400 * kMs));
}

}  // namespace

int main() {
    testFirstFrameIsNotAGap();
    testConsecutiveFramesAreNotGaps();
    testForwardJumpReportsSkippedFrames();
    testBackwardOrDuplicateSequenceIsResync();
    testResetClearsHistory();
    testFirstRequestAlwaysAllowed();
    testCooldownUsesUpperBoundWhenRttUnknown();
    testCooldownAdaptsToRtt();
    testRequestsAreThrottled();
    testRttChangeAppliesToNextCooldown();
    return sclient::test::finish("gap_detection_test");
}
