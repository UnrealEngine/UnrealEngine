// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#include "VerseVM/VVMLocation.h"
#include "VerseVM/VVMUniqueString.h"

namespace Verse::SocketDebugger
{
// The path of the source that breakpoints are set in, as the debug adapter sends it.
using VSourcePath = VUniqueString;

// The path of code, as code generation recorded it, relative to its package's directory.
using VFilePath = VUniqueString;

struct FBreakpoint
{
	uint32 Id;
	FLocation Location;
	bool bVerified = false;

	template <typename TVisitor>
	friend void Visit(TVisitor&, FBreakpoint&) {}
};

class FBreakpoints
{
public:
	void Set(const TWriteBarrier<VSourcePath>& SourcePath, TArray<FBreakpoint> Breakpoints);

	void Reset();

	template <typename FunctorType> // FunctorType is (VSourcePath&, FBreakpoint&) -> void
	void ForEach(FunctorType&& Functor)
	{
		for (auto& [SourcePath, SourcePathBreakpoints] : BySource)
		{
			for (FBreakpoint& Breakpoint : SourcePathBreakpoints)
			{
				Functor(*SourcePath, Breakpoint);
			}
		}
	}

	template <typename FunctorType> // FunctorType is (VSourcePath&, FBreakpoint&) -> void
	void ForEachAt(const FLocation& Location, FunctorType&& Functor)
	{
		auto I = ByLocation.Find(Location);
		if (!I)
		{
			return;
		}
		for (auto& [SourcePath, Index] : *I)
		{
			Functor(*SourcePath, (*Find(*SourcePath))[Index]);
		}
	}

	template <typename TVisitor>
	friend void Visit(TVisitor& Visitor, FBreakpoints& Value)
	{
		Visitor.Visit(Value.BySource, TEXT("BySource"));
	}

private:
	TArray<FBreakpoint>* Find(VSourcePath& SourcePath);

	// Owns the breakpoints, and keeps the sources they were set in live.
	TMap<TWriteBarrier<VSourcePath>, TArray<FBreakpoint>> BySource;

	// Refers to each breakpoint at each location by the source it was set in, a key of `BySource`, and its index there.
	TMap<FLocation, TArray<TPair<VSourcePath*, int32>>> ByLocation;
};

TOptional<FBreakpoints> ToFirstBreakpoints(FRunningContext, const FJsonValue&);

// The breakpoint's `Id` is left for the caller to assign.
TOptional<FBreakpoint> ToBreakpoint(const FJsonValue&);

// The breakpoints' `Id`s are left for the caller to assign.
TOptional<TPair<TWriteBarrier<VSourcePath>, TArray<FBreakpoint>>> ToBreakpoints(FRunningContext, const FJsonObject&);

TSharedRef<FJsonObject> ToJsonObject(const FBreakpoint&);

TSharedRef<FJsonObject> ToJsonObject(const TArray<FBreakpoint>&);
} // namespace Verse::SocketDebugger

#endif
