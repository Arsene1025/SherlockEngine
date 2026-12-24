#pragma once

// 엔진 DLL 의 내보내기 표시 (스크립트 DLL 용).
//
// 엔진은 SherlockEngine.dll 이고, 프로젝트 스크립트는 <프로젝트>Scripts.dll 로 따로 빌드되어 에디터·게임이
// LoadLibrary 로 올림. 스크립트 DLL 이 엔진의 함수·클래스를 부르려면 엔진 DLL 이 그 심볼을 내보내야 함:
//   - 엔진 프로젝트(SherlockEngine.vcxproj)는 SHERLOCK_ENGINE_EXPORTS 를 정의해 __declspec(dllexport)
//   - 그 밖(에디터·게임 exe, 스크립트 DLL)은 __declspec(dllimport)
// 내보내는 범위는 "스크립트가 쓰는 API" 뿐임:
// Behaviour·Script·GameObject·Transform·Scene·Camera·CameraComponent·Input·Time·Rigidbody,
// Log·Paths·BehaviourRegistry 의 함수, 그리고 exe 진입점(App/EntryPoints.h). 렌더러·RHI·에디터 내부는
// 내보내지 않음.
//
// 정적 라이브러리를 DLL 로 바꾼 이유: 컴포넌트 레지스트리·로그·입력 같은 전역 상태가 프로세스에 한 벌만 있어야 함.
// 스크립트 DLL 이 엔진 lib 를 따로 링크하면 그 DLL 안에 전역 상태의 복사본이 생겨, 스크립트가 등록한
// 컴포넌트를 에디터가 보지 못함.
#ifdef SHERLOCK_ENGINE_EXPORTS
#define SHERLOCK_API __declspec(dllexport)
#else
#define SHERLOCK_API __declspec(dllimport)
#endif

// C4251: 내보내는 클래스의 std::string·std::vector 멤버에 "dll-interface 가 없다" 경고.
// 엔진과 스크립트 DLL 은 같은 컴파일러·같은 CRT(/MD)로 빌드하는 것이 전제이므로
// (프로젝트 생성기가 같은 설정을 씀) 표준 라이브러리 타입을 경계 너머로 넘겨도 안전함.
// C4275: 내보내는 클래스가 내보내지 않는 기반 클래스(PropertyVisitor 같은 순수 인터페이스)를
// 상속할 때의 같은 종류 경고.
#pragma warning(disable : 4251 4275)

// 스크립트 API 버전.
// 엔진과 스크립트 DLL 이 서로 다른 헤더로 빌드됐는지 로드하기 전에 알아내는 데 씀.
// (Scene/Script.h 의 SherlockScriptAbi, Core/ScriptModule.cpp 의 검사)
//
// 버전을 올려야 하는 때: 스크립트가 보는 클래스
// (Behaviour·Script·GameObject·Transform·Scene·Camera·Input …)의
// 가상 함수 순서, 멤버 배치, 내보내는 함수의 시그니처를 바꿨을 때.
// 번호를 올리면 예전에 빌드한 스크립트 DLL 은 로드되지 않고 "다시 빌드하라"는 오류가 남 —
// 조용히 엉뚱한 메모리를 읽다가 죽는 것을 막음.
// 클래스 크기가 바뀌는 변경은 표식의 sizeof 비교가 자동으로 잡음.
// 크기가 그대로인 변경이 이 번호의 몫임.
//
// 버전 이력:
//   11  SceneEnvironment 끝에 FogSettings fog (안개), Renderer 에 가림 컬링 멤버.
//   10  UISystem 에 텍스처 미리 읽기 (멤버 추가 — 인라인 함수가 읽는 자리가 밀림).
//   9   DecalLook (Decal 의 모양 필드를 뽑음) · DecalPool
//       (docs/features/decal/decal-plan.html 6단계).
//   8   PropertyVisitor::JointPoints, WaterInteractor::points
//       (docs/features/water-contact-points/water-contact-points-plan.html).
//   7   Rain 에 지붕 밑 바닥 필드 (shelterSoftness·shelterDamp).
//   6   Rain 에 웅덩이 파동 필드
//       (docs/features/puddle-water/puddle-water-plan.html).
//   5   Scene::environment.post 에 화면 공간 반사 필드
//       (docs/features/puddle-water/puddle-water-plan.html).
//   4   Scene::environment.post 에 피사계 심도 필드
//       (docs/features/dof/dof-plan.html).
//   3   Transform 바뀜 번호 (멤버 추가),
//       GameObject 인라인 설정 함수가 구조 번호를 올림 (그리기 목록 캐시).
//   2   PlayContext::ui, PropertyVisitor::Event, Input 게임패드 (게임 UI 3~6단계).
#define SHERLOCK_SCRIPT_API_VERSION 11
