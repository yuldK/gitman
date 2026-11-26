# ADR-009: macOS 판은 같은 코드 위에 OS 어댑터만 더하고, 경로 규칙은 domain이 OS에 맞춰 답한다

## 상태

승인됨 - 2026-11-26

## 배경

luil이 macOS(AppKit host, Metal 렌더러, VoiceOver, FSEvents, 키체인, 앱 번들 등)를 지원하기 시작했다. gitman의 화면·상태·
Git/SVN 작업은 luil 위의 플랫폼 중립 코드라 그대로 쓸 수 있지만, 세 가지가 Windows에 묶여 있었다.

- **OS 어댑터**: 프로세스 실행(CreateProcess·job object·kill-on-close), 분리 실행, 문서·로그 파일(`\\?\` 경로, `MoveFileExW`),
  디렉터리 열거, 환경 변수, 파일 연결(HKCU 레지스트리), 파일 dialog(COM), 셸 열기(탐색기·`code.cmd`), cmd 배치 조회, 진입점이
  `src/platform/win32`에 Win32 API로 있다.
- **경로 규칙**: domain·application·infrastructure·presentation이 Win32 API는 부르지 않지만 Windows 경로의 모양을 전제했다. 절대
  경로 판정은 드라이브와 UNC만 받았고(`is_absolute_windows_path`), 경로를 `\`로 이었으며, Git·SVN은 `git.exe`·`svn.exe`와
  Program Files에서 찾았고, 기능 버튼의 프로그램은 `.exe`·`.com`만 받았다.
- **컴파일러**: MSVC만 썼다. clang에서만 드러나는 차이가 있다 (아래 "clang에서 드러난 것").

## 결정

### 어댑터: 계약은 함께 쓰고 구현만 OS마다 둔다

- `src/platform/win32`의 헤더(`win32_process_runner.h`, `project_file_system.h` 등)는 OS를 모르는 계약이다. macOS 구현은
  `src/platform/macos`에서 **같은 헤더의 같은 함수**를 정의하고, CMake가 OS마다 한쪽만 컴파일한다(`win32_sources.cmake`·
  `macos_sources.cmake`). 이름 공간도 `gitman::win32` 그대로다. luil이 macOS에서도 `luil::win32` 이름 공간과 `luil/win32/*.h`
  헤더를 그대로 쓰는 것과 같은 규칙이다. driver·relay처럼 OS를 모르는 조립은 두 OS가 같은 파일을 쓴다.
- Windows 쪽 파일은 옮기거나 이름을 바꾸지 않았다. 바뀐 것은 Windows 전용 대상과 .rc 설정을 `win32_targets.cmake`로 떼어 낸
  것과, delegate 헤더에 macOS에서만 쓰는 문서 열기 길(`open_documents_from_system`)을 `#if defined(__APPLE__)`로 둔 것뿐이다.

| 계약 | macOS 구현 |
| --- | --- |
| 프로세스 실행 | `posix_spawn`. `POSIX_SPAWN_CLOEXEC_DEFAULT`로 stdin·stdout·stderr 말고는 아무 기술자도 넘기지 않는다(상속 목록 자리). stdin은 `/dev/null`이다. 자식은 새 프로세스 그룹의 우두머리이고 취소·시간 초과는 그룹 전체에 SIGKILL을 보낸다(job object 자리). 기다림은 kqueue 하나(`NOTE_EXIT`·사용자 사건·제한 시간)다. reader thread는 `poll`로 자료와 깨우기 pipe를 함께 기다려, 손자가 쓰기 끝을 쥐고 남아도 유예 뒤에 끝난다. 신호로 끝난 자식의 종료 코드는 셸처럼 128 + 신호 번호다 |
| 분리 실행 | 새 세션(`POSIX_SPAWN_SETSID`), 표준 입출력은 `/dev/null`. 떼어 둔 thread가 거두어 좀비를 남기지 않는다. Windows의 "자기 콘솔 창" 자리는 없다 — 터미널이 필요한 도구는 `/usr/bin/open -a Terminal …`처럼 적는다 |
| 출력 변환 | 활성 code page가 없다. UTF-8이 아닌 byte는 변환하지 않고 U+FFFD로 대체한다 |
| 문서 저장 | 같은 폴더 임시 파일 → `F_FULLFSYNC`(안 되면 `fsync`) → `rename`. 덮어쓰지 않는 저장은 `renamex_np(RENAME_EXCL)`이다 |
| 경로 해석 | 상대 경로는 문서 폴더 기준으로 펴고 `.`·`..`를 글자로 접는다(링크를 풀지 않는다). 같은 저장소 판정은 ASCII 대소문자를 접는다 — macOS 기본 볼륨(APFS)도 대소문자를 가리지 않는다 |
| 디렉터리 열거 | `readdir`. 심볼릭 링크를 reparse point 자리에 두어 탐색이 판정 없이 빼고 까닭을 남긴다. 폴더를 가리키는 링크는 Windows junction처럼 `is_directory`도 참이다 — 그렇지 않으면 탐색이 폴더가 아닌 항목으로 보고 아무 표시 없이 건너뛴다 |
| 환경 변수 | 이름의 대소문자를 가린다. override 중복은 글자가 같을 때만이다 (Windows는 대소문자 무시) |
| 앱 설정 | `~/Library/Application Support/gitman/gitman.app-settings.json`. 번들은 서명으로 봉인되고 `/Applications`는 쓸 수 없는 자리라 Windows처럼 실행 파일 옆에 둘 수 없다 |
| 대화 상자·외부 열기 | `NSOpenPanel`(모달). 탐색기 자리는 Finder(`activateFileViewerSelectingURLs:`), VS Code는 번들 식별자 `com.microsoft.VSCode`로 찾는다 |
| 파일 연결 | Info.plist가 `.version-list` 형식(UTI `io.github.yuldk.gitman.version-list`)을 내보내고 그 편집기로 자신을 적는다. 등록은 `LSRegisterURL` + 기본 앱 지정이다. Launch Services에는 기본 앱을 "없음"으로 되돌리는 길이 없어 해제는 까닭을 담은 실패로 답한다 (다른 앱 고르기는 Finder의 정보 가져오기) |
| Finder의 문서 열기 | macOS는 문서를 명령줄이 아니라 Apple Event(`odoc`)로 보낸다. luil host가 넘기지 않으므로 진입점이 `NSApplicationWillFinishLaunchingNotification`에서 처리기를 걸고 delegate가 host가 선 뒤 연다 |
| cmd 배치 조회 | 서지 않는다. 아래 기능 버튼을 본다 |

### 경로 규칙: domain의 `path_syntax`가 이 OS의 규칙을 답한다

- `is_absolute_path`, `parent_directory`, `relative_path`, `join_native_path`, `native_path_separator`, `native_path_separators`,
  `is_native_path_separator`, `path_list_separator`, `native_root_length`를 `domain/path_syntax.h`에 두었다. Windows에서는 지금까지의
  규칙과 **같은 값**을 내고(드라이브·UNC, `\`·`/` 둘 다 구분자, `;`), POSIX에서는 `/`만 구분자이고 `/`로 시작하는 경로가 절대
  경로다(`\`는 파일 이름의 글자다). `to_display_path`도 POSIX에서는 그대로다.
- 경로를 받고 짓는 계층은 이 이름들만 쓰고 OS를 직접 묻지 않는다. `#if defined(_WIN32)`는 OS마다 규칙이 다른 몇 곳(기능 버튼의
  프로그램 허용 목록과 cmd 판정, 내장 변수의 `\` 통일, Git·SVN 실행 파일 이름과 기본 자리, `PATH` 항목의 따옴표 벗기기, 로컬 변경
  경로의 `\` 통일, 화면 문구)에만 남긴다.
- Windows에서 지은 문서의 **상대** 저장소 경로(`..\repo`)는 macOS의 경로 해석이 `\`를 구분자로 읽는다. 문서를 두 OS가 함께 쓰게
  하려는 것이다. 이름에 `\`가 든 폴더는 상대 경로로 가리킬 수 없고 절대 경로로 적어야 한다. 절대 Windows 경로(`C:\…`)는 macOS에서
  잘못된 경로로 보인다.

### 기능 버튼: cmd.exe는 Windows에만 있다

- `is_cmd_program`은 Windows가 아니면 늘 거짓이다. 그래서 cmd 전용 명령줄 조립, 보정과 최종 승인, 배치 파일 사전 조회는 macOS에서
  서지 않는다. `cmd.exe`라는 이름의 파일은 보통 프로그램이다.
- 프로그램 허용 목록(`.exe`·`.com`, 끝 점·공백 거절)은 Windows가 `.bat`·`.cmd`를 cmd로 다시 해석하는 길을 막는 규칙이다. POSIX의
  `execve`는 `#!` 스크립트에도 argv를 그대로 넘기므로 macOS는 절대 경로만 본다. 신뢰 확인(정의를 처음 실행할 때 묻기)은 같다.
- 표시용 명령줄은 POSIX 셸 꼴(작은따옴표)로 짓는다(`build_posix_command_line`). 실행은 인자 배열을 그대로 넘기므로 이 글은 기록용이다.

### clang에서 드러난 것

- **nlohmann/json을 json에서 중괄호로 초기화하지 않는다.** `json x { json::parse(...) }`와 `json x { json::array() }`는 MSVC에서
  복사지만 clang에서는 원소 하나짜리 배열이 된다. 앱 설정·문서 저장이 `[{…}]`·`[[]]`로 깨질 자리가 23곳 있었다. 값 초기화는
  `json x = ...;`로 쓴다. 소스 스타일 검사가 형이 글자로 보이는 꼴을 잡는다(luil의 같은 검사).
- `localtime_s`·`gmtime_s`는 MSVC의 이름이다. `domain/calendar_time.h`가 두 OS의 재진입 판을 감싼다.
- 경고는 MSVC와 같은 무게(`-Wall -Wextra -Werror`)다. 그 김에 쓰지 않는 private 필드·switch의 빠진 갈래·복사하는 range-for를 정리했다.

### 화면

- 시스템 제목 막대를 쓴다(luil의 기본). caption element가 자리를 차지하지 않으므로 caption 높이는 상수가 아니라 플랫폼에서 읽는다
  (`layout_caption_height()`). 앱 단추는 luil이 제목 막대 오른쪽에 세운다.
- 기본 UI 서체는 luil의 macOS 기본(시스템 서체)이다. 한글은 시스템의 글꼴 대체가 그린다(Windows의 Malgun Gothic 지정 자리).
- 탐색기·Windows 낱말이 든 문구(배너 메뉴, 로컬 변경 dialog, 파일 연결 안내, 프로그램 예시)는 macOS에서 Finder·POSIX 꼴이다.

### 빌드와 배포

- `GITMAN_PLATFORM`(windows·macos)으로 가른다. preset은 `macos-arm64`·`macos-arm64-tests`(Ninja Multi-Config)이고, Windows preset과
  함께 각자의 호스트에서만 보인다. 아키텍처와 배포 하한은 luil의 Skia 패키지와 같은 arm64·11.0이다.
- 앱은 번들 `Gitman.app`(식별자 `io.github.yuldk.gitman`)이다. 아이콘은 `assets/gitman.ico`를 `sips`로 옮긴 icns, 제3자 고지는
  `Contents/Resources`에 둔다. 빌드 뒤 ad-hoc 서명한다. Developer ID 서명·공증·배포 꾸러미(dmg)는 아직 없다.
- luil의 .rc 조각은 Windows에만 있다. macOS의 luil은 codicon을 라이브러리에 싣는다.

## 결과

- 두 OS가 화면·상태·Git/SVN 작업·기능 버튼·신뢰 규칙을 한 벌로 나눈다. OS 어댑터를 고치면 같은 계약의 test(`win32_process_runner_tests`,
  `win32_process_launcher_tests`, `json_project_store_tests` 등)가 두 OS에서 함께 본다. test 자식 프로그램은 명령이 같은 두 판
  (`process_test_child.cpp`·`process_test_child_posix.cpp`)이다.
- test가 Windows 꼴로 적은 경로는 `tests/helpers/platform_test_support.h`의 `native_path`가 이 OS의 꼴로 옮긴다(입력과 기대값을 같이).
  드라이브·UNC·code page·cmd.exe·레지스트리처럼 Windows 규칙 자체를 보는 test는 Windows에서만 돌고, macOS의 같은 계약은
  `tests/macos_platform_tests.cpp`가 본다.
- 한계: 번들은 배포용으로 서명·공증되지 않았다. 파일 dialog는 sheet가 아니라 모달이다. 파일 연결 해제는 Finder가 맡는다. 분리 실행은
  창을 띄우지 않는다. Finder의 문서 열기는 luil host가 받아 넘기는 편이 맞다 — luil에 들이면 진입점의 처리기를 걷어 낸다.
  Windows 빌드는 macOS 이식 커밋에서 다시 확인해야 한다(이 기계에서 MSVC로 빌드하지 못했다).
