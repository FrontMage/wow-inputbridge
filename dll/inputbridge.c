#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "../third_party/minhook/include/MinHook.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


#define MAX_PATH_BUF 1024
#define MAX_PAYLOAD 32768
#define WINHANDLER_FOCUS_PORT 7952
#define INPUTBRIDGE_BUILD_TAG "input-only-v1-20260308"

#define WOW_ADDR_BOOTSTRAP_INIT      0x00490250
#define WOW_ADDR_BOOTSTRAP_RELOAD    0x004908C0
#define WOW_ADDR_REGISTER_LUA_CFUNC  0x00704120
#define WOW_ADDR_LUA_ISNUMBER        0x006F34D0
#define WOW_ADDR_LUA_ISSTRING        0x006F3510
#define WOW_ADDR_LUA_TOINTEGER       0x006F3620
#define WOW_ADDR_LUA_TOSTRING        0x006F3690
#define WOW_ADDR_LUA_PUSHNIL         0x006F37F0
#define WOW_ADDR_LUA_PUSHSTRING      0x006F3890

typedef void (__cdecl *wow_bootstrap_init_t)(void);
typedef void (__fastcall *wow_register_lua_cfunc_t)(const char* name, void* fn);
typedef int (__fastcall *wow_lua_isnumber_t)(void* L, int idx);
typedef int (__fastcall *wow_lua_isstring_t)(void* L, int idx);
typedef int (__fastcall *wow_lua_tointeger_t)(void* L, int idx);
typedef const char* (__fastcall *wow_lua_tostring_t)(void* L, int idx);
typedef void (__fastcall *wow_lua_pushnil_t)(void* L);
typedef void (__fastcall *wow_lua_pushstring_t)(void* L, const char* s);

static volatile LONG g_running = 0;
static HANDLE g_worker = NULL;
static SOCKET g_sock = INVALID_SOCKET;

static CRITICAL_SECTION g_lock;
static LONG g_lock_ready = 0;

static char g_game_dir[MAX_PATH_BUF];
static char g_bind_ip[64] = "0.0.0.0";
static int g_bind_port = 38442;

static struct sockaddr_in g_last_client;
static int g_has_client = 0;

static char g_ime_payload[MAX_PAYLOAD];
static int g_ime_payload_len = 0;
static int g_lua_registered = 0;
static int g_hook_installed = 0;
static int g_hook_reload_installed = 0;
static void* g_orig_bootstrap_init = NULL;
static void* g_orig_bootstrap_reload = NULL;

static void log_line(const char* line);
static void register_lua_functions_once(void);
static int install_hook_minhook(void);
static void uninstall_hook_minhook(void);
static void __cdecl hook_bootstrap_init(void);
static void __cdecl hook_bootstrap_reload(void);

static void lock_state(void) {
  if (InterlockedCompareExchange(&g_lock_ready, 1, 1) == 1) {
    EnterCriticalSection(&g_lock);
  }
}

static void unlock_state(void) {
  if (InterlockedCompareExchange(&g_lock_ready, 1, 1) == 1) {
    LeaveCriticalSection(&g_lock);
  }
}

static void init_paths(void) {
  char exe_path[MAX_PATH_BUF];
  char* slash;
  DWORD n = GetModuleFileNameA(NULL, exe_path, sizeof(exe_path) - 1);
  if (n == 0 || n >= sizeof(exe_path)) {
    return;
  }
  exe_path[n] = '\0';
  slash = strrchr(exe_path, '\\');
  if (!slash) slash = strrchr(exe_path, '/');
  if (slash) *slash = '\0';

  _snprintf(g_game_dir, sizeof(g_game_dir) - 1, "%s", exe_path);
  g_game_dir[sizeof(g_game_dir) - 1] = '\0';
}

static void log_line(const char* line) {
  char path[MAX_PATH_BUF];
  FILE* f;
  SYSTEMTIME st;

  if (!line || !g_game_dir[0]) return;

  _snprintf(path, sizeof(path) - 1, "%s\\Logs\\InputBridge.log", g_game_dir);
  path[sizeof(path) - 1] = '\0';

  f = fopen(path, "a");
  if (!f) return;

  GetLocalTime(&st);
  fprintf(f, "[%04d-%02d-%02d %02d:%02d:%02d] %s\n",
          st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, line);
  fclose(f);
}

static int json_get_int(const char* s, const char* key, int* out) {
  char needle[128];
  char* p;
  long v;
  if (!s || !key || !out) return 0;
  _snprintf(needle, sizeof(needle) - 1, "\"%s\"", key);
  needle[sizeof(needle) - 1] = '\0';
  p = strstr((char*)s, needle);
  if (!p) return 0;
  p = strchr(p, ':');
  if (!p) return 0;
  ++p;
  while (*p == ' ' || *p == '\t') ++p;
  v = strtol(p, NULL, 10);
  *out = (int)v;
  return 1;
}

static int json_get_string(const char* s, const char* key, char* out, size_t out_cap) {
  char needle[128];
  char* p;
  char* q;
  size_t w = 0;
  if (!s || !key || !out || out_cap < 2) return 0;
  _snprintf(needle, sizeof(needle) - 1, "\"%s\"", key);
  needle[sizeof(needle) - 1] = '\0';
  p = strstr((char*)s, needle);
  if (!p) return 0;
  p = strchr(p, ':');
  if (!p) return 0;
  p = strchr(p, '"');
  if (!p) return 0;
  ++p;
  q = p;
  while (*q && !(*q == '"' && q[-1] != '\\')) ++q;
  if (!*q) return 0;
  while (p < q && w + 1 < out_cap) {
    char c = *p++;
    if (c == '\\' && p < q) {
      char e = *p++;
      switch (e) {
        case '\\': c = '\\'; break;
        case '"': c = '"'; break;
        case '/': c = '/'; break;
        case 'b': c = '\b'; break;
        case 'f': c = '\f'; break;
        case 'n': c = '\n'; break;
        case 'r': c = '\r'; break;
        case 't': c = '\t'; break;
        default:
          c = e;
          break;
      }
    }
    out[w++] = c;
  }
  out[w] = '\0';
  return 1;
}

static int lua_is_number(void* L, int idx) {
  wow_lua_isnumber_t fn = (wow_lua_isnumber_t)(uintptr_t)WOW_ADDR_LUA_ISNUMBER;
  return fn(L, idx) ? 1 : 0;
}

static int lua_is_string(void* L, int idx) {
  wow_lua_isstring_t fn = (wow_lua_isstring_t)(uintptr_t)WOW_ADDR_LUA_ISSTRING;
  return fn(L, idx) ? 1 : 0;
}

static int lua_to_integer(void* L, int idx) {
  wow_lua_tointeger_t fn = (wow_lua_tointeger_t)(uintptr_t)WOW_ADDR_LUA_TOINTEGER;
  return fn(L, idx);
}

static const char* lua_to_string(void* L, int idx) {
  wow_lua_tostring_t fn = (wow_lua_tostring_t)(uintptr_t)WOW_ADDR_LUA_TOSTRING;
  return fn(L, idx);
}

static void lua_push_nil(void* L) {
  wow_lua_pushnil_t fn = (wow_lua_pushnil_t)(uintptr_t)WOW_ADDR_LUA_PUSHNIL;
  fn(L);
}

static void lua_push_string(void* L, const char* s) {
  wow_lua_pushstring_t fn = (wow_lua_pushstring_t)(uintptr_t)WOW_ADDR_LUA_PUSHSTRING;
  fn(L, s ? s : "");
}

static int lua_return_ok(void* L, int ok) {
  if (ok) {
    lua_push_string(L, "1");
  } else {
    lua_push_nil(L);
  }
  return 1;
}

static void close_socket_locked(void) {
  if (g_sock != INVALID_SOCKET) {
    closesocket(g_sock);
    g_sock = INVALID_SOCKET;
  }
}

static int open_socket_locked(void) {
  SOCKET s;
  struct sockaddr_in bind_addr;
  u_long non_blocking = 1;
  BOOL yes = TRUE;
  unsigned long ip = INADDR_ANY;

  close_socket_locked();

  s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s == INVALID_SOCKET) {
    log_line("socket() failed");
    return 0;
  }

  ioctlsocket(s, FIONBIO, &non_blocking);
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));
  setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char*)&yes, sizeof(yes));

  if (strcmp(g_bind_ip, "0.0.0.0") != 0) {
    unsigned long x = inet_addr(g_bind_ip);
    if (x != INADDR_NONE) ip = x;
  }

  memset(&bind_addr, 0, sizeof(bind_addr));
  bind_addr.sin_family = AF_INET;
  bind_addr.sin_port = htons((u_short)g_bind_port);
  bind_addr.sin_addr.s_addr = ip;

  if (bind(s, (struct sockaddr*)&bind_addr, sizeof(bind_addr)) == SOCKET_ERROR) {
    closesocket(s);
    log_line("bind() failed");
    return 0;
  }

  g_sock = s;
  log_line("UDP socket bound");
  return 1;
}

static void apply_socket_config_locked(void) {
  close_socket_locked();
  open_socket_locked();
}

static void send_json_to_locked(const struct sockaddr_in* to, const char* json, int json_len) {
  if (g_sock == INVALID_SOCKET || !to || !json || json_len <= 0) return;
  sendto(g_sock, json, json_len, 0, (const struct sockaddr*)to, sizeof(*to));
}

static void json_escape_small(const char* in, char* out, size_t out_cap) {
  size_t w = 0;
  if (!out || out_cap == 0) return;
  out[0] = '\0';
  if (!in) return;

  while (*in && w + 2 < out_cap) {
    unsigned char c = (unsigned char)*in++;
    if (c == '\\' || c == '"') {
      if (w + 2 >= out_cap) break;
      out[w++] = '\\';
      out[w++] = (char)c;
    } else if (c >= 0x20) {
      out[w++] = (char)c;
    }
  }
  out[w] = '\0';
}

static void send_focus_event_locked(int focus, const char* box_name) {
  struct sockaddr_in to;
  char box_esc[128];
  char msg[256];
  int n;

  if (g_sock == INVALID_SOCKET) {
    return;
  }

  memset(&to, 0, sizeof(to));
  to.sin_family = AF_INET;
  to.sin_port = htons((u_short)WINHANDLER_FOCUS_PORT);
  to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  json_escape_small(box_name ? box_name : "", box_esc, sizeof(box_esc));
  n = _snprintf(
    msg,
    sizeof(msg) - 1,
    "{\"type\":\"ime_focus\",\"focus\":%d,\"box\":\"%s\"}",
    focus ? 1 : 0,
    box_esc
  );
  if (n <= 0) return;
  if (n > (int)sizeof(msg) - 1) n = (int)sizeof(msg) - 1;
  msg[n] = '\0';

  sendto(g_sock, msg, n, 0, (const struct sockaddr*)&to, sizeof(to));
}

static void handle_ime_commit_locked(const char* packet, const struct sockaddr_in* from) {
  char ime_ack[128];
  char ime_json[MAX_PAYLOAD];
  char text_b64[MAX_PAYLOAD];
  int seq = 0;
  int submit = 0;
  int ime_ok = 0;
  int ime_len;

  text_b64[0] = '\0';
  (void)json_get_int(packet, "seq", &seq);
  (void)json_get_int(packet, "submit", &submit);
  ime_ok = json_get_string(packet, "text_b64", text_b64, sizeof(text_b64));
  if (!ime_ok || !text_b64[0]) {
    return;
  }

  ime_len = _snprintf(
    ime_json,
    sizeof(ime_json) - 1,
    "{\"type\":\"ime_commit\",\"seq\":%d,\"submit\":%d,\"text_b64\":\"%s\"}",
    seq,
    submit ? 1 : 0,
    text_b64
  );

  if (ime_len > 0 && ime_len < (int)sizeof(g_ime_payload)) {
    memcpy(g_ime_payload, ime_json, (size_t)ime_len);
    g_ime_payload[ime_len] = '\0';
    g_ime_payload_len = ime_len;
    ime_ok = 1;
  } else {
    ime_ok = 0;
  }

  _snprintf(
    ime_ack,
    sizeof(ime_ack) - 1,
    "{\"type\":\"ime_ack\",\"seq\":%d,\"ok\":%d}",
    seq,
    ime_ok ? 1 : 0
  );
  ime_ack[sizeof(ime_ack) - 1] = '\0';
  send_json_to_locked(from, ime_ack, (int)strlen(ime_ack));
}

static void handle_packet_locked(const char* packet, int packet_len, const struct sockaddr_in* from) {
  const char* hello_ack = "{\"type\":\"hello_ack\",\"proto\":1,\"server\":\"inputbridge\"}";
  if (!packet || packet_len <= 0 || !from) return;

  g_last_client = *from;
  g_has_client = 1;

  if (strstr(packet, "\"type\":\"hello\"")) {
    send_json_to_locked(from, hello_ack, (int)strlen(hello_ack));
    return;
  }

  if (strstr(packet, "\"type\":\"ime_commit\"")) {
    handle_ime_commit_locked(packet, from);
    return;
  }
}

static void process_network(void) {
  int i;
  lock_state();
  for (i = 0; i < 16; ++i) {
    char buf[2048];
    struct sockaddr_in from;
    int from_len = sizeof(from);
    int n;
    if (g_sock == INVALID_SOCKET) break;
    n = recvfrom(g_sock, buf, sizeof(buf) - 1, 0, (struct sockaddr*)&from, &from_len);
    if (n <= 0) break;
    buf[n] = '\0';
    handle_packet_locked(buf, n, &from);
  }
  unlock_state();
}

static int __fastcall ib_lua_ping(void* L, void* edx_unused) {
  (void)L;
  (void)edx_unused;
  log_line("InputBridge_NativePing called");
  return 0;
}

static int __fastcall ib_lua_init(void* L, void* edx_unused) {
  char new_ip[64];
  const char* arg_ip = NULL;
  int new_port = 0;
  unsigned long parsed_ip;
  char msg[192];
  (void)edx_unused;

  lock_state();
  _snprintf(new_ip, sizeof(new_ip) - 1, "%s", g_bind_ip);
  new_ip[sizeof(new_ip) - 1] = '\0';
  new_port = g_bind_port;
  unlock_state();

  if (lua_is_string(L, 1)) {
    arg_ip = lua_to_string(L, 1);
    if (arg_ip && arg_ip[0]) {
      _snprintf(new_ip, sizeof(new_ip) - 1, "%s", arg_ip);
      new_ip[sizeof(new_ip) - 1] = '\0';
    }
  }

  if (lua_is_number(L, 2)) {
    new_port = lua_to_integer(L, 2);
  }

  if (new_port < 1024 || new_port > 65535) {
    new_port = 38442;
  }

  if (strcmp(new_ip, "0.0.0.0") != 0) {
    parsed_ip = inet_addr(new_ip);
    if (parsed_ip == INADDR_NONE) {
      log_line("InputBridge_NativeInit rejected invalid bind ip");
      return lua_return_ok(L, 0);
    }
  }

  lock_state();
  _snprintf(g_bind_ip, sizeof(g_bind_ip) - 1, "%s", new_ip);
  g_bind_ip[sizeof(g_bind_ip) - 1] = '\0';
  g_bind_port = new_port;
  apply_socket_config_locked();
  unlock_state();

  _snprintf(msg, sizeof(msg) - 1, "InputBridge_NativeInit bind=%s:%d", g_bind_ip, g_bind_port);
  msg[sizeof(msg) - 1] = '\0';
  log_line(msg);

  return lua_return_ok(L, 1);
}

static int __fastcall ib_lua_poll_ime(void* L, void* edx_unused) {
  char local_payload[MAX_PAYLOAD];
  int local_len = 0;
  (void)edx_unused;

  lock_state();
  if (g_ime_payload_len > 0 && g_ime_payload_len < (int)sizeof(local_payload)) {
    local_len = g_ime_payload_len;
    memcpy(local_payload, g_ime_payload, (size_t)local_len);
    local_payload[local_len] = '\0';
    g_ime_payload_len = 0;
    g_ime_payload[0] = '\0';
  }
  unlock_state();

  if (local_len > 0) {
    lua_push_string(L, local_payload);
  } else {
    lua_push_nil(L);
  }
  return 1;
}

static int __fastcall ib_lua_set_focus(void* L, void* edx_unused) {
  int focus = 0;
  const char* box_name = "";
  char logbuf[192];
  (void)edx_unused;

  if (lua_is_number(L, 1)) {
    focus = lua_to_integer(L, 1) ? 1 : 0;
  }
  if (lua_is_string(L, 2)) {
    const char* s = lua_to_string(L, 2);
    if (s) box_name = s;
  }

  lock_state();
  send_focus_event_locked(focus, box_name);
  unlock_state();

  _snprintf(logbuf, sizeof(logbuf) - 1, "InputBridge_NativeSetFocus focus=%d box=%s", focus, box_name);
  logbuf[sizeof(logbuf) - 1] = '\0';
  log_line(logbuf);
  return lua_return_ok(L, 1);
}

static void register_lua_functions_once(void) {
  wow_register_lua_cfunc_t register_fn;
  if (g_lua_registered) return;

  register_fn = (wow_register_lua_cfunc_t)(uintptr_t)WOW_ADDR_REGISTER_LUA_CFUNC;
  register_fn("InputBridge_NativePing", (void*)&ib_lua_ping);
  register_fn("InputBridge_NativeInit", (void*)&ib_lua_init);
  register_fn("InputBridge_NativePollIme", (void*)&ib_lua_poll_ime);
  register_fn("InputBridge_NativeSetFocus", (void*)&ib_lua_set_focus);

  g_lua_registered = 1;
  log_line("registered Lua functions: InputBridge_Native*");
}

static int install_hook_minhook(void) {
  MH_STATUS status;
  char msg[256];
  int primary_ok = 0;

  if (g_hook_installed || g_hook_reload_installed) return 1;

  status = MH_Initialize();
  if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED) {
    _snprintf(msg, sizeof(msg) - 1, "hook install failed: MH_Initialize %d", (int)status);
    msg[sizeof(msg) - 1] = '\0';
    log_line(msg);
    return 0;
  }

  status = MH_CreateHook(
    (LPVOID)(uintptr_t)WOW_ADDR_BOOTSTRAP_INIT,
    (LPVOID)&hook_bootstrap_init,
    &g_orig_bootstrap_init
  );
  if (status != MH_OK) {
    _snprintf(msg, sizeof(msg) - 1, "hook install failed: MH_CreateHook init %d", (int)status);
    msg[sizeof(msg) - 1] = '\0';
    log_line(msg);
  } else {
    status = MH_EnableHook((LPVOID)(uintptr_t)WOW_ADDR_BOOTSTRAP_INIT);
    if (status != MH_OK) {
      _snprintf(msg, sizeof(msg) - 1, "hook install failed: MH_EnableHook init %d", (int)status);
      msg[sizeof(msg) - 1] = '\0';
      log_line(msg);
    } else {
      primary_ok = 1;
      g_hook_installed = 1;
      log_line("hook installed: bootstrap init (0x490250)");
    }
  }

  status = MH_CreateHook(
    (LPVOID)(uintptr_t)WOW_ADDR_BOOTSTRAP_RELOAD,
    (LPVOID)&hook_bootstrap_reload,
    &g_orig_bootstrap_reload
  );
  if (status != MH_OK) {
    _snprintf(msg, sizeof(msg) - 1, "secondary hook skipped: MH_CreateHook reload %d", (int)status);
    msg[sizeof(msg) - 1] = '\0';
    log_line(msg);
  } else {
    status = MH_EnableHook((LPVOID)(uintptr_t)WOW_ADDR_BOOTSTRAP_RELOAD);
    if (status != MH_OK) {
      _snprintf(msg, sizeof(msg) - 1, "secondary hook skipped: MH_EnableHook reload %d", (int)status);
      msg[sizeof(msg) - 1] = '\0';
      log_line(msg);
    } else {
      g_hook_reload_installed = 1;
      log_line("hook installed: bootstrap reload (0x4908C0)");
    }
  }

  if (!primary_ok && !g_hook_reload_installed) {
    log_line("no bootstrap hook installed; Lua exports unavailable");
  }
  return primary_ok ? 1 : (g_hook_reload_installed ? 1 : 0);
}

static void uninstall_hook_minhook(void) {
  if (g_hook_reload_installed) {
    MH_DisableHook((LPVOID)(uintptr_t)WOW_ADDR_BOOTSTRAP_RELOAD);
    MH_RemoveHook((LPVOID)(uintptr_t)WOW_ADDR_BOOTSTRAP_RELOAD);
  }
  if (g_hook_installed) {
    MH_DisableHook((LPVOID)(uintptr_t)WOW_ADDR_BOOTSTRAP_INIT);
    MH_RemoveHook((LPVOID)(uintptr_t)WOW_ADDR_BOOTSTRAP_INIT);
  }
  if (g_hook_installed || g_hook_reload_installed) {
    MH_Uninitialize();
  }
  g_orig_bootstrap_init = NULL;
  g_orig_bootstrap_reload = NULL;
  g_hook_installed = 0;
  g_hook_reload_installed = 0;
  g_lua_registered = 0;
}

static void __cdecl hook_bootstrap_init(void) {
  wow_bootstrap_init_t original = (wow_bootstrap_init_t)g_orig_bootstrap_init;
  if (original) {
    original();
  }
  register_lua_functions_once();
}

static void __cdecl hook_bootstrap_reload(void) {
  wow_bootstrap_init_t original = (wow_bootstrap_init_t)g_orig_bootstrap_reload;
  if (original) {
    original();
  }
  register_lua_functions_once();
}

static DWORD WINAPI worker_thread(LPVOID unused) {
  WSADATA wsa;
  (void)unused;

  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    log_line("WSAStartup failed");
    return 0;
  }

  lock_state();
  apply_socket_config_locked();
  unlock_state();

  while (InterlockedCompareExchange(&g_running, 1, 1) == 1) {
    process_network();
    Sleep(20);
  }

  lock_state();
  close_socket_locked();
  unlock_state();
  WSACleanup();
  return 0;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved) {
  (void)reserved;
  if (reason == DLL_PROCESS_ATTACH) {
    char msg[128];
    init_paths();
    InitializeCriticalSection(&g_lock);
    InterlockedExchange(&g_lock_ready, 1);
    DisableThreadLibraryCalls(module);
    install_hook_minhook();

    InterlockedExchange(&g_running, 1);
    g_worker = CreateThread(NULL, 0, worker_thread, NULL, 0, NULL);

    _snprintf(msg, sizeof(msg) - 1, "InputBridge attached %s", INPUTBRIDGE_BUILD_TAG);
    msg[sizeof(msg) - 1] = '\0';
    log_line(msg);
  } else if (reason == DLL_PROCESS_DETACH) {
    InterlockedExchange(&g_running, 0);
    if (g_worker) {
      WaitForSingleObject(g_worker, 2000);
      CloseHandle(g_worker);
      g_worker = NULL;
    }
    uninstall_hook_minhook();

    if (InterlockedCompareExchange(&g_lock_ready, 1, 1) == 1) {
      lock_state();
      close_socket_locked();
      g_ime_payload_len = 0;
      g_ime_payload[0] = '\0';
      unlock_state();
      InterlockedExchange(&g_lock_ready, 0);
      DeleteCriticalSection(&g_lock);
    }
  }
  return TRUE;
}
