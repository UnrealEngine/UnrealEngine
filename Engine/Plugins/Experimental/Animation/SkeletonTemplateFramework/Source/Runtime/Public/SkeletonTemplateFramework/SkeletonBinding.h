// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SkeletonTemplateFramework/SkeletonTemplate.h"

#include "SkeletonBinding.generated.h"

class USkeleton;

// A skeleton attribute binding
USTRUCT()
struct FSkeletonAttributeBinding
{
	GENERATED_BODY()

	// The name of the attribute in the bound template
	UPROPERTY(EditAnywhere, Category = "Settings")
	FName AttributeName;

	// The name of the bone in the bound skeleton
	UPROPERTY(EditAnywhere, Category = "Settings")
	FName BoneName;
};

// A skeleton binding specifies how a skeleton binds to a template. A binding asset specifies
// which named attributes bones map to and it can override the named sets/mappings from the
// source template as needed for that skeleton.
UCLASS(MinimalAPI, BlueprintType)
class USkeletonBinding : public UObject
{
	GENERATED_BODY()

public:
	USkeletonBinding(const FObjectInitializer& ObjectInitializer);

	// Sets up the named attributes using the provided template
	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool InitializeFrom(const TObjectPtr<USkeletonTemplate> InTemplate, const TObjectPtr<USkeleton> InSkeleton);
	
protected:
	// The skeleton template to bind
	// We inherit everything from our parent template, allowing us to override things as needed
	UPROPERTY(EditAnywhere, Category = "Settings")
	TObjectPtr<USkeletonTemplate> Template;

	// The skeleton to bind
	// Bones/curves/etc from our skeleton can be bound to named attributes within the template
	// Any unbound entries are considered named attributes as well
	UPROPERTY(EditAnywhere, Category = "Settings")
	TObjectPtr<USkeleton> Skeleton;

	// The list of bound attributes
	UPROPERTY(EditAnywhere, Category = "Settings")
	TArray<FSkeletonAttributeBinding> AttributeBindings;

	// The list of attributes within this binding (includes attributes from the template and any unmapped entries from the skeleton)
	UPROPERTY(VisibleAnywhere, Category = "Settings")
	TArray<FSkeletonNamedAttribute> NamedAttributes;

	// The list of attribute sets within this binding (includes sets from the template and any overrides we might have)
	// TODO: A binding can only override sets not add/remove them
	UPROPERTY(EditAnywhere, Category = "Settings")
	TArray<FSkeletonNamedAttributeSet> NamedAttributeSets;

	// The list of attribute mappings within this binding (includes mappings from the template and any overrides we might have)
	// TODO: A binding can only override mappings not add/remove them
	UPROPERTY(EditAnywhere, Category = "Settings")
	TArray<FSkeletonNamedAttributeMapping> NamedAttributeMappings;

	// The cached skeleton GUID, if it differs from the one in the bound skeleton,
	// we are stale and we need to recompute our effective data
	UPROPERTY()
	FGuid CachedSkeletonGuid;

	// The cached template hash value, if the hash differs it means our effective data
	// is stale and needs to be recomputed
	UPROPERTY()
	uint32 CachedParentTemplateHash = 0;
};
