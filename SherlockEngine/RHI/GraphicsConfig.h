#pragma once
#include <cstdint>

// 동시에 진행 중일 수 있는 프레임 수.
//
// D3D11에서는 드라이버가 CPU/GPU 동기화를 알아서 하므로 1이어도 동작함.
// 그래도 Dynamic 버퍼를 이 수만큼 복제해 두는 것은 D3D12 때문임.
// D3D12에서는 GPU가 아직 읽고 있는 버퍼를 CPU가 덮어쓰면 안 되므로,
// 프레임 N의 업로드는 슬롯 N % kFrameCount 에 하고 펜스로 프레임 N−kFrameCount 의 완료를 기다림.
// D3D12 백엔드가 이 구조로 구현되어 있음.
//
// kFrameCount 가 1..3 중 어느 값이든 화면은 같아야 함. 다르면 "이전 프레임 데이터에 기대는" 버그가 있다는 뜻임.
constexpr uint32_t kFrameCount = 2;

// 프레임마다 기록할 수 있는 GPU 타임스탬프 슬롯 수 (Profiler).
// 슬롯은 0 부터 순서대로 쓰며, 구간 하나가 시작·끝 두 칸을 씀.
// GPU 클러스터 비닝의 단계별 구간(Bin*) 5 개가 더해져 32 → 64 로 늘림
// (디퍼드·SSAO·블룸·파티클·미리보기를 모두 켜도 남게).
// 반사 프로브 캡처 프레임은 장면 패스를 6 번 더 그려 (면마다 G-buffer·라이팅·포워드 구간)
// 64 → 128 로 늘림 (docs/features/puddle-water/reflection-probe-record.html).
// 포워드·그림자·G-buffer 를 더 잘게 나누면서 캡처 프레임(장면 패스 6 번 더)에 맞춰 128 → 256 으로 늘림.
constexpr uint32_t kMaxTimestamps = 256;

// 프레임마다 쓸 수 있는 파이프라인 통계 쿼리 수 (Profiler::PipelineStatsPass 의 개수 이상).
constexpr uint32_t kMaxPipelineStats = 4;
