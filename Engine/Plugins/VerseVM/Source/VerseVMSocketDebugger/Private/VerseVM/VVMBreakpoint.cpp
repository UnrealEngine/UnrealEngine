// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMBreakpoint.h"
#include "VVMStringUtil.h"

#include "Misc/Paths.h"

#include "HAL/FileManager.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#include "VerseVM/VVMLocation.h"

namespace Verse
{
namespace
{
template <typename TContext>
VUniqueString& ToUniqueString(TContext&& Context, const FString& Arg)
{
	return VUniqueString::New(::Forward<TContext>(Context), FUtf8StringView{StringCast<UTF8CHAR>(*Arg).Get()});
}

VUniqueString* TryGetSourcePath(FRunningContext Context, const FJsonObject& Object)
{
	const TSharedPtr<FJsonObject>* SourceObject;
	if (!Object.TryGetObjectField(TEXT("source"), SourceObject))
	{
		return {};
	}
	FString FilePath;
	if (!(*SourceObject)->TryGetStringField(TEXT("path"), FilePath))
	{
		return {};
	}
	FString SourcePath = SocketDebugger::GetSourcePath(FilePath);
	return &ToUniqueString(Context, SourcePath);
}
} // namespace

FString SocketDebugger::GetSourcePath(const FString& FilePath)
{
	FString Result = FPaths::FindCorrectCase(FilePath);
	FPaths::NormalizeFilename(Result);
	return Result;
}

FString SocketDebugger::GetSourcePath(VUniqueString& FilePath)
{
	return GetSourcePath(ToString(FilePath));
}

VUniqueString& SocketDebugger::GetSourcePath(FAllocationContext Context, const FString& FilePath)
{
	return ToUniqueString(Context, GetSourcePath(FilePath));
}

VUniqueString& SocketDebugger::GetSourcePath(FAllocationContext Context, VUniqueString& FilePath)
{
	return GetSourcePath(Context, ToString(FilePath));
}

TOptional<SocketDebugger::FBreakpoints> SocketDebugger::ToFirstBreakpoints(FRunningContext Context, const FJsonValue& Value)
{
	const TArray<TSharedPtr<FJsonValue>>* Array;
	if (!Value.TryGetArray(Array))
	{
		return {};
	}
	FBreakpoints FirstBreakpoints;
	for (const TSharedPtr<FJsonValue>& Element : *Array)
	{
		const TSharedPtr<FJsonObject>* Object;
		if (!Element->TryGetObject(Object))
		{
			return {};
		}
		VUniqueString* SourcePath = TryGetSourcePath(Context, **Object);
		if (!SourcePath)
		{
			return {};
		}
		// The first set of breakpoints come from VerseDebugSession with id's
		// already assigned.
		uint32 Id;
		if (!(*Object)->TryGetNumberField(TEXT("id"), Id))
		{
			return {};
		}
		uint32 Line;
		if (!(*Object)->TryGetNumberField(TEXT("line"), Line))
		{
			return {};
		}
		FirstBreakpoints.FindOrAdd(TWriteBarrier{Context, *SourcePath}).Emplace(Id, FLocation{Line});
	}
	return FirstBreakpoints;
}

TOptional<SocketDebugger::FBreakpoint> SocketDebugger::ToBreakpoint(uint64& NumBreakpoints, const FJsonValue& Value)
{
	const TSharedPtr<FJsonObject>* Object;
	if (!Value.TryGetObject(Object))
	{
		return {};
	}
	// New breakpoints added via "setBreakpoints" after attach must be assigned
	// a unique id.
	uint32 Id = NumBreakpoints++;
	uint32 Line;
	if (!(*Object)->TryGetNumberField(TEXT("line"), Line))
	{
		return {};
	}
	return FBreakpoint{Id, FLocation{Line}};
}

TOptional<TTuple<TWriteBarrier<VUniqueString>, SocketDebugger::FSourcePathBreakpoints>> SocketDebugger::ToBreakpoints(
	FRunningContext Context,
	uint64& NumBreakpoints,
	const FJsonObject& Object)
{
	VUniqueString* SourcePath = TryGetSourcePath(Context, Object);
	if (!SourcePath)
	{
		return {};
	}
	const TArray<TSharedPtr<FJsonValue>>* SourceBreakpoints;
	if (!Object.TryGetArrayField(TEXT("breakpoints"), SourceBreakpoints))
	{
		return {};
	}
	TArray<FBreakpoint> Breakpoints;
	for (const TSharedPtr<FJsonValue>& SourceBreakpoint : *SourceBreakpoints)
	{
		TOptional<FBreakpoint> Breakpoint = ToBreakpoint(NumBreakpoints, *SourceBreakpoint);
		if (!Breakpoint)
		{
			return {};
		}
		Breakpoints.Emplace(::MoveTemp(*Breakpoint));
	}
	return TTuple<TWriteBarrier<VUniqueString>, FSourcePathBreakpoints>{
		TWriteBarrier{Context, *SourcePath},
		::MoveTemp(Breakpoints)
    };
}

TSharedRef<FJsonObject> SocketDebugger::ToJsonObject(const FBreakpoint& Breakpoint)
{
	TSharedRef<FJsonObject> Result = ::MakeShared<FJsonObject>();
	Result->SetNumberField(TEXT("id"), Breakpoint.Id);
	Result->SetBoolField(TEXT("verified"), Breakpoint.Verified);
	Result->SetNumberField(TEXT("line"), Breakpoint.Location.Line);
	return Result;
}

TSharedRef<FJsonObject> SocketDebugger::ToJsonObject(const TArray<FBreakpoint>& Breakpoints)
{
	TArray<TSharedPtr<FJsonValue>> Array;
	Array.Reserve(Breakpoints.Num());
	for (const FBreakpoint& Breakpoint : Breakpoints)
	{
		Array.Emplace(::MakeShared<FJsonValueObject>(ToJsonObject(Breakpoint)));
	}
	TSharedRef<FJsonObject> Object = ::MakeShared<FJsonObject>();
	Object->SetArrayField(TEXT("breakpoints"), ::MoveTemp(Array));
	return Object;
}
} // namespace Verse

#endif
