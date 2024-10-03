// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "SkeletonTemplate.generated.h"

// A skeleton named attribute
USTRUCT()
struct FSkeletonNamedAttribute
{
	GENERATED_BODY()

	// The name of the attribute
	UPROPERTY(EditAnywhere, Category = "Settings")
	FName Name;

	// The name of the parent attribute (optional)
	UPROPERTY(EditAnywhere, Category = "Settings")
	FName ParentName;

	// TODO: Attribute Type
};

// A skeleton named attribute set
USTRUCT()
struct FSkeletonNamedAttributeSet
{
	GENERATED_BODY()

	// The name of the attribute set
	UPROPERTY(EditAnywhere, Category = "Settings")
	FName Name;

	// The list of attributes within this set
	UPROPERTY(EditAnywhere, Category = "Settings")
	TArray<FName> NamedAttributes;

	// TODO: Add a hierarchy table, it maps named attributes to which sub-parts are included
	// Sub-parts are defined per attribute type (e.g. FTransform has rotation/translation/scale sub-parts)
};

// A skeleton named attribute mapping
USTRUCT()
struct FSkeletonNamedAttributeMapping
{
	GENERATED_BODY()

	// The name of the attribute mapping
	UPROPERTY(EditAnywhere, Category = "Settings")
	FName Name;

	// The name of the source attribute set to use as keys in our mapping
	UPROPERTY(EditAnywhere, Category = "Settings")
	FName SourceAttributeSet;

	// TODO: Mapping type

	// TODO: Add a hierarchy table, it maps named attributes from our source set to values of the mapping type
};

// A skeleton template specifies a list of attributes that skeletons can contain as well
// as sets and data mappings. A skeleton binding asset can then map each attribute to
// a skeleton bone/curve/etc as well as override any set/mapping values inherited from
// its template.
UCLASS(MinimalAPI, BlueprintType)
class USkeletonTemplate : public UObject
{
	GENERATED_BODY()

public:
	USkeletonTemplate(const FObjectInitializer& ObjectInitializer);

protected:
	// An optional parent template we can derive from
	// We inherit everything from our parent template, allowing us to override things as needed
	UPROPERTY(EditAnywhere, Category = "Settings")
	TObjectPtr<USkeletonTemplate> ParentTemplate;

	// The list of attributes within this template
	UPROPERTY(EditAnywhere, Category = "Settings")
	TArray<FSkeletonNamedAttribute> NamedAttributes;

	// The list of attribute sets within this template
	UPROPERTY(EditAnywhere, Category = "Settings")
	TArray<FSkeletonNamedAttributeSet> NamedAttributeSets;

	// The list of attribute mappings within this template
	UPROPERTY(EditAnywhere, Category = "Settings")
	TArray<FSkeletonNamedAttributeMapping> NamedAttributeMappings;

	// The list of attributes within this template, including the parent template
	UPROPERTY()
	TArray<FSkeletonNamedAttribute> EffectiveNamedAttributes;

	// The list of attribute sets within this template, including the parent template
	UPROPERTY()
	TArray<FSkeletonNamedAttributeSet> EffectiveNamedAttributeSets;

	// The list of attribute mappings within this template, including the parent template
	UPROPERTY()
	TArray<FSkeletonNamedAttributeMapping> EffectiveNamedAttributeMappings;

	// The is a hash of our user authored values that derived templates can rely on to
	// detect staleness
	UPROPERTY()
	uint32 AssetHash = 0;

	// The cached parent template hash value, if the hash differs it means our effective data
	// is stale and needs to be recomputed from the parent and our user authored values
	UPROPERTY()
	uint32 CachedParentTemplateHash = 0;
};
