// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P1.2): misc OS functions on Wasm.

#include "WasmPlatformMisc.h"
#include "WasmStartup.h"
#include "CoreGlobals.h"
#include "HAL/PlatformTime.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Guid.h"
#include "Math/UnrealMathUtility.h"
#include "Containers/StringConv.h"
#include "Logging/LogMacros.h"
#include <emscripten/emscripten.h>
#include <emscripten/threading.h>
#include <emscripten/console.h>
#include <atomic>

namespace UE::Wasm::Private
{
	std::atomic<int32> GReturnCode{-1};
}

void FWasmPlatformMisc::PlatformPreInit()
{
	FGenericPlatformMisc::PlatformPreInit();
}

void FWasmPlatformMisc::PlatformInit()
{
	UE_LOGF(LogInit, Log, "Wasm: %d logical cores reported by the browser, %d worker threads", NumberOfCoresIncludingHyperthreads(), NumberOfWorkerThreadsToSpawn());
}

int32 FWasmPlatformMisc::NumberOfCoresIncludingHyperthreads()
{
	static int32 Cores = FMath::Max(1, emscripten_num_logical_cores());
	return Cores;
}

int32 FWasmPlatformMisc::NumberOfCores()
{
	return FMath::Max(2, NumberOfCoresIncludingHyperthreads() / 2);
}

int32 FWasmPlatformMisc::NumberOfWorkerThreadsToSpawn()
{
	// The pthread pool is min(hardwareConcurrency, 16) + 4; leave room for the named threads (render, audio, IO, physics)
	return FMath::Clamp(NumberOfCoresIncludingHyperthreads() - 4, 2, 12);
}

const TCHAR* FWasmPlatformMisc::GetDefaultDeviceProfileName()
{
	return TEXT("Wasm");
}

/** Posts a log line to BroadcastChannel 'ue-log', where a page overlay or the Play panel's error box can read it from any thread */
// The address as a double, as WasmStartup.cpp does, so the same code serves wasm32 and wasm64 (no BigInt pointer)
EM_JS(void, WasmPlatformMisc_BroadcastLine, (double Line), {
	try {
		if (typeof BroadcastChannel === "undefined") { return; }
		if (!globalThis.__ueLogChannel) { globalThis.__ueLogChannel = new BroadcastChannel("ue-log"); }
		globalThis.__ueLogChannel.postMessage(UTF8ToString(Line));
	} catch (Error) {
	}
});

void FWasmPlatformMisc::LocalPrint(const TCHAR* Str)
{
	// Each call is one console line in the browser
	FTCHARToUTF8 Utf8(Str);
	int32 Length = Utf8.Length();
	while (Length > 0 && (Utf8.Get()[Length - 1] == '\n' || Utf8.Get()[Length - 1] == '\r'))
	{
		--Length;
	}
	if (Length > 0)
	{
		TArray<ANSICHAR> Line;
		Line.Append(Utf8.Get(), Length);
		Line.Add('\0');
		// Off the main thread, the worker's own console: emscripten_out proxies each line to the main thread, which is also the
		// WebGPU executor, so during long main-thread work (pipeline creation at load) lines arrived in bursts tens of seconds late
		WasmPlatformMisc_BroadcastLine(double(UPTRINT(Line.GetData())));
		// The large-game web port E1: in Node a worker's console.log goes through the parent asynchronously and is lost when ExitProcess ends the
		// process (WasmSmoke printed nothing after PreInit), so Node keeps emscripten_out
		if (emscripten_is_main_runtime_thread() || FWasmStartup::IsNode())
		{
			emscripten_out(Line.GetData());
		}
		else
		{
			emscripten_console_log(Line.GetData());
		}
	}
}

void FWasmPlatformMisc::LowLevelOutputDebugString(const TCHAR* Message)
{
	LocalPrint(Message);
}

void FWasmPlatformMisc::RequestExit(bool Force, const TCHAR* CallSite)
{
	UE_LOGF(LogCore, Log, "FPlatformMisc::RequestExit(%i, %ls)", Force, CallSite ? CallSite : TEXT("<NoCallSiteInfo>"));
	if (Force)
	{
		// UE 5.9: emscripten_force_exit runs exitRuntime, which calls every C++ static destructor on the browser
		// main thread while the log, render and WebGPU threads still run: use-after-free after every automation Quit
		// (RequestExitWithStatus(true, ...)). Flush the log and end as main() does, without exitRuntime.
		if (GLog)
		{
			GLog->Flush();
		}
		FWasmStartup::ExitProcess(UE::Wasm::Private::GReturnCode.load() >= 0 ? UE::Wasm::Private::GReturnCode.load() : 1);
	}
	RequestEngineExit(TEXT("Wasm RequestExit"));
}

void FWasmPlatformMisc::RequestExitWithStatus(bool Force, uint8 ReturnCode, const TCHAR* CallSite)
{
	UE::Wasm::Private::GReturnCode.store(ReturnCode);
	RequestExit(Force, CallSite);
}

bool FWasmPlatformMisc::HasOverriddenReturnCode(uint8* OverriddenReturnCodeToUsePtr)
{
	const int32 Code = UE::Wasm::Private::GReturnCode.load();
	if (Code >= 0 && OverriddenReturnCodeToUsePtr != nullptr)
	{
		*OverriddenReturnCodeToUsePtr = uint8(Code);
	}
	return Code >= 0;
}

FString FWasmPlatformMisc::GetOSVersion()
{
	return TEXT("Browser (WebAssembly)");
}

FString FWasmPlatformMisc::GetCPUBrand()
{
	return TEXT("WebAssembly");
}

FString FWasmPlatformMisc::GetCPUVendor()
{
	return TEXT("WebAssembly");
}

int32 FWasmPlatformMisc::GetMaxPathLength()
{
	return 4096;
}

const TCHAR* FWasmPlatformMisc::GetNullRHIShaderFormat()
{
	return TEXT("SF_WEBGPU_ES3_1");
}

void FWasmPlatformMisc::CreateGuid(FGuid& Result)
{
	// crypto.getRandomValues through Emscripten's getentropy
	uint32 Words[4] = {};
	if (getentropy(Words, sizeof(Words)) != 0)
	{
		FGenericPlatformMisc::CreateGuid(Result);
		return;
	}
	Result = FGuid(Words[0], Words[1], Words[2], Words[3]);
}
