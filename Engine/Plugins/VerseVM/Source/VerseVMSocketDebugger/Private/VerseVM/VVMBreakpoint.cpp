// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMBreakpoint.h"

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

SocketDebugger::VSourcePath* TryGetSourcePath(FRunningContext Context, const FJsonObject& Object)
{
	const TSharedPtr<FJsonObject>* SourceObject;
	if (!Object.TryGetObjectField(TEXT("source"), SourceObject))
	{
		return {};
	}
	FString SourcePath;
	if (!(*SourceObject)->TryGetStringField(TEXT("path"), SourcePath))
	{
		return {};
	}
	return &ToUniqueString(Context, SourcePath);
}
} // namespace

TOptional<SocketDebugger::FBreakpoints> SocketDebugger::ToFirstBreakpoints(FRunningContext Context, const FJsonValue& Value)
{
	const TArray<TSharedPtr<FJsonValue>>* Array;
	if (!Value.TryGetArray(Array))
	{
		return {};
	}
	TMap<TWriteBarrier<VSourcePath>, TArray<FBreakpoint>> BySource;
	for (const TSharedPtr<FJsonValue>& Element : *Array)
	{
		const TSharedPtr<FJsonObject>* Object;
		if (!Element->TryGetObject(Object))
		{
			continue;
		}
		VSourcePath* SourcePath = TryGetSourcePath(Context, **Object);
		if (!SourcePath)
		{
			continue;
		}
		// The first set of breakpoints come from VerseDebugSession with id's
		// already assigned.
		uint32 Id;
		if (!(*Object)->TryGetNumberField(TEXT("id"), Id))
		{
			continue;
		}
		uint32 Line;
		if (!(*Object)->TryGetNumberField(TEXT("line"), Line))
		{
			continue;
		}
		BySource.FindOrAdd(TWriteBarrier{Context, *SourcePath}).Emplace(Id, FLocation{Line});
	}
	FBreakpoints FirstBreakpoints;
	for (auto& [SourcePath, SourcePathBreakpoints] : BySource)
	{
		FirstBreakpoints.Set(SourcePath, ::MoveTemp(SourcePathBreakpoints));
	}
	return FirstBreakpoints;
}

void SocketDebugger::FBreakpoints::Set(const TWriteBarrier<VSourcePath>& SourcePath, TArray<FBreakpoint> Breakpoints)
{
	VSourcePath* Key = SourcePath.Get();
	if (auto I = Find(*Key))
	{
		for (const FBreakpoint& Breakpoint : *I)
		{
			if (auto J = ByLocation.Find(Breakpoint.Location))
			{
				J->RemoveAll([Key](const TPair<VSourcePath*, int32>& Arg) { return Arg.Key == Key; });
				if (J->IsEmpty())
				{
					ByLocation.Remove(Breakpoint.Location);
				}
			}
		}
	}
	for (auto First = Breakpoints.GetData(), Last = First + Breakpoints.Num(), I = First; I != Last; ++I)
	{
		ByLocation.FindOrAdd(I->Location).Emplace(Key, I - First);
	}
	BySource.FindOrAdd(SourcePath) = ::MoveTemp(Breakpoints);
}

void SocketDebugger::FBreakpoints::Reset()
{
	BySource.Reset();
	ByLocation.Reset();
}

TArray<SocketDebugger::FBreakpoint>* SocketDebugger::FBreakpoints::Find(VSourcePath& SourcePath)
{
	return BySource.FindByHash(GetTypeHash(SourcePath), &SourcePath);
}

TOptional<SocketDebugger::FBreakpoint> SocketDebugger::ToBreakpoint(const FJsonValue& Value)
{
	const TSharedPtr<FJsonObject>* Object;
	if (!Value.TryGetObject(Object))
	{
		return {};
	}
	uint32 Line;
	if (!(*Object)->TryGetNumberField(TEXT("line"), Line))
	{
		return {};
	}
	return FBreakpoint{0, FLocation{Line}};
}

TOptional<TPair<TWriteBarrier<SocketDebugger::VSourcePath>, TArray<SocketDebugger::FBreakpoint>>> SocketDebugger::ToBreakpoints(
	FRunningContext Context,
	const FJsonObject& Object)
{
	VSourcePath* SourcePath = TryGetSourcePath(Context, Object);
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
		TOptional<FBreakpoint> Breakpoint = ToBreakpoint(*SourceBreakpoint);
		if (!Breakpoint)
		{
			return {};
		}
		Breakpoints.Emplace(::MoveTemp(*Breakpoint));
	}
	return TPair<TWriteBarrier<VSourcePath>, TArray<FBreakpoint>>{
		TWriteBarrier{Context, *SourcePath},
		::MoveTemp(Breakpoints)};
}

TSharedRef<FJsonObject> SocketDebugger::ToJsonObject(const FBreakpoint& Breakpoint)
{
	TSharedRef<FJsonObject> Result = ::MakeShared<FJsonObject>();
	Result->SetNumberField(TEXT("id"), Breakpoint.Id);
	Result->SetBoolField(TEXT("verified"), Breakpoint.bVerified);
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
