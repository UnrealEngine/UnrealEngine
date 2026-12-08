// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once
#include "GenericPlatform/GenericPlatformStackWalk.h"

/**
* Wasm platform stack walking
*/
struct CORE_API FWasmPlatformStackWalk : public FGenericPlatformStackWalk
{
	typedef FGenericPlatformStackWalk Parent;

	static void ProgramCounterToSymbolInfo(uint64 ProgramCounter,FProgramCounterSymbolInfo& out_SymbolInfo);
	static uint32 CaptureStackBackTrace(uint64* BackTrace,uint32 MaxDepth,void* Context = nullptr);
	//Additional
	static int32 GetStackBackTraceString(char* OutputString, int32 MaxLen);
};

typedef FWasmPlatformStackWalk FPlatformStackWalk;
