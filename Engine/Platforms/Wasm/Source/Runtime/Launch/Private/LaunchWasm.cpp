// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Misc/App.h"
#include "Misc/OutputDeviceError.h"
#include "WasmPlatformMisc.h"
#include "LaunchEngineLoop.h"
#include "EngineAnalytics.h"
#include "Interfaces/IAnalyticsProvider.h"
THIRD_PARTY_INCLUDES_START
	#ifdef WASM_USE_SDL2
		#include <SDL.h>
	#endif
	#include <emscripten/emscripten.h>
	#include <emscripten/trace.h>
	#include <emscripten/html5.h>
THIRD_PARTY_INCLUDES_END

DEFINE_LOG_CATEGORY_STATIC(LogWasmLaunch, Log, All);

#include <string.h>
#include <locale.h>

FEngineLoop	GEngineLoop;
TCHAR GCmdLine[2048];


extern "C"
{
	void UE_ConsoleCommand(const char* Command)
	{
		FString CommandCopy(Command);
		printf("$$$$$ Command: %s\n", Command);
		ExecuteOnGameThread(TEXT("Add Deferred Command"), [CommandCopy] {
			GEngine->DeferredCommands.Add(CommandCopy);
			});
	}
}

static uint32 FrameCount = 1;
void Wasm_Tick()
{
	int64 Foo = 4;
	int& Cookie = *((int*)(Foo - 4));
	
//	printf("Pre tick %d - %d\n", FrameCount, Cookie);
//	COOKIE()
	
	FTaskTagScope Scope(ETaskTag::EGameThread);

//	UE_LOGF(LogTemp,Display,"Wasm_Tick %f", FPlatformTime::Seconds());
	char Buf[128];
	sprintf(Buf, "Frame %u", FrameCount);

//	printf("Start tick %d - %d\n", FrameCount, Cookie);
//	COOKIE()

	emscripten_trace_record_frame_start();
	emscripten_trace_enter_context(Buf);
	GEngineLoop.Tick();
	emscripten_trace_exit_context();
	emscripten_trace_record_frame_end();

//	printf("End tick %d - %d\n", FrameCount, Cookie);
//	COOKIE()


	// Assuming 60fps, log out the memory report. This isn't important to be
	// exactly every second, it just needs done periodically
	static double Time = FPlatformTime::Seconds();
	if (FrameCount % 600 == 0)
	{
		emscripten_trace_report_memory_layout();

		FPlatformMisc::LowLevelOutputDebugStringf(TEXT("AverageFrameTime: %.3f\n"), (FPlatformTime::Seconds() - Time) / 600.0 * 1000.0);
		Time = FPlatformTime::Seconds();
	}

	++FrameCount;
//	printf("Post tick %d - %d\n", FrameCount, Cookie);
//	COOKIE()
}

const char *beforeunload_callback(int eventType, const void *reserved, void *userData)
{
	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().EndSession();
	}
	return ""; // don't show a confirmation dialog to not block
}

void Wasm_Init ()
{
	double StartTime = FPlatformTime::Seconds();

	COOKIE()

	FTaskTagScope::SetTagNone();
	FTaskTagScope Scope(ETaskTag::EGameThread);

	IsInGameThread();

	COOKIE()

	UE_LOGF(LogTemp,Display,"Wasm_Init");
	emscripten_trace_record_frame_start();

	// initialize the engine
	UE_LOGF(LogTemp,Display,"PreInit Start");
	emscripten_trace_enter_context("PreInit");
	IsInGameThread();
	COOKIE()
	GEngineLoop.PreInit(0, NULL, GCmdLine);
	COOKIE()
	IsInGameThread();
	emscripten_trace_exit_context();
	UE_LOGF(LogWasmLaunch,Display,"PreInit Complete");

	UE_LOGF(LogWasmLaunch,Display,"Init Start");
	emscripten_trace_enter_context("Init");
	COOKIE()
	GEngineLoop.Init();
	COOKIE()
	emscripten_set_beforeunload_callback(0, beforeunload_callback);
	emscripten_trace_exit_context();
	UE_LOGF(LogWasmLaunch,Display,"Init Complete");
	
	emscripten_trace_record_frame_end();

	FPlatformMisc::LowLevelOutputDebugStringf(TEXT("Time to startup: %f\n"), FPlatformTime::Seconds() - StartTime);
	// main loop
	COOKIE()
	emscripten_set_main_loop(Wasm_Tick, 0, false);
	COOKIE()
//	emscripten_set_main_loop(Wasm_Tick, 0, false);
//	emscripten_set_main_loop_timing(EM_TIMING_SETIMMEDIATE, 0);
//	EM_ASM(throw 'SimulateInfiniteLoop');
}

class FWasmExec : private FSelfRegisteringExec
{
public:

	FWasmExec()
		{}

	/** Console commands **/
	virtual bool Exec( UWorld* InWorld, const TCHAR* Cmd, FOutputDevice& Ar ) override
	{
		if (FParse::Command(&Cmd, TEXT("em_trace_close")))
		{
			emscripten_trace_exit_context();//"main");
			emscripten_trace_close();
			return true;
		}
		return false;
	}
};
static TUniquePtr<FWasmExec> GWasmExec;

/*
#if Wasm_ENABLE_RENDERER_THREAD
// Keep the Wasm Canvas on the main thread to receive proxied WebGL events to.
#define EMSCRIPTEN_PTHREAD_TRANSFERRED_CANVASES ""
#else
// Transfer the canvas to the main UE4 application thread so that OffscreenCanvas
// can be used on it. Using OffscreenCanvas ties the WebGL context to being only
// accessible from a single thread, so UE4 multithreaded rendering cannot be
// enabled at the same time this is used.
#define EMSCRIPTEN_PTHREAD_TRANSFERRED_CANVASES "#canvas"
#endif
*/

int main(int argc, char** argv)
{
	// Specify the application wide locale to be UTF-8 aware. Without this,
	// wprintf family of functions will fail on not being able to handle
	// non-ASCII characters such as Scandinavian å, ä and ö. Even more,
	// current UE_LOGF() handling is not able to cope with these kind of
	// failures, and would crash.
	setlocale(LC_ALL, "C.UTF-8");

	UE_LOGF(LogWasmLaunch,Display,"Starting UE4 ... %ls\n", GCmdLine);

	// TODO: configure this via the command line?
//	emscripten_trace_configure("http://127.0.0.1:5000/", "UE4Game");
	GWasmExec = MakeUnique<FWasmExec>();

	emscripten_trace_enter_context("main");

#ifdef WASM_USE_SDL2
	EM_ASM({console.log("SDL_Init")});
	SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_NOPARACHUTE);
#endif
	GCmdLine[0] = 0;
	// to-do use Platform Str functions.
	FCString::Strcpy(GCmdLine, TEXT(" "));

	for (int Option = 1; Option < argc; Option++)
	{
		FCString::Strcat(GCmdLine, TEXT("  "));
		FCString::Strcat(GCmdLine, ANSI_TO_TCHAR(argv[Option]));
	}
#if ENABLE_WEBGPU_DEVTOOLS
	FCString::Strcat(GCmdLine, TEXT(" -nosound -onethread"));
#endif

	UE_LOGF(LogWasmLaunch,Display,"Command line: %ls\n", GCmdLine);

	void InitDevice(void (*callback)());
	InitDevice([]() {
		Wasm_Init();
		});

	return 0;
}


void EmptyLinkFunctionForStaticInitializationWasmWin32(void) {}
