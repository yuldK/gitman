# macOS의 실행 파일 target과 앱 번들이다. src/CMakeLists.txt가 gitman_lib을 세운 뒤 include한다.
# include라 경로의 기준(CMAKE_CURRENT_SOURCE_DIR)은 src/다.
#
# 번들 배치 (Windows의 `bin\` 배치와 같은 뜻이다):
#   Gitman.app/Contents/MacOS/Gitman                     앱
#   Gitman.app/Contents/Resources/gitman.icns            앱 아이콘
#   Gitman.app/Contents/Resources/third_party_notices.txt
#  - 앱 설정은 실행 파일 옆이 아니라 `~/Library/Application Support/gitman`이다 (번들은 서명으로 봉인된다).
#  - 코드가 아닌 파일이 `Contents/MacOS`에 있으면 codesign이 번들 서명을 거절하므로 자원은 `Contents/Resources`에 둔다.

# AppKit은 delegate(파일 고르기·Finder)와 진입점이, CoreServices는 파일 연결(Launch Services)과 문서 열기 Apple Event가
# 직접 쓴다. luil도 같은 framework를 PUBLIC으로 나르지만 gitman이 직접 쓰는 것은 여기 적는다.
target_link_libraries(gitman_lib
    PUBLIC
        "-framework AppKit"
        "-framework CoreServices"
        "-framework Foundation")

set(gitman_app_files)
gitman_add_source_filter(gitman_app_files "app"
    platform/macos/macos_main.mm)
add_executable(gitman ${gitman_app_files})
target_link_libraries(gitman PRIVATE gitman_lib)
gitman_add_macos_bundle(gitman
    IDENTIFIER "io.github.yuldk.gitman"
    NAME "Gitman"
    EXECUTABLE "Gitman"
    TEMPLATE "${CMAKE_CURRENT_SOURCE_DIR}/platform/macos/resources/Info.plist.in"
    ICON "gitman.icns")

# 앱 아이콘(.icns)은 assets/gitman.ico에서 만든다. sips가 ICO의 가장 큰 그림을 icns로 옮긴다.
set(gitman_icon_file "${CMAKE_CURRENT_BINARY_DIR}/generated/gitman.icns")
add_custom_command(
    OUTPUT "${gitman_icon_file}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/generated"
    COMMAND sips -s format icns "${PROJECT_SOURCE_DIR}/assets/gitman.ico" --out "${gitman_icon_file}" >/dev/null
    DEPENDS "${PROJECT_SOURCE_DIR}/assets/gitman.ico"
    COMMENT "Converting the app icon to icns")
add_custom_target(gitman_icon DEPENDS "${gitman_icon_file}")
add_dependencies(gitman gitman_icon)

# 자원을 번들 안에 놓고 마지막에 ad-hoc 서명한다. 배포용 서명(Developer ID·공증)이 아니다. 이 기계에서 돌리는 개발 빌드용이다.
add_custom_command(TARGET gitman POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:gitman>/Resources"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${GITMAN_THIRD_PARTY_NOTICES}" "${gitman_icon_file}"
        "$<TARGET_BUNDLE_CONTENT_DIR:gitman>/Resources/"
    COMMAND codesign --force --sign - "$<TARGET_BUNDLE_DIR:gitman>"
    COMMENT "Assembling and signing the Gitman app bundle (ad hoc)"
    VERBATIM)

install(TARGETS gitman BUNDLE DESTINATION .)
