/* ---------------------------------------------------------------------------
   Enslaved Enhanced - Arabic text shaping for the F10 panel
   ---------------------------------------------------------------------------
   Dear ImGui draws text left to right and has no Arabic shaping or bidi.
   Arabic panel translations are stored in logical order; ShapeArabicText()
   converts a UTF-8 string to visual order using Arabic Presentation Forms-B
   (plus the lam-alef ligatures in Forms-A). Every form used here exists in
   the Segoe UI fallback font that hudgui.cpp merges into the panel font.

   Logical Arabic context selects isolated / final / initial / medial forms;
   Latin words, numbers, percentages and punctuation stay in left-to-right
   runs, RTL runs are reversed and mirrored brackets are restored. Text with
   no Arabic letters is copied unchanged. The output is for display only:
   never pass shaped text as a printf format string (use TrFormat()).
   --------------------------------------------------------------------------- */
struct ArabicLetterForms {
    unsigned short base;
    unsigned short isolated;
    unsigned short finalForm;
    unsigned short initial;
    unsigned short medial;
};

static const ArabicLetterForms kArabicLetterForms[] = {
    { 0x0621, 0xFE80, 0x0000, 0x0000, 0x0000 },   /* hamza */
    { 0x0622, 0xFE81, 0xFE82, 0x0000, 0x0000 },   /* alef madda */
    { 0x0623, 0xFE83, 0xFE84, 0x0000, 0x0000 },   /* alef hamza above */
    { 0x0624, 0xFE85, 0xFE86, 0x0000, 0x0000 },   /* waw hamza */
    { 0x0625, 0xFE87, 0xFE88, 0x0000, 0x0000 },   /* alef hamza below */
    { 0x0626, 0xFE89, 0xFE8A, 0xFE8B, 0xFE8C },   /* yeh hamza */
    { 0x0627, 0xFE8D, 0xFE8E, 0x0000, 0x0000 },   /* alef */
    { 0x0628, 0xFE8F, 0xFE90, 0xFE91, 0xFE92 },   /* beh */
    { 0x0629, 0xFE93, 0xFE94, 0x0000, 0x0000 },   /* teh marbuta */
    { 0x062A, 0xFE95, 0xFE96, 0xFE97, 0xFE98 },   /* teh */
    { 0x062B, 0xFE99, 0xFE9A, 0xFE9B, 0xFE9C },   /* theh */
    { 0x062C, 0xFE9D, 0xFE9E, 0xFE9F, 0xFEA0 },   /* jeem */
    { 0x062D, 0xFEA1, 0xFEA2, 0xFEA3, 0xFEA4 },   /* hah */
    { 0x062E, 0xFEA5, 0xFEA6, 0xFEA7, 0xFEA8 },   /* khah */
    { 0x062F, 0xFEA9, 0xFEAA, 0x0000, 0x0000 },   /* dal */
    { 0x0630, 0xFEAB, 0xFEAC, 0x0000, 0x0000 },   /* thal */
    { 0x0631, 0xFEAD, 0xFEAE, 0x0000, 0x0000 },   /* reh */
    { 0x0632, 0xFEAF, 0xFEB0, 0x0000, 0x0000 },   /* zain */
    { 0x0633, 0xFEB1, 0xFEB2, 0xFEB3, 0xFEB4 },   /* seen */
    { 0x0634, 0xFEB5, 0xFEB6, 0xFEB7, 0xFEB8 },   /* sheen */
    { 0x0635, 0xFEB9, 0xFEBA, 0xFEBB, 0xFEBC },   /* sad */
    { 0x0636, 0xFEBD, 0xFEBE, 0xFEBF, 0xFEC0 },   /* dad */
    { 0x0637, 0xFEC1, 0xFEC2, 0xFEC3, 0xFEC4 },   /* tah */
    { 0x0638, 0xFEC5, 0xFEC6, 0xFEC7, 0xFEC8 },   /* zah */
    { 0x0639, 0xFEC9, 0xFECA, 0xFECB, 0xFECC },   /* ain */
    { 0x063A, 0xFECD, 0xFECE, 0xFECF, 0xFED0 },   /* ghain */
    { 0x0641, 0xFED1, 0xFED2, 0xFED3, 0xFED4 },   /* feh */
    { 0x0642, 0xFED5, 0xFED6, 0xFED7, 0xFED8 },   /* qaf */
    { 0x0643, 0xFED9, 0xFEDA, 0xFEDB, 0xFEDC },   /* kaf */
    { 0x0644, 0xFEDD, 0xFEDE, 0xFEDF, 0xFEE0 },   /* lam */
    { 0x0645, 0xFEE1, 0xFEE2, 0xFEE3, 0xFEE4 },   /* meem */
    { 0x0646, 0xFEE5, 0xFEE6, 0xFEE7, 0xFEE8 },   /* noon */
    { 0x0647, 0xFEE9, 0xFEEA, 0xFEEB, 0xFEEC },   /* heh */
    { 0x0648, 0xFEED, 0xFEEE, 0x0000, 0x0000 },   /* waw */
    { 0x0649, 0xFEEF, 0xFEF0, 0x0000, 0x0000 },   /* alef maksura */
    { 0x064A, 0xFEF1, 0xFEF2, 0xFEF3, 0xFEF4 },   /* yeh */
    { 0x0671, 0xFB50, 0xFB51, 0x0000, 0x0000 },   /* alef wasla */
};

#define EE_AR_MAX_CODEPOINTS 2048

static const ArabicLetterForms* FindArabicLetterForms(unsigned int cp) {
    const int count = (int)(sizeof(kArabicLetterForms) /
                            sizeof(kArabicLetterForms[0]));
    for (int i = 0; i < count; ++i) {
        if (kArabicLetterForms[i].base == cp) {
            return &kArabicLetterForms[i];
        }
    }
    return NULL;
}

static bool ArabicIsTransparent(unsigned int cp) {
    return (cp >= 0x064B && cp <= 0x065F) || cp == 0x0670 ||
           (cp >= 0x06D6 && cp <= 0x06ED) ||
           (cp >= 0x0610 && cp <= 0x061A);
}

static bool ArabicJoinsForward(unsigned int cp) {
    if (cp == 0x0640) {
        return true;   /* tatweel */
    }
    const ArabicLetterForms* f = FindArabicLetterForms(cp);
    return f && f->initial != 0;
}

static bool ArabicJoinsBackward(unsigned int cp) {
    if (cp == 0x0640) {
        return true;
    }
    const ArabicLetterForms* f = FindArabicLetterForms(cp);
    return f && f->finalForm != 0;
}

/* Lam + alef ligatures (isolated, final). */
static bool ArabicLamAlef(unsigned int alef, unsigned int* isolated,
                          unsigned int* finalForm) {
    switch (alef) {
    case 0x0622: *isolated = 0xFEF5; *finalForm = 0xFEF6; return true;
    case 0x0623: *isolated = 0xFEF7; *finalForm = 0xFEF8; return true;
    case 0x0625: *isolated = 0xFEF9; *finalForm = 0xFEFA; return true;
    case 0x0627: *isolated = 0xFEFB; *finalForm = 0xFEFC; return true;
    default: return false;
    }
}

/* UTF-8 helpers. Invalid bytes are passed through as U+FFFD-free raw bytes
   only on the copy path; decoded input must be valid UTF-8 (our tables are). */
static int ArabicDecodeUtf8(const char* s, unsigned int* out, int maxOut) {
    int n = 0;
    const unsigned char* p = (const unsigned char*)s;
    while (*p && n < maxOut) {
        unsigned int cp;
        if (*p < 0x80) {
            cp = *p++;
        } else if ((*p & 0xE0) == 0xC0 && p[1]) {
            cp = ((unsigned int)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
            p += 2;
        } else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) {
            cp = ((unsigned int)(p[0] & 0x0F) << 12) |
                 ((unsigned int)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
            p += 3;
        } else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
            cp = ((unsigned int)(p[0] & 0x07) << 18) |
                 ((unsigned int)(p[1] & 0x3F) << 12) |
                 ((unsigned int)(p[2] & 0x3F) << 6) | (p[3] & 0x3F);
            p += 4;
        } else {
            cp = *p++;
        }
        out[n++] = cp;
    }
    return (*p == 0) ? n : -1;
}

static int ArabicEncodeUtf8(unsigned int cp, char* out) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static bool ArabicContainsArabic(const char* s) {
    const unsigned char* p = (const unsigned char*)s;
    while (*p) {
        unsigned int cp = *p;
        if (*p >= 0x80) {
            if ((*p & 0xE0) == 0xC0 && p[1]) {
                cp = ((unsigned int)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
            } else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) {
                cp = ((unsigned int)(p[0] & 0x0F) << 12) |
                     ((unsigned int)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
            }
        }
        if ((cp >= 0x0600 && cp <= 0x06FF) || (cp >= 0x0750 && cp <= 0x077F) ||
            (cp >= 0x08A0 && cp <= 0x08FF) || (cp >= 0xFB50 && cp <= 0xFDFF) ||
            (cp >= 0xFE70 && cp <= 0xFEFF)) {
            return true;
        }
        if (*p < 0x80) {
            ++p;
        } else if ((*p & 0xE0) == 0xC0 && p[1]) {
            p += 2;
        } else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) {
            p += 3;
        } else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
            p += 4;
        } else {
            ++p;
        }
    }
    return false;
}

/* Resolved bidi class values. */
enum { kArabicClassR = 0, kArabicClassL = 1, kArabicClassN = 2 };

static int ArabicClassify(unsigned int cp) {
    if (cp == 0x0640) {
        return kArabicClassR;   /* tatweel */
    }
    if ((cp >= 0x0600 && cp <= 0x06FF) || (cp >= 0x0750 && cp <= 0x077F) ||
        (cp >= 0x08A0 && cp <= 0x08FF) || (cp >= 0xFB50 && cp <= 0xFDFF) ||
        (cp >= 0xFE70 && cp <= 0xFEFF)) {
        if ((cp >= 0x0660 && cp <= 0x0669) || (cp >= 0x06F0 && cp <= 0x06F9)) {
            return kArabicClassL;   /* arabic-indic digits stay LTR */
        }
        return kArabicClassR;
    }
    if (cp < 0x80) {
        if ((cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') ||
            (cp >= 'a' && cp <= 'z')) {
            return kArabicClassL;
        }
        return kArabicClassN;
    }
    if (cp == 0x00D7 || cp == 0x00F7 || cp == 0x00B0 || cp == 0x00B7 ||
        cp == 0x00AB || cp == 0x00BB) {
        return kArabicClassN;
    }
    if (cp >= 0x00C0 && !(cp >= 0x2000 && cp <= 0x206F)) {
        return kArabicClassL;   /* accented latin, cyrillic, greek */
    }
    return kArabicClassN;
}

static bool ArabicIsDigit(unsigned int cp) {
    return (cp >= '0' && cp <= '9') || (cp >= 0x0660 && cp <= 0x0669) ||
           (cp >= 0x06F0 && cp <= 0x06F9);
}

static unsigned int ArabicMirror(unsigned int cp) {
    switch (cp) {
    case '(': return ')';
    case ')': return '(';
    case '[': return ']';
    case ']': return '[';
    case '{': return '}';
    case '}': return '{';
    case '<': return '>';
    case '>': return '<';
    default: return cp;
    }
}

/* Converts logical-order Arabic UTF-8 to visual-order presentation forms.
   `dstSize` includes the terminating NUL. Returns dst. Non-Arabic input and
   anything that does not fit is copied unchanged (fail safe). */
static const char* ShapeArabicText(const char* src, char* dst, int dstSize) {
    if (!dst || dstSize <= 0) {
        return dst;
    }
    if (!src || !ArabicContainsArabic(src)) {
        if (src) {
            int i = 0;
            for (; src[i] && i < dstSize - 1; ++i) {
                dst[i] = src[i];
            }
            dst[i] = 0;
            return dst;
        }
        dst[0] = 0;
        return dst;
    }
    unsigned int cps[EE_AR_MAX_CODEPOINTS];
    unsigned int shaped[EE_AR_MAX_CODEPOINTS];
    int cls[EE_AR_MAX_CODEPOINTS];
    const int n = ArabicDecodeUtf8(src, cps, EE_AR_MAX_CODEPOINTS);
    if (n <= 0) {
        int i = 0;
        for (; src[i] && i < dstSize - 1; ++i) {
            dst[i] = src[i];
        }
        dst[i] = 0;
        return dst;
    }

    /* ---- contextual shaping (logical order) ---- */
    int sn = 0;
    for (int i = 0; i < n; ) {
        const unsigned int cp = cps[i];
        if (ArabicIsTransparent(cp) || cp == 0x0640) {
            shaped[sn++] = cp;
            ++i;
            continue;
        }
        int pi = i - 1;
        while (pi >= 0 && ArabicIsTransparent(cps[pi])) {
            --pi;
        }
        int ni = i + 1;
        while (ni < n && ArabicIsTransparent(cps[ni])) {
            ++ni;
        }
        if (cp == 0x0644 && ni < n) {
            unsigned int iso = 0, fin = 0;
            if (ArabicLamAlef(cps[ni], &iso, &fin)) {
                const bool prevJoins = pi >= 0 && ArabicJoinsForward(cps[pi]);
                shaped[sn++] = prevJoins ? fin : iso;
                i = ni + 1;
                continue;
            }
        }
        const ArabicLetterForms* f = FindArabicLetterForms(cp);
        if (f) {
            const bool joinPrev = pi >= 0 && ArabicJoinsForward(cps[pi]) &&
                                  ArabicJoinsBackward(cp);
            const bool joinNext = ni < n && ArabicJoinsBackward(cps[ni]) &&
                                  ArabicJoinsForward(cp);
            unsigned int form = f->isolated;
            if (joinPrev && joinNext && f->medial) {
                form = f->medial;
            } else if (joinPrev && f->finalForm) {
                form = f->finalForm;
            } else if (joinNext && f->initial) {
                form = f->initial;
            }
            shaped[sn++] = form;
            ++i;
            continue;
        }
        shaped[sn++] = cp;
        ++i;
    }

    /* ---- simplified bidi: classify, resolve, reverse runs ---- */
    for (int i = 0; i < sn; ++i) {
        cls[i] = (ArabicIsTransparent(shaped[i]) || shaped[i] == 0x0640)
                     ? kArabicClassN
                     : ArabicClassify(shaped[i]);
    }
    /* Separators between LTR tokens, and a percent sign next to a digit,
       stay inside the LTR run (e.g. "F10", "hudscale.ini", "100%"). */
    bool changed = true;
    while (changed) {
        changed = false;
        for (int i = 0; i < sn; ++i) {
            if (cls[i] != kArabicClassN) {
                continue;
            }
            const unsigned int cp = shaped[i];
            int j = i - 1;
            while (j >= 0 && cls[j] == kArabicClassN) {
                --j;
            }
            int k = i + 1;
            while (k < sn && cls[k] == kArabicClassN) {
                ++k;
            }
            const int left = j >= 0 ? cls[j] : -1;
            const int right = k < sn ? cls[k] : -1;
            const bool sep = cp == '.' || cp == '/' || cp == ':' ||
                             cp == '\\' || cp == '_' || cp == '-' ||
                             cp == '+' || cp == '#' || cp == '%' ||
                             cp == ',' || cp == '=' || cp == '&' ||
                             cp == '~' || cp == '^' || cp == '@' || cp == '|';
            if (sep && left == kArabicClassL && right == kArabicClassL) {
                cls[i] = kArabicClassL;
                changed = true;
                continue;
            }
            if (cp == '%' || cp == '-' || cp == '+') {
                const bool leftDigit = j == i - 1 && left == kArabicClassL &&
                                       ArabicIsDigit(shaped[j]);
                const bool rightDigit = k == i + 1 && right == kArabicClassL &&
                                        ArabicIsDigit(shaped[k]);
                if (leftDigit || rightDigit) {
                    cls[i] = kArabicClassL;
                    changed = true;
                    continue;
                }
            }
        }
    }
    /* Neutral runs: L only when both flanks are L; otherwise base RTL. */
    for (int i = 0; i < sn; ) {
        if (cls[i] != kArabicClassN) {
            ++i;
            continue;
        }
        int j = i;
        while (j < sn && cls[j] == kArabicClassN) {
            ++j;
        }
        int left = i - 1;
        while (left >= 0 && cls[left] == kArabicClassN) {
            --left;
        }
        int right = j;
        while (right < sn && cls[right] == kArabicClassN) {
            ++right;
        }
        const int lt = left >= 0 ? cls[left] : kArabicClassR;
        const int rt = right < sn ? cls[right] : kArabicClassR;
        const int resolved = (lt == kArabicClassL && rt == kArabicClassL)
                                 ? kArabicClassL : kArabicClassR;
        for (int k = i; k < j; ++k) {
            cls[k] = resolved;
        }
        i = j;
    }
    /* Runs in reverse order; RTL runs reversed internally with brackets
       mirrored; LTR runs keep their order. */
    unsigned int visual[EE_AR_MAX_CODEPOINTS];
    int vn = 0;
    int end = sn;
    while (end > 0) {
        const int type = cls[end - 1];
        int start = end - 1;
        while (start > 0 && cls[start - 1] == type) {
            --start;
        }
        if (type == kArabicClassR) {
            for (int k = end - 1; k >= start; --k) {
                visual[vn++] = ArabicMirror(shaped[k]);
            }
        } else {
            for (int k = start; k < end; ++k) {
                visual[vn++] = shaped[k];
            }
        }
        end = start;
    }
    int outLen = 0;
    for (int i = 0; i < vn; ++i) {
        if (outLen + 4 >= dstSize) {
            /* Does not fit: fail safe with the logical source. */
            int k = 0;
            for (; src[k] && k < dstSize - 1; ++k) {
                dst[k] = src[k];
            }
            dst[k] = 0;
            return dst;
        }
        outLen += ArabicEncodeUtf8(visual[i], dst + outLen);
    }
    dst[outLen] = 0;
    return dst;
}
