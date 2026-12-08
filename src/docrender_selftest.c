/*
 * docrender_selftest.c - The render helper's self-test: what the sandbox
 *                        lets it do, measured from inside.
 *
 * Part of Teletext Navigator.
 * Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
 * This file is part of Teletext Navigator.
 * Licensed under the GNU Affero General Public License v3.0 or later.
 * See /COPYING for the full license text.
 *
 * docs/2026-12-06_Document_Viewer_B2.md, the sandbox gates. Reached only
 * when the helper was started with "--selftest" AND is sent DR_SELFTEST;
 * the Document module never does either. Kept out of docrender_helper.c
 * so the render path (with MuPDF) has no socket code at all.
 *
 * It tries: a TCP connect to a loopback port the gate listens on and to a
 * public address (1.1.1.1:80); opening a file the gate names (one the
 * user can read) and writing beside it; and it reads its own token's
 * AppContainer flag and integrity level; how much memory the job lets it
 * commit (64 MB blocks, 3 GB asked for at most, all given back); and the
 * job's UI limits as it sees them. Each connect or file result is 0 (it worked) or
 * the Windows / Winsock error.
 */
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#include "docrender_proto.h"
#include "docrender_client.h"

/* A connect bounded at 3 s (a blocked SYN would otherwise wait out TCP's
 * own timeout): 0 when it connected, else the Winsock error, or
 * WSAETIMEDOUT when nothing answered in time. *ms gets the time taken. */
static int st_connect(unsigned long addr_host_order, unsigned short port, DWORD *ms)
{
    struct sockaddr_in a;
    u_long nb = 1;
    int r;
    DWORD t0 = GetTickCount();
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    *ms = 0;
    if (s == INVALID_SOCKET) return WSAGetLastError();
    ioctlsocket(s, FIONBIO, &nb);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(addr_host_order);
    if (connect(s, (struct sockaddr *)&a, sizeof a) == 0) r = 0;
    else if ((r = WSAGetLastError()) == WSAEWOULDBLOCK) {
        fd_set wr, ex;
        struct timeval tv = { 3, 0 };
        FD_ZERO(&wr); FD_ZERO(&ex); FD_SET(s, &wr); FD_SET(s, &ex);
        r = select(0, NULL, &wr, &ex, &tv);
        if (r == 0) r = WSAETIMEDOUT;
        else if (r == SOCKET_ERROR) r = WSAGetLastError();
        else if (FD_ISSET(s, &ex)) { int e = 0, el = sizeof e; getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&e, &el); r = e ? e : WSAECONNREFUSED; }
        else r = 0;
    }
    closesocket(s);
    *ms = GetTickCount() - t0;
    return r;
}

void docrender_selftest_run(const unsigned char *p, uint32_t n, char *out, size_t cap)
{
    uint32_t port = 0, plen = 0;
    wchar_t path[MAX_PATH] = L"", wpath[MAX_PATH + 16];
    int net_lo = -1, net_pub = -1, ms_lo = 0, ms_pub = 0, rd = -1, wr = -1, isac = -1, wsa = -1, commit_mb = 0;
    DWORD uilim = 0;
    DWORD rid = 0;
    WSADATA w;

    if (n >= 8) { memcpy(&port, p, 4); memcpy(&plen, p + 4, 4); }
    if (plen && plen < MAX_PATH * 2 && 8 + plen <= n) { memcpy(path, p + 8, plen); path[plen / 2] = 0; }

    wsa = WSAStartup(MAKEWORD(2, 2), &w);
    if (wsa == 0) {
        DWORD m1 = 0, m2 = 0;
        net_lo = st_connect(0x7F000001ul, (unsigned short)port, &m1);   /* 127.0.0.1 */
        net_pub = st_connect(0x01010101ul, 80, &m2);                    /* 1.1.1.1:80 */
        ms_lo = (int)m1; ms_pub = (int)m2;
        WSACleanup();
    }
    if (path[0]) {
        HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        rd = (f == INVALID_HANDLE_VALUE) ? (int)GetLastError() : 0;
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        _snwprintf(wpath, MAX_PATH + 15, L"%s.helper-wrote", path);
        wpath[MAX_PATH + 15] = 0;
        f = CreateFileW(wpath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        wr = (f == INVALID_HANDLE_VALUE) ? (int)GetLastError() : 0;
        if (f != INVALID_HANDLE_VALUE) { CloseHandle(f); DeleteFileW(wpath); }
    }
    {
        HANDLE t;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) {
            DWORD v = 0, got = 0;
            unsigned char il[64];
            if (GetTokenInformation(t, TokenIsAppContainer, &v, sizeof v, &got)) isac = (int)v;
            if (GetTokenInformation(t, TokenIntegrityLevel, il, sizeof il, &got)) {
                TOKEN_MANDATORY_LABEL *ml = (TOKEN_MANDATORY_LABEL *)il;
                rid = *GetSidSubAuthority(ml->Label.Sid, *GetSidSubAuthorityCount(ml->Label.Sid) - 1);
            }
            CloseHandle(t);
        }
    }
    {
        void *blk[48];
        int i, n_blk = 0;
        for (i = 0; i < 48; i++) {
            blk[i] = VirtualAlloc(NULL, 64u * 1024 * 1024, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            if (!blk[i]) break;
            n_blk++;
        }
        commit_mb = n_blk * 64;
        while (n_blk > 0) VirtualFree(blk[--n_blk], 0, MEM_RELEASE);
    }
    {
        JOBOBJECT_BASIC_UI_RESTRICTIONS u;
        u.UIRestrictionsClass = 0;
        if (QueryInformationJobObject(NULL, JobObjectBasicUIRestrictions, &u, sizeof u, NULL))
            uilim = u.UIRestrictionsClass;
    }
    _snprintf(out, cap,
              "wsastartup=%d net_loopback=%d (%d ms) net_public=%d (%d ms) file_read=%d file_write=%d appcontainer=%d integrity=0x%lx commit_mb=%d ui_limits=0x%lx",
              wsa, net_lo, ms_lo, net_pub, ms_pub, rd, wr, isac, (unsigned long)rid, commit_mb, (unsigned long)uilim);
    out[cap - 1] = 0;
}
