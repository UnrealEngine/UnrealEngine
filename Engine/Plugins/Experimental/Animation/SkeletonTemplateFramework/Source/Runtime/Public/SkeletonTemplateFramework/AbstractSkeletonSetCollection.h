// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "AbstractSkeletonSetCollection.generated.h"

USTRUCT()
struct FAbstractSkeletonSet
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Default)
	FName SetName;

	UPROPERTY(EditAnywhere, Category = Default)
	FName ParentSetName;
};

UCLASS(MinimalAPI, BlueprintType)
class UAbstractSkeletonSetCollection : public UObject
{
	GENERATED_BODY()

public:
	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool AddSet(const FName SetName, const FName ParentSetName = NAME_None);

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool HasSet(const FName SetName) const;

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool RenameSet(const FName OldSetName, const FName NewSetName);

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool RemoveSet(const FName SetName);

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool ReparentSet(const FName SetName, const FName NewParentName);

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API const TArrayView<const FAbstractSkeletonSet> GetSetHierarchy() const;

	FName GetParentSetName(const FName SetName) const;

private:
	// Returns true if SetName is a descendant of AncestorSetName.
	// This is for strict descendants, i.e. a set is not a descendant of itself.
	bool IsDescendantOf(const FName SetName, const FName AncestorSetName) const;

	int32 GetSetIndex(const FName SetName) const;

	void SortSetHierarchy();

	FAbstractSkeletonSet& GetSetRef(const FName SetName);

	UPROPERTY()
	TArray<FAbstractSkeletonSet> SetHierarchy; 
};
