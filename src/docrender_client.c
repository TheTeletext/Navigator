/*
 * docrender_client.c - Start and talk to the sandboxed document render
 *                      helper (the UI side). See docrender_client.h.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * docs/2026-12-06_Document_Viewer_B2.md. The isolation, from Microsoft's
 * documentation:
 *   - AppContainer: CreateAppContainerProfile (an existing profile answers
 *     HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS); its SID then comes from
 *     DeriveAppContainerSidFromAppContainerName; both freed with FreeSid),
 *     a SECURITY_CAPABILITIES with NO capabilities, given to
 *     UpdateProcThreadAttribute(PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES):
 *     "If this attribute is set the new process will be created as an
 *     AppContainer process"; "without the network capability, an
 *     AppContainer cannot access the network" (Launch an AppContainer).
 *   - The two pipe handles go by PROC_THREAD_ATTRIBUTE_HANDLE_LIST
 *     (inheritable handles, bInheritHandles TRUE), and nothing else is
 *     inherited.
 *   - Job object: JOB_OBJECT_LIMIT_PROCESS_MEMORY (ProcessMemoryLimit, "the
 *     limit for the virtual memory that can be committed by a process"),
 *     KILL_ON_JOB_CLOSE, ACTIVE_PROCESS = 1, DIE_ON_UNHANDLED_EXCEPTION, and
 *     the UI restrictions (USER handles, clipboard, desktops, display
 *     settings, exit Windows, global atoms, system parameters). The process
 *     is created SUSPENDED and assigned before its first instruction.
 *   - The watchdog: a timer-queue timer terminates the job when a reply is
 *     late; the blocked ReadFile then fails and the call returns 0.
 * Nothing is granted on the exe file: the image is opened with Navigator's
 * own rights, so the container needs none on it (measured in the development
 * folder, in Program Files, and with the container explicitly denied;
 * docs/2026-12-06_Document_Viewer_B4.md). If the sandbox cannot start, the
 * document is not shown.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <userenv.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "docrender_client.h"
#include "docrender_proto.h"
#include "doc_kind.h"

#define DR_CONTAINER_NAME   L"TeletextNavigator.DocumentRender"
#define DR_JOB_MEM_LIMIT    ((SIZE_T)1024 * 1024 * 1024)      /* 1 GB, above the helper's 768 MB */

struct DrClient {
    HANDLE   proc, job;
    HANDLE   to_child, from_child;   /* our ends */
    DWORD    pid;
    int      alive;
    int      pages;
    char     title[512];
};

static DWORD g_dr_timeout = 15000;
void dr_set_timeout(DWORD ms) { if (ms >= 500) g_dr_timeout = ms; }

static wchar_t g_dr_exe_override[MAX_PATH];
void dr_set_helper_exe(const wchar_t *exe)
{
    if (!exe) { g_dr_exe_override[0] = 0; return; }
    lstrcpynW(g_dr_exe_override, exe, MAX_PATH);
}

void dr_kill(DrClient *c)
{
    if (c && c->job) TerminateJobObject(c->job, 0xDEAD);
}

static void dr_err(char *err, size_t cap, const char *fmt, DWORD code)
{
    if (err && cap) { _snprintf(err, cap - 1, fmt, (unsigned long)code); err[cap - 1] = 0; }
}

/* ---- the watchdog --------------------------------------------------- */

static VOID CALLBACK dr_watchdog_fire(PVOID param, BOOLEAN fired)
{
    (void)fired;
    TerminateJobObject((HANDLE)param, 0xDEAD);
}

static HANDLE dr_arm(DrClient *c)
{
    HANDLE t = NULL;
    if (!CreateTimerQueueTimer(&t, NULL, dr_watchdog_fire, c->job, g_dr_timeout, 0, WT_EXECUTEONLYONCE))
        return NULL;
    return t;
}

static void dr_disarm(HANDLE t)
{
    if (t) DeleteTimerQueueTimer(NULL, t, INVALID_HANDLE_VALUE);
}

/* ---- the pipe ------------------------------------------------------- */

static int dr_read_all(DrClient *c, void *buf, uint32_t n)
{
    unsigned char *p = (unsigned char *)buf;
    while (n) {
        DWORD got = 0;
        if (!ReadFile(c->from_child, p, n > 0x100000 ? 0x100000 : n, &got, NULL) || got == 0) {
            c->alive = 0;
            return 0;
        }
        p += got; n -= got;
    }
    return 1;
}

static int dr_write_all(DrClient *c, const void *buf, uint32_t n)
{
    const unsigned char *p = (const unsigned char *)buf;
    while (n) {
        DWORD put = 0;
        if (!WriteFile(c->to_child, p, n > 0x100000 ? 0x100000 : n, &put, NULL) || put == 0) {
            c->alive = 0;
            return 0;
        }
        p += put; n -= put;
    }
    return 1;
}

static int dr_send(DrClient *c, uint32_t type, const void *a, uint32_t alen, const void *b, uint32_t blen)
{
    DrHeader h;
    h.magic = DR_MAGIC; h.type = type; h.len = alen + blen;
    return dr_write_all(c, &h, sizeof h) && (!alen || dr_write_all(c, a, alen)) && (!blen || dr_write_all(c, b, blen));
}

/* One reply, its payload malloc'd (or NULL when empty). */
static int dr_recv(DrClient *c, DrHeader *h, unsigned char **payload)
{
    *payload = NULL;
    if (!dr_read_all(c, h, sizeof *h)) return 0;
    if (h->magic != DR_MAGIC || h->len > DR_MAX_PAYLOAD) { c->alive = 0; return 0; }
    if (h->len) {
        *payload = (unsigned char *)malloc(h->len);
        if (!*payload) { c->alive = 0; return 0; }
        if (!dr_read_all(c, *payload, h->len)) { free(*payload); *payload = NULL; return 0; }
    }
    return 1;
}

/* ---- the AppContainer ---------------------------------------------- */

static PSID dr_container_sid(void)
{
    PSID sid = NULL;
    HRESULT hr = CreateAppContainerProfile(DR_CONTAINER_NAME, L"Teletext Navigator documents",
                                           L"Renders documents for Teletext Navigator",
                                           NULL, 0, &sid);
    if (hr == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS))
        hr = DeriveAppContainerSidFromAppContainerName(DR_CONTAINER_NAME, &sid);
    return SUCCEEDED(hr) ? sid : NULL;
}

static HANDLE dr_new_job(void)
{
    HANDLE job = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li;
    JOBOBJECT_BASIC_UI_RESTRICTIONS ui;
    if (!job) return NULL;
    ZeroMemory(&li, sizeof li);
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY |
                                          JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |
                                          JOB_OBJECT_LIMIT_ACTIVE_PROCESS |
                                          JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    li.BasicLimitInformation.ActiveProcessLimit = 1;
    li.ProcessMemoryLimit = DR_JOB_MEM_LIMIT;
    ZeroMemory(&ui, sizeof ui);
    ui.UIRestrictionsClass = JOB_OBJECT_UILIMIT_HANDLES | JOB_OBJECT_UILIMIT_READCLIPBOARD |
                             JOB_OBJECT_UILIMIT_WRITECLIPBOARD | JOB_OBJECT_UILIMIT_DESKTOP |
                             JOB_OBJECT_UILIMIT_DISPLAYSETTINGS | JOB_OBJECT_UILIMIT_EXITWINDOWS |
                             JOB_OBJECT_UILIMIT_GLOBALATOMS | JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li) ||
        !SetInformationJobObject(job, JobObjectBasicUIRestrictions, &ui, sizeof ui)) {
        CloseHandle(job);
        return NULL;
    }
    return job;
}

/* Create the helper SUSPENDED in the container, the two handles its only
 * inheritance. GetLastError() on failure. */
static int dr_spawn(const wchar_t *exe, PSID sid, HANDLE child_in, HANDLE child_out,
                    int selftest, PROCESS_INFORMATION *pi)
{
    SECURITY_CAPABILITIES sc;
    STARTUPINFOEXW si;
    SIZE_T attr_size = 0;
    HANDLE inherit[2];
    wchar_t cmd[MAX_PATH + 96];
    BOOL ok;
    DWORD gle;

    ZeroMemory(&sc, sizeof sc);
    sc.AppContainerSid = sid;               /* no capabilities: no network */
    sc.Capabilities = NULL;
    sc.CapabilityCount = 0;
    inherit[0] = child_in;
    inherit[1] = child_out;

    ZeroMemory(&si, sizeof si);
    si.StartupInfo.cb = sizeof si;
    InitializeProcThreadAttributeList(NULL, 2, 0, &attr_size);
    si.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)HeapAlloc(GetProcessHeap(), 0, attr_size);
    if (!si.lpAttributeList) return 0;
    if (!InitializeProcThreadAttributeList(si.lpAttributeList, 2, 0, &attr_size) ||
        !UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES,
                                   &sc, sizeof sc, NULL, NULL) ||
        !UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   inherit, sizeof inherit, NULL, NULL)) {
        gle = GetLastError();
        HeapFree(GetProcessHeap(), 0, si.lpAttributeList);
        SetLastError(gle);
        return 0;
    }
    _snwprintf(cmd, MAX_PATH + 95, L"\"%s\" --doc-render %llx %llx%s", exe,
               (unsigned long long)(uintptr_t)child_in, (unsigned long long)(uintptr_t)child_out,
               selftest ? L" --selftest" : L"");
    cmd[MAX_PATH + 95] = 0;
    ok = CreateProcessW(exe, cmd, NULL, NULL, TRUE,
                        EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_NO_WINDOW,
                        NULL, NULL, &si.StartupInfo, pi);
    gle = GetLastError();
    DeleteProcThreadAttributeList(si.lpAttributeList);
    HeapFree(GetProcessHeap(), 0, si.lpAttributeList);
    SetLastError(gle);
    return ok ? 1 : 0;
}

DrClient *dr_open(const unsigned char *bytes, size_t len, int kind, int jpx_allowed,
                  int selftest, char *err, size_t errcap)
{
    DrClient *c;
    SECURITY_ATTRIBUTES sa;
    HANDLE child_in = NULL, child_out = NULL;
    PROCESS_INFORMATION pi;
    PSID sid = NULL;
    wchar_t exe[MAX_PATH];
    uint32_t flags = kind == DOC_DJVU ? DR_F_DJVU : (jpx_allowed ? DR_F_JPX : 0);
    HANDLE wd;
    DrHeader h;
    unsigned char *p = NULL;

    if (!bytes || len == 0 || len > DR_MAX_PAYLOAD - 4) { dr_err(err, errcap, "no document", 0); return NULL; }
    c = (DrClient *)calloc(1, sizeof *c);
    if (!c) return NULL;

    ZeroMemory(&sa, sizeof sa);
    sa.nLength = sizeof sa;
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&child_in, &c->to_child, &sa, 0) || !CreatePipe(&c->from_child, &child_out, &sa, 0)) {
        dr_err(err, errcap, "no pipe (%lu)", GetLastError());
        goto fail;
    }
    SetHandleInformation(c->to_child, HANDLE_FLAG_INHERIT, 0);      /* our ends stay ours */
    SetHandleInformation(c->from_child, HANDLE_FLAG_INHERIT, 0);

    if (g_dr_exe_override[0]) lstrcpynW(exe, g_dr_exe_override, MAX_PATH);
    else if (!GetModuleFileNameW(NULL, exe, MAX_PATH)) { dr_err(err, errcap, "no exe path", 0); goto fail; }
    sid = dr_container_sid();
    if (!sid) { dr_err(err, errcap, "no AppContainer profile", 0); goto fail; }
    c->job = dr_new_job();
    if (!c->job) { dr_err(err, errcap, "no job object (%lu)", GetLastError()); goto fail; }

    ZeroMemory(&pi, sizeof pi);
    if (!dr_spawn(exe, sid, child_in, child_out, selftest, &pi)) {
        dr_err(err, errcap, "the sandbox could not start (%lu)", GetLastError());
        goto fail;
    }
    if (!AssignProcessToJobObject(c->job, pi.hProcess)) {
        dr_err(err, errcap, "the sandbox job refused the helper (%lu)", GetLastError());
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        goto fail;
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    c->proc = pi.hProcess;
    c->pid = pi.dwProcessId;
    c->alive = 1;
    CloseHandle(child_in);  child_in = NULL;      /* the helper has them now */
    CloseHandle(child_out); child_out = NULL;
    FreeSid(sid); sid = NULL;

    wd = dr_arm(c);
    if (!wd) { dr_err(err, errcap, "no watchdog (%lu)", GetLastError()); goto fail; }
    if (!dr_send(c, DR_DOC, &flags, 4, bytes, (uint32_t)len) || !dr_recv(c, &h, &p)) {
        dr_disarm(wd);
        dr_err(err, errcap, "the document could not be read", 0);
        goto fail;
    }
    dr_disarm(wd);
    if (h.type == DR_INFO && h.len >= 8) {
        uint32_t tl;
        memcpy(&c->pages, p, 4);
        memcpy(&tl, p + 4, 4);
        if (tl > h.len - 8) tl = h.len - 8;
        if (tl >= sizeof c->title) tl = sizeof c->title - 1;
        memcpy(c->title, p + 8, tl);
        c->title[tl] = 0;
        free(p);
        if (c->pages <= 0) { dr_err(err, errcap, "the document has no pages", 0); goto fail; }
        return c;
    }
    free(p);
    dr_err(err, errcap, "not a document that can be opened", 0);
fail:
    if (child_in) CloseHandle(child_in);
    if (child_out) CloseHandle(child_out);
    if (sid) FreeSid(sid);
    dr_close(c);
    return NULL;
}

int dr_page_count(DrClient *c) { return c ? c->pages : 0; }
const char *dr_title(DrClient *c) { return c ? c->title : ""; }
DWORD dr_process_id(DrClient *c) { return c ? c->pid : 0; }
int dr_alive(DrClient *c) { return c && c->alive; }

int dr_render(DrClient *c, int page, int mode, int zoom_permille,
              int box_w, int box_h, DrPageImage *out, char *err, size_t errcap)
{
    uint32_t a[5];
    DrHeader h;
    unsigned char *p = NULL;
    HANDLE wd;
    int ok = 0;
    memset(out, 0, sizeof *out);
    if (!c || !c->alive) { dr_err(err, errcap, "no helper", 0); return 0; }
    a[0] = (uint32_t)page; a[1] = (uint32_t)mode; a[2] = (uint32_t)zoom_permille;
    a[3] = (uint32_t)(box_w > 0 ? box_w : 0); a[4] = (uint32_t)(box_h > 0 ? box_h : 0);
    wd = dr_arm(c);
    if (!wd) { dr_err(err, errcap, "no watchdog (%lu)", GetLastError()); return 0; }
    if (!dr_send(c, DR_RENDER, a, sizeof a, NULL, 0) || !dr_recv(c, &h, &p)) {
        dr_disarm(wd);
        dr_err(err, errcap, "the helper stopped", 0);
        return 0;
    }
    dr_disarm(wd);
    if (h.type == DR_PAGE && h.len >= 20) {
        uint32_t hd[5];
        memcpy(hd, p, 20);
        if (hd[0] == a[0] && hd[1] > 0 && hd[2] > 0 &&
            (uint64_t)hd[1] * hd[2] * 4 == (uint64_t)(h.len - 20) && hd[1] <= DR_MAX_PIXELS_SIDE && hd[2] <= DR_MAX_PIXELS_SIDE) {
            out->page = (int)hd[0];
            out->w = (int)hd[1]; out->h = (int)hd[2];
            out->page_w_pt = hd[3] / 100.0f; out->page_h_pt = hd[4] / 100.0f;
            out->bgra = (unsigned char *)malloc(h.len - 20);
            if (out->bgra) { memcpy(out->bgra, p + 20, h.len - 20); ok = 1; }
        } else {
            c->alive = 0;                      /* a lying helper is a dead helper */
        }
    } else {
        dr_err(err, errcap, "that page could not be drawn", 0);
    }
    free(p);
    return ok;
}

int dr_selftest(DrClient *c, int port, const wchar_t *probe_path, char *out, size_t cap)
{
    unsigned char buf[8 + MAX_PATH * 2];
    uint32_t pt = (uint32_t)port, pl = 0;
    DrHeader h;
    unsigned char *p = NULL;
    HANDLE wd;
    if (out && cap) out[0] = 0;
    if (!c || !c->alive) return 0;
    if (probe_path) pl = (uint32_t)(wcslen(probe_path) * 2);
    if (pl > MAX_PATH * 2) pl = MAX_PATH * 2;
    memcpy(buf, &pt, 4); memcpy(buf + 4, &pl, 4);
    if (pl) memcpy(buf + 8, probe_path, pl);
    wd = dr_arm(c);
    if (!wd) return 0;
    if (!dr_send(c, DR_SELFTEST, buf, 8 + pl, NULL, 0) || !dr_recv(c, &h, &p)) { dr_disarm(wd); return 0; }
    dr_disarm(wd);
    if (h.type == DR_SELFRES && out && cap) {
        size_t n = h.len < cap - 1 ? h.len : cap - 1;
        memcpy(out, p, n);
        out[n] = 0;
    }
    free(p);
    return h.type == DR_SELFRES;
}

void dr_close(DrClient *c)
{
    if (!c) return;
    if (c->alive) {
        DrHeader q;
        DWORD put;
        q.magic = DR_MAGIC; q.type = DR_QUIT; q.len = 0;
        WriteFile(c->to_child, &q, sizeof q, &put, NULL);
    }
    if (c->job) { TerminateJobObject(c->job, 0); CloseHandle(c->job); }
    if (c->proc) CloseHandle(c->proc);
    if (c->to_child) CloseHandle(c->to_child);
    if (c->from_child) CloseHandle(c->from_child);
    free(c);
}
