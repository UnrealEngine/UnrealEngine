// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"

#include "UAFSkeletonUserData.generated.h"

#define UE_API UAF_API

class UAbstractSkeletonLabelBinding;
class UAbstractSkeletonSetBinding;
class USkeleton;
struct FUAFLabelReference;

// Encapsulates the extra skeleton user data necessary for UAF
UCLASS(MinimalAPI, BlueprintType, meta = (DisplayName = "UAF Skeleton Data"))
class UUAFSkeletonUserData : public UAssetUserData
{
	GENERATED_BODY()

public:
	// Returns the UAF skeleton user data associated with the specified skeleton
	// If one isn't set by the user, a new one is allocated on demand and cached
	static UE_API UUAFSkeletonUserData* FromSkeleton(TNonNullPtr<USkeleton> Skeleton);

	// The default abstract skeleton label binding asset to use
	UE_API UAbstractSkeletonLabelBinding* GetLabelBinding() const;

	// The default abstract skeleton set binding asset to use
	UE_API UAbstractSkeletonSetBinding* GetSetBinding() const;

	// Returns the attribute name InLabel is bound to on InSkeleton's UAF label binding (a bone name for
	// bone-transform labels, otherwise the curve / animation-attribute name). NAME_None if unresolved.
	static UE_API FName GetLabelAttributeName(const USkeleton* InSkeleton, const FUAFLabelReference& InLabel);

private:
	// The default abstract skeleton label binding asset to use
	UPROPERTY(EditAnywhere, Category = AbstractSkeleton)
	TObjectPtr<UAbstractSkeletonLabelBinding> LabelBinding;

	// The default abstract skeleton set binding asset to use
	UPROPERTY(EditAnywhere, Category = AbstractSkeleton)
	TObjectPtr<UAbstractSkeletonSetBinding> SetBinding;
};

#undef UE_API
