// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P1.2): a fatal error prints the message and the call stack, then the harness marker
// `HARNESS ABORT <message>` (plan Appendix F), then aborts.

#include "WasmPlatformOutputDevices.h"
#include "Containers/StringConv.h"
#include "CoreGlobals.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformStackWalk.h"
#include "Misc/OutputDeviceError.h"
#include "Misc/OutputDeviceRedirector.h"
#include <emscripten/emscripten.h>
#include <emscripten/console.h>
#include <stdlib.h>

namespace
{
	class FWasmErrorOutputDevice final : public FOutputDeviceError
	{
	public:
		virtual void Serialize(const TCHAR* Msg, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			FCString::Strncpy(GErrorHist, Msg, UE_ARRAY_COUNT(GErrorHist) - 5);
			FCString::Strncat(GErrorHist, TEXT("\r\n\r\n"), UE_ARRAY_COUNT(GErrorHist) - 1);

			ANSICHAR StackTrace[16384] = {};
			FPlatformStackWalk::StackWalkAndDump(StackTrace, sizeof(StackTrace), 1);

			emscripten_err(TCHAR_TO_UTF8(*FString::Printf(TEXT("Fatal error: %s"), Msg)));
			emscripten_err(StackTrace);
			if (GLog)
			{
				GLog->Panic();
			}
			// One line, no newlines, for the harness
			FString Marker = FString::Printf(TEXT("HARNESS ABORT %s"), Msg).Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
			emscripten_out(TCHAR_TO_UTF8(*Marker));
			abort();
		}

		virtual void HandleError() override
		{
			GIsGuarded = false;
			GIsRunning = false;
			GIsCriticalError = true;
			GLogConsole = nullptr;
		}
	};
}

FOutputDeviceError* FWasmOutputDevices::GetError()
{
	static FWasmErrorOutputDevice Singleton;
	return &Singleton;
}
