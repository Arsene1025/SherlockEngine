#pragma once

// 안개 설정 (높이 안개). 씬의 환경(SceneEnvironment::fog)에 들어가 씬 JSON 으로 저장·복원·되돌리기됨.
// 디퍼드 프레임에서만 그림 (Renderer::RenderFog, Shaders/FogPixelShader.hlsl).
// 불투명·하늘 뒤, 반투명 앞에서 깊이로 월드 위치를 되살려 카메라와 그 점 사이의 안개를 구해 hdr 에 합성함.
// 반투명 재질은 그 뒤에 그려 자기 거리만큼 안개를 받고 (Shaders/Fog.hlsli),
// 파티클·빗줄기·검 궤적은 안개를 받지 않음.
//
// 밀도는 높이에 따라 지수로 옅어짐: 밀도(y) = density × exp(−heightFalloff × (y − baseHeight)).
// 시선을 따라 적분한 값(광학 두께)을 τ 라 하면 덮는 정도 = min(1 − exp(−τ), maxOpacity).
//   color           안개 색 (선형 HDR. 노출·톤매핑을 거침)
//   density         baseHeight 높이에서의 밀도 (1/m). 0.02 면 수평으로 50 m 에서 약 63% 덮임
//   heightFalloff   높이 1 m 마다 옅어지는 비율 (1/m). 0 = 높이와 무관한 고른 안개
//   baseHeight      밀도의 기준 높이 (월드 y, m). 보통 바닥·수면 높이
//   startDistance   카메라에서 이 거리까지는 안개 없음 (m). 캐릭터 둘레가 뿌옇지 않게
//   maxOpacity      덮는 정도의 상한 (0~1). 먼 물체의 윤곽이 완전히 사라지지 않게
//   skyDistance     하늘(아무것도 안 그려진 픽셀)을 이 거리에 있는 것으로 봄 (m)
//
// 볼륨 포그를 더할 때: 셰이더의 EvaluateFog (Fog.hlsli) 가 산란광과 투과율을 돌려주는 자리에 3D 격자 조회를 넣으면
// 합성 식, 반투명 처리, 패스 순서는 그대로 쓸 수 있음. 격자를 채우는 컴퓨트는 Renderer::RenderFog 를 부르기 전에 돌림.
struct FogSettings
{
	bool enabled = false;
	float color[3] = { 0.5f, 0.55f, 0.6f };
	float density = 0.02f;
	float heightFalloff = 0.08f;
	float baseHeight = 0.0f;
	float startDistance = 4.0f;
	float maxOpacity = 0.9f;
	float skyDistance = 400.0f;
};
