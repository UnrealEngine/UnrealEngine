// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Engine glue header: the NDK's android_native_app_glue.h, unchanged, plus the engine extensions below.
// UEBuildAndroid.cs puts this directory ahead of $NDKROOT/sources/android/native_app_glue on the system include path,
// so every #include <android_native_app_glue.h> (engine, plugins, licensee code) lands here and gets the NDK
// declarations (struct android_app, APP_CMD_*, LOOPER_ID_*, android_main) exactly as the NDK defines them.
// The implementation that replaces the NDK's android_native_app_glue.c is Launch/Private/Android/AndroidNativeAppGlue.cpp.

#pragma once

// What the engine extensions below use, included directly: when this header is reached by a module-relative path
// instead of the system include path (e.g. a standalone header compile), #include_next does not reach the NDK header.
#include <stddef.h>
#include <stdint.h>
#include <android/input.h>
#include <android/looper.h>
#include <android/native_activity.h>
#include <android/native_window.h>

// UBT's standalone header compile (UE_DIRECT_HEADER_COMPILE) reaches this file by an absolute or module path, where
// #include_next is an error (-Winclude-next-absolute-path) and could not find the NDK header anyway.
#ifndef UE_DIRECT_HEADER_COMPILE
#include_next <android_native_app_glue.h>
#endif

// Declared by the NDK header too; repeated for the same standalone case.
struct android_app;

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------------------------------------
 * Unreal Engine extensions
 *
 * Differences from the NDK glue (all configurable; UE_AndroidAppGlue_GetLegacyConfig restores NDK behaviour):
 * - Commands carry their payload (window, input queue) and a sequence number. android_app::window / pendingWindow
 *   are written only by the event thread, from the command being executed, so they always describe that command.
 * - Window references are owned by the command (ANativeWindow_acquire on the UI thread), so a window cannot be
 *   freed by the framework before the event thread has seen INIT_WINDOW / TERM_WINDOW.
 * - UI-thread waits are per-command and bounded (monotonic clock). Lifecycle and INIT_WINDOW do not wait;
 *   TERM_WINDOW waits up to windowDestroyedWaitMs; the NDK waited unbounded for all of them.
 * - Optional InputWorker thread owns the AInputQueue: events are finished immediately with the application's
 *   decision and a copy is forwarded to the event thread, so a busy event thread cannot cause input ANRs.
 * - Queued INIT/TERM pairs for the same window and duplicate resize/redraw/config commands are coalesced.
 * - No ALooper is created on the android_main thread; the event thread attaches with UE_AndroidAppGlue_AttachEventLooper.
 * ------------------------------------------------------------------------------------------------ */

#define UE_ANDROID_APP_GLUE 1

/** Wait forever, as the NDK glue does. */
#define UE_ANDROID_GLUE_WAIT_UNBOUNDED (-1)

/** Largest input copy the InputWorker forwards; must stay <= PIPE_BUF so pipe writes are atomic. */
#define UE_ANDROID_GLUE_MAX_INPUT_COPY 1024

typedef struct UE_AndroidAppGlueConfig
{
    /** START/RESUME/PAUSE/STOP: wait for the event thread to dequeue. NDK: unbounded. Engine: 0. */
    int32_t lifecycleWaitMs;
    /** INIT_WINDOW: wait for dequeue. NDK: unbounded. Engine: 0 (the command holds its own window ref). */
    int32_t windowCreatedWaitMs;
    /** TERM_WINDOW: wait for the event thread to finish handling it. NDK: unbounded. Engine: 2000. */
    int32_t windowDestroyedWaitMs;
    /** SAVE_STATE: wait for completion and return savedState. NDK: unbounded. Engine: 0 (no saved state). */
    int32_t saveStateWaitMs;
    /** DESTROY: NDK waits until android_main returns. Engine: 2000, then onDestroyTimedOut and _exit(0). */
    int32_t destroyWaitMs;
    /** Report waits at least this long through onWaitFinished. */
    int32_t slowWaitReportMs;
    /** Coalesce queued commands that are made redundant by a later one. */
    int32_t bCoalesceCommands;
    /** Forward onNativeWindowResized as APP_CMD_WINDOW_RESIZED. */
    int32_t bForwardWindowResized;
    /** Use the InputWorker thread (requires inputDecide + inputProcess hooks). Fixed at creation. */
    int32_t bInputWorker;
} UE_AndroidAppGlueConfig;

typedef struct UE_AndroidAppGlueHooks
{
    /** UI thread, before waiting on TERM_WINDOW: lets the renderer stop using the window at its next safe point. */
    void (*onWindowGoingAway)(struct android_app* app, ANativeWindow* window);
    /** UI thread, after a wait that took >= slowWaitReportMs or hit its deadline. Called without glue locks held. */
    void (*onWaitFinished)(struct android_app* app, int8_t cmd, int32_t waitedMs, int32_t timedOut);
    /** UI thread, when destroyWaitMs expires: exit the process the application's way; the glue _exit(0)s if it returns. */
    void (*onDestroyTimedOut)(struct android_app* app);
    /**
     * InputWorker thread. Return 1 if handled, 0 for default (Java) dispatch. Must not block, call into Java, or touch
     * state owned by the event thread (thread-safe globals are fine). Fill outCopy (inputCopySize bytes) and set
     * *outPost to forward it to inputProcess.
     */
    int32_t (*inputDecide)(struct android_app* app, const AInputEvent* event, void* outCopy, int32_t* outPost);
    /** Event thread: process a copy produced by inputDecide. */
    void (*inputProcess)(struct android_app* app, const void* copy);
    size_t inputCopySize;
} UE_AndroidAppGlueHooks;

typedef struct UE_AndroidAppGlueStats
{
    uint32_t waitTimeouts;
    uint32_t coalescedCommands;
    uint32_t droppedInputEvents;    /* only once ~4MB of copies are backlogged behind a wedged event thread */
    int32_t maxWaitMs;
} UE_AndroidAppGlueStats;

/**
 * Implemented by the application (weak default: engine defaults, no hooks). Called on the UI thread inside
 * ANativeActivity_onCreate, before any activity callback can reach the glue. Engine config is not loaded yet.
 */
void UE_AndroidAppGlue_GetInitialSettings(UE_AndroidAppGlueConfig* outConfig, UE_AndroidAppGlueHooks* outHooks);

void UE_AndroidAppGlue_GetDefaultConfig(UE_AndroidAppGlueConfig* outConfig);
void UE_AndroidAppGlue_GetLegacyConfig(UE_AndroidAppGlueConfig* outConfig);

/** Any thread. bInputWorker is ignored after creation. */
void UE_AndroidAppGlue_SetConfig(struct android_app* app, const UE_AndroidAppGlueConfig* config);
void UE_AndroidAppGlue_GetStats(struct android_app* app, UE_AndroidAppGlueStats* outStats);

/**
 * Event thread: prepares this thread's ALooper with the command source (LOOPER_ID_MAIN) and, with the InputWorker,
 * the forwarded-input source (LOOPER_ID_INPUT), and sets app->looper. Poll it and call source->process as usual.
 */
ALooper* UE_AndroidAppGlue_AttachEventLooper(struct android_app* app);

#ifdef __cplusplus
}
#endif
