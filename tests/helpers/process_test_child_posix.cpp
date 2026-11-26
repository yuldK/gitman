// 프로세스 실행 계층 test가 사용하는 자식 프로그램의 POSIX 판이다 (Windows 판은 process_test_child.cpp).
//
// 명령과 출력은 Windows 판과 같다. argv는 셸을 거치지 않고 그대로 오므로 인용 규칙이 없다. 출력은 표준 입출력 버퍼를 피하려고
// `write`로 바로 쓴다.
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <unistd.h>

#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

extern char** environ;

namespace {
    constexpr int usage_exit_code { 90 };
    constexpr int unknown_command_exit_code { 99 };

    void write_bytes(const int stream, const std::string_view bytes)
    {
        std::size_t offset { 0 };
        while (offset < bytes.size())
        {
            const ssize_t written { ::write(stream, bytes.data() + offset, bytes.size() - offset) };
            if (written < 0 && errno == EINTR)
                continue;
            if (written <= 0)
                return;
            offset += static_cast<std::size_t>(written);
        }
    }

    void sleep_milliseconds(const long milliseconds)
    {
        ::usleep(static_cast<useconds_t>(milliseconds) * 1000u);
    }

    int hex_digit_value(const char digit) noexcept
    {
        if (digit >= '0' && digit <= '9')
            return digit - '0';
        if (digit >= 'a' && digit <= 'f')
            return 10 + (digit - 'a');
        if (digit >= 'A' && digit <= 'F')
            return 10 + (digit - 'A');
        return -1;
    }

    std::string module_path()
    {
        std::uint32_t size { 0 };
        static_cast<void>(::_NSGetExecutablePath(nullptr, &size));
        std::string path(static_cast<std::size_t>(size) + 1u, '\0');
        if (::_NSGetExecutablePath(path.data(), &size) != 0)
            return {};
        path.resize(std::char_traits<char>::length(path.c_str()));
        return path;
    }

    // 같은 실행 파일을 인자와 함께 띄운다. 표준 입출력을 물려준다.
    bool spawn_self(const std::vector<std::string>& arguments)
    {
        const std::string self { module_path() };
        if (self.empty())
            return false;
        std::vector<std::string> storage { self };
        storage.insert(storage.end(), arguments.begin(), arguments.end());
        std::vector<char*> argv {};
        for (std::string& value : storage)
            argv.push_back(value.data());
        argv.push_back(nullptr);
        pid_t child { -1 };
        return ::posix_spawn(&child, self.c_str(), nullptr, nullptr, argv.data(), environ) == 0;
    }

    int run_echo_args(const int argc, char** const argv)
    {
        // 인용 왕복을 확인하려고 대괄호로 감싸 argv를 한 줄씩 출력한다.
        for (int index = 2; index < argc; ++index)
            write_bytes(STDOUT_FILENO, std::string { "[" } + argv[index] + "]\n");
        return 0;
    }

    int run_echo_cwd()
    {
        char directory[PATH_MAX] {};
        if (::getcwd(directory, sizeof(directory)) == nullptr)
            return 91;
        write_bytes(STDOUT_FILENO, std::string { directory } + "\n");
        return 0;
    }

    int run_echo_env(const int argc, char** const argv)
    {
        if (argc < 3)
            return usage_exit_code;
        const char* const value { std::getenv(argv[2]) };
        // 빈 값으로 정의된 것도 Windows 판처럼 정의되지 않은 것으로 적는다 (`GetEnvironmentVariableW`가 0을 돌려준다).
        if (value == nullptr || *value == '\0')
        {
            write_bytes(STDOUT_FILENO, "<unset>\n");
            return 0;
        }
        write_bytes(STDOUT_FILENO, std::string { value } + "\n");
        return 0;
    }

    int run_emit(const int argc, char** const argv)
    {
        if (argc < 3)
            return usage_exit_code;
        const long total { std::strtol(argv[2], nullptr, 10) };
        const int stream { argc >= 4 && std::string_view { argv[3] } == "stderr" ? STDERR_FILENO : STDOUT_FILENO };
        std::string line {};
        for (std::size_t index = 0; index < 60; ++index)
            line.push_back(static_cast<char>('a' + (index % 26)));
        line.push_back('\n');
        long written { 0 };
        while (written < total)
        {
            write_bytes(stream, line);
            written += static_cast<long>(line.size());
        }
        return 0;
    }

    int run_interleave(const int argc, char** const argv)
    {
        if (argc < 3)
            return usage_exit_code;
        const long count { std::strtol(argv[2], nullptr, 10) };
        for (long index = 0; index < count; ++index)
        {
            write_bytes(STDOUT_FILENO, "out " + std::to_string(index) + "\n");
            write_bytes(STDERR_FILENO, "err " + std::to_string(index) + "\n");
        }
        return 0;
    }

    int run_emit_bytes(const int argc, char** const argv)
    {
        if (argc < 3)
            return usage_exit_code;
        const std::string_view text { argv[2] };
        if (text.size() % 2 != 0)
            return usage_exit_code;
        std::string bytes {};
        for (std::size_t index = 0; index < text.size(); index += 2)
        {
            const int high { hex_digit_value(text[index]) };
            const int low { hex_digit_value(text[index + 1]) };
            if (high < 0 || low < 0)
                return usage_exit_code;
            bytes.push_back(static_cast<char>((high << 4) | low));
        }
        write_bytes(STDOUT_FILENO, bytes);
        return 0;
    }

    int run_emit_mixed()
    {
        // 한글 CRLF 줄, 잘못된 byte, 진행 표시 두 개와 줄 끝 없는 tail을 낸다.
        write_bytes(STDOUT_FILENO, "\xed\x95\x9c\xea\xb8\x80 line\r\n");
        write_bytes(STDOUT_FILENO, "broken \xff\xfe end\n");
        write_bytes(STDOUT_FILENO, "progress 10%\rprogress 100%\r");
        write_bytes(STDOUT_FILENO, "no newline tail");
        return 0;
    }

    int run_emit_split()
    {
        // 3 byte 문자가 두 번의 읽기에 걸치도록 나눠 보낸다.
        write_bytes(STDOUT_FILENO, std::string_view { "\xed\x95", 2 });
        sleep_milliseconds(150);
        write_bytes(STDOUT_FILENO, std::string_view { "\x9c\n", 2 });
        return 0;
    }

    int run_sleep(const int argc, char** const argv)
    {
        if (argc < 3)
            return usage_exit_code;
        // 대기 전에 한 줄을 내보내 timeout 이전 출력이 전달되는지 확인할 수 있게 한다.
        write_bytes(STDOUT_FILENO, "sleeping\n");
        sleep_milliseconds(std::strtol(argv[2], nullptr, 10));
        write_bytes(STDOUT_FILENO, "woke\n");
        return 0;
    }

    int run_write_marker(const int argc, char** const argv)
    {
        if (argc < 4)
            return usage_exit_code;
        sleep_milliseconds(std::strtol(argv[2], nullptr, 10));
        const int file { ::open(argv[3], O_WRONLY | O_CREAT | O_TRUNC, 0644) };
        if (file < 0)
            return 93;
        ::close(file);
        return 0;
    }

    // 손자 프로세스를 만들고 오래 대기한다. 프로세스 그룹이 트리를 함께 종료하는지 확인할 때 손자가 남아 있으면 지정한 시간 뒤
    // marker 파일을 만든다. 손자의 표준 출력은 /dev/null이라 출력 pipe를 잡지 않는다 (Windows 판은 상속하지 않는다).
    int run_spawn_child(const int argc, char** const argv)
    {
        if (argc < 4)
            return usage_exit_code;
        const std::string self { module_path() };
        if (self.empty())
            return 94;
        posix_spawn_file_actions_t actions {};
        ::posix_spawn_file_actions_init(&actions);
        ::posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
        ::posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
        std::vector<std::string> storage { self, "write-marker", argv[2], argv[3] };
        std::vector<char*> arguments {};
        for (std::string& value : storage)
            arguments.push_back(value.data());
        arguments.push_back(nullptr);
        pid_t child { -1 };
        const int spawned { ::posix_spawn(&child, self.c_str(), &actions, nullptr, arguments.data(), environ) };
        ::posix_spawn_file_actions_destroy(&actions);
        if (spawned != 0)
            return 95;
        write_bytes(STDOUT_FILENO, "spawned\n");
        sleep_milliseconds(60000);
        return 0;
    }

    // 아무 출력 없이 대기만 한다. 상속한 표준 handle을 잡은 채 살아남는 손자 역할이다.
    int run_hold_handles(const int argc, char** const argv)
    {
        if (argc < 3)
            return usage_exit_code;
        sleep_milliseconds(std::strtol(argv[2], nullptr, 10));
        return 0;
    }

    // 표준 handle을 물려준 손자를 만들고 기다리지 않은 채 즉시 끝난다. 자식이 정상 종료해도 출력 pipe를 잡은 프로세스가 남는
    // 상황을 재현한다.
    int run_spawn_detached(const int argc, char** const argv)
    {
        if (argc < 3)
            return usage_exit_code;
        if (spawn_self({ "hold-handles", argv[2] }) == false)
            return 95;
        write_bytes(STDOUT_FILENO, "detached\n");
        return 0;
    }

    // 출력 pipe가 없는 분리 실행 test용이다. 작업 폴더와 고른 환경 변수를 파일에 적는다. 다 쓴 뒤 이름을 바꿔, 파일을 기다리는
    // test가 반쯤 쓴 내용을 읽지 않게 한다.
    int run_write_report(const int argc, char** const argv)
    {
        if (argc < 3)
            return usage_exit_code;
        char directory[PATH_MAX] {};
        if (::getcwd(directory, sizeof(directory)) == nullptr)
            return 91;
        std::string report { std::string { "cwd=" } + directory + "\n" };
        for (int index = 3; index < argc; ++index)
        {
            const char* const value { std::getenv(argv[index]) };
            report.append(std::string { argv[index] } + "=");
            report.append(value == nullptr || *value == '\0' ? "<unset>" : value);
            report.push_back('\n');
        }
        const std::string target { argv[2] };
        const std::string partial { target + ".partial" };
        const int file { ::open(partial.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644) };
        if (file < 0)
            return 93;
        write_bytes(file, report);
        ::close(file);
        return std::rename(partial.c_str(), target.c_str()) == 0 ? 0 : 93;
    }

    int run_read_stdin()
    {
        char buffer[64] {};
        const ssize_t read_count { ::read(STDIN_FILENO, buffer, sizeof(buffer)) };
        // stdin이 /dev/null이면 오류 없이 0 byte를 읽는다. 프롬프트 대기가 없다는 뜻이다.
        return read_count == 0 ? 0 : 92;
    }
} // namespace

int main(const int argc, char** const argv)
{
    if (argc < 2)
        return usage_exit_code;

    const std::string_view command { argv[1] };
    if (command == "exit")
        return argc >= 3 ? static_cast<int>(std::strtol(argv[2], nullptr, 10)) : usage_exit_code;
    if (command == "echo-args")
        return run_echo_args(argc, argv);
    if (command == "echo-cwd")
        return run_echo_cwd();
    if (command == "echo-env")
        return run_echo_env(argc, argv);
    if (command == "emit")
        return run_emit(argc, argv);
    if (command == "interleave")
        return run_interleave(argc, argv);
    if (command == "emit-bytes")
        return run_emit_bytes(argc, argv);
    if (command == "emit-mixed")
        return run_emit_mixed();
    if (command == "emit-split")
        return run_emit_split();
    if (command == "sleep")
        return run_sleep(argc, argv);
    if (command == "write-marker")
        return run_write_marker(argc, argv);
    if (command == "spawn-child")
        return run_spawn_child(argc, argv);
    if (command == "hold-handles")
        return run_hold_handles(argc, argv);
    if (command == "spawn-detached")
        return run_spawn_detached(argc, argv);
    if (command == "read-stdin")
        return run_read_stdin();
    if (command == "write-report")
        return run_write_report(argc, argv);
    return unknown_command_exit_code;
}
