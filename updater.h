#pragma once
#include <windows.h>
#include <array>
#include <filesystem>
#include <future>
#include <optional>
#include <string>

namespace updates {
struct Release { std::string version, hash; };
std::future<std::optional<Release>> checkAtStartup(const std::wstring& settings);
std::future<std::filesystem::path> download(const std::wstring& settings, const Release& release);
void startInstaller(const std::filesystem::path& file,const Release& release);
std::optional<int> handleInstallerCommand();
std::future<std::filesystem::path> prepareDriverSetup();
void launchDriverSetup(HWND owner,const std::filesystem::path& path);
}
