#pragma once
#include "SzCore/FileUtil.h"

namespace sz {
fs::path GetExecutableDir();
fs::path GetUserDataDir();        // %APPDATA%/SzEngineNext (created on demand): preferences, layouts, logs
fs::path GetDocumentsDir();
void ShowInExplorer(const fs::path& path);   // selects the file / opens the folder
void OpenWithShell(const fs::path& path);
} // namespace sz
