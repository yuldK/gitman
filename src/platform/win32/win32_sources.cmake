# Windows의 OS 어댑터 구현이다. src/CMakeLists.txt가 gitman_lib의 파일 목록을 짓는 중에 include한다.
# include라 경로의 기준(CMAKE_CURRENT_SOURCE_DIR)은 src/다. 계약 헤더는 src/CMakeLists.txt가 두 OS에 함께 싣는다.

# luil delegate의 Win32 구현이다 (파일 dialog, 셸 열기).
gitman_add_source_filter(gitman_lib_files "platform/host"
    platform/win32/gitman_delegate.cpp)

# 파일·디렉터리 접근 — 문서·설정 경로, 디렉터리 열거, 로그 파일, VCS 파일 probe다.
gitman_add_source_filter(gitman_lib_files "platform/file_system"
    platform/win32/project_file_system.cpp
    platform/win32/win32_app_settings_path.cpp
    platform/win32/win32_directory_enumerator.cpp
    platform/win32/win32_log_file_system.cpp
    platform/win32/win32_vcs_file_probe.cpp
    platform/win32/win32_cmd_target_inspector.cpp
    platform/win32/workspace_document_file_system.cpp)

# 외부 프로세스 실행·분리 실행과 환경 block, 출력 code page 변환, UTF-8/UTF-16 경계다.
gitman_add_source_filter(gitman_lib_files "platform/process"
    platform/win32/utf8.cpp
    platform/win32/utf8.h
    platform/win32/win32_environment_block.cpp
    platform/win32/win32_environment_block.h
    platform/win32/win32_process_launcher.cpp
    platform/win32/win32_process_runner.cpp
    platform/win32/win32_text_transcoder.cpp)

# 파일 연결 레지스트리 쓰기다.
gitman_add_source_filter(gitman_lib_files "platform/shell"
    platform/win32/win32_file_association.cpp)
