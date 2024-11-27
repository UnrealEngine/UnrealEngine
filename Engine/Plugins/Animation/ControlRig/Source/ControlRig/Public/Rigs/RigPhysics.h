// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RigHierarchyComponents.h"
#include "RigPhysics.generated.h"

// This simply exposes FGuid to blueprint, and thus custom UI at some point.
USTRUCT(BlueprintType)
struct CONTROLRIG_API FRigPhysicsSolverID
{
public:
	
	GENERATED_BODY()
	
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Physics, meta=(ShowOnlyInnerProperties))
	FGuid Guid;

	FRigPhysicsSolverID() : Guid() { }
	explicit FRigPhysicsSolverID(const FGuid& InGuid) : Guid(InGuid) { }

	bool IsValid() const
	{
		return Guid.IsValid();
	}

	FString ToString() const
	{
		return Guid.ToString();
	}

	bool operator == (const FRigPhysicsSolverID& InOther) const
	{
		return Guid == InOther.Guid;
	}

	bool operator != (const FRigPhysicsSolverID& InOther) const
	{
		return !(*this == InOther);
	}

	friend FArchive& operator <<(FArchive& Ar, FRigPhysicsSolverID& ID)
	{
		Ar << ID.Guid;
		return Ar;
	}

	friend uint32 GetTypeHash(const FRigPhysicsSolverID& InID)
	{
		return GetTypeHash(InID.Guid);
	}
};

// Danny TODO This is just inheriting from the base component to acquire the casting functions - is there a better way?
USTRUCT(BlueprintType)
struct CONTROLRIG_API FRigPhysicsSolverBase : public FRigBaseComponent
{
	GENERATED_BODY()
	DECLARE_RIG_COMPONENT_METHODS(FRigPhysicsSolverBase)

	virtual ~FRigPhysicsSolverBase() {}

	FName               Name;
	FRigPhysicsSolverID SolverID;
};

USTRUCT()
struct CONTROLRIG_API FRigPhysicsSolverDescription_Deprecated
{
public:
	
	GENERATED_BODY()

	UPROPERTY()
	FRigPhysicsSolverID ID;

	UPROPERTY()
	FName Name;

	FRigPhysicsSolverDescription_Deprecated()
	: ID()
	, Name(NAME_None)
	{}
	
	void Serialize(FArchive& Ar);
	friend FArchive& operator<<(FArchive& Ar, FRigPhysicsSolverDescription_Deprecated& P)
	{
		P.Serialize(Ar);
		return Ar;
	}
};