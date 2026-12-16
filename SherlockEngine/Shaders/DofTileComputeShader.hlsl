#include "Dof.hlsli"

// 피사계 심도 ③ 타일 (docs/features/dof/dof-plan.html 3.5). 스레드 하나가 16 × 16 px 타일 하나 (반해상도 8 × 8).
//   모드 0 (줄이기): t38 = 반해상도 (a = 부호 있는 반경) → 타일의 앞 최대 반경 (−r 의 최댓값) 과 뒤 최대 반경.
//   모드 1 (넓히기): t38 = 줄인 타일 → 이웃 ±R 타일 (R = ⌈반경 상한 / 16⌉, 1~4) 의 최댓값.
//     반경 r 인 표본은 r 픽셀 떨어진 픽셀까지 닿으므로,
//     모으기 패스는 넓힌 값만큼 둘레를 보면 닿는 표본을 놓치지 않음.
//   u0 : 타일 RG16F (x = 앞 최대, y = 뒤 최대. 둘 다 0 이상)

Texture2D<float4> dofTileInput : register(t38);
RWTexture2D<float2> dofTileOut : register(u0);

[numthreads(8, 8, 1)]
void CS_DofTile(uint3 id : SV_DispatchThreadID)
{
    const int2 tiles = DofTileCount();
    if ((int)id.x >= tiles.x || (int)id.y >= tiles.y) return;

    float2 maximum = 0.0f;
    if (dofMode.w < 0.5f)
    {
        const int2 maxCoord = int2(dofSize.zw) - 1;
        const int2 base = int2(id.xy) * 8;
        for (int y = 0; y < 8; ++y)
        {
            for (int x = 0; x < 8; ++x)
            {
                const float r = dofTileInput.Load(int3(min(base + int2(x, y), maxCoord), 0)).a;
                maximum = max(maximum, float2(-r, r));
            }
        }
    }
    else
    {
        const int reach = clamp((int)ceil(dofLens.w / kDofTileSize), 1, 4);
        for (int y = -reach; y <= reach; ++y)
        {
            for (int x = -reach; x <= reach; ++x)
            {
                const int2 c = clamp(int2(id.xy) + int2(x, y), int2(0, 0), tiles - 1);
                maximum = max(maximum, dofTileInput.Load(int3(c, 0)).xy);
            }
        }
    }
    dofTileOut[id.xy] = maximum;
}
