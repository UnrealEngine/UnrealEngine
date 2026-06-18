// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNextRigVMFunctionData.generated.h"

// Packed (direction|index) for a function's external variable: top bit = input/output, lower 31 bits = the external-variable index.
struct FArgumentIndexAndDirection
{
	FArgumentIndexAndDirection(uint32 Index, bool bIsInput)
	{
		check(Index <= 0x7FFFFFFFu);
		Value = (bIsInput ? (1u << 31) : 0u) | (Index & 0x7FFFFFFFu);
	}

	bool IsInput() const { return (Value & 0x80000000u) != 0; }
	bool IsOutput() const { return !IsInput(); }
	uint32 GetIndex() const { return Value & 0x7FFFFFFFu; }
	uint32 GetValue() const { return Value; }

	explicit FArgumentIndexAndDirection(uint32 InValue) : Value(InValue) {}
protected:
	uint32 Value;
};

// Rebuilt from scratch by UUAFRigVMAssetEditorData::BuildFunctionWrapperEvents on every compile, so internal layout changes don't require a serialization version gate.
USTRUCT()
struct FAnimNextRigVMFunctionData
{
	GENERATED_BODY()

	friend class UUAFRigVMAssetEditorData;

	// Stable GUID identifying the function (survives renames). This corresponds to the RigVM function's GUID
	UPROPERTY()
	FGuid FunctionGuid;

	// The name of the function
	UPROPERTY()
	FName Name;

	// The mangled event name of the function
	UPROPERTY()
	FName EventName;

	// Public functions are allowed for cross-vm calls, private are internal(owner)-asset only
	UPROPERTY()
	bool bIsPublic = true;

	FArgumentIndexAndDirection ArgumentIndexAndDirection(const FName& InName) const
	{
		const int32 ArgArrayIndex = ArgNames.IndexOfByKey(InName);
		check(ArgArrayIndex != INDEX_NONE);
		return FArgumentIndexAndDirection(ArgumentIndexAndDirections[ArgArrayIndex]);
	}
	uint32 NumberOfArguments() const { return ArgumentIndexAndDirections.Num(); }
	FArgumentIndexAndDirection ArgumentIndexAndDirection(int32 Index) const { return FArgumentIndexAndDirection(ArgumentIndexAndDirections[Index]); }

protected:
	// Packed (direction|index) into RigVM external variables for each arg.
	// Parallel to ArgNames: ArgumentIndexAndDirections[i] is the packed value for arg i.
	UPROPERTY()
	TArray<uint32> ArgumentIndexAndDirections;

	// Argument names; parallel to ArgumentIndexAndDirections for name-based dispatch lookup.
	UPROPERTY()
	TArray<FName> ArgNames;
};
