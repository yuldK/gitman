# Windows의 실행 파일 target과 resource다. src/CMakeLists.txt가 gitman_lib을 세운 뒤 include한다.
# include라 경로의 기준(CMAKE_CURRENT_SOURCE_DIR)은 src/다.

# `advapi32`는 win32_file_association.cpp의 `Reg*` 때문에 명시한다.
target_link_libraries(gitman_lib PUBLIC advapi32)

set(gitman_resource_directory "${CMAKE_CURRENT_SOURCE_DIR}/platform/win32/resources")
set(gitman_manifest_file "${gitman_resource_directory}/gitman.manifest")
set(gitman_resource_ids_file "${gitman_resource_directory}/resource_ids.h")
set(gitman_resource_template "${gitman_resource_directory}/gitman.rc.in")
set(gitman_app_icon "${CMAKE_CURRENT_SOURCE_DIR}/../assets/gitman.ico")

file(TO_CMAKE_PATH "${gitman_manifest_file}" GITMAN_MANIFEST_PATH)
file(TO_CMAKE_PATH "${gitman_resource_ids_file}" GITMAN_RESOURCE_IDS_PATH)
file(TO_CMAKE_PATH "${gitman_app_icon}" GITMAN_APP_ICON_PATH)
configure_file(
    "${gitman_resource_template}"
    "${GITMAN_GENERATED_RESOURCE}"
    @ONLY)
set_source_files_properties(
    "${GITMAN_GENERATED_RESOURCE}"
    PROPERTIES
        GENERATED TRUE
        OBJECT_DEPENDS "${gitman_app_icon}")


# resource는 두 .rc다: luil 조각(코디콘 폰트·라이선스·고지, ID 101~104)과 gitman
# 조각(manifest·아이콘·VERSIONINFO).
set(gitman_app_files)
gitman_add_source_filter(gitman_app_files "app"
    platform/win32/main.cpp)
gitman_add_source_filter(gitman_app_files "resource"
    "${GITMAN_GENERATED_LUIL_RESOURCE}"
    "${GITMAN_GENERATED_RESOURCE}"
    "${gitman_resource_ids_file}")
add_executable(gitman WIN32 ${gitman_app_files})
target_link_libraries(gitman PRIVATE gitman_lib)
gitman_disable_automatic_windows_manifest(gitman)

install(TARGETS gitman RUNTIME DESTINATION .)
