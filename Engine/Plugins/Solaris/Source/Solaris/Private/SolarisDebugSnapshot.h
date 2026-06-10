// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "uLang/Common/Text/UTF8String.h"
#include "UObject/Script.h" // For CodeSkipSizeType

/* FSolarisVariable
 *****************************************************************************/

struct FSolarisVariable
{
	FName Name;
	uLang::CUTF8String Value;
	int32 ChildAggregateIndex; // If this type as child variables (e.g. an object), this is their index in the Aggregates array of the stack frame, INDEX_NONE if not set
	bool bParam; // This is the value of a function parameter
};

/* FSolarisAggregate
 *****************************************************************************/

struct FSolarisAggregate
{
	TArray<FSolarisVariable> Variables;
};

/* FSolarisStackFrame
 *****************************************************************************/

struct FSolarisStackFrame
{
	enum class EId : int32 {};

	EId Id; // Unique global identifier of this stack frame
	CodeSkipSizeType ByteCodeOffset; // The byte code offset within the scope
	UFunction* Scope; // The function scope of this frame
	int32 AggregateIndexParams; // Where in the snapshot's aggregate array to find the aggregate of this stack frame's parameters
	int32 AggregateIndexLocals; // Same, for non-parameter locals
	int32 AggregateIndexSelf; // Same, for the context object
};

/* FSolarisDebugSnapshot
 *****************************************************************************/

struct FSolarisDebugSnapshot
{
	FSolarisDebugSnapshot(const UObject* ActiveObject, const FFrame& StackFrame, int RecursionDepth);

	// Given a UStruct, gather its properties and create an aggregate from it
	// Returns the index in the aggregate array of the newly created aggregrate
	int32 RecursivelyGatherAggregate(UStruct* Struct, void* Data, TOptional<bool> bParamFilter, int RecursionDepth);

	TArray<FSolarisStackFrame> StackFrames;

	// Aggregates are groups of variables in a function scope or object
	// In the DAP these are referenced by the "variablesReference" (subtract 1 to get the index)
	TArray<FSolarisAggregate> Aggregates;
};
