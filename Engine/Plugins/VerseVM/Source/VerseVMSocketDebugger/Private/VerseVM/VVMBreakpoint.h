// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#include "VerseVM/VVMLocation.h"
#include "VerseVM/VVMUniqueString.h"

namespace Verse::SocketDebugger
{
struct FBreakpoint
{
	uint32 Id;
	FLocation Location;
	bool Verified = false;

	template <typename TVisitor>
	friend void Visit(TVisitor&, FBreakpoint&) {}
};

using FSourcePathBreakpoints = TArray<FBreakpoint>;

using FBreakpoints = TMap<TWriteBarrier<VUniqueString>, FSourcePathBreakpoints>;

FString GetSourcePath(const FString& FilePath);

FString GetSourcePath(VUniqueString& FilePath);

VUniqueString& GetSourcePath(FAllocationContext, const FString& FilePath);

VUniqueString& GetSourcePath(FAllocationContext, VUniqueString& FilePath);

TOptional<FBreakpoints> ToFirstBreakpoints(FRunningContext, const FJsonValue&);

// The breakpoint's `Id` is left for the caller to assign.
TOptional<FBreakpoint> ToBreakpoint(const FJsonValue&);

// The breakpoints' `Id`s are left for the caller to assign.
TOptional<TTuple<TWriteBarrier<VUniqueString>, FSourcePathBreakpoints>> ToBreakpoints(FRunningContext, const FJsonObject&);

TSharedRef<FJsonObject> ToJsonObject(const FBreakpoint&);

TSharedRef<FJsonObject> ToJsonObject(const TArray<FBreakpoint>&);
} // namespace Verse::SocketDebugger

#endif
