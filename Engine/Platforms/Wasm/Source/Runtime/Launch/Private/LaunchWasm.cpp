// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// main() for Wasm. With -sPROXY_TO_PTHREAD main() runs on a pthread, which becomes the game thread; the browser's main
// thread stays free for WebGPU, input and audio. The page bridge (WasmPage) tells the page when the game is ready.

#include "CoreMinimal.h"
#include "EngineAnalytics.h"
#include "Interfaces/IAnalyticsProvider.h"
#include "LaunchEngineLoop.h"

THIRD_PARTY_INCLUDES_START
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
THIRD_PARTY_INCLUDES_END

#include <locale.h>

DEFINE_LOG_CATEGORY_STATIC(LogWasmLaunch, Log, All);

FEngineLoop GEngineLoop;
static TCHAR GCmdLine[2048];

static void WasmTick()
{
	FTaskTagScope Scope(ETaskTag::EGameThread);
	GEngineLoop.Tick();
}

static const char* OnBeforeUnload(int EventType, const void* Reserved, void* UserData)
{
	// A closing tab does not run the engine's exit, so the analytics session ends here
	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().EndSession();
	}
	return "";   // no confirmation dialog
}

static void WasmInit()
{
	FTaskTagScope::SetTagNone();
	FTaskTagScope Scope(ETaskTag::EGameThread);

	const double StartTime = FPlatformTime::Seconds();
	// The RHI's device comes up inside PreInit: WebRHI waits on this pthread for the browser's adapter and device
	GEngineLoop.PreInit(0, nullptr, GCmdLine);
	GEngineLoop.Init();
	emscripten_set_beforeunload_callback(nullptr, &OnBeforeUnload);
	UE_LOGF(LogWasmLaunch, Display, "Engine init took %.2f s", FPlatformTime::Seconds() - StartTime);

	// One engine frame per browser frame; the main loop keeps the runtime alive after main() returns
	emscripten_set_main_loop(&WasmTick, 0, false);
}

int main(int ArgC, char** ArgV)
{
	// UTF-8 aware wide printf: without it non-ASCII characters fail to print, and the log cannot cope with that failure
	setlocale(LC_ALL, "C.UTF-8");

	FCString::Strcpy(GCmdLine, TEXT(""));
	for (int32 Index = 1; Index < ArgC; ++Index)
	{
		FCString::StrncatTruncateDest(GCmdLine, UE_ARRAY_COUNT(GCmdLine), TEXT(" "));
		// The page passes each argument as it was given, quotes taken off: one with a space is quoted again, as -Key="a b" or
		// "a b", the way the desktop launchers do, so -ExecCmds="r.X 1" or a path with a space stays one argument
		const FString Arg = UTF8_TO_TCHAR(ArgV[Index]);
		FString Quoted = Arg;
		int32 Equals = INDEX_NONE;
		if (Arg.Contains(TEXT(" ")) && !Arg.Contains(TEXT("\"")))
		{
			Quoted = Arg.StartsWith(TEXT("-")) && Arg.FindChar(TEXT('='), Equals)
				? Arg.Left(Equals + 1) + TEXT("\"") + Arg.Mid(Equals + 1) + TEXT("\"")
				: TEXT("\"") + Arg + TEXT("\"");
		}
		FCString::StrncatTruncateDest(GCmdLine, UE_ARRAY_COUNT(GCmdLine), *Quoted);
	}
#if ENABLE_WEBGPU_DEVTOOLS
	FCString::StrncatTruncateDest(GCmdLine, UE_ARRAY_COUNT(GCmdLine), TEXT(" -nosound -onethread"));
#endif
	UE_LOGF(LogWasmLaunch, Display, "Command line:%ls", GCmdLine);

	WasmInit();
	return 0;
}
