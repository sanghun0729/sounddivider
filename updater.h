#pragma once
#include <windows.h>
#include <array>
#include <filesystem>
#include <future>
#include <optional>
#include <string>

namespace updates {
struct Release { std::string version, hash; };
std::future<std::optional<Release>> checkAtStartup();
std::future<std::filesystem::path> download(const Release& release);
void startInstaller(const std::filesystem::path& file,const Release& release);
std::optional<int> handleInstallerCommand();
std::future<std::filesystem::path> prepareDriverSetup();
std::future<DWORD> installDriver(HWND owner,const std::filesystem::path& path);
}
