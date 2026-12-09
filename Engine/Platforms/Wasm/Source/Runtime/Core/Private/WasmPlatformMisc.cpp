// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	WasmMisc.cpp: Wasm implementations of misc functions
=============================================================================*/

#include "WasmPlatformMisc.h"
#include "AutoRTFM.h"
#include "WasmPlatformProcess.h"

#include "WasmJavaScriptFx.h"
#include "Containers/StringConv.h"
#include <emscripten/trace.h>

#if UE_ENABLE_ICU
THIRD_PARTY_INCLUDES_START
	#include "unicode/locid.h"
THIRD_PARTY_INCLUDES_END
#endif
#include "WasmPlatformCrashContext.h"
THIRD_PARTY_INCLUDES_START
	#include <ctime>
	#include <errno.h>
	#include <unistd.h>
THIRD_PARTY_INCLUDES_END

//#include "WasmMapPakDownloaderModule.h"
//#include "WasmMapPakDownloader.h"

DEFINE_LOG_CATEGORY_STATIC(LogWasmMisc, Log, All);

void FWasmMisc::PlatformInit()
{
	// Identity.
	UE_LOGF(LogInit, Log, "Computer: %ls", FPlatformProcess::ComputerName());
	UE_LOGF(LogInit, Log, "User: %ls", FPlatformProcess::UserName());
	UE_LOGF(LogInit, Log, "Current Culture: %ls", *FWasmMisc::GetDefaultLocale());

	// Timer resolution.
	UE_LOGF(LogInit, Log, "High frequency timer resolution =%f MHz", 0.000001 / FPlatformTime::GetSecondsPerCycle());
}

// Defines the PlatformFeatures module name for Wasm, used by PlatformFeatures.h.
const TCHAR* FWasmMisc::GetPlatformFeaturesModuleName()
{
	return TEXT("WasmPlatformFeatures");
}

FString FWasmMisc::GetDefaultLocale()
{
	char AsciiCultureName[512];
	if (UE_GetCurrentCultureName(AsciiCultureName,sizeof(AsciiCultureName)))
	{
		return FString(StringCast<TCHAR>(AsciiCultureName).Get());
	}
#if UE_ENABLE_ICU
	icu::Locale ICUDefaultLocale = icu::Locale::getDefault();
	return FString(ICUDefaultLocale.getName());
#else
	return TEXT("en");
#endif
}

void FWasmMisc::GetSecureRandomBytes(void* Dest, SIZE_T Size)
{
	AutoRTFM::RecordOpenWrite(Dest, Size);
	// getentropy fills at most 256 bytes per call.
	constexpr SIZE_T MaxBytesPerCall = 256;
	uint8* Out = static_cast<uint8*>(Dest);
	while (Size > 0)
	{
		const SIZE_T Count = FMath::Min(Size, MaxBytesPerCall);
		if (getentropy(Out, Count) != 0)
		{
			LowLevelFatalError(TEXT("getentropy failed: %d"), errno);
		}
		Out += Count;
		Size -= Count;
	}
}

EAppReturnType::Type FWasmMisc::MessageBoxExt(EAppMsgType::Type MsgType, const TCHAR* Text, const TCHAR* Caption)
{
	UE_LOGF(LogWasmMisc, Display, "MessageBox: %ls", Text);
	return static_cast<EAppReturnType::Type>(UE_MessageBox(MsgType, TCHAR_TO_ANSI(Text), TCHAR_TO_ANSI(Caption)));
}

UE::HAL::FCrashHandlerFunction GWasmCrashHandler = nullptr;

extern "C"
{
	// callback from javascript.
	void on_fatal(const char* msg, const char* error)
	{
#ifdef __EMSCRIPTEN_TRACING__
		emscripten_log(EM_LOG_CONSOLE, "Fatal Error: Closing trace!");
		emscripten_trace_close();
#endif
		// !!JM todo: pass msg & error to a crash context? Must be copied?
		if (GWasmCrashHandler)
		{
			FString Message = FString::Printf(TEXT("Fatal error: %s"), ANSI_TO_TCHAR(msg));
			FWasmCrashContext Ctx(ECrashContextType::Crash, *Message);
			GWasmCrashHandler(Ctx);
		}
	}
}

void FWasmCrashContext::SetHandler(UE::HAL::FCrashHandlerFunction CrashHandler)
{
	GWasmCrashHandler = CrashHandler;
}

void FWasmMisc::LocalPrint(const TCHAR* Str)
{
#if UE_ALLOW_ENGINE_STDIO_OUTPUT
	printf("%s", TCHAR_TO_UTF8(Str));
#endif
}

/** Implement platform specific static cleanup function */
void FGenericCrashContext::CleanupPlatformSpecificFiles()
{

}
