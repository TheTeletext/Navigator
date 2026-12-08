/*
 * gemini_tofu.c - Trust On First Use for the Gemini tab. See gemini_tofu.h.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#include "gemini_tofu.h"
#include "suite_config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define STORE_NAME L"KNOWNHST.INI"

/* The built-in pins. gemini.teletext.ca, re-probed on the wire on
 * 2026-11-30 18:26 UTC (Phase 2 report s2): SPKI SHA-256 of its P-256 key,
 * and the NotAfter of the certificate that carried it. */
static const struct {
    const char *host; int port;
    const char *key;  const char *expires;
} g_seeds[] = {
    { "gemini.teletext.ca", 1965,
      "198eddd1d9dbdd4b4c3739c6cab569772ab19984f63282264630aab4c63dc690",
      "2126-10-07T23:03:34Z" },
};

static CRITICAL_SECTION g_cs;
static volatile LONG g_cs_init = 0;

static void lock(void)
{
    if (InterlockedCompareExchange(&g_cs_init, 1, 0) == 0) {
        InitializeCriticalSection(&g_cs);
        InterlockedExchange(&g_cs_init, 2);
    }
    while (g_cs_init != 2) Sleep(0);
    EnterCriticalSection(&g_cs);
}
static void unlock(void) { LeaveCriticalSection(&g_cs); }

wchar_t *gemini_tofu_store_path(wchar_t *out, size_t cap)
{
    wchar_t ini[MAX_PATH], *slash;
    if (!out || cap == 0) return out;
    out[0] = 0;
    suite_config_file_w(ini, MAX_PATH);
    if (!ini[0]) return out;
    slash = wcsrchr(ini, L'\\');
    if (slash) slash[1] = 0; else ini[0] = 0;
    _snwprintf(out, cap - 1, L"%s%s", ini, STORE_NAME);
    out[cap - 1] = 0;
    return out;
}

/* Create the store with a UTF-16 byte-order mark so the profile API keeps
 * any host name intact (as NAVIGATR.INI is created). */
static int ensure_store(const wchar_t *path)
{
    wchar_t dir[MAX_PATH], *slash;
    HANDLE h;
    if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) return 1;
    lstrcpynW(dir, path, MAX_PATH);
    slash = wcsrchr(dir, L'\\');
    if (slash) { *slash = 0; suite_config_ensure_dir_w(dir); }
    h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
    {
        static const unsigned char bom[2] = { 0xFF, 0xFE };
        DWORD wr = 0;
        WriteFile(h, bom, 2, &wr, NULL);
    }
    CloseHandle(h);
    return 1;
}

static void section_name(const char *host, int port, wchar_t *out, size_t cap)
{
    wchar_t wh[256];
    char lower[256];
    int i;
    for (i = 0; host[i] && i < 255; i++) lower[i] = (char)((host[i] >= 'A' && host[i] <= 'Z') ? host[i] + 32 : host[i]);
    lower[i] = 0;
    MultiByteToWideChar(CP_UTF8, 0, lower, -1, wh, 256);
    wh[255] = 0;
    _snwprintf(out, cap - 1, L"%s:%d", wh, port);
    out[cap - 1] = 0;
}

static void get_val(const wchar_t *path, const wchar_t *sec, const wchar_t *key, char *out, size_t cap)
{
    wchar_t w[128];
    GetPrivateProfileStringW(sec, key, L"", w, 128, path);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL);
    out[cap - 1] = 0;
}

static void put_val(const wchar_t *path, const wchar_t *sec, const wchar_t *key, const char *val)
{
    wchar_t w[128];
    MultiByteToWideChar(CP_UTF8, 0, val, -1, w, 128);
    w[127] = 0;
    WritePrivateProfileStringW(sec, key, w, path);
}

static int seed_index(const char *host, int port)
{
    int i;
    for (i = 0; i < (int)(sizeof g_seeds / sizeof g_seeds[0]); i++)
        if (port == g_seeds[i].port && lstrcmpiA(host, g_seeds[i].host) == 0) return i;
    return -1;
}

/* "2126-10-07T23:03:34Z" later than now? (ISO strings of one shape compare
 * as text.) An empty or malformed date counts as expired. */
static int iso_in_future(const char *iso)
{
    SYSTEMTIME st;
    char now[32];
    if (!iso || strlen(iso) != 20) return 0;
    GetSystemTime(&st);
    _snprintf(now, sizeof now, "%04u-%02u-%02uT%02u:%02u:%02uZ",
              st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    now[sizeof now - 1] = 0;
    return strcmp(iso, now) > 0;
}

static void now_iso(char *out, size_t cap)
{
    SYSTEMTIME st;
    GetSystemTime(&st);
    _snprintf(out, cap - 1, "%04u-%02u-%02uT%02u:%02u:%02uZ",
              st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    out[cap - 1] = 0;
}

/* The pin for host:port: the stored one first (the store is only ever
 * written for a seeded host by a re-pin after the seed expired), else the
 * seed. 1 found. */
static int find_pin(const wchar_t *path, const char *host, int port,
                    char *key, char *expires, char *since)
{
    wchar_t sec[300];
    int s;
    section_name(host, port, sec, 300);
    key[0] = expires[0] = since[0] = 0;
    if (path[0]) {
        get_val(path, sec, L"Key", key, 65);
        if (key[0]) {
            get_val(path, sec, L"Expires", expires, 32);
            get_val(path, sec, L"FirstSeen", since, 32);
            return 1;
        }
    }
    s = seed_index(host, port);
    if (s >= 0) {
        lstrcpynA(key, g_seeds[s].key, 65);
        lstrcpynA(expires, g_seeds[s].expires, 32);
        lstrcpynA(since, "built in", 32);
        return 2;
    }
    return 0;
}

static void write_pin(const wchar_t *path, const char *host, int port,
                      const char *key, const char *expires, const char *since)
{
    wchar_t sec[300];
    if (!path[0] || !ensure_store(path)) return;
    section_name(host, port, sec, 300);
    put_val(path, sec, L"Key", key);
    put_val(path, sec, L"Expires", expires);
    put_val(path, sec, L"FirstSeen", since);
}

int gemini_tofu_lookup(const char *host, int port, gemini_tofu_info *info)
{
    wchar_t path[MAX_PATH];
    char key[65], exp[32], since[32];
    int r;
    gemini_tofu_store_path(path, MAX_PATH);
    lock();
    r = find_pin(path, host, port, key, exp, since);
    unlock();
    if (info) {
        ZeroMemory(info, sizeof *info);
        if (r) {
            info->outcome = (r == 2) ? TOFU_SEED : TOFU_KNOWN;
            lstrcpynA(info->pinned_key_hex, key, sizeof info->pinned_key_hex);
            lstrcpynA(info->pinned_expires, exp, sizeof info->pinned_expires);
            lstrcpynA(info->pinned_since, since, sizeof info->pinned_since);
        }
    }
    return r ? 1 : 0;
}

int gemini_tofu_forget(const char *host, int port)
{
    wchar_t path[MAX_PATH], sec[300];
    char key[65];
    gemini_tofu_store_path(path, MAX_PATH);
    if (!path[0]) return 0;
    section_name(host, port, sec, 300);
    lock();
    get_val(path, sec, L"Key", key, 65);
    if (key[0]) WritePrivateProfileStringW(sec, NULL, NULL, path);
    unlock();
    return key[0] != 0;
}

int gemini_tofu_enum(gemini_tofu_entry *out, int max)
{
    wchar_t path[MAX_PATH], *names, *p;
    int n = 0, i;
    DWORD got;
    for (i = 0; i < (int)(sizeof g_seeds / sizeof g_seeds[0]) && n < max; i++, n++) {
        memset(&out[n], 0, sizeof out[n]);
        lstrcpynA(out[n].host, g_seeds[i].host, sizeof out[n].host);
        out[n].port = g_seeds[i].port;
        lstrcpynA(out[n].key_hex, g_seeds[i].key, sizeof out[n].key_hex);
        lstrcpynA(out[n].expires, g_seeds[i].expires, sizeof out[n].expires);
        lstrcpynA(out[n].since, "built in", sizeof out[n].since);
        out[n].built_in = 1;
    }
    gemini_tofu_store_path(path, MAX_PATH);
    if (!path[0] || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return n;
    names = (wchar_t *)malloc(65536 * sizeof(wchar_t));
    if (!names) return n;
    lock();
    got = GetPrivateProfileSectionNamesW(names, 65536, path);
    for (p = names; got && *p && n < max; p += wcslen(p) + 1) {
        char sec[300], key[65];
        char *colon;
        WideCharToMultiByte(CP_UTF8, 0, p, -1, sec, sizeof sec, NULL, NULL);
        sec[sizeof sec - 1] = 0;
        colon = strrchr(sec, ':');
        if (!colon) continue;
        get_val(path, p, L"Key", key, sizeof key);
        if (!key[0]) continue;
        memset(&out[n], 0, sizeof out[n]);
        *colon = 0;
        lstrcpynA(out[n].host, sec, sizeof out[n].host);
        out[n].port = atoi(colon + 1);
        lstrcpynA(out[n].key_hex, key, sizeof out[n].key_hex);
        get_val(path, p, L"Expires", out[n].expires, sizeof out[n].expires);
        get_val(path, p, L"FirstSeen", out[n].since, sizeof out[n].since);
        n++;
    }
    unlock();
    free(names);
    return n;
}

static void say(char *why, size_t cap, const char *fmt, const char *host)
{
    if (why && cap) { _snprintf(why, cap - 1, fmt, host); why[cap - 1] = 0; }
}

suite_tls_verdict gemini_tofu_policy(const suite_tls_peer *p, void *ctx,
                                     char *why, size_t cap)
{
    gemini_tofu_info local, *info = ctx ? (gemini_tofu_info *)ctx : &local;
    wchar_t path[MAX_PATH];
    char key[65], exp[32], since[32], presented_exp[32], now[32];
    int found;

    ZeroMemory(info, sizeof *info);
    suite_tls_hex(p->spki_sha256, 32, info->key_hex, sizeof info->key_hex);

    if (!p->name_ok) {
        info->outcome = TOFU_REFUSE_NAME;
        say(why, cap, "The certificate presented by %s is not valid for this site.", p->host);
        return SUITE_TLS_REJECT;
    }
    if (p->time_status == SUITE_TLS_TIME_EXPIRED) {
        info->outcome = TOFU_REFUSE_EXPIRED;
        say(why, cap, "The certificate presented by %s has expired.", p->host);
        return SUITE_TLS_REJECT;
    }
    if (p->time_status == SUITE_TLS_TIME_NOT_YET) {
        info->outcome = TOFU_REFUSE_NOTYET;
        say(why, cap, "The certificate presented by %s is not yet valid.", p->host);
        return SUITE_TLS_REJECT;
    }

    suite_tls_filetime_iso(&p->not_after, presented_exp, sizeof presented_exp);
    gemini_tofu_store_path(path, MAX_PATH);
    lock();
    found = find_pin(path, p->host, p->port, key, exp, since);
    if (found) {
        lstrcpynA(info->pinned_key_hex, key, sizeof info->pinned_key_hex);
        lstrcpynA(info->pinned_expires, exp, sizeof info->pinned_expires);
        lstrcpynA(info->pinned_since, since, sizeof info->pinned_since);
    }
    if (!found) {
        now_iso(now, sizeof now);
        write_pin(path, p->host, p->port, info->key_hex, presented_exp, now);
        info->outcome = TOFU_FIRST;
        lstrcpynA(info->pinned_key_hex, info->key_hex, sizeof info->pinned_key_hex);
        lstrcpynA(info->pinned_expires, presented_exp, sizeof info->pinned_expires);
        lstrcpynA(info->pinned_since, now, sizeof info->pinned_since);
        unlock();
        return SUITE_TLS_ACCEPT;
    }
    if (lstrcmpiA(key, info->key_hex) == 0) {
        info->outcome = (found == 2) ? TOFU_SEED : TOFU_KNOWN;
        /* The same key on a re-issued certificate: keep the later date. */
        if (found == 1 && strcmp(presented_exp, exp) > 0) {
            write_pin(path, p->host, p->port, key, presented_exp, since);
            lstrcpynA(info->pinned_expires, presented_exp, sizeof info->pinned_expires);
        }
        unlock();
        return SUITE_TLS_ACCEPT;
    }
    if (iso_in_future(exp)) {
        info->outcome = TOFU_REFUSE_CHANGED;
        unlock();
        say(why, cap, "The site %s presented a different certificate from the one Teletext Navigator recorded.", p->host);
        return SUITE_TLS_REJECT;
    }
    /* The pinned certificate has run out: the new key is accepted and pinned. */
    now_iso(now, sizeof now);
    write_pin(path, p->host, p->port, info->key_hex, presented_exp, now);
    info->outcome = TOFU_REPINNED;
    lstrcpynA(info->pinned_key_hex, info->key_hex, sizeof info->pinned_key_hex);
    lstrcpynA(info->pinned_since, now, sizeof info->pinned_since);
    lstrcpynA(info->pinned_expires, presented_exp, sizeof info->pinned_expires);
    unlock();
    return SUITE_TLS_ACCEPT;
}
