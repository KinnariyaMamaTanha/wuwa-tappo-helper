#ifndef TAPPO_DESKTOP_H
#define TAPPO_DESKTOP_H
#define COBJMACROS
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <initguid.h>
#include <uiautomation.h>
#include "logic.h"

#define COM(p, f, ...) ((p)->lpVtbl->f((p), ##__VA_ARGS__))
#define DROP(p) do { if (p) { COM(p, Release); (p) = NULL; } } while (0)
#define CHECK(expr) do { if (FAILED(expr)) goto done; } while (0)
typedef IUIAutomationElement Element;
typedef struct {
    IUIAutomation *uia;
    IUIAutomationCondition *dock, *all;
    IUIAutomationCacheRequest *cache;
} Reader;
typedef struct {
    View view;
    Element *button;
    HWND window;
    DWORD pid;
} Snapshot;

static void close_reader(Reader *r) {
    DROP(r->dock);
    DROP(r->all);
    DROP(r->cache);
    DROP(r->uia);
}

static inline bool open_reader(Reader *r) {
    VARIANT cls = {.vt = VT_BSTR, .bstrVal = SysAllocString(L"pet-dock-content")};
    if (!cls.bstrVal) return false;
    bool ok = false;
    CHECK(CoCreateInstance(&CLSID_CUIAutomation, NULL, CLSCTX_INPROC_SERVER,
                           &IID_IUIAutomation, (void **)&r->uia));
    CHECK(COM(r->uia, CreatePropertyCondition, UIA_ClassNamePropertyId, cls, &r->dock));
    CHECK(COM(r->uia, CreateTrueCondition, &r->all));
    CHECK(COM(r->uia, CreateCacheRequest, &r->cache));
    const int props[] = {UIA_ClassNamePropertyId, UIA_ControlTypePropertyId,
        UIA_NamePropertyId, UIA_IsEnabledPropertyId, UIA_IsOffscreenPropertyId};
    for (size_t i = 0; i < ARRAYSIZE(props); i++)
        CHECK(COM(r->cache, AddProperty, props[i]));
    ok = true;
done:
    VariantClear(&cls);
    if (!ok) close_reader(r);
    return ok;
}

static DWORD target_pid(HWND w) {
    if (!w || !IsWindowVisible(w) || IsIconic(w)) return 0;
    DWORD pid = 0, n = 1024;
    GetWindowThreadProcessId(w, &pid);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return 0;
    wchar_t path[1024];
    BOOL ok = QueryFullProcessImageNameW(process, 0, path, &n);
    CloseHandle(process);
    const wchar_t *file = ok ? wcsrchr(path, L'\\') : NULL;
    return file && !_wcsicmp(file + 1, L"WuwaTappo.exe") ? pid : 0;
}

static bool parse_element(Snapshot *s, Element *e) {
    BSTR cls = NULL, name = NULL;
    int type = 0;
    BOOL off = TRUE, enabled = FALSE;
    bool ok = false;
    View *v = &s->view;
    CHECK(COM(e, get_CachedControlType, &type));
    CHECK(COM(e, get_CachedClassName, &cls));
    CHECK(COM(e, get_CachedIsOffscreen, &off));
    if (type == UIA_ButtonControlTypeId && cls && !wcsncmp(cls, L"reward-btn", 10)) {
        CHECK(COM(e, get_CachedIsEnabled, &enabled));
        v->buttons++;
        if (off || !enabled || wcscmp(cls, L"reward-btn")) v->busy = true;
        else if (!s->button) {
            COM(e, AddRef);
            s->button = e;
        }
    } else if (type == UIA_TextControlTypeId && !off) {
        CHECK(COM(e, get_CachedName, &name));
        int value = read_balance(name);
        if (value >= 0) {
            if (v->balance >= 0) goto done; /* ambiguous counter */
            v->balance = value;
        }
    } else if (type == UIA_ImageControlTypeId && cls && !wcscmp(cls, L"reward-countdown")) {
        CHECK(COM(e, get_CachedName, &name));
        int seconds = read_timer(name);
        if (seconds >= 0) {
            v->timers++;
            if (v->earliest < 0 || seconds < v->earliest) v->earliest = seconds;
        }
    }
    ok = true;
done:
    SysFreeString(cls);
    SysFreeString(name);
    return ok;
}

static HWND web_view(HWND w) {
    if (!w) return NULL;
    HWND web = FindWindowExW(w, NULL, L"WRY_WEBVIEW", NULL);
    if (web) web = FindWindowExW(web, NULL, L"Chrome_WidgetWin_0", NULL);
    if (web) web = FindWindowExW(web, NULL, L"Chrome_WidgetWin_1", NULL);
    return web && IsChild(w, web) ? web : NULL;
}

static bool snapshot(Reader *r, HWND w, Snapshot *s) {
    *s = (Snapshot){.window=w, .pid=target_pid(w), .view={.balance=-1, .earliest=-1}};
    if (!s->pid) return false;
    Element *root = NULL, *dock = NULL, *e = NULL;
    IUIAutomationElementArray *list = NULL;
    bool ok = false;
    int n = 0;
    /* The outer Tauri window can expose an empty tree across integrity levels. */
    HWND web = web_view(w);
    if (!web) goto done;
    CHECK(COM(r->uia, ElementFromHandle, web, &root));
    if (!root) goto done;
    CHECK(COM(root, FindFirst, TreeScope_Descendants, r->dock, &dock));
    if (!dock) goto done;
    CHECK(COM(dock, FindAllBuildCache, TreeScope_Descendants, r->all, r->cache, &list));
    if (!list) goto done;
    CHECK(COM(list, get_Length, &n));
    for (int i = 0; i < n; i++) {
        CHECK(COM(list, GetElement, i, &e));
        if (!e || !parse_element(s, e)) goto done;
        DROP(e);
    }
    ok = s->view.balance >= 0 && s->view.buttons + s->view.timers <= 2;
done:
    DROP(e);
    DROP(list);
    DROP(dock);
    DROP(root);
    if (!ok) DROP(s->button);
    return ok;
}

/* No coordinate fallback. Revalidate the live node before invoking it. */
static HRESULT invoke_chest(const Snapshot *s, bool inspect_only) {
    IUIAutomationInvokePattern *pattern = NULL;
    Element *e = s->button;
    BOOL enabled = FALSE, off = TRUE;
    BSTR cls = NULL;
    HRESULT hr = E_FAIL;
    if (!e || !ready(s->view) || s->pid != target_pid(s->window)) return hr;
    CHECK(COM(e, get_CurrentClassName, &cls));
    CHECK(COM(e, get_CurrentIsEnabled, &enabled));
    CHECK(COM(e, get_CurrentIsOffscreen, &off));
    if (!cls || wcscmp(cls, L"reward-btn") || !enabled || off) goto done;
    hr = COM(e, GetCurrentPatternAs, UIA_InvokePatternId,
             &IID_IUIAutomationInvokePattern, (void **)&pattern);
    if (SUCCEEDED(hr)) {
        if (!pattern) hr = E_NOINTERFACE;
        else if (!inspect_only) hr = COM(pattern, Invoke);
    }
done:
    SysFreeString(cls);
    DROP(pattern);
    return hr;
}
#endif
