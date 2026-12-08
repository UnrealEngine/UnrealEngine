// Copyright Epic Games, Inc. All Rights Reserved.

#include "WasmPlatformOutputDevices.h"
#include "HAL/OutputDevices.h"
#include "Containers/StringConv.h"
#include "Misc/VarargsHelper.h"
#include <emscripten/trace.h>

class FTraceOutputDevice : public FOutputDevice
{
	virtual void Serialize( const TCHAR* V, ELogVerbosity::Type Verbosity, const class FName& Category )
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
		var InMsg = UTF8ToString($0);
		var InFile = UTF8ToString($1);
		alert('Expression (' + InMsg + ') failed in ' + InFile + ':' + $2 + '!\nCheck console for details.\n');
		var callstack = new Error;
		throw callstack.stack;
	}, msg, file, line);
}

