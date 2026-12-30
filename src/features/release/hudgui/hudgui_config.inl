/* ---------------------------------------------------------------------------
   Enslaved Enhanced - Panel page: preset profiles and config backups
   ---------------------------------------------------------------------------
   Profiles are plain INI files in EnslavedEnhanced\profiles\. They use the
   same sections and keys as the plugin INIs ([Display], [Visuals], [HUD],
   [Cap], [Softlock], ...), plus a [Profile] section for the display name.
   Loading one writes its keys into the matching plugin INIs after backing up
   the current files.

   Backups copy only the mod's own INI files (EnslavedEnhanced.ini and the
   plugin INIs). Game saves and the Documents Monkey*.ini files are never
   read, listed or written.

   Backup folder naming:
     config-<stamp>        manual backup or pre-profile safety copy; these are
                           what "Restore latest backup" picks from
     pre-restore-<stamp>   automatic safety copy made before a restore
   --------------------------------------------------------------------------- */

struct ConfigFileRef {
    std::string path;
    std::string name;
};

const int kConfigFileMax = 16;

/* Every INI the mod owns, whether or not the file currently exists. */
int ListConfigTargets(ConfigFileRef* out, int maxOut) {
    int count = 0;
    if (g_logFolder.empty() || maxOut <= 0) {
        return 0;
    }
    out[count].path = g_logFolder + "\\EnslavedEnhanced.ini";
    out[count].name = "EnslavedEnhanced.ini";
    ++count;
    static const char* const kPluginInis[] = {
        "display.ini", "visuals.ini", "hudscale.ini", "hudgui.ini",
        "framecap.ini", "introskip.ini", "input.ini", "photo.ini",
        "glyphs.ini", "audio.ini", "comfort.ini"
    };
    for (int i = 0; i < (int)(sizeof(kPluginInis) / sizeof(kPluginInis[0])) &&
                    count < maxOut;
         ++i) {
        out[count].path = g_logFolder + "\\plugins\\" + kPluginInis[i];
        out[count].name = kPluginInis[i];
        ++count;
    }
    return count;
}

int CollectExistingConfigFiles(ConfigFileRef* out, int maxOut) {
    ConfigFileRef all[kConfigFileMax];
    const int total = ListConfigTargets(all, kConfigFileMax);
    int count = 0;
    for (int i = 0; i < total && count < maxOut; ++i) {
        if (GetFileAttributesA(all[i].path.c_str()) != INVALID_FILE_ATTRIBUTES) {
            out[count++] = all[i];
        }
    }
    return count;
}

bool EnsureDirectoryA(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    const DWORD attr = GetFileAttributesA(path.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES) {
        return (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    }
    return CreateDirectoryA(path.c_str(), NULL) != 0 ||
           GetLastError() == ERROR_ALREADY_EXISTS;
}

std::string BackupsRoot() {
    return g_logFolder.empty() ? std::string() : g_logFolder + "\\backups";
}

std::string ProfilesRoot() {
    return g_logFolder.empty() ? std::string() : g_logFolder + "\\profiles";
}

/* Creates a timestamped backup folder. Returns the number of files copied, or
   -1 on failure. `leaf` receives the folder name (e.g. config-20261227-...). */
int CreateConfigBackupImpl(const char* prefix, const char* suffix,
                           char* leaf, size_t leafSize) {
    if (leaf && leafSize) {
        leaf[0] = '\0';
    }
    const std::string root = BackupsRoot();
    if (root.empty() || !EnsureDirectoryA(root)) {
        return -1;
    }
    ConfigFileRef files[kConfigFileMax];
    const int fileCount = CollectExistingConfigFiles(files, kConfigFileMax);
    if (fileCount <= 0) {
        return -1;
    }
    SYSTEMTIME st;
    GetLocalTime(&st);
    char stamp[48];
    _snprintf_s(stamp, sizeof(stamp), _TRUNCATE, "%s%04u%02u%02u-%02u%02u%02u",
                prefix, (unsigned)st.wYear, (unsigned)st.wMonth,
                (unsigned)st.wDay, (unsigned)st.wHour, (unsigned)st.wMinute,
                (unsigned)st.wSecond);
    std::string name;
    std::string folder;
    bool created = false;
    for (int attempt = 0; attempt < 100 && !created; ++attempt) {
        char candidate[96];
        if (attempt == 0) {
            _snprintf_s(candidate, sizeof(candidate), _TRUNCATE, "%s%s", stamp,
                        suffix ? suffix : "");
        } else {
            _snprintf_s(candidate, sizeof(candidate), _TRUNCATE, "%s-%d%s",
                        stamp, attempt + 1, suffix ? suffix : "");
        }
        name = candidate;
        folder = root + "\\" + name;
        if (CreateDirectoryA(folder.c_str(), NULL)) {
            created = true;
            break;
        }
        if (GetLastError() != ERROR_ALREADY_EXISTS) {
            return -1;
        }
    }
    if (!created) {
        return -1;
    }
    int copied = 0;
    for (int i = 0; i < fileCount; ++i) {
        const std::string dst = folder + "\\" + files[i].name;
        if (!CopyFileA(files[i].path.c_str(), dst.c_str(), FALSE)) {
            Log(EE_LEVEL_WARN, "hudgui: backup: could not copy %s (error %lu)",
                files[i].name.c_str(), (unsigned long)GetLastError());
            return -1;
        }
        ++copied;
    }
    const std::string infoPath = folder + "\\backup-info.txt";
    FILE* info = NULL;
    if (fopen_s(&info, infoPath.c_str(), "wb") == 0 && info) {
        fprintf(info, "Enslaved Enhanced config backup\r\nversion=%s\r\nfiles=%d\r\n",
                EE_VERSION, copied);
        fclose(info);
    }
    if (leaf && leafSize) {
        _snprintf_s(leaf, leafSize, _TRUNCATE, "%s", name.c_str());
    }
    Log(EE_LEVEL_INFO, "hudgui: backed up %d config files to backups\\%s",
        copied, name.c_str());
    return copied;
}

bool FindLatestConfigBackup(std::string* outName) {
    const std::string root = BackupsRoot();
    if (root.empty()) {
        return false;
    }
    WIN32_FIND_DATAA fd;
    HANDLE find = FindFirstFileA((root + "\\config-*").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) {
        return false;
    }
    std::string best;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            continue;
        }
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) {
            continue;
        }
        if (best.empty() || _stricmp(fd.cFileName, best.c_str()) > 0) {
            best = fd.cFileName;
        }
    } while (FindNextFileA(find, &fd));
    FindClose(find);
    if (best.empty()) {
        return false;
    }
    if (outName) {
        *outName = best;
    }
    return true;
}

/* Copies files from a backups\<leaf> folder back into the live INI paths.
   Returns the number restored, or -1 when nothing could be restored. */
int RestoreConfigBackup(const std::string& leaf) {
    if (leaf.empty() || leaf.find("..") != std::string::npos ||
        leaf.find('\\') != std::string::npos ||
        leaf.find('/') != std::string::npos) {
        return -1;
    }
    const std::string folder = BackupsRoot() + "\\" + leaf;
    ConfigFileRef targets[kConfigFileMax];
    const int total = ListConfigTargets(targets, kConfigFileMax);
    int restored = 0;
    for (int i = 0; i < total; ++i) {
        const std::string src = folder + "\\" + targets[i].name;
        if (GetFileAttributesA(src.c_str()) == INVALID_FILE_ATTRIBUTES) {
            continue;
        }
        if (!CopyFileA(src.c_str(), targets[i].path.c_str(), FALSE)) {
            Log(EE_LEVEL_WARN, "hudgui: restore: could not write %s (error %lu)",
                targets[i].name.c_str(), (unsigned long)GetLastError());
            return restored > 0 ? restored : -1;
        }
        ++restored;
    }
    return restored > 0 ? restored : -1;
}

void ReloadAllConfigValues() {
    LoadHudValues();
    LoadDisplayValues();
    LoadFrameValues();
    LoadVisualValues();
    LoadInputValues();
    LoadPhotoValues();
}

/* ---- profiles ------------------------------------------------------------- */
struct ProfileEntry {
    std::string path;
    std::string fileName;
    std::string name;
    std::string description;
};

std::string TrimCopy(const std::string& text) {
    size_t first = 0;
    size_t last = text.size();
    while (first < last &&
           (text[first] == ' ' || text[first] == '\t' || text[first] == '\r' ||
            text[first] == '\n')) {
        ++first;
    }
    while (last > first &&
           (text[last - 1] == ' ' || text[last - 1] == '\t' ||
            text[last - 1] == '\r' || text[last - 1] == '\n')) {
        --last;
    }
    return text.substr(first, last - first);
}

bool ReadProfileMeta(const std::string& path, const std::string& fileName,
                     ProfileEntry* entry) {
    FILE* file = NULL;
    if (fopen_s(&file, path.c_str(), "rb") != 0 || !file) {
        return false;
    }
    entry->path = path;
    entry->fileName = fileName;
    entry->name = fileName;
    const size_t dot = entry->name.find_last_of('.');
    if (dot != std::string::npos) {
        entry->name = entry->name.substr(0, dot);
    }
    entry->description.clear();
    char buffer[512];
    bool inProfile = false;
    while (fgets(buffer, (int)sizeof(buffer), file)) {
        std::string line = TrimCopy(std::string(buffer));
        if (line.empty() || line[0] == ';' || line[0] == '#') {
            continue;
        }
        if (line[0] == '[') {
            const size_t close = line.find(']');
            if (close == std::string::npos) {
                inProfile = false;
            } else {
                const std::string section =
                    TrimCopy(line.substr(1, close - 1));
                inProfile = _stricmp(section.c_str(), "Profile") == 0;
            }
            continue;
        }
        if (!inProfile) {
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = TrimCopy(line.substr(0, eq));
        const std::string value = TrimCopy(line.substr(eq + 1));
        if (_stricmp(key.c_str(), "Name") == 0 && !value.empty()) {
            entry->name = value;
        } else if (_stricmp(key.c_str(), "Description") == 0) {
            entry->description = value;
        }
    }
    fclose(file);
    return true;
}

const char* const kBuiltInProfileOrder[] = {
    "16x9.ini", "16x10.ini", "21x9-2x1.ini", "steam-deck.ini"
};

int ListProfiles(ProfileEntry* out, int maxOut) {
    const std::string root = ProfilesRoot();
    if (root.empty() || maxOut <= 0) {
        return 0;
    }
    /* Collect the file names first so the built-ins keep a stable order. */
    std::string fileNames[32];
    int fileCount = 0;
    WIN32_FIND_DATAA fd;
    HANDLE find = FindFirstFileA((root + "\\*.ini").c_str(), &fd);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                fileCount < 32) {
                fileNames[fileCount++] = fd.cFileName;
            }
        } while (FindNextFileA(find, &fd));
        FindClose(find);
    }
    bool used[32] = { false };
    int count = 0;
    for (int order = 0;
         order < (int)(sizeof(kBuiltInProfileOrder) /
                       sizeof(kBuiltInProfileOrder[0])) &&
         count < maxOut;
         ++order) {
        for (int i = 0; i < fileCount; ++i) {
            if (!used[i] &&
                _stricmp(fileNames[i].c_str(), kBuiltInProfileOrder[order]) == 0) {
                used[i] = true;
                if (ReadProfileMeta(root + "\\" + fileNames[i], fileNames[i],
                                    &out[count])) {
                    ++count;
                }
            }
        }
    }
    /* Any extra profile files, alphabetically. */
    for (int i = 1; i < fileCount; ++i) {
        const std::string key = fileNames[i];
        int j = i - 1;
        while (j >= 0 && _stricmp(fileNames[j].c_str(), key.c_str()) > 0) {
            fileNames[j + 1] = fileNames[j];
            --j;
        }
        fileNames[j + 1] = key;
    }
    /* Sort again on the reordered array: used[] no longer matches, so simply
       skip names that were already picked as built-ins. */
    for (int i = 0; i < fileCount && count < maxOut; ++i) {
        bool builtIn = false;
        for (int order = 0;
             order < (int)(sizeof(kBuiltInProfileOrder) /
                           sizeof(kBuiltInProfileOrder[0]));
             ++order) {
            if (_stricmp(fileNames[i].c_str(), kBuiltInProfileOrder[order]) == 0) {
                builtIn = true;
                break;
            }
        }
        if (builtIn) {
            continue;
        }
        if (ReadProfileMeta(root + "\\" + fileNames[i], fileNames[i],
                            &out[count])) {
            ++count;
        }
    }
    return count;
}

/* Maps a profile section name to the plugin INI that owns it. */
bool MapProfileSection(const std::string& section, const char** iniName,
                       const char** iniSection) {
    static const struct {
        const char* section;
        const char* ini;
    } kMap[] = {
        { "Display",  "display.ini" },
        { "Visuals",  "visuals.ini" },
        { "HUD",      "hudscale.ini" },
        { "Cap",      "framecap.ini" },
        { "Softlock", "framecap.ini" },
        { "Panel",    "hudgui.ini" },
        { "Intro",    "introskip.ini" },
        { "Input",    "input.ini" },
        { "Photo",    "photo.ini" },
        { "Glyphs",   "glyphs.ini" },
    };
    for (int i = 0; i < (int)(sizeof(kMap) / sizeof(kMap[0])); ++i) {
        if (_stricmp(section.c_str(), kMap[i].section) == 0) {
            *iniName = kMap[i].ini;
            *iniSection = kMap[i].section;
            return true;
        }
    }
    return false;
}

/* Writes every key in a profile into the plugin INIs. Returns true when all
   recognised keys were written; `written` receives the count. */
bool ApplyProfileFile(const std::string& path, int* written) {
    if (written) {
        *written = 0;
    }
    FILE* file = NULL;
    if (fopen_s(&file, path.c_str(), "rb") != 0 || !file) {
        return false;
    }
    const char* targetIni = NULL;
    const char* targetSection = NULL;
    bool inProfileMeta = false;
    bool skipSection = false;
    bool ok = true;
    int count = 0;
    char buffer[512];
    while (fgets(buffer, (int)sizeof(buffer), file)) {
        std::string line = TrimCopy(std::string(buffer));
        if (line.empty() || line[0] == ';' || line[0] == '#') {
            continue;
        }
        if (line[0] == '[') {
            const size_t close = line.find(']');
            targetIni = NULL;
            targetSection = NULL;
            inProfileMeta = false;
            skipSection = true;
            if (close != std::string::npos) {
                const std::string section = TrimCopy(line.substr(1, close - 1));
                if (_stricmp(section.c_str(), "Profile") == 0) {
                    inProfileMeta = true;
                    skipSection = false;
                } else if (MapProfileSection(section, &targetIni,
                                             &targetSection)) {
                    skipSection = false;
                } else {
                    Log(EE_LEVEL_WARN, "hudgui: profile %s: unknown section [%s] "
                        "ignored", path.c_str(), section.c_str());
                }
            }
            continue;
        }
        if (inProfileMeta || skipSection || !targetIni || !targetSection) {
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = TrimCopy(line.substr(0, eq));
        const std::string value = TrimCopy(line.substr(eq + 1));
        if (key.empty()) {
            continue;
        }
        const std::string targetPath = g_logFolder + "\\plugins\\" + targetIni;
        if (!WriteIniValue(targetSection, key.c_str(), value.c_str(),
                           targetPath, targetIni)) {
            ok = false;
            continue;
        }
        ++count;
    }
    fclose(file);
    if (written) {
        *written = count;
    }
    return ok && count > 0;
}

/* ---- Panel page UI -------------------------------------------------------- */
char g_configStatus[256] = "";
bool g_configStatusOk = true;
/* Backup folder created by the last profile load this session; "Undo last
   profile load" restores it (with a fresh pre-restore safety copy). */
char g_lastProfileBackup[64] = "";

void SetConfigStatus(bool ok, const char* format, ...) {
    g_configStatusOk = ok;
    va_list args;
    va_start(args, format);
    _vsnprintf_s(g_configStatus, sizeof(g_configStatus), _TRUNCATE, format,
                 args);
    va_end(args);
}

/* Formats a translated status message: the logical translation is formatted
   first (so printf arguments keep their order) and Arabic is shaped to visual
   order afterwards. */
void SetConfigStatusTr(bool ok, const char* key, ...) {
    char logical[384];
    char shown[384];
    const char* format = TrRaw(key);
    va_list args;
    va_start(args, key);
    _vsnprintf_s(logical, sizeof(logical), _TRUNCATE, format, args);
    va_end(args);
    if (UiLanguageIsRtl(g_panelLanguage)) {
        ShapeArabicText(logical, shown, (int)sizeof(shown));
    } else {
        _snprintf_s(shown, sizeof(shown), _TRUNCATE, "%s", logical);
    }
    SetConfigStatus(ok, "%s", shown);
}

void DrawProfileSection() {
    const float s = g_uiScale;
    SectionHeader(Tr("Preset profiles"));
    ProfileEntry profiles[16];
    const int profileCount = ListProfiles(profiles, 16);
    if (profileCount == 0) {
        Hint(Tr("No profiles found in EnslavedEnhanced\\profiles."));
    } else {
        for (int i = 0; i < profileCount; ++i) {
            if (i % 2 != 0) {
                ImGui::SameLine(0.0f, 6.0f * s);
            }
            char label[128];
            _snprintf_s(label, sizeof(label), _TRUNCATE, "%s##profile%d",
                        profiles[i].name.c_str(), i);
            if (BlueButton(label)) {
                char leaf[64];
                const int backed = CreateConfigBackupImpl("config-", NULL, leaf,
                                                          sizeof(leaf));
                if (backed < 0) {
                    SetConfigStatus(false, "%s",
                                    Tr("Could not back up the settings. Check that EnslavedEnhanced is writable."));
                } else {
                    int keys = 0;
                    if (ApplyProfileFile(profiles[i].path, &keys)) {
                        ReloadAllConfigValues();
                        _snprintf_s(g_lastProfileBackup,
                                    sizeof(g_lastProfileBackup), _TRUNCATE,
                                    "%s", leaf);
                        SetConfigStatusTr(true, "Loaded profile %s (%d settings). Backup: backups\\%s",
                                          profiles[i].name.c_str(), keys, leaf);
                        Log(EE_LEVEL_INFO, "hudgui: loaded profile %s (%d keys, backup %s)",
                            profiles[i].name.c_str(), keys, leaf);
                    } else {
                        SetConfigStatusTr(false, "Could not apply profile %s. Check that the INI files are writable.",
                                          profiles[i].name.c_str());
                    }
                }
            }
        }
        if (profileCount % 2 != 0) {
            ImGui::NewLine();
        }
    }
    Hint(Tr("Loads the profile's settings; your current INI files are backed up first. Display changes apply on the next launch."));
    if (BlueButton(Tr("Undo last profile load"))) {
        if (!g_lastProfileBackup[0]) {
            SetConfigStatus(false, "%s", Tr("No profile load to undo."));
        } else {
            char safety[64];
            const int backed = CreateConfigBackupImpl("pre-restore-", NULL,
                                                      safety, sizeof(safety));
            if (backed < 0) {
                SetConfigStatus(false, "%s",
                                Tr("Could not back up the settings. Check that EnslavedEnhanced is writable."));
            } else {
                const int restored = RestoreConfigBackup(g_lastProfileBackup);
                if (restored < 0) {
                    SetConfigStatusTr(false, "Could not restore %s.",
                                      g_lastProfileBackup);
                } else {
                    ReloadAllConfigValues();
                    SetConfigStatusTr(true, "Restored %d files from %s. Restart the game to apply them.",
                                      restored, g_lastProfileBackup);
                    Log(EE_LEVEL_INFO, "hudgui: undid the last profile load "
                        "(%d config files restored from %s, safety backup %s)",
                        restored, g_lastProfileBackup, safety);
                    g_lastProfileBackup[0] = '\0';
                }
            }
        }
    }
    ImGui::SameLine(0.0f, 6.0f * s);
    if (BlueButton(Tr("Open profiles folder"))) {
        if (EnsureDirectoryA(ProfilesRoot())) {
            ShellExecuteA(NULL, "open", ProfilesRoot().c_str(), NULL, NULL,
                          SW_SHOWNORMAL);
        }
    }
}

void DrawBackupSection() {
    const float s = g_uiScale;
    SectionHeader(Tr("Settings backups"));
    if (BlueButton(Tr("Back up settings now"))) {
        char leaf[64];
        const int copied = CreateConfigBackupImpl("config-", NULL, leaf,
                                                  sizeof(leaf));
        if (copied < 0) {
            SetConfigStatus(false, "%s",
                            Tr("Could not back up the settings. Check that EnslavedEnhanced is writable."));
        } else {
            SetConfigStatusTr(true, "Backed up %d files to backups\\%s",
                              copied, leaf);
        }
    }
    ImGui::SameLine(0.0f, 6.0f * s);
    if (BlueButton(Tr("Restore latest backup"))) {
        std::string latest;
        if (!FindLatestConfigBackup(&latest)) {
            SetConfigStatus(false, "%s", Tr("No backup found yet."));
        } else {
            char safety[64];
            const int backed = CreateConfigBackupImpl("pre-restore-", NULL,
                                                      safety, sizeof(safety));
            if (backed < 0) {
                /* Never overwrite the live INIs without a safety copy. */
                SetConfigStatus(false, "%s",
                                Tr("Could not back up the settings. Check that EnslavedEnhanced is writable."));
            } else {
                const int restored = RestoreConfigBackup(latest);
                if (restored < 0) {
                    SetConfigStatusTr(false, "Could not restore %s.",
                                      latest.c_str());
                } else {
                    ReloadAllConfigValues();
                    SetConfigStatusTr(true, "Restored %d files from %s. Restart the game to apply them.",
                                      restored, latest.c_str());
                    Log(EE_LEVEL_INFO, "hudgui: restored %d config files from %s "
                        "(safety backup %s)", restored, latest.c_str(), safety);
                }
            }
        }
    }
    ImGui::SameLine(0.0f, 6.0f * s);
    if (BlueButton(Tr("Open backups folder"))) {
        if (EnsureDirectoryA(BackupsRoot())) {
            ShellExecuteA(NULL, "open", BackupsRoot().c_str(), NULL, NULL,
                          SW_SHOWNORMAL);
        }
    }
    Hint(Tr("Only the mod's own .ini files are backed up; game saves are never touched."));
    if (g_configStatus[0]) {
        if (g_configStatusOk) {
            Hint(g_configStatus);
        } else {
            Notice(g_configStatus, ImVec4(0.96f, 0.62f, 0.42f, 1.0f));
        }
    }
}
