#include "platform/macos/posix_process.h"

#include "platform/macos/posix_file.h"

#include <algorithm>
#include <utility>

extern char** environ;

namespace gitman::macos {
    spawn_arguments make_spawn_arguments(
        const std::u8string& executable, const std::vector<std::u8string>& arguments, const std::vector<process_environment_override>& overrides)
    {
        spawn_arguments result {};
        result.argument_storage.reserve(arguments.size() + 1);
        result.argument_storage.push_back(to_narrow(executable));
        for (const std::u8string& argument : arguments)
            result.argument_storage.push_back(to_narrow(argument));

        for (char** cursor { environ }; cursor != nullptr && *cursor != nullptr; ++cursor)
            result.environment_storage.emplace_back(*cursor);
        for (const process_environment_override& entry : overrides)
        {
            const std::string name { to_narrow(entry.name) };
            const auto existing {
                std::ranges::find_if(result.environment_storage,
                    [&name](const std::string& value) { return value.size() > name.size() && value.compare(0, name.size(), name) == 0 && value[name.size()] == '='; }),
            };
            if (entry.value.has_value() == false)
            {
                if (existing != result.environment_storage.end())
                    result.environment_storage.erase(existing);
                continue;
            }
            std::string assignment { name + "=" + to_narrow(*entry.value) };
            if (existing != result.environment_storage.end())
                *existing = std::move(assignment);
            else
                result.environment_storage.push_back(std::move(assignment));
        }

        for (std::string& value : result.argument_storage)
            result.argv.push_back(value.data());
        result.argv.push_back(nullptr);
        for (std::string& value : result.environment_storage)
            result.envp.push_back(value.data());
        result.envp.push_back(nullptr);
        return result;
    }
} // namespace gitman::macos
