// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNextVariableReference.h"
#include "UObject/SoftObjectPath.h"

class UUAFRigVMAsset;
struct FAnimNextVariableReference;

// A soft reference to an AnimNext variable
struct FAnimNextSoftVariableReference
{
	FAnimNextSoftVariableReference() = default;

	// Construct a soft reference from a FName
	static FAnimNextSoftVariableReference FromName(FName InName, const FSoftObjectPath& InSoftObjectPath)
	{
		return FAnimNextSoftVariableReference(InName, InSoftObjectPath);
	}

	explicit FAnimNextSoftVariableReference(const FAnimNextVariableReference& VariableReference) : Name(VariableReference.GetName()), SoftObjectPath(VariableReference.GetObject()) 
	{
		ensureAlwaysMsgf(!UE::UAF::IsInternalVariableName(Name), TEXT("Attempting to create soft variable reference using a variable name indicative of a programmatic variable %s"), *Name.ToString());
	}

	// Get the name of the variable
	FName GetName() const
	{
		return Name;
	}

	// Get the asset or struct that the variable reference is contained in
	const FSoftObjectPath& GetSoftObjectPath() const
	{
		return SoftObjectPath;
	}

	// Check whether this can ever refer to a valid variable
	bool IsNone() const
	{
		return Name.IsNone() || SoftObjectPath.IsNull();
	}

	// Set this reference to None
	void Reset()
	{
		Name = NAME_None; 
		SoftObjectPath.Reset();
	}

	bool operator==(const FAnimNextSoftVariableReference& InOther) const
	{
		return Name == InOther.Name && SoftObjectPath == InOther.SoftObjectPath;
	}

	bool operator!=(const FAnimNextSoftVariableReference& InOther) const
	{
		return !(*this == InOther);
	}

	friend uint32 GetTypeHash(const FAnimNextSoftVariableReference& InKey)
	{
		return HashCombineFast(GetTypeHash(InKey.Name), GetTypeHash(InKey.SoftObjectPath));
	}
private:
	FAnimNextSoftVariableReference(FName InName, const FSoftObjectPath& InSoftObjectPath)
		   : Name(InName)
		   , SoftObjectPath(InSoftObjectPath)
	{}

private:
	// The name of the variable
	FName Name;

	// The asset or struct that the variable reference is contained in
	FSoftObjectPath SoftObjectPath;
};

