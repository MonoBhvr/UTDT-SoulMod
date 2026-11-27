# 06. 원본 경로 마스터 매핑표 및 빌드/디버깅 플레이북 (Master Paths & Playbook)

> **현재 상태 주석, 2026-09-14:** 이 문서의 Windows 명령과 절대 경로는 운영 참고용 기록입니다. 빌드는 실제 Aurie, YYToolkit, UMT dependency directory가 필요하며 Linux에서는 Windows native lane을 완전히 실행할 수 없습니다. 런처는 managed execution copy를 준비한 뒤 안전한 deployment adapter 부재를 typed `RuntimeDeploymentUnavailable`로 보고합니다. operation 상태는 [모드 포맷 상태표](../docs/mod-format.md), native mod DLL 경계는 [Modder C API](../docs/mod-api.md)를 참조하십시오.

## 1. 개요 (Overview)

본 문서는 **UTDT-SoulMod** 프로젝트의 모든 원본 절대 경로(Absolute Paths), 상대 경로(Relative Paths), 에셋 파일 위치, 소스코드 및 로그 파일 경로를 1:1로 완전하게 기록한 **마스터 경로 매핑표(Master Path Reference Table)**와 실전 빌드/디버깅 플레이북입니다.

---

## 2. 전체 원본 경로 마스터 매핑표 (Master Path Reference Table)

### 2.1 프로젝트 루트 및 핵심 경로
| 경로 종류 | 절대/상대 경로 | 역할 및 구성 요소 |
| :--- | :--- | :--- |
| **프로젝트 워크스페이스 루트** | `d:\UTDT-SoulMod\` | 리포지토리 전체 루트 디렉터리 |
| **프로세스 문서 경로** | `d:\UTDT-SoulMod\process\` | 개발 프로세스, 이력, 청사진 문서 8종 수록 |
| **기존 공식 문서 경로** | `d:\UTDT-SoulMod\docs\` | `architecture.md`, `mod-format.md`, `dtkr-poc.md` 등 사전 문서 |

### 2.2 소스코드 및 컴파일 프로젝트 경로
| 경로 종류 | 절대 경로 | 역할 및 파일 구성 |
| :--- | :--- | :--- |
| **C++ 모듈 소스 파일** | `d:\UTDT-SoulMod\scratch\AurieFramework\SoulModPlugin\source\ModuleMain.cpp` | 메인 인젝션 및 루틴 후킹 C++ 구현체 |
| **오퍼레이션 헤더** | `d:\UTDT-SoulMod\scratch\AurieFramework\SoulModPlugin\include\RuntimeOperations.hpp` | manifest/operations 데이터 파서 |
| **글로벌 JSON 로더 헤더** | `d:\UTDT-SoulMod\scratch\AurieFramework\SoulModPlugin\include\GlobalJsonLoad.hpp` | global.json.load 에포크 상태 머신 |
| **재시작 코디네이터 헤더** | `d:\UTDT-SoulMod\scratch\AurieFramework\SoulModPlugin\include\RestartCoordinator.hpp` | game_restart 동기화 제어 |
| **MSVC C++ 프로젝트** | `d:\UTDT-SoulMod\scratch\AurieFramework\SoulModPlugin\SoulModPlugin.vcxproj` | Visual Studio 2022 프로젝트 |
| **빌드 출력 DLL** | `d:\UTDT-SoulMod\scratch\AurieFramework\YYToolkit\x64\Release\SoulModPlugin.dll` | MSBuild 생성 Release x64 DLL |

### 2.3 테스트 게임 및 바이너리 경로
| 경로 종류 | 절대 경로 | 역할 및 검증 핑거프린트 |
| :--- | :--- | :--- |
| **테스트 게임 디렉터리** | `d:\UTDT-SoulMod\scratch\test_game\` | 런타임 구동 및 인젝션 테스트 실행 폴더 |
| **게임 실행 바이너리** | `d:\UTDT-SoulMod\scratch\test_game\DELTARUNE.exe` | GM 2.x x64 Runner (SHA256: `0CF40FAEC70583D4E67EBFD6F49BE08D5473595B61A3CBED28AD1A02ED939495`) |
| **게임 자원 아카이브** | `d:\UTDT-SoulMod\scratch\test_game\data.win` | GML 자원 (SHA256: `82A7041A530407C5F17E439A97BDF53E4A24E30775A7ECBC2879369B9D2441D6`) |
| **Aurie 모드 인젝션 DLL** | `d:\UTDT-SoulMod\scratch\test_game\mods\aurie\SoulModPlugin.dll` | 게임 실행 시 프로세스에 자동 주입되는 DLL |

### 2.4 모드 에셋 및 테스트 데이터 경로
| 경로 종류 | 절대/상대 경로 | 역할 및 데이터 내용 |
| :--- | :--- | :--- |
| **번역 JSON 데이터베이스** | `d:\UTDT-SoulMod\scratch\test_game\mods\test\lang_ko.json` (또는 `d:\UTDT-SoulMod\mods\test\lang_ko.json`) | 총 6,240개 완성형 한글 번역 키-값 항목 |
| **한글 Vector TTF 폰트** | `d:\UTDT-SoulMod\scratch\test_game\mods\test\fonts\fnt_ja_main_dtkr\fnt_ja_main.ttf` | 32..55203 커버리지 FreeType Vector TTF 폰트 |
| **갈무리11 폰트** | `d:\UTDT-SoulMod\scratch\test_game\mods\aurie\assets\fonts\Galmuri11.ttf` | 오퍼레이션 테스트용 픽셀 TTF 폰트 |

### 2.5 로그, 캡처 도구 및 크래시 덤프 경로
| 경로 종류 | 절대 경로 | 역할 및 검증 항목 |
| :--- | :--- | :--- |
| **플러그인 런타임 로그** | `C:\Users\Public\SoulModPlugin.log` | C++ 런타임 수술 및 오퍼레이션 로깅 파일 |
| **윈도우 크래시 덤프 경로** | `%LOCALAPPDATA%\CrashDumps\` (`C:\Users\dlgus\AppData\Local\CrashDumps\`) | 인젝션 크래시 덤프 (.dmp) 저장 폴더 |
| **스크린샷 캡처 도구** | `d:\UTDT-SoulMod\scratch\WindowPrintCap.exe` | PrintWindow API 기반 화면 자동 캡처 도구 |
| **최종 검증 화면 캡처** | `C:\Users\dlgus\.gemini\antigravity\brain\138464a1-6731-4d19-9034-0eb6d14f7b09\stage_f6_final_screen.png` | 화면 한글 출력 검증 이미지 |

---

## 3. 원클릭 빌드, 배치 및 실행 명령어 세트 (One-Click Commands)

PowerShell 터미널에서 다음 명령어를 실행하여 원본 경로를 기반으로 한 일괄 빌드 및 테스트 구동을 실행할 수 있습니다.

```powershell
# 1. ModuleMain.cpp 인코딩 보장
$path = "d:\UTDT-SoulMod\scratch\AurieFramework\SoulModPlugin\source\ModuleMain.cpp"
$content = Get-Content $path -Raw -Encoding UTF8
[System.IO.File]::WriteAllText($path, $content, [System.Text.Encoding]::UTF8)

# 2. MSBuild 실행
& "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe" `
    "d:\UTDT-SoulMod\scratch\AurieFramework\SoulModPlugin\SoulModPlugin.vcxproj" `
    /t:Clean,Build /p:Configuration=Release /p:Platform=x64 /p:SolutionDir="d:\UTDT-SoulMod\scratch\AurieFramework\YYToolkit\\"

# 3. DLL 복사
Copy-Item "d:\UTDT-SoulMod\scratch\AurieFramework\YYToolkit\x64\Release\SoulModPlugin.dll" `
          "d:\UTDT-SoulMod\scratch\test_game\mods\aurie\SoulModPlugin.dll" -Force

# 4. 게임 프로세스 실행 및 캡처 검증
Remove-Item -Force "C:\Users\Public\SoulModPlugin.log" -ErrorAction SilentlyContinue
$p = Start-Process "d:\UTDT-SoulMod\scratch\test_game\DELTARUNE.exe" -WorkingDirectory "d:\UTDT-SoulMod\scratch\test_game" -PassThru
Start-Sleep -Seconds 6
$closeRes = $p.CloseMainWindow()
$p.WaitForExit(10000)
Get-Content "C:\Users\Public\SoulModPlugin.log"
```

---

## 4. 트러블슈팅 및 예외 대응 매뉴얼 (Troubleshooting Playbook)

| 증상 / 장애 현상 | 원인 (Root Cause) | 조치 및 해결 방법 (Solution) |
| :--- | :--- | :--- |
| **Access Violation (`0xC0000005`) 발생** | `CFont` 구조체의 `+0x10` 필드를 1D 배열로 오인하여 직렬 메모리 읽기 시도 | `+0x10`은 `CFontGlyph**` 64비트 포인터 배열 주소임. 개별 글리프 메모리는 24바이트 구조체로 힙 할당해야 함. |
| **화면에 노란색/흰색 사각형(Solid Box) 출력** | 텍스처 UV 좌표 스케일링 미맞춤으로 인한 DirectX 11 UV 범위 초과 (`UV > 1.0`) | `CTexturePageItem` 텍스처 교체 방식 대신 `font_add` + `g_ppFontAssets` 포인터 128B 복사 방식으로 우회할 것. |
| **한글 문자가 깨지거나 `?`로 출력됨 (Mojibake)** | MSVC CP949 ANSI 문자와 GameMaker VM UTF-8 간 이중 인코딩 불일치 | C++ 소스코드 내 한국어 문자열에 C++20 `u8""` 명시적 리터럴 (`(const char*)u8"텍스트"`)을 반드시 적용할 것. |
| **한글 글리프 일부가 출력되지 않고 잘림** | 바닐라 `CFont` 구조체의 `last` 필드가 `12287`로 제한되어 유니코드 `U+AC00` 이상 차단 | 동적 `FTFont` 수술 시 `pFont->last` 범주 필드를 `55203`으로 확장 동기화할 것. |
| **화면 아래에 `"f 1 %:"` 문자열 잔상 남아있음** | GML `scr_84_draw_text_outline` 다중 패스 오프셋 출력 시 원시 포맷 스펙시파이어 통과 | `ProcessTextHook` 함수 상단에서 `strContent == "f 1 %:"` 문자열을 검사하여 `return`으로 가로채 억제할 것. |
