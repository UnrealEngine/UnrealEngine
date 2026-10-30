/*
 * Copyright (C) 2010 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * Modified by Epic Games, Inc. 2026. Changes: UI-thread waits are per command and bounded; commands carry their
 * window (with a reference) and a sequence number; redundant queued commands are coalesced; an optional input thread
 * owns the AInputQueue and forwards copies of events to the event thread; no looper on the android_main thread;
 * configuration, hook and statistics API (UE_AndroidAppGlue_*); startup failures abort; onDestroy timeout exits.
 * Modifications Copyright Epic Games, Inc. All Rights Reserved.
 */

// Engine-owned native activity glue, derived from NDK r27c (27.2.12479018) sources/android/native_app_glue/
// android_native_app_glue.c. TPS-approved against that release only: re-syncing from another NDK needs a new TPS review.
// Replaces the NDK file UBT used to force-add to Launch. Deliberately free of engine headers: it runs before
// the engine exists and must not depend on Core. Only compiled for Android (Private/Android).
// See android_native_app_glue.h for the behavioural differences.

#include <android_native_app_glue.h>

#include <jni.h>

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <android/log.h>

#include <atomic>
#include <deque>
#include <new>
#include <vector>

#define GLUE_LOGI(...) ((void)__android_log_print(ANDROID_LOG_INFO, "UEAppGlue", __VA_ARGS__))
#define GLUE_LOGW(...) ((void)__android_log_print(ANDROID_LOG_WARN, "UEAppGlue", __VA_ARGS__))
#define GLUE_LOGE(...) ((void)__android_log_print(ANDROID_LOG_ERROR, "UEAppGlue", __VA_ARGS__))

namespace UE::AndroidAppGlue::Private
{
	struct FCommand
	{
		int8_t Cmd = -1;
		bool bCancelled = false;
		ANativeWindow* Window = nullptr;    // +1 ref owned by the command
		AInputQueue* InputQueue = nullptr;  // legacy input path only
		uint64_t Seq = 0;
	};

	struct FWaitResult
	{
		int32_t WaitedMs = 0;
		bool bTimedOut = false;
		bool bWaited = false;
	};

	struct FInputWorker
	{
		pthread_t Thread{};
		AInputQueue* Queue = nullptr;
		int WakePipe[2] = {-1, -1};
		std::atomic<bool> bStop{false};
		bool bRunning = false;

		// InputWorker only. Copies the full InputPipe could not take, oldest first: dropping them could lose an up event
		// and leave a touch or key stuck down. Kept across worker restarts so the event thread still sees every up.
		std::vector<unsigned char> Backlog;
		size_t BacklogHead = 0;
		bool bWaitingForPipe = false;
	};

	// ~10k copies of the engine's ~350-byte FAndroidInputEventCopy; past this the event thread is wedged for good.
	constexpr size_t InputBacklogMaxBytes = 4 * 1024 * 1024;
	constexpr int LOOPER_ID_INPUT_PIPE_WRITABLE = LOOPER_ID_USER + 1;

	struct FAppState
	{
		// First member, so android_app* and FAppState* convert both ways; plugins only ever see android_app.
		android_app App;

		UE_AndroidAppGlueHooks Hooks{};
		UE_AndroidAppGlueConfig Config{};   // guarded by App.mutex
		bool bInputWorkerActive = false;    // fixed at creation

		std::deque<FCommand> Queue;         // guarded by App.mutex; one msgwrite byte per entry
		uint64_t NextSeq = 0;               // guarded by App.mutex
		uint64_t DequeuedSeq = 0;           // guarded by App.mutex
		uint64_t CompletedSeq = 0;          // guarded by App.mutex
		FCommand Current;                   // event thread only

		ANativeWindow* UiWindow = nullptr;  // UI thread only: the window the framework last gave us

		int InputPipe[2] = {-1, -1};        // InputWorker -> event thread copies
		FInputWorker InputWorker;

		std::atomic<uint32_t> WaitTimeouts{0};
		std::atomic<uint32_t> CoalescedCommands{0};
		std::atomic<uint32_t> DroppedInputEvents{0};
		std::atomic<int32_t> MaxWaitMs{0};
	};

	static FAppState* ToState(android_app* App)
	{
		return reinterpret_cast<FAppState*>(App);
	}

	static FAppState* ToState(ANativeActivity* Activity)
	{
		return reinterpret_cast<FAppState*>(Activity->instance);
	}

	static int64_t MonotonicNowMs()
	{
		timespec Now;
		clock_gettime(CLOCK_MONOTONIC, &Now);
		return int64_t(Now.tv_sec) * 1000 + Now.tv_nsec / 1000000;
	}

	static bool IsCoalescableDuplicate(int8_t Cmd)
	{
		return Cmd == APP_CMD_WINDOW_RESIZED || Cmd == APP_CMD_WINDOW_REDRAW_NEEDED
			|| Cmd == APP_CMD_CONFIG_CHANGED || Cmd == APP_CMD_CONTENT_RECT_CHANGED || Cmd == APP_CMD_LOW_MEMORY;
	}

	// Caller holds App.mutex. If the event thread never saw this window (its INIT is still queued), cancels that INIT and
	// anything queued for the window since, and returns true: no TERM_WINDOW is needed.
	static bool CancelUnseenWindow(FAppState* State, ANativeWindow* Window)
	{
		if (!State->Config.bCoalesceCommands)
		{
			return false;
		}
		for (auto It = State->Queue.begin(); It != State->Queue.end(); ++It)
		{
			if (!It->bCancelled && It->Cmd == APP_CMD_INIT_WINDOW && It->Window == Window)
			{
				for (auto Later = It; Later != State->Queue.end(); ++Later)
				{
					if (Later == It || Later->Cmd == APP_CMD_WINDOW_RESIZED || Later->Cmd == APP_CMD_WINDOW_REDRAW_NEEDED)
					{
						Later->bCancelled = true;
						State->CoalescedCommands.fetch_add(1, std::memory_order_relaxed);
					}
				}
				return true;
			}
		}
		return false;
	}

	// Caller holds App.mutex. Returns the sequence to wait on, or 0 if the command was coalesced away.
	static uint64_t PostCommand(FAppState* State, int8_t Cmd, ANativeWindow* Window = nullptr, AInputQueue* InputQueue = nullptr)
	{
		if (Cmd == APP_CMD_TERM_WINDOW && CancelUnseenWindow(State, Window))
		{
			return 0;
		}
		if (State->Config.bCoalesceCommands)
		{
			if (IsCoalescableDuplicate(Cmd))
			{
				for (const FCommand& Queued : State->Queue)
				{
					if (!Queued.bCancelled && Queued.Cmd == Cmd)
					{
						State->CoalescedCommands.fetch_add(1, std::memory_order_relaxed);
						return Queued.Seq;
					}
				}
			}
		}

		if (Window != nullptr)
		{
			ANativeWindow_acquire(Window);
		}

		FCommand Command;
		Command.Cmd = Cmd;
		Command.Window = Window;
		Command.InputQueue = InputQueue;
		Command.Seq = ++State->NextSeq;
		State->Queue.push_back(Command);

		if (write(State->App.msgwrite, &Cmd, sizeof(Cmd)) != sizeof(Cmd))
		{
			GLUE_LOGE("Failure writing android_app cmd: %s", strerror(errno));
		}
		return Command.Seq;
	}

	// Caller holds App.mutex. The only place the UI thread blocks on the event thread.
	static FWaitResult WaitForCommand(FAppState* State, uint64_t Seq, bool bUntilCompleted, int32_t TimeoutMs)
	{
		FWaitResult Result;
		if (Seq == 0 || TimeoutMs == 0)
		{
			return Result;
		}

		auto IsDone = [State, Seq, bUntilCompleted]()
		{
			return (bUntilCompleted ? State->CompletedSeq : State->DequeuedSeq) >= Seq;
		};

		const int64_t StartMs = MonotonicNowMs();
		Result.bWaited = !IsDone();
		if (TimeoutMs < 0)
		{
			while (!IsDone())
			{
				pthread_cond_wait(&State->App.cond, &State->App.mutex);
			}
		}
		else
		{
			// App.cond uses CLOCK_MONOTONIC (see CreateApp), so wall-clock changes cannot stretch the deadline.
			timespec Deadline;
			clock_gettime(CLOCK_MONOTONIC, &Deadline);
			Deadline.tv_sec += TimeoutMs / 1000;
			Deadline.tv_nsec += (TimeoutMs % 1000) * 1000000L;
			if (Deadline.tv_nsec >= 1000000000L)
			{
				Deadline.tv_sec += 1;
				Deadline.tv_nsec -= 1000000000L;
			}
			while (!IsDone())
			{
				if (pthread_cond_timedwait(&State->App.cond, &State->App.mutex, &Deadline) == ETIMEDOUT)
				{
					Result.bTimedOut = !IsDone();
					break;
				}
			}
		}

		Result.WaitedMs = int32_t(MonotonicNowMs() - StartMs);
		if (Result.bTimedOut)
		{
			State->WaitTimeouts.fetch_add(1, std::memory_order_relaxed);
		}
		int32_t PrevMax = State->MaxWaitMs.load(std::memory_order_relaxed);
		while (Result.WaitedMs > PrevMax && !State->MaxWaitMs.compare_exchange_weak(PrevMax, Result.WaitedMs))
		{
		}
		return Result;
	}

	// Called after App.mutex is released: hooks may log, take engine locks, etc.
	static void ReportWait(FAppState* State, int8_t Cmd, const FWaitResult& Result, int32_t ReportThresholdMs)
	{
		if (!Result.bWaited)
		{
			return;
		}
		if (Result.bTimedOut)
		{
			GLUE_LOGW("cmd %d: event thread did not respond within %d ms; continuing", Cmd, Result.WaitedMs);
		}
		if (State->Hooks.onWaitFinished && (Result.bTimedOut || Result.WaitedMs >= ReportThresholdMs))
		{
			State->Hooks.onWaitFinished(&State->App, Cmd, Result.WaitedMs, Result.bTimedOut ? 1 : 0);
		}
	}

	// Posts a command and waits per policy; the common shape of every activity callback.
	static void PostAndWait(FAppState* State, int8_t Cmd, bool bUntilCompleted, int32_t UE_AndroidAppGlueConfig::*WaitMember,
		ANativeWindow* Window = nullptr, AInputQueue* InputQueue = nullptr)
	{
		pthread_mutex_lock(&State->App.mutex);
		const uint64_t Seq = PostCommand(State, Cmd, Window, InputQueue);
		const int32_t TimeoutMs = WaitMember ? State->Config.*WaitMember : 0;
		const int32_t ReportMs = State->Config.slowWaitReportMs;
		const FWaitResult Result = WaitForCommand(State, Seq, bUntilCompleted, TimeoutMs);
		pthread_mutex_unlock(&State->App.mutex);
		ReportWait(State, Cmd, Result, ReportMs);
	}

	static void FreeSavedState(android_app* App)
	{
		pthread_mutex_lock(&App->mutex);
		if (App->savedState != nullptr)
		{
			free(App->savedState);
			App->savedState = nullptr;
			App->savedStateSize = 0;
		}
		pthread_mutex_unlock(&App->mutex);
	}

	// ---------------------------------------------------------------------------------------------
	// InputWorker: owns the AInputQueue so events are always finished promptly, whatever the event thread is doing.
	// ---------------------------------------------------------------------------------------------

	// Non-blocking: a wedged event thread must never stall input finishing (that is the ANR we are avoiding).
	// Records are <= PIPE_BUF, so a write is all or nothing.
	static bool WriteInputCopy(FAppState* State, const unsigned char* Copy)
	{
		return write(State->InputPipe[1], Copy, State->Hooks.inputCopySize) == (ssize_t)State->Hooks.inputCopySize;
	}

	static void PostInputCopy(FAppState* State, const unsigned char* Copy)
	{
		FInputWorker& Worker = State->InputWorker;
		const size_t Size = State->Hooks.inputCopySize;
		if (Worker.Backlog.empty() && WriteInputCopy(State, Copy))
		{
			return;
		}
		if (Worker.Backlog.size() - Worker.BacklogHead + Size > InputBacklogMaxBytes)
		{
			State->DroppedInputEvents.fetch_add(1, std::memory_order_relaxed);
			return;
		}
		Worker.Backlog.insert(Worker.Backlog.end(), Copy, Copy + Size);
	}

	// Writes as much of the backlog as the pipe takes, and polls for the pipe draining only while some is left.
	static void FlushInputBacklog(FAppState* State, ALooper* Looper)
	{
		FInputWorker& Worker = State->InputWorker;
		const size_t Size = State->Hooks.inputCopySize;
		while (Worker.BacklogHead < Worker.Backlog.size() && WriteInputCopy(State, &Worker.Backlog[Worker.BacklogHead]))
		{
			Worker.BacklogHead += Size;
		}
		if (Worker.BacklogHead == Worker.Backlog.size())
		{
			Worker.Backlog.clear();
			Worker.BacklogHead = 0;
		}
		else if (Worker.BacklogHead * 2 >= Worker.Backlog.size())
		{
			Worker.Backlog.erase(Worker.Backlog.begin(), Worker.Backlog.begin() + Worker.BacklogHead);
			Worker.BacklogHead = 0;
		}

		const bool bWait = !Worker.Backlog.empty();
		if (bWait != Worker.bWaitingForPipe)
		{
			if (bWait)
			{
				ALooper_addFd(Looper, State->InputPipe[1], LOOPER_ID_INPUT_PIPE_WRITABLE, ALOOPER_EVENT_OUTPUT, nullptr, nullptr);
			}
			else
			{
				ALooper_removeFd(Looper, State->InputPipe[1]);
			}
			Worker.bWaitingForPipe = bWait;
		}
	}

	static void* InputWorkerMain(void* Param)
	{
		FAppState* State = static_cast<FAppState*>(Param);
		FInputWorker& Worker = State->InputWorker;
		pthread_setname_np(pthread_self(), "InputWorker");

		ALooper* Looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
		AInputQueue_attachLooper(Worker.Queue, Looper, LOOPER_ID_INPUT, nullptr, nullptr);
		ALooper_addFd(Looper, Worker.WakePipe[0], LOOPER_ID_USER, ALOOPER_EVENT_INPUT, nullptr, nullptr);
		FlushInputBacklog(State, Looper);

		alignas(16) unsigned char Copy[UE_ANDROID_GLUE_MAX_INPUT_COPY];
		while (!Worker.bStop.load(std::memory_order_acquire))
		{
			const int Ident = ALooper_pollOnce(-1, nullptr, nullptr, nullptr);
			if (Ident == LOOPER_ID_INPUT)
			{
				AInputEvent* Event = nullptr;
				while (AInputQueue_getEvent(Worker.Queue, &Event) >= 0)
				{
					if (AInputQueue_preDispatchEvent(Worker.Queue, Event))
					{
						continue;
					}

					int32_t bPost = 0;
					const int32_t Handled = State->Hooks.inputDecide(&State->App, Event, Copy, &bPost);
					AInputQueue_finishEvent(Worker.Queue, Event, Handled);
					if (bPost)
					{
						PostInputCopy(State, Copy);
					}
				}
			}
			if (Worker.bWaitingForPipe || !Worker.Backlog.empty())
			{
				FlushInputBacklog(State, Looper);
			}
		}

		if (Worker.bWaitingForPipe)
		{
			ALooper_removeFd(Looper, State->InputPipe[1]);
			Worker.bWaitingForPipe = false;
		}
		ALooper_removeFd(Looper, Worker.WakePipe[0]);
		AInputQueue_detachLooper(Worker.Queue);
		return nullptr;
	}

	static void StartInputWorker(FAppState* State, AInputQueue* Queue)
	{
		FInputWorker& Worker = State->InputWorker;
		Worker.Queue = Queue;
		Worker.bStop.store(false, std::memory_order_release);
		if (pipe2(Worker.WakePipe, O_CLOEXEC) != 0)
		{
			GLUE_LOGE("InputWorker wake pipe: %s", strerror(errno));
			Worker.Queue = nullptr;
			return;
		}
		const int Error = pthread_create(&Worker.Thread, nullptr, InputWorkerMain, State);
		if (Error != 0)
		{
			// Only under resource exhaustion; input goes unconsumed, but nothing leaks and StopInputWorker stays a no-op.
			GLUE_LOGE("InputWorker thread: %s", strerror(Error));
			close(Worker.WakePipe[0]);
			close(Worker.WakePipe[1]);
			Worker.WakePipe[0] = Worker.WakePipe[1] = -1;
			Worker.Queue = nullptr;
			return;
		}
		Worker.bRunning = true;
	}

	// UI thread, from onInputQueueDestroyed: the queue is only valid until we return. The worker never blocks
	// on anything but its looper, so this join is short.
	static void StopInputWorker(FAppState* State)
	{
		FInputWorker& Worker = State->InputWorker;
		if (!Worker.bRunning)
		{
			return;
		}
		Worker.bStop.store(true, std::memory_order_release);
		const char Wake = 1;
		const ssize_t Written = write(Worker.WakePipe[1], &Wake, 1);
		(void)Written;
		pthread_join(Worker.Thread, nullptr);
		close(Worker.WakePipe[0]);
		close(Worker.WakePipe[1]);
		Worker.WakePipe[0] = Worker.WakePipe[1] = -1;
		Worker.Queue = nullptr;
		Worker.bRunning = false;
	}

	// Event thread: drain forwarded copies. Writes are whole records (<= PIPE_BUF), so reads are too.
	static void ProcessForwardedInput(android_app* App, android_poll_source*)
	{
		FAppState* State = ToState(App);
		alignas(16) unsigned char Copy[UE_ANDROID_GLUE_MAX_INPUT_COPY];
		while (read(State->InputPipe[0], Copy, State->Hooks.inputCopySize) == (ssize_t)State->Hooks.inputCopySize)
		{
			State->Hooks.inputProcess(App, Copy);
		}
	}

	// Event thread, NDK-compatible path (InputWorker disabled).
	static void ProcessQueuedInput(android_app* App, android_poll_source*)
	{
		// A poll batch can still hold a readiness response for a queue pre_exec just detached.
		if (App->inputQueue == nullptr)
		{
			return;
		}
		AInputEvent* Event = nullptr;
		while (AInputQueue_getEvent(App->inputQueue, &Event) >= 0)
		{
			if (AInputQueue_preDispatchEvent(App->inputQueue, Event))
			{
				continue;
			}
			int32_t Handled = 0;
			if (App->onInputEvent != nullptr)
			{
				Handled = App->onInputEvent(App, Event);
			}
			AInputQueue_finishEvent(App->inputQueue, Event, Handled);
		}
	}

	static void ProcessCommand(android_app* App, android_poll_source*)
	{
		const int8_t Cmd = android_app_read_cmd(App);
		if (Cmd < 0)
		{
			// Coalesced away (or read failure): still complete it so nobody waits on it.
			android_app_post_exec_cmd(App, Cmd);
			return;
		}
		android_app_pre_exec_cmd(App, Cmd);
		if (App->onAppCmd != nullptr)
		{
			App->onAppCmd(App, Cmd);
		}
		android_app_post_exec_cmd(App, Cmd);
	}

	static void DestroyApp(android_app* App)
	{
		FreeSavedState(App);
		pthread_mutex_lock(&App->mutex);
		if (App->inputQueue != nullptr)
		{
			AInputQueue_detachLooper(App->inputQueue);
		}
		AConfiguration_delete(App->config);
		App->destroyed = 1;
		pthread_cond_broadcast(&App->cond);
		pthread_mutex_unlock(&App->mutex);
		// Can't touch the app after this unless onDestroy has given up waiting (it then never frees it).
	}

	static void* AppEntry(void* Param)
	{
		android_app* App = static_cast<android_app*>(Param);

		App->config = AConfiguration_new();
		AConfiguration_fromAssetManager(App->config, App->activity->assetManager);

		App->cmdPollSource.id = LOOPER_ID_MAIN;
		App->cmdPollSource.app = App;
		App->cmdPollSource.process = ProcessCommand;
		App->inputPollSource.id = LOOPER_ID_INPUT;
		App->inputPollSource.app = App;
		App->inputPollSource.process = ToState(App)->bInputWorkerActive ? ProcessForwardedInput : ProcessQueuedInput;

		// Unlike the NDK glue, no looper is prepared here: UE runs the game on this thread and processes
		// commands on its event thread, which calls UE_AndroidAppGlue_AttachEventLooper.

		pthread_mutex_lock(&App->mutex);
		App->running = 1;
		pthread_cond_broadcast(&App->cond);
		pthread_mutex_unlock(&App->mutex);

		android_main(App);

		DestroyApp(App);
		return nullptr;
	}

	static android_app* CreateApp(ANativeActivity* Activity, void* SavedState, size_t SavedStateSize)
	{
		FAppState* State = new (std::nothrow) FAppState();
		if (State == nullptr)
		{
			return nullptr;
		}
		android_app* App = &State->App;
		memset(App, 0, sizeof(*App));
		App->activity = Activity;

		UE_AndroidAppGlue_GetDefaultConfig(&State->Config);
		UE_AndroidAppGlue_GetInitialSettings(&State->Config, &State->Hooks);
		State->bInputWorkerActive = State->Config.bInputWorker && State->Hooks.inputDecide && State->Hooks.inputProcess
			&& State->Hooks.inputCopySize > 0 && State->Hooks.inputCopySize <= UE_ANDROID_GLUE_MAX_INPUT_COPY;

		pthread_mutex_init(&App->mutex, nullptr);
		pthread_condattr_t CondAttr;
		pthread_condattr_init(&CondAttr);
		pthread_condattr_setclock(&CondAttr, CLOCK_MONOTONIC);
		pthread_cond_init(&App->cond, &CondAttr);
		pthread_condattr_destroy(&CondAttr);

		if (SavedState != nullptr)
		{
			App->savedState = malloc(SavedStateSize);
			if (App->savedState != nullptr)
			{
				App->savedStateSize = SavedStateSize;
				memcpy(App->savedState, SavedState, SavedStateSize);
			}
		}

		// The NDK glue returns null here, and every callback then dereferences the null instance; without the command
		// pipe or the app thread there is no app to run, so fail loudly instead.
		int MsgPipe[2];
		if (pipe2(MsgPipe, O_CLOEXEC) != 0)
		{
			GLUE_LOGE("could not create pipe: %s", strerror(errno));
			abort();
		}
		App->msgread = MsgPipe[0];
		App->msgwrite = MsgPipe[1];

		if (State->bInputWorkerActive)
		{
			// Write end non-blocking (never stall the InputWorker); read end non-blocking so the drain loop terminates.
			if (pipe2(State->InputPipe, O_CLOEXEC | O_NONBLOCK) != 0)
			{
				GLUE_LOGE("could not create input pipe: %s", strerror(errno));
				State->bInputWorkerActive = false;
			}
		}
		GLUE_LOGI("created: inputWorker=%d windowDestroyedWaitMs=%d lifecycleWaitMs=%d", State->bInputWorkerActive,
			State->Config.windowDestroyedWaitMs, State->Config.lifecycleWaitMs);

		pthread_attr_t Attr;
		pthread_attr_init(&Attr);
		pthread_attr_setdetachstate(&Attr, PTHREAD_CREATE_DETACHED);
		const int ThreadError = pthread_create(&App->thread, &Attr, AppEntry, App);
		pthread_attr_destroy(&Attr);
		if (ThreadError != 0)
		{
			GLUE_LOGE("could not create app thread: %s", strerror(ThreadError));
			abort();
		}

		pthread_mutex_lock(&App->mutex);
		while (!App->running)
		{
			pthread_cond_wait(&App->cond, &App->mutex);
		}
		pthread_mutex_unlock(&App->mutex);

		return App;
	}

	// ---------------------------------------------------------------------------------------------
	// ANativeActivity callbacks (UI thread)
	// ---------------------------------------------------------------------------------------------

	static void OnDestroy(ANativeActivity* Activity)
	{
		FAppState* State = ToState(Activity);
		android_app* App = &State->App;

		pthread_mutex_lock(&App->mutex);
		PostCommand(State, APP_CMD_DESTROY);
		const int32_t TimeoutMs = State->Config.destroyWaitMs;
		const int64_t StartMs = MonotonicNowMs();
		bool bTimedOut = false;
		if (TimeoutMs < 0)
		{
			while (!App->destroyed)
			{
				pthread_cond_wait(&App->cond, &App->mutex);
			}
		}
		else
		{
			timespec Deadline;
			clock_gettime(CLOCK_MONOTONIC, &Deadline);
			Deadline.tv_sec += TimeoutMs / 1000;
			Deadline.tv_nsec += (TimeoutMs % 1000) * 1000000L;
			if (Deadline.tv_nsec >= 1000000000L)
			{
				Deadline.tv_sec += 1;
				Deadline.tv_nsec -= 1000000000L;
			}
			while (!App->destroyed && !bTimedOut)
			{
				bTimedOut = pthread_cond_timedwait(&App->cond, &App->mutex, &Deadline) == ETIMEDOUT;
			}
		}
		const bool bDestroyed = App->destroyed != 0;
		pthread_mutex_unlock(&App->mutex);

		if (!bDestroyed)
		{
			// The app would have exited on APP_CMD_DESTROY (UE force-quits there) had its event thread been free.
			// Returning would leave it running in a process that can get a second ANativeActivity_onCreate.
			GLUE_LOGW("onDestroy: android_main still running after %d ms; exiting the process",
				int32_t(MonotonicNowMs() - StartMs));
			if (State->Hooks.onDestroyTimedOut != nullptr)
			{
				State->Hooks.onDestroyTimedOut(App);
			}
			_exit(0);
		}

		StopInputWorker(State);
		close(App->msgread);
		close(App->msgwrite);
		if (State->InputPipe[0] >= 0)
		{
			close(State->InputPipe[0]);
			close(State->InputPipe[1]);
		}
		pthread_cond_destroy(&App->cond);
		pthread_mutex_destroy(&App->mutex);
		delete State;
	}

	static void OnStart(ANativeActivity* Activity)
	{
		PostAndWait(ToState(Activity), APP_CMD_START, false, &UE_AndroidAppGlueConfig::lifecycleWaitMs);
	}

	static void OnResume(ANativeActivity* Activity)
	{
		PostAndWait(ToState(Activity), APP_CMD_RESUME, false, &UE_AndroidAppGlueConfig::lifecycleWaitMs);
	}

	static void OnPause(ANativeActivity* Activity)
	{
		PostAndWait(ToState(Activity), APP_CMD_PAUSE, false, &UE_AndroidAppGlueConfig::lifecycleWaitMs);
	}

	static void OnStop(ANativeActivity* Activity)
	{
		PostAndWait(ToState(Activity), APP_CMD_STOP, false, &UE_AndroidAppGlueConfig::lifecycleWaitMs);
	}

	static void* OnSaveInstanceState(ANativeActivity* Activity, size_t* OutLen)
	{
		FAppState* State = ToState(Activity);
		android_app* App = &State->App;
		*OutLen = 0;

		pthread_mutex_lock(&App->mutex);
		App->stateSaved = 0;
		const uint64_t Seq = PostCommand(State, APP_CMD_SAVE_STATE);
		const int32_t ReportMs = State->Config.slowWaitReportMs;
		const FWaitResult Result = WaitForCommand(State, Seq, true, State->Config.saveStateWaitMs);

		void* SavedState = nullptr;
		if (App->stateSaved && App->savedState != nullptr)
		{
			SavedState = App->savedState;
			*OutLen = App->savedStateSize;
			App->savedState = nullptr;
			App->savedStateSize = 0;
		}
		pthread_mutex_unlock(&App->mutex);

		ReportWait(State, APP_CMD_SAVE_STATE, Result, ReportMs);
		return SavedState;
	}

	static void OnConfigurationChanged(ANativeActivity* Activity)
	{
		PostAndWait(ToState(Activity), APP_CMD_CONFIG_CHANGED, false, nullptr);
	}

	static void OnContentRectChanged(ANativeActivity* Activity, const ARect* Rect)
	{
		FAppState* State = ToState(Activity);
		pthread_mutex_lock(&State->App.mutex);
		State->App.pendingContentRect = *Rect;
		PostCommand(State, APP_CMD_CONTENT_RECT_CHANGED);
		pthread_mutex_unlock(&State->App.mutex);
	}

	static void OnLowMemory(ANativeActivity* Activity)
	{
		PostAndWait(ToState(Activity), APP_CMD_LOW_MEMORY, false, nullptr);
	}

	static void OnWindowFocusChanged(ANativeActivity* Activity, int Focused)
	{
		PostAndWait(ToState(Activity), Focused ? APP_CMD_GAINED_FOCUS : APP_CMD_LOST_FOCUS, false, nullptr);
	}

	static void OnNativeWindowDestroyed(ANativeActivity* Activity, ANativeWindow* Window)
	{
		FAppState* State = ToState(Activity);
		State->UiWindow = nullptr;

		// Decided before onWindowGoingAway: a window the event thread never saw is cancelled outright, so the engine is
		// never told it is going away (it would keep that mark with no TERM_WINDOW to clear it). Once its INIT has been
		// dequeued it cannot be cancelled any more, so the PostAndWait below then always posts TERM_WINDOW.
		pthread_mutex_lock(&State->App.mutex);
		const bool bUnseen = CancelUnseenWindow(State, Window);
		pthread_mutex_unlock(&State->App.mutex);
		if (bUnseen)
		{
			return;
		}

		// Before waiting, so the renderer can bail at its next present instead of after its whole queue.
		if (State->Hooks.onWindowGoingAway)
		{
			State->Hooks.onWindowGoingAway(&State->App, Window);
		}

		// After a timeout the framework abandons the BufferQueue; UE keeps its own ref (FAndroidWindow::AcquireWindowRef)
		// and the command keeps one until TERM_WINDOW is processed, so the pointer stays valid.
		PostAndWait(State, APP_CMD_TERM_WINDOW, true, &UE_AndroidAppGlueConfig::windowDestroyedWaitMs, Window);
	}

	static void OnNativeWindowCreated(ANativeActivity* Activity, ANativeWindow* Window)
	{
		FAppState* State = ToState(Activity);
		if (State->UiWindow != nullptr && State->UiWindow != Window)
		{
			// The NDK glue terminates a window the framework never destroyed; keep that behaviour.
			OnNativeWindowDestroyed(Activity, State->UiWindow);
		}
		State->UiWindow = Window;
		PostAndWait(State, APP_CMD_INIT_WINDOW, false, &UE_AndroidAppGlueConfig::windowCreatedWaitMs, Window);
	}

	static void OnNativeWindowRedrawNeeded(ANativeActivity* Activity, ANativeWindow*)
	{
		PostAndWait(ToState(Activity), APP_CMD_WINDOW_REDRAW_NEEDED, false, nullptr);
	}

	static void OnNativeWindowResized(ANativeActivity* Activity, ANativeWindow*)
	{
		FAppState* State = ToState(Activity);
		pthread_mutex_lock(&State->App.mutex);
		const bool bForward = State->Config.bForwardWindowResized != 0;
		pthread_mutex_unlock(&State->App.mutex);
		if (bForward)
		{
			PostAndWait(State, APP_CMD_WINDOW_RESIZED, false, nullptr);
		}
	}

	static void OnInputQueueCreated(ANativeActivity* Activity, AInputQueue* Queue)
	{
		FAppState* State = ToState(Activity);
		if (State->bInputWorkerActive)
		{
			StartInputWorker(State, Queue);
			return;
		}
		// NDK path: the event thread must attach before we return, so this wait stays unbounded. Completion, not
		// dequeue: the attach happens in pre_exec, after read_cmd has already marked the command dequeued.
		pthread_mutex_lock(&State->App.mutex);
		const uint64_t Seq = PostCommand(State, APP_CMD_INPUT_CHANGED, nullptr, Queue);
		WaitForCommand(State, Seq, true, UE_ANDROID_GLUE_WAIT_UNBOUNDED);
		pthread_mutex_unlock(&State->App.mutex);
	}

	static void OnInputQueueDestroyed(ANativeActivity* Activity, AInputQueue*)
	{
		FAppState* State = ToState(Activity);
		if (State->bInputWorkerActive)
		{
			StopInputWorker(State);
			return;
		}
		// NDK path: the queue is freed once we return, so wait for completion: pre_exec (after the dequeue) detaches it.
		pthread_mutex_lock(&State->App.mutex);
		const uint64_t Seq = PostCommand(State, APP_CMD_INPUT_CHANGED, nullptr, nullptr);
		WaitForCommand(State, Seq, true, UE_ANDROID_GLUE_WAIT_UNBOUNDED);
		pthread_mutex_unlock(&State->App.mutex);
	}
}

// The C-linkage entry points are defined inside the namespace (they are still the global extern "C" functions the
// header declares) instead of a using-directive, which would leak FAppState/FCommand/ToState into the rest of the
// Launch unity file.
namespace UE::AndroidAppGlue::Private
{

// -------------------------------------------------------------------------------------------------
// NDK-compatible API
// -------------------------------------------------------------------------------------------------

extern "C" int8_t android_app_read_cmd(struct android_app* App)
{
	FAppState* State = ToState(App);
	int8_t Byte = -1;
	if (read(App->msgread, &Byte, sizeof(Byte)) != sizeof(Byte))
	{
		GLUE_LOGE("No data on command pipe!");
		return -1;
	}

	pthread_mutex_lock(&App->mutex);
	// Every queued command wrote its own Cmd byte. A byte that doesn't match the front entry came from code writing
	// msgwrite directly (as UE's old OnNativeWindowResized did); run it as a payload-less command.
	if (State->Queue.empty() || State->Queue.front().Cmd != Byte)
	{
		pthread_mutex_unlock(&App->mutex);
		State->Current = FCommand();
		State->Current.Cmd = Byte;
		return Byte;
	}
	State->Current = State->Queue.front();
	State->Queue.pop_front();
	State->DequeuedSeq = State->Current.Seq;
	pthread_cond_broadcast(&App->cond);
	pthread_mutex_unlock(&App->mutex);

	return State->Current.bCancelled ? -1 : State->Current.Cmd;
}

extern "C" void android_app_pre_exec_cmd(struct android_app* App, int8_t Cmd)
{
	FAppState* State = ToState(App);
	const FCommand& Command = State->Current;

	switch (Cmd)
	{
		case APP_CMD_INPUT_CHANGED:
			pthread_mutex_lock(&App->mutex);
			if (App->inputQueue != nullptr)
			{
				AInputQueue_detachLooper(App->inputQueue);
			}
			App->inputQueue = Command.InputQueue;
			App->pendingInputQueue = Command.InputQueue;
			if (App->inputQueue != nullptr)
			{
				AInputQueue_attachLooper(App->inputQueue, App->looper, LOOPER_ID_INPUT, nullptr, &App->inputPollSource);
			}
			pthread_cond_broadcast(&App->cond);
			pthread_mutex_unlock(&App->mutex);
			break;

		// window / pendingWindow are written only here, from the command, so they always describe the window this
		// command is about even when the UI thread has moved on (bounded TERM_WINDOW, newer window already posted).
		case APP_CMD_INIT_WINDOW:
			pthread_mutex_lock(&App->mutex);
			App->window = Command.Window;
			App->pendingWindow = Command.Window;
			pthread_mutex_unlock(&App->mutex);
			break;

		case APP_CMD_TERM_WINDOW:
			pthread_mutex_lock(&App->mutex);
			App->window = Command.Window;
			App->pendingWindow = nullptr;
			pthread_mutex_unlock(&App->mutex);
			break;

		case APP_CMD_CONTENT_RECT_CHANGED:
			pthread_mutex_lock(&App->mutex);
			App->contentRect = App->pendingContentRect;
			pthread_mutex_unlock(&App->mutex);
			break;

		case APP_CMD_RESUME:
		case APP_CMD_START:
		case APP_CMD_PAUSE:
		case APP_CMD_STOP:
			pthread_mutex_lock(&App->mutex);
			App->activityState = Cmd;
			pthread_mutex_unlock(&App->mutex);
			break;

		case APP_CMD_CONFIG_CHANGED:
			AConfiguration_fromAssetManager(App->config, App->activity->assetManager);
			break;

		case APP_CMD_DESTROY:
			App->destroyRequested = 1;
			break;
	}
}

extern "C" void android_app_post_exec_cmd(struct android_app* App, int8_t Cmd)
{
	FAppState* State = ToState(App);
	FCommand& Command = State->Current;

	switch (Cmd)
	{
		case APP_CMD_TERM_WINDOW:
			pthread_mutex_lock(&App->mutex);
			if (App->window == Command.Window)
			{
				App->window = nullptr;
			}
			pthread_mutex_unlock(&App->mutex);
			break;

		case APP_CMD_SAVE_STATE:
			pthread_mutex_lock(&App->mutex);
			App->stateSaved = 1;
			pthread_mutex_unlock(&App->mutex);
			break;

		case APP_CMD_RESUME:
			FreeSavedState(App);
			break;
	}

	// By now the engine holds its own window ref (HandleWindowCreated_EventThread) or has released it (TERM_WINDOW).
	if (Command.Window != nullptr)
	{
		ANativeWindow_release(Command.Window);
		Command.Window = nullptr;
	}

	// Raw msgwrite commands have no sequence and must not move completion backwards.
	if (Command.Seq != 0)
	{
		pthread_mutex_lock(&App->mutex);
		State->CompletedSeq = Command.Seq;
		pthread_cond_broadcast(&App->cond);
		pthread_mutex_unlock(&App->mutex);
	}
}

extern "C" void app_dummy()
{
}

extern "C" JNIEXPORT void ANativeActivity_onCreate(ANativeActivity* Activity, void* SavedState, size_t SavedStateSize)
{
	ANativeActivityCallbacks* Callbacks = Activity->callbacks;
	Callbacks->onConfigurationChanged = OnConfigurationChanged;
	Callbacks->onContentRectChanged = OnContentRectChanged;
	Callbacks->onDestroy = OnDestroy;
	Callbacks->onInputQueueCreated = OnInputQueueCreated;
	Callbacks->onInputQueueDestroyed = OnInputQueueDestroyed;
	Callbacks->onLowMemory = OnLowMemory;
	Callbacks->onNativeWindowCreated = OnNativeWindowCreated;
	Callbacks->onNativeWindowDestroyed = OnNativeWindowDestroyed;
	Callbacks->onNativeWindowRedrawNeeded = OnNativeWindowRedrawNeeded;
	Callbacks->onNativeWindowResized = OnNativeWindowResized;
	Callbacks->onPause = OnPause;
	Callbacks->onResume = OnResume;
	Callbacks->onSaveInstanceState = OnSaveInstanceState;
	Callbacks->onStart = OnStart;
	Callbacks->onStop = OnStop;
	Callbacks->onWindowFocusChanged = OnWindowFocusChanged;

	Activity->instance = CreateApp(Activity, SavedState, SavedStateSize);
}

// -------------------------------------------------------------------------------------------------
// Engine extensions
// -------------------------------------------------------------------------------------------------

extern "C" void UE_AndroidAppGlue_GetDefaultConfig(UE_AndroidAppGlueConfig* OutConfig)
{
	OutConfig->lifecycleWaitMs = 0;
	OutConfig->windowCreatedWaitMs = 0;
	// Input-dispatch ANR fires after 5 s on AOSP/Pixel and 10 s on Samsung; leave room for other UI-thread work.
	OutConfig->windowDestroyedWaitMs = 2000;
	OutConfig->saveStateWaitMs = 0;
	OutConfig->destroyWaitMs = 2000;
	OutConfig->slowWaitReportMs = 100;
	OutConfig->bCoalesceCommands = 1;
	OutConfig->bForwardWindowResized = 1;
	OutConfig->bInputWorker = 1;
}

extern "C" void UE_AndroidAppGlue_GetLegacyConfig(UE_AndroidAppGlueConfig* OutConfig)
{
	OutConfig->lifecycleWaitMs = UE_ANDROID_GLUE_WAIT_UNBOUNDED;
	OutConfig->windowCreatedWaitMs = UE_ANDROID_GLUE_WAIT_UNBOUNDED;
	OutConfig->windowDestroyedWaitMs = UE_ANDROID_GLUE_WAIT_UNBOUNDED;
	OutConfig->saveStateWaitMs = UE_ANDROID_GLUE_WAIT_UNBOUNDED;
	OutConfig->destroyWaitMs = UE_ANDROID_GLUE_WAIT_UNBOUNDED;
	OutConfig->slowWaitReportMs = 100;
	OutConfig->bCoalesceCommands = 0;
	OutConfig->bForwardWindowResized = 1;
	OutConfig->bInputWorker = 0;
}

// LaunchAndroid.cpp provides the real one. Targets built with USE_ANDROID_LAUNCH=0 (low-level tests) bring their own
// android_main and get this weak default. Omitted when the macro is known to be 1: in the Launch unity file both
// definitions share a translation unit, where weak + strong is a redefinition.
#if !defined(USE_ANDROID_LAUNCH) || !USE_ANDROID_LAUNCH
extern "C" __attribute__((weak)) void UE_AndroidAppGlue_GetInitialSettings(UE_AndroidAppGlueConfig* OutConfig, UE_AndroidAppGlueHooks* OutHooks)
{
	UE_AndroidAppGlue_GetDefaultConfig(OutConfig);
	memset(OutHooks, 0, sizeof(*OutHooks));
}
#endif

extern "C" void UE_AndroidAppGlue_SetConfig(struct android_app* App, const UE_AndroidAppGlueConfig* Config)
{
	FAppState* State = ToState(App);
	pthread_mutex_lock(&App->mutex);
	const int32_t bInputWorker = State->Config.bInputWorker;
	State->Config = *Config;
	State->Config.bInputWorker = bInputWorker;
	pthread_mutex_unlock(&App->mutex);
}

extern "C" void UE_AndroidAppGlue_GetStats(struct android_app* App, UE_AndroidAppGlueStats* OutStats)
{
	FAppState* State = ToState(App);
	OutStats->waitTimeouts = State->WaitTimeouts.load(std::memory_order_relaxed);
	OutStats->coalescedCommands = State->CoalescedCommands.load(std::memory_order_relaxed);
	OutStats->droppedInputEvents = State->DroppedInputEvents.load(std::memory_order_relaxed);
	OutStats->maxWaitMs = State->MaxWaitMs.load(std::memory_order_relaxed);
}

extern "C" ALooper* UE_AndroidAppGlue_AttachEventLooper(struct android_app* App)
{
	FAppState* State = ToState(App);
	ALooper* Looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
	ALooper_addFd(Looper, App->msgread, LOOPER_ID_MAIN, ALOOPER_EVENT_INPUT, nullptr, &App->cmdPollSource);
	if (State->bInputWorkerActive)
	{
		ALooper_addFd(Looper, State->InputPipe[0], LOOPER_ID_INPUT, ALOOPER_EVENT_INPUT, nullptr, &App->inputPollSource);
	}

	pthread_mutex_lock(&App->mutex);
	App->looper = Looper;
	pthread_mutex_unlock(&App->mutex);
	return Looper;
}

} // namespace UE::AndroidAppGlue::Private

// Unity hygiene: this file shares a translation unit with the rest of Launch's Android sources.
#undef GLUE_LOGI
#undef GLUE_LOGW
#undef GLUE_LOGE

