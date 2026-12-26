/* sichttest_control.h — interface S of the DLL SichttestControl (C).
 *
 * The only binding boundary between the application under test and the tester
 * Sichttest.exe. Description: docs/Specification.md §3 to §5.
 *
 * Principles: C types only; strings are UTF-8, null-terminated; memory never
 * changes owner (what the DLL returns is valid until the next call or the end of
 * the callback; what the application passes in, the DLL copies at once); every
 * structure starts with its size; no call throws.
 *
 * The application does not link against the DLL, it loads it at run time (§8).
 */
#ifndef SICHTTEST_CONTROL_H
#define SICHTTEST_CONTROL_H

#include <stdint.h>

#define STS_S_MAJOR 2          /* version of interface S the application is compiled with */
#define STS_S_MINOR 0          /* 2.0: English names; the calls are those of S 1.1 */

#define STS_P_MAJOR 2          /* version of protocol P between DLL and tester */
#define STS_P_MINOR 0          /* 2.0: English names; the messages are those of P 1.1 */

/* The product version (tag of the repository) is not here: the DLL carries it, the
   application asks for it with sts_version(). When DLL and tester are built, it comes as
   the define STS_PRODUCT from Solution.json. */

#if defined(_WIN32) && defined(SichttestControl_EXPORTS)
#  define STS_API __declspec(dllexport)
#else
#  define STS_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sts_session sts_session;        /* opaque */
typedef struct sts_reply sts_reply;            /* opaque, lives only during the callback */

typedef enum {
    STS_OK = 0,            /* done */
    STS_ERROR = 1,         /* action known but failed (the text says why) */
    STS_UNKNOWN = 2,       /* the application does not know this action */
    STS_INVALID = 3,       /* arguments do not fit */
    STS_INCOMPATIBLE = 4,  /* version S or P does not fit */
    STS_NO_TESTER = 5      /* no tester reachable */
} sts_status;

/* Flags of an action (sts_action.flags), meaning in §3. */
#define STS_ASKS_FIRST        0x1u   /* changes state that can be lost; the tester asks before */
#define STS_FIRST_RUN_ONLY    0x2u   /* tears down; skipped when a run is resumed */
#define STS_WAITS_FOR_HUMAN   0x4u   /* asks in the application; no time limit in the tester */
#define STS_ENDS_APPLICATION  0x8u   /* after the reply the application exits or restarts */

/* sts_state() */
#define STS_DISCONNECTED  0
#define STS_CONNECTING    1
#define STS_CONNECTED     2
#define STS_REJECTED      3

/* Callback of an action. Runs in the thread that calls sts_pump() — i.e. the GUI thread. */
typedef sts_status (*sts_callback)(void* user,
                                   const char* action,          /* name as registered */
                                   const char* arguments_json,  /* JSON object, UTF-8 */
                                   sts_reply* reply);           /* text for the tester */

typedef struct {
    uint32_t     size;           /* sizeof(sts_action) */
    const char*  name;           /* [a-z0-9_.], owned by the application */
    const char*  description;    /* one sentence, shown in the tester */
    const char*  parameters;     /* hint: "file=<path>" or similar, free text */
    uint32_t     flags;          /* STS_ASKS_FIRST | STS_FIRST_RUN_ONLY | STS_WAITS_FOR_HUMAN |
                                    STS_ENDS_APPLICATION */
    sts_callback callback;
    void*        user;
} sts_action;

typedef struct {
    uint32_t    size;            /* sizeof(sts_config) */
    uint16_t    s_major, s_minor;/* STS_S_MAJOR / STS_S_MINOR of the application */
    const char* application;     /* "MyApp" — the name the lists use */
    const char* version;         /* version of the application, goes into the test log */
    const char* project_file;    /* optional: path of the project file in a folder .sichttest; otherwise search rule §7 */
} sts_config;

/* Versions of the DLL, available without a session. Every pointer may be NULL. */
STS_API void       sts_version(uint16_t* s_major, uint16_t* s_minor,
                               uint16_t* p_major_min, uint16_t* p_major_max,
                               const char** product);                 /* "0.4.0" = tag of the repository */

/* Create a session; checks S (§5). Opens nothing yet. If it fails, sts_last_error(NULL)
   names the reason. */
STS_API sts_status sts_open(const sts_config* config, sts_session** session);
/* Register an action; before or after connecting (later ones are sent on). */
STS_API sts_status sts_register_action(sts_session* session, const sts_action* action);
/* Waker: called from the reader thread of the DLL as soon as something is waiting. May only
   post a nudge into the GUI thread (e.g. post an event). */
STS_API void       sts_set_waker(sts_session* session, void (*waker)(void* user), void* user);
/* Connect to the tester; starts it if none is listening. Returns at once, the result
   shows in the state. */
STS_API sts_status sts_connect(sts_session* session);
/* In the GUI thread: carry out waiting calls (callbacks run HERE). Returns their number. */
STS_API int        sts_pump(sts_session* session);
/* Attach a text to the reply (only inside the callback). */
STS_API void       sts_set_reply_text(sts_reply* reply, const char* text);
/* Free message to the tester; appears there in the status line and in the log. */
STS_API sts_status sts_notify(sts_session* session, const char* text);
/* Report a named state that the application sets up and tears down again (for example a test
   database). name: [a-z0-9_.]; standing: 0 or 1; text: free, may be NULL. Allowed at any time,
   also before sts_connect(): the DLL keeps the latest value per name and sends it on every
   change and after every connect. */
STS_API sts_status sts_report_state(sts_session* session, const char* name, int standing, const char* text);
/* Callback when an existing connection to the tester ends. orderly = 1: the tester said
   goodbye (it was closed); 0: connection lost. Runs like the callback of an action inside
   sts_pump(). The DLL does not reconnect by itself afterwards. */
STS_API void       sts_on_end(sts_session* session, void (*callback)(void* user, int orderly), void* user);
/* STS_DISCONNECTED, STS_CONNECTING, STS_CONNECTED or STS_REJECTED (version). */
STS_API int        sts_state(sts_session* session);
/* Reason of the last failure of this session. The text stays until a new failure replaces
   it; a success does not clear it. It is meaningful only right after a call that reported an
   error, or while the state is STS_DISCONNECTED or STS_REJECTED. */
STS_API const char* sts_last_error(sts_session* session);
/* Still writes out the goodbye (at most 2 s), then ends. Do not call from a callback. */
STS_API void       sts_close(sts_session* session);

#ifdef __cplusplus
}
#endif

#endif /* SICHTTEST_CONTROL_H */
