# Butterscotch 트랙 — 분석 기록 (2026-10-13)

## 발단 (사용자 제안)
외부 조작(Aurie 패치 + 외부 드라이버) 방식은 획기적이지만 불안정하다.
GameMaker Studio 실행기를 우리가 소유하면 런타임 적용이 안정적이지 않겠냐는 제안.
후보: https://github.com/ButterscotchRunner/Butterscotch (GMS VM을 C로 재작성한 오픈소스 실행기).

## 확인한 사실 (D:/UTDT-SoulMod에서 조사)
- Butterscotch 지원 상한: 바이트코드 **WAD v14/v16/v17** (`src/wad_versions.h`, 리드미 "up to 17 (GMS 2.2+)").
- 호환 리스트는 이슈 템플릿 기반이라 기계 판독 불가. 현행 DELTARUNE 동작 확인 기록 없음.
- 우리 `data.win`은 2025년식 빌드 (Chapter 5·6·7 문자열 인게임 OCR 확인). GMS 2.2보다 새 버전 빌드 가능성 큼.
- `scratch/lib`의 UMT DLL은 WinPS 5.1에서 로드 불가라 data.win 바이트코드 버전 미확인.
- 기존 Aurie 경로 실체 증명 완료 (시도 5): 리다이렉트 히트 2540회, epoch 적용, 가드 재시작, 클린 종료.
  남은 건 하니스 타임스탬프 게이트 1개 + 실행 격리.

## 판단 (pivot 보류, fallback 유지)
1. 호환 리스크 높음 (WAD17 상한 vs 2025 빌드, 신버전 GML 함수/오디오/Steam 미지원 가능).
2. 노력은 promoted 파이프라인 전체 재작성급.
3. 현행 경로는 증명 1개 게이트 남음.
- 선행 스파이크 (저렴, 야간): Butterscotch 빌드 + 우리 data.win 부팅 시도, 어디서 죽는지 기록.

## 이 디렉토리 (D:/SoulMod-Client) 용도
- Butterscotch 클라이언트 트랙 작업 공간. 원본 D:/UTDT-SoulMod (Aurie 트랙)와 분리.
- 제외하고 복사됨: `scratch/test_game` (Steam에서 재생성), `runtime/build*` (재빌드).
- 포함됨: `.git` (이력), `.omo` (증거/계획), `scratch/AurieFramework` (빌드 의존성).

## 다음 단계 (사용자 승인 후)
1. Butterscotch 소스 취득 + 빌드 (MSVC).
2. 우리 data.win 읽기 전용 부팅 시도, 실패 지점 기록.
3. 결과에 따라: 본격 포팅 vs 트랙 종료.

## 목표 확정 (2026-10-14, 사용자 정정)
외부 후크(Aurie식)가 목표가 아니다. Butterscotch 실행기 자체를 수정해서
클라이언트 내부에서 가로채는 것이 목표. DTKR 콘텐츠 파이프라인
(문자열/폰트/스프라이트 실행 op + 코드·오디오·영상 리뷰 항목)은 그 가로채기
지점에 공급할 입력으로 이미 확정·검증됨.
