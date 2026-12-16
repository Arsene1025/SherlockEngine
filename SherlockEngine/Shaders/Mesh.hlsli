// 메시 그리기: 오브젝트 셋 (Layout_Object) 과 정점 입출력.
// 상수버퍼 배치는 Graphics/ShaderConstants.h 와 바이트 단위로 같아야 함.
//
//   b1 PerObject (VS·PS), b7 Skin (스킨 VS), b13 PrevSkin (스킨 VS, 속도 버퍼),
//   t21 인스턴스 행렬 (INSTANCED VS 변형만)
#ifndef SHERLOCK_MESH_HLSLI
#define SHERLOCK_MESH_HLSLI

#include "Common.hlsli"
#ifdef LOD_FADE
#include "LodFade.hlsli"   // 메시 LOD 크로스페이드 변형의 VS·PS (BasicLodFade*, GBufferLodFade*)
#endif

// b1: 드로우마다. 행렬은 VS, 강조 색·디졸브는 PS (MaterialSurface.hlsli, Dissolve.hlsli).
// (256바이트 — 넘기지 말 것, ShaderConstants.h 참고)
cbuffer PerObject : register(b1)
{
    matrix world;
    matrix worldInvTranspose;
    matrix prevWorld;           // 지난 프레임 World. 처음 보는 오브젝트·그림자 패스는 world 와 같음 (속도 0)
    // 오브젝트별 강조 (C++ Scene/Highlight.h). 강조가 없으면 모두 0.
    float4 highlightTint;       // rgb = 섞을 색 (선형), a = 섞는 양 [0, 1]
    float4 highlightFlash;      // rgb = 발광에 더할 색 × 세기, a = 디졸브 경계 폭 (노이즈 값 단위. 남는 칸을 빌림)
    float4 highlightRim;        // rgb = 가장자리 빛 색 × 세기, a = 지수 (C++ 가 0.1 이상으로 자름)
    // 디졸브 (C++ Scene/Dissolve.h, Dissolve.hlsli). 디졸브가 없으면 모두 0.
    float4 dissolveEdge;        // rgb = 경계 빛 색 × 세기, a = 진행도 [0, 1] (0 = 끔)
}

// t21: 인스턴싱 (docs/features/rhi-features/rhi-features-plan.html 3단계).
// INSTANCED 를 정의한 VS 변형(Basic·Shadow·ShadowAlpha Instanced, BasicLodFade)만 선언하고 읽음.
// 원소는 오브젝트 하나 (C++ InstanceData, m_objects 순서), 행렬 관례는 b1 과 같음.
// 오브젝트 번호는 인스턴스 단위 정점 속성 INSTANCE (슬롯 1) 로 받음 —
// DrawIndexedInstanced 의 startInstance 가 더해진 값이라 배치마다 오프셋을 따로 넘기지 않음.
#ifdef INSTANCED
struct InstanceData
{
    matrix world;
    matrix worldInvTranspose;
    matrix prevWorld;
};
StructuredBuffer<InstanceData> instances : register(t21);
#ifdef LOD_FADE
// 메시 LOD 크로스페이드 변형: 스트림 번호의 위 비트는 진행도 (LodFade.hlsli). 아래 23 비트만 t21 번호.
#define INSTANCE_INDEX(input) ((input).instanceIndex & LOD_FADE_OBJECT_MASK)
#else
#define INSTANCE_INDEX(input) (input).instanceIndex
#endif
#else
#define INSTANCE_INDEX(input) 0u
#endif

// 오브젝트 행렬 셋: 일반 VS 는 b1 에서, 인스턴스 VS 는 t21[인스턴스 번호] 에서.
// VS 본문은 이 함수 하나로 두 변형을 같이 씀.
struct ObjectMatrices
{
    matrix world;
    matrix worldInvTranspose;
    matrix prevWorld;
};
ObjectMatrices LoadObjectMatrices(uint instanceIndex)
{
    ObjectMatrices m;
#ifdef INSTANCED
    const InstanceData d = instances[instanceIndex];
    m.world = d.world;
    m.worldInvTranspose = d.worldInvTranspose;
    m.prevWorld = d.prevWorld;
#else
    m.world = world;
    m.worldInvTranspose = worldInvTranspose;
    m.prevWorld = prevWorld;
#endif
    return m;
}

// b7: 스키닝 조인트 행렬 팔레트. 스킨 VS(*SkinVertexShader.hlsl)만 읽음. (16384바이트)
// palette[j] = 역바인드 · 조인트 월드 · (메시 노드 월드)⁻¹ 를 C++ 가 전치해서 올림
// (world 와 같은 관례, mul(v, M)).
static const uint MAX_JOINTS = 256;   // ShaderConstants.h 의 kMaxSkinJoints 와 같아야 함
cbuffer Skin : register(b7)
{
    matrix joints[MAX_JOINTS];
}

// 정점의 조인트 번호 4개·가중치 4개로 섞은 스킨 행렬. 가중치 합이 1 이 되게 임포터가 맞춰 둠.
matrix SkinMatrix(uint4 jointIndices, float4 jointWeights)
{
    return joints[jointIndices.x] * jointWeights.x
         + joints[jointIndices.y] * jointWeights.y
         + joints[jointIndices.z] * jointWeights.z
         + joints[jointIndices.w] * jointWeights.w;
}

// b13: 지난 프레임 팔레트 (b7 과 같은 배치). 메인·G-buffer 스킨 VS 가 속도용 이전 위치를 만들 때만 읽음.
// 지난 프레임이 없는 오브젝트는 C++ 가 이번 팔레트를 그대로 올림 (속도 0).
cbuffer PrevSkin : register(b13)
{
    matrix prevJoints[MAX_JOINTS];
}

matrix PrevSkinMatrix(uint4 jointIndices, float4 jointWeights)
{
    return prevJoints[jointIndices.x] * jointWeights.x
         + prevJoints[jointIndices.y] * jointWeights.y
         + prevJoints[jointIndices.z] * jointWeights.z
         + prevJoints[jointIndices.w] * jointWeights.w;
}

struct VSInput
{
    float3 position : POSITION;
    float4 col : COLOR0;
    float3 normal : NORMAL0;
    float2 uv : TEXCOORD0;
    float4 tangent : TANGENT0;   // xyz = u 증가 방향, w = 손잡이. B = cross(N, T) * w
#ifdef INSTANCED
    uint instanceIndex : INSTANCE;   // 슬롯 1, 인스턴스마다 (t21 의 번호)
#endif
};

struct VSOutput
{
    float4 position : SV_POSITION;
    float4 col : COLOR0;
    float3 normal : NORMAL0;
    float2 uv : TEXCOORD0;
    float3 worldPosition : TEXCOORD1;
    float4 tangent : TANGENT0;
    // 속도 버퍼: 같은 정점을 이번·지난 프레임의 지터 없는 행렬로 투영한 클립 좌표
    // (Velocity.hlsli 의 VelocityUV 가 받음)
    float4 currClip : TEXCOORD2;
    float4 prevClip : TEXCOORD3;
#ifdef LOD_FADE
    nointerpolation float lodFade : TEXCOORD4;   // 메시 LOD 크로스페이드 진행도 (나타나는 쪽 +f, 사라지는 쪽 −f. LodFade.hlsli)
#endif
};

// 월드 행렬이 반사(행렬식 < 0, 예: scale -1 미러)이면 노멀((W⁻¹)ᵀ)과 탄젠트(W)가 따로 변환되어 cross(N, T) 의
// 방향이 뒤집힘. 그래서 탄젠트 손잡이 w 에 행렬식의 부호를 곱해야 B = cross(N, T) * w 가 표면을 제대로
// 따라감. 스케일 0 이어도 0 이 되지 않도록 sign() 대신 삼항을 씀. 행렬식 부호는 전치해도 같아서 C++ 가 전치해
// 올린 world 를 그대로 써도 됨. 탄젠트를 출력하는 모든 VS(디퍼드 G-buffer 포함)가 이 함수를 거칠 것.
float TangentHandedness(float tangentW, matrix worldMatrix)
{
    const float det = dot(cross(worldMatrix[0].xyz, worldMatrix[1].xyz), worldMatrix[2].xyz);
    return det < 0.0f ? -tangentW : tangentW;
}

#endif // SHERLOCK_MESH_HLSLI
