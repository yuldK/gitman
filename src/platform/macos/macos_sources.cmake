# macOS의 OS 어댑터 구현이다. src/CMakeLists.txt가 gitman_lib의 파일 목록을 짓는 중에 include한다.
# include라 경로의 기준(CMAKE_CURRENT_SOURCE_DIR)은 src/다. 각 파일은 `platform/win32`의 같은 이름 헤더를 같은 함수로
# 구현한다 (ADR-009). AppKit을 부르는 파일만 Objective-C++(.mm)다.

# luil delegate의 macOS 구현이다 (NSOpenPanel, Finder·VS Code 열기, Finder의 문서 열기).
gitman_add_source_filter(gitman_lib_files "platform/host"
    platform/macos/gitman_delegate.mm)

# 파일·디렉터리 접근 — 문서·설정 경로, 디렉터리 열거, 로그 파일, VCS 파일 probe와 그 POSIX 도우미다.
gitman_add_source_filter(gitman_lib_files "platform/file_system"
    platform/macos/macos_app_settings_path.cpp
    platform/macos/macos_cmd_target_inspector.cpp
    platform/macos/macos_directory_enumerator.cpp
    platform/macos/macos_log_file_system.cpp
    platform/macos/macos_vcs_file_probe.cpp
    platform/macos/posix_file.cpp
    platform/macos/posix_file.h
    platform/macos/project_file_system.cpp
    platform/macos/workspace_document_file_system.cpp)

# 외부 프로세스 실행(posix_spawn·kqueue)·분리 실행과 출력 변환이다.
gitman_add_source_filter(gitman_lib_files "platform/process"
    platform/macos/macos_process_launcher.cpp
    platform/macos/macos_process_runner.cpp
    platform/macos/macos_text_transcoder.cpp
    platform/macos/posix_process.cpp
    platform/macos/posix_process.h)

# 파일 연결(Launch Services)이다.
gitman_add_source_filter(gitman_lib_files "platform/shell"
    platform/macos/macos_file_association.cpp)
