// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WasmPlatformOutputDevices.h"
#include "HAL/FeedbackContextAnsi.h"
#include "HAL/OutputDevices.h"
#include "HAL/PlatformMisc.h"
#include "Containers/StringConv.h"
#include "Logging/StructuredLog.h"
#include "Misc/CommandLine.h"
#include "Misc/FeedbackContext.h"
#include "Misc/Parse.h"
#include "Misc/StringBuilder.h"
#include "Misc/VarargsHelper.h"
#include "Templates/TypeCompatibleBytes.h"
#include <emscripten/trace.h>

class FTraceOutputDevice : public FOutputDevice
{
	virtual void Serialize( const TCHAR* V, ELogVerbosity::Type Verbosity, const class FName& Category ) override
	{
		//emscripten_trace_log_message(Category.GetPlainANSIString(), TCHAR_TO_ANSI(V));0

		// NOTE: this is already being printed via FWasmMisc::LocalPrint()
		//emscripten_log(EM_LOG_CONSOLE, TCHAR_TO_ANSI(V));
	}
};

FOutputDevice* FWasmPlatformOutputDevices::GetLog()
{
	static FTraceOutputDevice Singleton;
	return &Singleton;
}

// Debug output and the generic feedback context's echo both reach the page console through stdout
class FWasmFeedbackContext final : public FFeedbackContext
{
public:
	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		Serialize(V, Verbosity, Category, -1.0);
	}

	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time) override
	{
		if (ShouldEcho(Verbosity))
		{
			TStringBuilder<512> Line;
			FormatLine(Line, V, Verbosity, Category, Time);
			Line.AppendChar(TEXT('\n'));
			FFeedbackContextAnsi::LocalPrint(*Line);
		}

		FFeedbackContext::Serialize(V, Verbosity, Category, Time);
	}

	virtual void SerializeRecord(const UE::FLogRecord& Record) override
	{
		if (ShouldEcho(Record.GetVerbosity()))
		{
			TStringBuilder<512> Line;
			FormatRecordLine(Line, Record);
			Line.AppendChar(TEXT('\n'));
			FFeedbackContextAnsi::LocalPrint(*Line);
		}

		FFeedbackContext::SerializeRecord(Record);
	}

	virtual FContextSupplier* GetContext() const override
	{
		return Context;
	}

	virtual void SetContext(FContextSupplier* InContext) override
	{
		Context = InContext;
	}

private:
	static bool ShouldEcho(ELogVerbosity::Type Verbosity)
	{
		return !IsDebugOutputInstalled() && (Verbosity == ELogVerbosity::Error || Verbosity == ELogVerbosity::Warning || Verbosity == ELogVerbosity::Display);
	}

	// Mirrors the condition FGenericPlatformOutputDevices::SetupOutputDevices adds FOutputDeviceDebug under
	static bool IsDebugOutputInstalled()
	{
#if !NO_LOGGING && USE_DEBUG_LOGGING
		static const bool bInstalled = FPlatformMisc::HasSeparateChannelForDebugOutput() && !FParse::Param(FCommandLine::Get(), TEXT("NODEBUGOUTPUT"));
		return bInstalled;
#else
		return false;
#endif
	}

	FContextSupplier* Context = nullptr;
};

FFeedbackContext* FWasmPlatformOutputDevices::GetFeedbackContext()
{
	// Never destroyed, as in the generic version: crash handlers flush it and can run during static destruction
	static TTypeCompatibleBytes<FWasmFeedbackContext> Storage;
	static FWasmFeedbackContext* Singleton = new(Storage.GetTypedPtr()) FWasmFeedbackContext();
	return Singleton;
}

void UE_emscripten_log(int Flags, const TCHAR* Fmt, ...)
{
	GROWABLE_LOGF(
		emscripten_log(EM_LOG_CONSOLE, "%s", TCHAR_TO_UTF8(Buffer));
	);
	
}

void UE_wasm_break_msg(const char* msg, const char* file, int line)
{
	EM_ASM(
	{
		var InMsg = UTF8ToString(Number($0));
		var InFile = UTF8ToString(Number($1));
		throw new Error('Expression (' + InMsg + ') failed in ' + InFile + ':' + $2);
	}, msg, file, line);
}

