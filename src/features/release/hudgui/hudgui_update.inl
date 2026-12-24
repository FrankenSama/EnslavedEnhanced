/* Panel update checker. Included by hudgui.cpp inside the anonymous namespace,
   after the row and hint helpers it draws with. */

/* ---- GitHub release update check -------------------------------------------
   The button starts a short worker thread that asks the GitHub API for the
   repository's latest release, so the render thread never blocks on the
   network. Only `tag_name` is used; the link the panel opens is always the fixed
   releases page, never an address taken from the response.
   The check is panel-only and opt-in: closing the panel never starts it. */
const wchar_t* const kUpdateApiHost = L"api.github.com";
const wchar_t* const kUpdateApiPath =
    L"/repos/FrankenSama/EnslavedEnhanced/releases/latest";
const char* const kUpdateReleasesPage =
    "https://github.com/FrankenSama/EnslavedEnhanced/releases/latest";

enum UpdateCheckState {
    kUpdateIdle = 0,
    kUpdateChecking,
    kUpdateUpToDate,
    kUpdateAvailable,
    kUpdateFailed
};

SRWLOCK g_updateLock = SRWLOCK_INIT;
volatile LONG g_updateState = kUpdateIdle;
char g_updateTag[64] = "";
char g_updateError[192] = "";
LONG g_updateLastLogged = -1;

void SetUpdateResult(LONG state, const char* tag, const char* error) {
    AcquireSRWLockExclusive(&g_updateLock);
    _snprintf_s(g_updateTag, sizeof(g_updateTag), _TRUNCATE, "%s",
                tag ? tag : "");
    _snprintf_s(g_updateError, sizeof(g_updateError), _TRUNCATE, "%s",
                error ? error : "");
    InterlockedExchange(&g_updateState, state);
    ReleaseSRWLockExclusive(&g_updateLock);
}

void CopyUpdateState(LONG* state, char* tag, size_t tagSize, char* error,
                     size_t errorSize) {
    AcquireSRWLockShared(&g_updateLock);
    if (state) {
        *state = g_updateState;
    }
    if (tag && tagSize) {
        _snprintf_s(tag, tagSize, _TRUNCATE, "%s", g_updateTag);
    }
    if (error && errorSize) {
        _snprintf_s(error, errorSize, _TRUNCATE, "%s", g_updateError);
    }
    ReleaseSRWLockShared(&g_updateLock);
}

struct PanelVersion {
    int parts[3];
};

bool ParsePanelVersion(const char* text, PanelVersion* out) {
    if (!text || !out) {
        return false;
    }
    out->parts[0] = out->parts[1] = out->parts[2] = 0;
    const char* p = text;
    while (*p == ' ' || *p == '\t') {
        ++p;
    }
    if (*p == 'v' || *p == 'V') {
        ++p;
    }
    int count = 0;
    while (count < 3 && *p >= '0' && *p <= '9') {
        int value = 0;
        while (*p >= '0' && *p <= '9') {
            value = value * 10 + (*p - '0');
            if (value > 1000000) {
                return false;
            }
            ++p;
        }
        out->parts[count++] = value;
        if (*p != '.') {
            break;
        }
        ++p;
        if (*p < '0' || *p > '9') {
            return false;
        }
    }
    return count > 0;
}

int ComparePanelVersion(const PanelVersion& a, const PanelVersion& b) {
    for (int i = 0; i < 3; ++i) {
        if (a.parts[i] != b.parts[i]) {
            return a.parts[i] < b.parts[i] ? -1 : 1;
        }
    }
    return 0;
}

int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Reads one JSON string value for a top-level key. Escapes used by the GitHub
   API (quotes, slashes and \uXXXX) are decoded; anything else is kept. */
bool JsonGetString(const std::string& body, const char* key, std::string* out) {
    if (!key || !out) {
        return false;
    }
    const std::string needle = std::string("\"") + key + "\"";
    size_t pos = body.find(needle);
    if (pos == std::string::npos) {
        return false;
    }
    pos += needle.size();
    while (pos < body.size() &&
           (body[pos] == ' ' || body[pos] == '\t' || body[pos] == '\r' ||
            body[pos] == '\n')) {
        ++pos;
    }
    if (pos >= body.size() || body[pos] != ':') {
        return false;
    }
    ++pos;
    while (pos < body.size() &&
           (body[pos] == ' ' || body[pos] == '\t' || body[pos] == '\r' ||
            body[pos] == '\n')) {
        ++pos;
    }
    if (pos >= body.size() || body[pos] != '"') {
        return false;
    }
    ++pos;
    std::string result;
    while (pos < body.size()) {
        const char c = body[pos++];
        if (c == '"') {
            *out = result;
            return true;
        }
        if (c != '\\') {
            result.push_back(c);
            continue;
        }
        if (pos >= body.size()) {
            break;
        }
        const char esc = body[pos++];
        switch (esc) {
        case '"': result.push_back('"'); break;
        case '\\': result.push_back('\\'); break;
        case '/': result.push_back('/'); break;
        case 'b': result.push_back('\b'); break;
        case 'f': result.push_back('\f'); break;
        case 'n': result.push_back('\n'); break;
        case 'r': result.push_back('\r'); break;
        case 't': result.push_back('\t'); break;
        case 'u': {
            if (pos + 4 > body.size()) {
                return false;
            }
            unsigned code = 0;
            for (int i = 0; i < 4; ++i) {
                const int digit = HexDigit(body[pos + i]);
                if (digit < 0) {
                    return false;
                }
                code = (code << 4) | (unsigned)digit;
            }
            pos += 4;
            if (code < 0x80u) {
                result.push_back((char)code);
            } else if (code < 0x800u) {
                result.push_back((char)(0xC0u | (code >> 6)));
                result.push_back((char)(0x80u | (code & 0x3Fu)));
            } else {
                result.push_back((char)(0xE0u | (code >> 12)));
                result.push_back((char)(0x80u | ((code >> 6) & 0x3Fu)));
                result.push_back((char)(0x80u | (code & 0x3Fu)));
            }
            break;
        }
        default: result.push_back(esc); break;
        }
    }
    return false;
}

void TrimPanelText(std::string* text) {
    if (!text) {
        return;
    }
    size_t start = 0;
    while (start < text->size() &&
           ((*text)[start] == ' ' || (*text)[start] == '\t' ||
            (*text)[start] == '\r' || (*text)[start] == '\n')) {
        ++start;
    }
    size_t end = text->size();
    while (end > start &&
           ((*text)[end - 1] == ' ' || (*text)[end - 1] == '\t' ||
            (*text)[end - 1] == '\r' || (*text)[end - 1] == '\n')) {
        --end;
    }
    if (start > 0 || end < text->size()) {
        *text = text->substr(start, end - start);
    }
}

void FormatWinHttpError(char* out, size_t outSize, const char* prefix,
                        DWORD code) {
    _snprintf_s(out, outSize, _TRUNCATE, "%s %lu", prefix,
                (unsigned long)code);
}

DWORD WINAPI UpdateCheckThread(LPVOID) {
    char error[192] = "";
    DWORD winError = 0;
    HINTERNET session = NULL;
    HINTERNET connection = NULL;
    HINTERNET request = NULL;
    std::string body;
    for (;;) {
        session = WinHttpOpen(L"EnslavedEnhanced",
                              WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS,
                              0);
        if (!session) {
            winError = GetLastError();
            FormatWinHttpError(error, sizeof(error), "WinHTTP error", winError);
            break;
        }
        WinHttpSetTimeouts(session, 6000, 6000, 8000, 8000);
        connection = WinHttpConnect(session, kUpdateApiHost,
                                    INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (!connection) {
            winError = GetLastError();
            FormatWinHttpError(error, sizeof(error), "WinHTTP error", winError);
            break;
        }
        request = WinHttpOpenRequest(
            connection, L"GET", kUpdateApiPath, NULL, WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (!request) {
            winError = GetLastError();
            FormatWinHttpError(error, sizeof(error), "WinHTTP error", winError);
            break;
        }
        static const wchar_t kHeaders[] =
            L"Accept: application/vnd.github+json\r\n"
            L"User-Agent: EnslavedEnhanced\r\n"
            L"X-GitHub-Api-Version: 2022-11-28\r\n";
        if (!WinHttpSendRequest(request, kHeaders, (DWORD)-1L,
                                WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(request, NULL)) {
            winError = GetLastError();
            FormatWinHttpError(error, sizeof(error), "WinHTTP error", winError);
            break;
        }
        DWORD status = 0;
        DWORD statusSize = sizeof(status);
        if (!WinHttpQueryHeaders(
                request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                WINHTTP_NO_HEADER_INDEX)) {
            winError = GetLastError();
            FormatWinHttpError(error, sizeof(error), "WinHTTP error", winError);
            break;
        }
        if (status != 200) {
            _snprintf_s(error, sizeof(error), _TRUNCATE, "HTTP %lu",
                        (unsigned long)status);
            break;
        }
        char buffer[4096];
        for (;;) {
            DWORD read = 0;
            if (!WinHttpReadData(request, buffer, sizeof(buffer), &read)) {
                winError = GetLastError();
                FormatWinHttpError(error, sizeof(error), "WinHTTP error",
                                   winError);
                break;
            }
            if (read == 0) {
                break;
            }
            body.append(buffer, read);
            if (body.size() > 262144) {
                break;
            }
        }
        if (error[0]) {
            break;
        }
        std::string tag;
        if (!JsonGetString(body, "tag_name", &tag) || tag.empty()) {
            _snprintf_s(error, sizeof(error), _TRUNCATE,
                        "unexpected GitHub response");
            break;
        }
        TrimPanelText(&tag);
        PanelVersion latest;
        PanelVersion current;
        if (!ParsePanelVersion(tag.c_str(), &latest) ||
            !ParsePanelVersion(EE_VERSION, &current)) {
            _snprintf_s(error, sizeof(error), _TRUNCATE,
                        "unrecognized version tag");
            break;
        }
        SetUpdateResult(ComparePanelVersion(latest, current) > 0
                            ? kUpdateAvailable
                            : kUpdateUpToDate,
                        tag.c_str(), "");
        break;
    }
    if (request) WinHttpCloseHandle(request);
    if (connection) WinHttpCloseHandle(connection);
    if (session) WinHttpCloseHandle(session);
    if (error[0]) {
        SetUpdateResult(kUpdateFailed, "", error);
    }
    return 0;
}

void StartUpdateCheck() {
    AcquireSRWLockExclusive(&g_updateLock);
    if (g_updateState == kUpdateChecking) {
        ReleaseSRWLockExclusive(&g_updateLock);
        return;
    }
    g_updateTag[0] = 0;
    g_updateError[0] = 0;
    InterlockedExchange(&g_updateState, kUpdateChecking);
    ReleaseSRWLockExclusive(&g_updateLock);
    g_updateLastLogged = -1;
    Log(EE_LEVEL_INFO, "hudgui: update check: asking GitHub for the latest release");
    HANDLE thread = CreateThread(NULL, 0, UpdateCheckThread, NULL, 0, NULL);
    if (!thread) {
        SetUpdateResult(kUpdateFailed, "", "could not start the worker thread");
        return;
    }
    CloseHandle(thread);
}

void LogUpdateStateIfChanged(LONG state, const char* tag, const char* error) {
    if (state == kUpdateIdle || state == kUpdateChecking ||
        state == g_updateLastLogged) {
        return;
    }
    g_updateLastLogged = state;
    if (state == kUpdateUpToDate) {
        Log(EE_LEVEL_INFO, "hudgui: update check: GitHub latest %s, running %s -> no newer release",
            tag, EE_VERSION);
    } else if (state == kUpdateAvailable) {
        Log(EE_LEVEL_INFO, "hudgui: update check: update available %s (running %s) %s",
            tag, EE_VERSION, kUpdateReleasesPage);
    } else if (state == kUpdateFailed) {
        Log(EE_LEVEL_WARN, "hudgui: update check failed: %s", error);
    }
}

void DrawUpdateSection() {
    SectionHeader(Tr("Updates"));
    {
        char versionLine[160];
        _snprintf_s(versionLine, sizeof(versionLine), _TRUNCATE,
                    Tr("Installed version: %s"), EE_VERSION);
        Hint(versionLine);
        LONG updateState = kUpdateIdle;
        char updateTag[64] = "";
        char updateError[192] = "";
        CopyUpdateState(&updateState, updateTag, sizeof(updateTag), updateError,
                        sizeof(updateError));
        LogUpdateStateIfChanged(updateState, updateTag, updateError);
        const bool checking = updateState == kUpdateChecking;
        ImGui::BeginDisabled(checking);
        if (BlueButton(Tr("Check for updates"))) {
            StartUpdateCheck();
        }
        ImGui::EndDisabled();
        if (updateState == kUpdateChecking) {
            Notice(Tr("Checking for updates..."), kDimTextColor);
        } else if (updateState == kUpdateUpToDate) {
            char line[320];
            _snprintf_s(line, sizeof(line), _TRUNCATE,
                        Tr("No newer release found (latest on GitHub: %s)."),
                        updateTag);
            Notice(line, ImVec4(0.45f, 0.86f, 0.62f, 1.0f));
        } else if (updateState == kUpdateAvailable) {
            char line[320];
            _snprintf_s(line, sizeof(line), _TRUNCATE,
                        Tr("Update available: %s (you have v%s)."), updateTag,
                        EE_VERSION);
            Notice(line, ImVec4(0.96f, 0.82f, 0.35f, 1.0f));
            if (BlueButton(Tr("Open release page"))) {
                ShellExecuteA(NULL, "open", kUpdateReleasesPage, NULL, NULL,
                              SW_SHOWNORMAL);
            }
        } else if (updateState == kUpdateFailed) {
            char line[384];
            _snprintf_s(line, sizeof(line), _TRUNCATE,
                        Tr("Could not check for updates: %s"), updateError);
            Notice(line, ImVec4(0.96f, 0.52f, 0.45f, 1.0f));
        }
        Hint(Tr("Checks GitHub for a newer release. Requires an internet connection."));
    }
}
