#pragma once
#include <string>

// 에디터에서 새 스크립트 만들기 (유니티의 Create > C# Script, 언리얼의 New C++ Class).
//
// 스크립트는 프로젝트에 속함.
// <프로젝트>\Scripts\<이름>.h (선언) 와 <이름>.cpp (구현 + SHERLOCK_SCRIPT) 를 템플릿으로 생성함.
//
// 스크립트 DLL 프로젝트(<Name>Scripts.vcxproj, ProjectGenerator 가 만듦)가
// Scripts\**\*.cpp(하위 폴더 포함)를 와일드카드로 컴파일하므로 vcxproj 에 따로 등록할 필요가 없음.
// 엔진 솔루션에는 Sample 프로젝트의 SampleScripts.vcxproj 가 들어 있음.
// Visual Studio 에서는 "프로젝트 다시 로드" 후 새 파일이 보임.
//
// C++ 이므로 빌드해야 Inspector 목록에 나타남. 에디터를 다시 실행할 필요는 없음.
// 에디터의 Build scripts 가 MSBuild 로 스크립트 DLL 을 빌드한 뒤 DLL 을 다시 올림(핫리로드).
// Visual Studio 에서 빌드(Ctrl+Shift+B)해도 켜져 있는 에디터가 새 DLL 을 알아채고 다시 올림.
// 재생 중이면 멈춘 뒤에 올림.
namespace ScriptCreator
{
	bool IsAvailable();                                              // 프로젝트가 열려 있는지 여부
	std::wstring GetScriptsDir();                                    // <프로젝트>\Scripts\ (끝 백슬래시)
	std::wstring GetScriptPath(const std::string& typeName);         // 그 스크립트의 .cpp (존재하지 않을 수도 있음)
	std::wstring GetScriptHeaderPath(const std::string& typeName);   // 그 스크립트의 .h
	bool IsValidClassName(const std::string& name);                  // C++ 식별자 + 예약어 아님
	// 파일 두 개를 생성함. 실패하면 false 를 반환하고 error 에 이유를 담음. 이미 있으면 실패.
	bool Create(const std::string& className, std::string& error);
	bool Open(const std::wstring& path);            // ShellExecute "open" — 연결 프로그램(보통 VS)
	bool OpenScript(const std::string& typeName);   // .h 와 .cpp 를 엶 (있는 파일만)
}
