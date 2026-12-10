// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MainLoopContext.h"

#include "Async/UniqueLock.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace UE::MainLoop
{

FContext::FContext(FStringView InCommandLine)
	: CommandLine(InCommandLine)
{
}

FContext::FContext(int32 ArgC, TCHAR* ArgV[])
	: CommandLine(FCommandLine::BuildFromArgV(nullptr, ArgC, ArgV, nullptr))
{
}

FContext::~FContext()
{
	Release(0);
}

void FContext::Release(int32 Mark)
{
	const int32 Num = NumObjects.load(std::memory_order_relaxed);
	NumObjects.store(FMath::Min(Mark, Num), std::memory_order_relaxed);
	for (int32 Index = Num - 1; Index >= Mark; --Index)
	{
		if (Objects[Index].Destroy)
		{
			Objects[Index].Destroy(Objects[Index].Ptr);
		}
		Objects[Index] = FObject();
	}
}

void FContext::ResetExitRequest()
{
	ExitReason.store(nullptr, std::memory_order_relaxed);
	ExitCode.store(0, std::memory_order_relaxed);
}

bool FContext::HasParam(const TCHAR* Param) const
{
	return FParse::Param(*CommandLine, Param);
}

bool FContext::GetValue(const TCHAR* Match, int32& OutValue) const
{
	return FParse::Value(*CommandLine, Match, OutValue);
}

bool FContext::GetValue(const TCHAR* Match, float& OutValue) const
{
	return FParse::Value(*CommandLine, Match, OutValue);
}

bool FContext::GetValue(const TCHAR* Match, FString& OutValue) const
{
	return FParse::Value(*CommandLine, Match, OutValue);
}

void FContext::RequestExit(const TCHAR* Reason, int32 InExitCode)
{
	check(Reason);
	UE::TUniqueLock Lock(Mutex);
	if (!ExitReason.load(std::memory_order_relaxed))
	{
		// The code first: whoever sees the reason reads the code that came with it.
		ExitCode.store(InExitCode, std::memory_order_relaxed);
		ExitReason.store(Reason, std::memory_order_release);
	}
}

bool FContext::IsExitRequested() const
{
	return ExitReason.load(std::memory_order_acquire) != nullptr;
}

const TCHAR* FContext::GetExitReason() const
{
	return ExitReason.load(std::memory_order_acquire);
}

int32 FContext::GetExitCode() const
{
	return ExitCode.load(std::memory_order_relaxed);
}

FLoop& FContext::GetLoop() const
{
	checkf(Loop, TEXT("Only a running step can reach its loop"));
	return *Loop;
}

void FContext::SetObject(FStepId Id, uint64 Type, void* Ptr, void (*Destroy)(void*))
{
	UE::TUniqueLock Lock(Mutex);
	const int32 Num = NumObjects.load(std::memory_order_relaxed);
	for (int32 Index = 0; Index < Num; ++Index)
	{
		if (Objects[Index].Id == Id)
		{
			LowLevelFatalError(TEXT("Object '%hs' is already published in the context"), Id.Name);
		}
	}
	if (Num == MaxObjects)
	{
		LowLevelFatalError(TEXT("Too many objects in the context, publishing '%hs'. Raise FContext::MaxObjects."), Id.Name);
	}

	Objects[Num].Id = Id;
	Objects[Num].Type = Type;
	Objects[Num].Ptr = Ptr;
	Objects[Num].Destroy = Destroy;
	NumObjects.store(Num + 1, std::memory_order_release);
}

void* FContext::FindObject(FStepId Id, uint64 Type) const
{
	for (int32 Index = 0, Num = NumObjects.load(std::memory_order_acquire); Index < Num; ++Index)
	{
		if (Objects[Index].Id == Id)
		{
			checkf(Objects[Index].Type == Type, TEXT("Object '%hs' is looked up as another type than it was published as"), Id.Name);
			return Objects[Index].Ptr;
		}
	}
	return nullptr;
}

} // namespace UE::MainLoop
