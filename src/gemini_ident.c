/*
 * gemini_ident.c - Gemini identities. See gemini_ident.h.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 */
#include "gemini_ident.h"
#include "suite_config.h"

#include <ncrypt.h>
#include <objbase.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define STORE_NAME L"GEMIDENT.INI"

static CRITICAL_SECTION g_cs;
static volatile LONG g_cs_init = 0;
static void lock(void)
{
    if (InterlockedCompareExchange(&g_cs_init, 1, 0) == 0) { InitializeCriticalSection(&g_cs); InterlockedExchange(&g_cs_init, 2); }
    while (g_cs_init != 2) Sleep(0);
    EnterCriticalSection(&g_cs);
}
static void unlock(void) { LeaveCriticalSection(&g_cs); }

static void set_err(char *err, size_t cap, const char *s) { if (err && cap) { lstrcpynA(err, s, (int)cap); } }

wchar_t *gemini_ident_store_path(wchar_t *out, size_t cap)
{
    wchar_t ini[MAX_PATH], *slash;
    if (!out || !cap) return out;
    out[0] = 0;
    suite_config_file_w(ini, MAX_PATH);
    if (!ini[0]) return out;
    slash = wcsrchr(ini, L'\\');
    if (slash) slash[1] = 0; else ini[0] = 0;
    _snwprintf(out, cap - 1, L"%s%s", ini, STORE_NAME);
    out[cap - 1] = 0;
    return out;
}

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
    { static const unsigned char bom[2] = { 0xFF, 0xFE }; DWORD wr = 0; WriteFile(h, bom, 2, &wr, NULL); }
    CloseHandle(h);
    return 1;
}

static void get_a(const wchar_t *path, const wchar_t *sec, const wchar_t *key, char *out, size_t cap)
{
    wchar_t w[4096];
    GetPrivateProfileStringW(sec, key, L"", w, 4096, path);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL);
    out[cap - 1] = 0;
}
static void put_a(const wchar_t *path, const wchar_t *sec, const wchar_t *key, const char *val)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, val, -1, NULL, 0);
    wchar_t *w = (wchar_t *)malloc((n + 1) * sizeof(wchar_t));
    if (!w) return;
    MultiByteToWideChar(CP_UTF8, 0, val, -1, w, n);
    WritePrivateProfileStringW(sec, key, w, path);
    free(w);
}
static void widen(const char *s, wchar_t *w, int cap) { MultiByteToWideChar(CP_UTF8, 0, s, -1, w, cap); w[cap - 1] = 0; }

static void new_guid(char *out, size_t cap)
{
    GUID g;
    CoCreateGuid(&g);
    _snprintf(out, cap - 1, "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
              (unsigned long)g.Data1, g.Data2, g.Data3, g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
              g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    out[cap - 1] = 0;
}

static void store_id(const wchar_t *path, char *out, size_t cap)
{
    get_a(path, L"Store", L"Id", out, cap);
    if (!out[0]) {
        new_guid(out, cap);
        ensure_store(path);
        put_a(path, L"Store", L"Id", out);
    }
}

static void iso_now_plus(int years, char *out, size_t cap, SYSTEMTIME *st_out)
{
    SYSTEMTIME st;
    GetSystemTime(&st);
    st.wYear = (WORD)(st.wYear + years);
    if (st.wMonth == 2 && st.wDay == 29) st.wDay = 28;
    if (st_out) *st_out = st;
    _snprintf(out, cap - 1, "%04u-%02u-%02uT%02u:%02u:%02uZ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    out[cap - 1] = 0;
}

static void sec_of(const char *id, wchar_t *sec, int cap)
{
    wchar_t w[64];
    widen(id, w, 64);
    _snwprintf(sec, cap - 1, L"Identity:%s", w);
    sec[cap - 1] = 0;
}

static int read_ident(const wchar_t *path, const char *id, gemini_identity *o)
{
    wchar_t sec[80];
    memset(o, 0, sizeof *o);
    sec_of(id, sec, 80);
    get_a(path, sec, L"Name", o->name, sizeof o->name);
    get_a(path, sec, L"Container", o->container, sizeof o->container);
    if (!o->container[0]) return 0;
    lstrcpynA(o->id, id, sizeof o->id);
    get_a(path, sec, L"Created", o->created, sizeof o->created);
    get_a(path, sec, L"Expires", o->expires, sizeof o->expires);
    get_a(path, sec, L"Fingerprint", o->fingerprint, sizeof o->fingerprint);
    return 1;
}

int gemini_ident_create(const char *name, int years, gemini_identity *out, char *err, size_t cap)
{
    wchar_t path[MAX_PATH], wname[GEMINI_IDENT_NAME_MAX + 1], wcont[200], sec[80];
    char sid[40], iid[40], cont[200], created[32], expires[32];
    NCRYPT_PROV_HANDLE prov = 0;
    NCRYPT_KEY_HANDLE key = 0;
    DWORD exp_policy = 0, n, enc_len = 0, b64len = 0;
    SECURITY_STATUS ss;
    CERT_RDN_ATTR attr;
    CERT_RDN rdn;
    CERT_NAME_INFO ni;
    BYTE *enc = NULL;
    CERT_NAME_BLOB subject;
    CRYPT_KEY_PROV_INFO kpi;
    CRYPT_ALGORITHM_IDENTIFIER alg;
    SYSTEMTIME st_from, st_to;
    PCCERT_CONTEXT c = NULL;
    char *b64 = NULL;
    BYTE h[32];
    DWORD hl = 32;
    int ok = 0, wn;

    if (years != 1 && years != 10) years = 5;
    wn = MultiByteToWideChar(CP_UTF8, 0, name ? name : "", -1, NULL, 0) - 1;
    {   /* trim, and the X.520 limit */
        wchar_t tmp[512];
        int a = 0, b;
        MultiByteToWideChar(CP_UTF8, 0, name ? name : "", -1, tmp, 512);
        tmp[511] = 0;
        while (tmp[a] == L' ') a++;
        b = (int)wcslen(tmp);
        while (b > a && tmp[b - 1] == L' ') b--;
        if (b - a <= 0) { set_err(err, cap, "Type a name for the identity."); return 0; }
        if (b - a > GEMINI_IDENT_NAME_MAX) { set_err(err, cap, "The name can have at most 64 characters."); return 0; }
        memcpy(wname, tmp + a, (b - a) * sizeof(wchar_t));
        wname[b - a] = 0;
        (void)wn;
    }
    gemini_ident_store_path(path, MAX_PATH);
    if (!path[0] || !ensure_store(path)) { set_err(err, cap, "The identity store could not be opened."); return 0; }

    lock();
    store_id(path, sid, sizeof sid);
    new_guid(iid, sizeof iid);
    _snprintf(cont, sizeof cont - 1, "TeletextNavigator-Gemini-%s-%s", sid, iid);
    cont[sizeof cont - 1] = 0;
    widen(cont, wcont, 200);

    /* the key: ECDSA P-256, persisted, NOT exportable */
    if (NCryptOpenStorageProvider(&prov, MS_KEY_STORAGE_PROVIDER, 0) != ERROR_SUCCESS) { set_err(err, cap, "The Windows key store could not be opened."); goto done; }
    ss = NCryptCreatePersistedKey(prov, &key, NCRYPT_ECDSA_P256_ALGORITHM, wcont, 0, 0);
    if (ss != ERROR_SUCCESS) { set_err(err, cap, "The key could not be created."); goto done; }
    NCryptSetProperty(key, NCRYPT_EXPORT_POLICY_PROPERTY, (PBYTE)&exp_policy, sizeof exp_policy, NCRYPT_PERSIST_FLAG);
    if (NCryptFinalizeKey(key, 0) != ERROR_SUCCESS) { set_err(err, cap, "The key could not be created."); NCryptDeleteKey(key, 0); key = 0; goto done; }

    /* the subject: CN = the name, a UTF-8 string (no quoting rules apply) */
    attr.pszObjId = (LPSTR)szOID_COMMON_NAME;
    attr.dwValueType = CERT_RDN_UTF8_STRING;
    attr.Value.cbData = (DWORD)(wcslen(wname) * sizeof(wchar_t));
    attr.Value.pbData = (BYTE *)wname;
    rdn.cRDNAttr = 1; rdn.rgRDNAttr = &attr;
    ni.cRDN = 1; ni.rgRDN = &rdn;
    if (!CryptEncodeObjectEx(X509_ASN_ENCODING, X509_UNICODE_NAME, &ni, CRYPT_ENCODE_ALLOC_FLAG, NULL, &enc, &enc_len)) {
        set_err(err, cap, "The certificate could not be made."); NCryptDeleteKey(key, 0); key = 0; goto done;
    }
    subject.cbData = enc_len; subject.pbData = enc;
    memset(&kpi, 0, sizeof kpi);
    kpi.pwszContainerName = wcont;
    kpi.pwszProvName = (LPWSTR)MS_KEY_STORAGE_PROVIDER;
    memset(&alg, 0, sizeof alg);
    alg.pszObjId = (LPSTR)szOID_ECDSA_SHA256;
    iso_now_plus(0, created, sizeof created, &st_from);
    iso_now_plus(years, expires, sizeof expires, &st_to);
    c = CertCreateSelfSignCertificate(key, &subject, 0, &kpi, &alg, &st_from, &st_to, NULL);
    LocalFree(enc);
    if (!c) { set_err(err, cap, "The certificate could not be made."); NCryptDeleteKey(key, 0); key = 0; goto done; }

    /* the store entry */
    CryptBinaryToStringA(c->pbCertEncoded, c->cbCertEncoded, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, NULL, &b64len);
    b64 = (char *)malloc(b64len + 1);
    if (!b64 || !CryptBinaryToStringA(c->pbCertEncoded, c->cbCertEncoded, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, b64, &b64len)) {
        set_err(err, cap, "The identity could not be saved."); NCryptDeleteKey(key, 0); key = 0; goto done;
    }
    CryptHashCertificate2(L"SHA256", 0, NULL, c->pbCertEncoded, c->cbCertEncoded, h, &hl);
    {
        char hex[65], u8name[GEMINI_IDENT_NAME_MAX * 4 + 1];
        int i;
        for (i = 0; i < 32; i++) _snprintf(hex + 2 * i, 3, "%02x", h[i]);
        hex[64] = 0;
        WideCharToMultiByte(CP_UTF8, 0, wname, -1, u8name, sizeof u8name, NULL, NULL);
        sec_of(iid, sec, 80);
        put_a(path, sec, L"Name", u8name);
        put_a(path, sec, L"Created", created);
        put_a(path, sec, L"Expires", expires);
        put_a(path, sec, L"Fingerprint", hex);
        put_a(path, sec, L"Certificate", b64);
        put_a(path, sec, L"Container", cont);
        n = 0; (void)n;
        if (out) read_ident(path, iid, out);
    }
    NCryptFreeObject(key); key = 0;
    ok = 1;
done:
    if (c) CertFreeCertificateContext(c);
    free(b64);
    if (key) NCryptFreeObject(key);
    if (prov) NCryptFreeObject(prov);
    unlock();
    return ok;
}

/* The identity ids in this store, in file order. */
static int ident_ids(const wchar_t *path, char ids[][40], int max)
{
    wchar_t *names = (wchar_t *)malloc(65536 * sizeof(wchar_t)), *p;
    int n = 0;
    if (!names) return 0;
    if (GetPrivateProfileSectionNamesW(names, 65536, path)) {
        for (p = names; *p && n < max; p += wcslen(p) + 1) {
            if (!wcsncmp(p, L"Identity:", 9)) {
                WideCharToMultiByte(CP_UTF8, 0, p + 9, -1, ids[n], 40, NULL, NULL);
                ids[n][39] = 0;
                n++;
            }
        }
    }
    free(names);
    return n;
}

int gemini_ident_list(gemini_identity *out, int max)
{
    wchar_t path[MAX_PATH];
    char ids[64][40];
    int n, i, k = 0;
    gemini_ident_store_path(path, MAX_PATH);
    if (!path[0] || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return 0;
    lock();
    n = ident_ids(path, ids, 64);
    for (i = 0; i < n && k < max; i++) if (read_ident(path, ids[i], &out[k])) k++;
    unlock();
    return k;
}

int gemini_ident_get(const char *id, gemini_identity *out)
{
    wchar_t path[MAX_PATH];
    int r;
    gemini_ident_store_path(path, MAX_PATH);
    if (!path[0] || !id || !id[0]) return 0;
    lock();
    r = read_ident(path, id, out);
    unlock();
    return r;
}

/* Remove every [Use] line whose value is id (or every line, id NULL). */
static void remove_uses(const wchar_t *path, const char *id)
{
    wchar_t *buf = (wchar_t *)malloc(65536 * sizeof(wchar_t)), *p;
    if (!buf) return;
    if (GetPrivateProfileSectionW(L"Use", buf, 65536, path)) {
        for (p = buf; *p; p += wcslen(p) + 1) {
            wchar_t *eq = wcschr(p, L'=');
            char v[64];
            if (!eq) continue;
            *eq = 0;
            WideCharToMultiByte(CP_UTF8, 0, eq + 1, -1, v, sizeof v, NULL, NULL);
            v[63] = 0;
            if (!id || !lstrcmpiA(v, id)) WritePrivateProfileStringW(L"Use", p, NULL, path);
            *eq = L'=';
        }
    }
    free(buf);
}

static int delete_locked(const wchar_t *path, const char *id)
{
    gemini_identity g;
    wchar_t sec[80], wcont[200];
    NCRYPT_PROV_HANDLE prov = 0;
    NCRYPT_KEY_HANDLE key = 0;
    if (!read_ident(path, id, &g)) return 0;
    widen(g.container, wcont, 200);
    if (NCryptOpenStorageProvider(&prov, MS_KEY_STORAGE_PROVIDER, 0) == ERROR_SUCCESS) {
        if (NCryptOpenKey(prov, &key, wcont, 0, 0) == ERROR_SUCCESS && key) NCryptDeleteKey(key, 0);
        NCryptFreeObject(prov);
    }
    sec_of(id, sec, 80);
    WritePrivateProfileStringW(sec, NULL, NULL, path);
    remove_uses(path, id);
    return 1;
}

int gemini_ident_delete(const char *id)
{
    wchar_t path[MAX_PATH];
    int r;
    gemini_ident_store_path(path, MAX_PATH);
    if (!path[0] || !id) return 0;
    lock();
    r = delete_locked(path, id);
    unlock();
    return r;
}

int gemini_ident_delete_all(void)
{
    wchar_t path[MAX_PATH];
    char ids[64][40];
    int n, i, k = 0;
    gemini_ident_store_path(path, MAX_PATH);
    if (!path[0] || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return 0;
    lock();
    n = ident_ids(path, ids, 64);
    for (i = 0; i < n; i++) k += delete_locked(path, ids[i]);
    unlock();
    return k;
}

PCCERT_CONTEXT gemini_ident_cert(const char *id)
{
    wchar_t path[MAX_PATH], sec[80], wcont[200];
    char b64[4096];
    gemini_identity g;
    BYTE der[2048];
    DWORD dl = sizeof der;
    PCCERT_CONTEXT c = NULL;
    NCRYPT_PROV_HANDLE prov = 0;
    NCRYPT_KEY_HANDLE key = 0;
    CRYPT_KEY_PROV_INFO kpi;
    gemini_ident_store_path(path, MAX_PATH);
    if (!path[0] || !id) return NULL;
    lock();
    if (!read_ident(path, id, &g)) { unlock(); return NULL; }
    sec_of(id, sec, 80);
    get_a(path, sec, L"Certificate", b64, sizeof b64);
    unlock();
    if (!CryptStringToBinaryA(b64, 0, CRYPT_STRING_BASE64, der, &dl, NULL, NULL)) return NULL;
    widen(g.container, wcont, 200);
    /* the key must still be there (it is lost with the Windows profile) */
    if (NCryptOpenStorageProvider(&prov, MS_KEY_STORAGE_PROVIDER, 0) != ERROR_SUCCESS) return NULL;
    if (NCryptOpenKey(prov, &key, wcont, 0, 0) != ERROR_SUCCESS) { NCryptFreeObject(prov); return NULL; }
    NCryptFreeObject(key);
    NCryptFreeObject(prov);
    c = CertCreateCertificateContext(X509_ASN_ENCODING, der, dl);
    if (!c) return NULL;
    memset(&kpi, 0, sizeof kpi);
    kpi.pwszContainerName = wcont;
    kpi.pwszProvName = (LPWSTR)MS_KEY_STORAGE_PROVIDER;
    if (!CertSetCertificateContextProperty(c, CERT_KEY_PROV_INFO_PROP_ID, 0, &kpi)) {
        CertFreeCertificateContext(c);
        return NULL;
    }
    return c;
}

static void use_key(const char *host, int port, const char *prefix, wchar_t *out, int cap)
{
    char k[1400];
    char lh[256];
    int i;
    for (i = 0; host[i] && i < 255; i++) lh[i] = (char)((host[i] >= 'A' && host[i] <= 'Z') ? host[i] + 32 : host[i]);
    lh[i] = 0;
    _snprintf(k, sizeof k - 1, "%s:%d%s", lh, port, (prefix && prefix[0]) ? prefix : "/");
    k[sizeof k - 1] = 0;
    widen(k, out, cap);
}

/* The [Use] line for a request: the longest key that is host:port + a
 * prefix of the path. Returns 1 with the key (and its value). */
static int match_use(const wchar_t *path, const char *host, int port, const char *req_path,
                     wchar_t *key_out, int key_cap, char *id_out, size_t id_cap)
{
    wchar_t want[1400], *buf, *p, base[300];
    size_t best = 0;
    int found = 0;
    use_key(host, port, (req_path && req_path[0]) ? req_path : "/", want, 1400);
    use_key(host, port, "", base, 300);
    base[wcslen(base) - 1] = 0;                       /* "host:port" */
    buf = (wchar_t *)malloc(65536 * sizeof(wchar_t));
    if (!buf) return 0;
    if (GetPrivateProfileSectionW(L"Use", buf, 65536, path)) {
        for (p = buf; *p; p += wcslen(p) + 1) {
            wchar_t *eq = wcschr(p, L'=');
            size_t kl;
            if (!eq) continue;
            kl = (size_t)(eq - p);
            if (kl <= wcslen(base) || _wcsnicmp(p, base, wcslen(base)) != 0 || p[wcslen(base)] != L'/') continue;
            if (wcsncmp(p, want, kl) != 0 && _wcsnicmp(p, want, wcslen(base)) == 0) {
                /* host part matches case-insensitively; the path part must match exactly */
                if (wcsncmp(p + wcslen(base), want + wcslen(base), kl - wcslen(base)) != 0) continue;
            } else if (wcsncmp(p, want, kl) != 0) continue;
            if (kl > best) {
                best = kl;
                found = 1;
                if (key_out) { lstrcpynW(key_out, p, (int)(kl + 1 < (size_t)key_cap ? kl + 1 : (size_t)key_cap)); }
                if (id_out) { WideCharToMultiByte(CP_UTF8, 0, eq + 1, -1, id_out, (int)id_cap, NULL, NULL); id_out[id_cap - 1] = 0; }
            }
        }
    }
    free(buf);
    return found;
}

int gemini_ident_for(const char *host, int port, const char *path_in, gemini_identity *out,
                     char *prefix_out, size_t prefix_cap)
{
    wchar_t path[MAX_PATH], key[1400];
    char id[64];
    int r = 0;
    gemini_ident_store_path(path, MAX_PATH);
    if (!path[0] || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES || !host) return 0;
    lock();
    if (match_use(path, host, port, path_in, key, 1400, id, sizeof id)) {
        gemini_identity g;
        if (read_ident(path, id, &g)) {
            if (out) *out = g;
            if (prefix_out && prefix_cap) {
                wchar_t *slash = wcschr(key, L'/');
                WideCharToMultiByte(CP_UTF8, 0, slash ? slash : L"/", -1, prefix_out, (int)prefix_cap, NULL, NULL);
                prefix_out[prefix_cap - 1] = 0;
            }
            r = 1;
        }
    }
    unlock();
    return r;
}

int gemini_ident_activate(const char *host, int port, const char *prefix, const char *id)
{
    wchar_t path[MAX_PATH], key[1400], wid[64];
    gemini_ident_store_path(path, MAX_PATH);
    if (!path[0] || !host || !id || !ensure_store(path)) return 0;
    use_key(host, port, prefix, key, 1400);
    widen(id, wid, 64);
    lock();
    WritePrivateProfileStringW(L"Use", key, wid, path);
    unlock();
    return 1;
}

int gemini_ident_deactivate_for(const char *host, int port, const char *req_path)
{
    wchar_t path[MAX_PATH], key[1400];
    int r = 0;
    gemini_ident_store_path(path, MAX_PATH);
    if (!path[0] || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return 0;
    lock();
    if (match_use(path, host, port, req_path, key, 1400, NULL, 0)) {
        WritePrivateProfileStringW(L"Use", key, NULL, path);
        r = 1;
    }
    unlock();
    return r;
}

int gemini_ident_uses(const char *id, char *out, size_t cap)
{
    wchar_t path[MAX_PATH], *buf, *p;
    size_t o = 0;
    int n = 0;
    if (out && cap) out[0] = 0;
    gemini_ident_store_path(path, MAX_PATH);
    if (!path[0] || !id) return 0;
    buf = (wchar_t *)malloc(65536 * sizeof(wchar_t));
    if (!buf) return 0;
    lock();
    if (GetPrivateProfileSectionW(L"Use", buf, 65536, path)) {
        for (p = buf; *p; p += wcslen(p) + 1) {
            wchar_t *eq = wcschr(p, L'=');
            char v[64], k[1400];
            if (!eq) continue;
            WideCharToMultiByte(CP_UTF8, 0, eq + 1, -1, v, sizeof v, NULL, NULL);
            v[63] = 0;
            if (lstrcmpiA(v, id)) continue;
            *eq = 0;
            WideCharToMultiByte(CP_UTF8, 0, p, -1, k, sizeof k, NULL, NULL);
            *eq = L'=';
            k[sizeof k - 1] = 0;
            if (out && o + strlen(k) + 3 < cap) {
                if (n) { out[o++] = ','; out[o++] = ' '; }
                memcpy(out + o, k, strlen(k));
                o += strlen(k);
                out[o] = 0;
            }
            n++;
        }
    }
    unlock();
    free(buf);
    return n;
}

int gemini_ident_tls12_allowed(const char *host, int port)
{
    wchar_t path[MAX_PATH], key[300];
    char v[8];
    gemini_ident_store_path(path, MAX_PATH);
    if (!path[0] || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return 0;
    use_key(host, port, "", key, 300);
    key[wcslen(key) - 1] = 0;
    lock();
    get_a(path, L"TLS12", key, v, sizeof v);
    unlock();
    return v[0] == '1';
}

void gemini_ident_tls12_allow(const char *host, int port)
{
    wchar_t path[MAX_PATH], key[300];
    gemini_ident_store_path(path, MAX_PATH);
    if (!path[0] || !ensure_store(path)) return;
    use_key(host, port, "", key, 300);
    key[wcslen(key) - 1] = 0;
    lock();
    WritePrivateProfileStringW(L"TLS12", key, L"1", path);
    unlock();
}
