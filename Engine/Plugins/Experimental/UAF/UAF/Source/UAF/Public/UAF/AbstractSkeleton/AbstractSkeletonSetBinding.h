// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AbstractSkeletonSetCollection.h"
#include "Animation/AnimData/AttributeIdentifier.h"
#include "Animation/BuiltInAttributeTypes.h"
#include "UAF/Attributes/AttributeBindingData.h"

#include "AbstractSkeletonSetBinding.generated.h"

#define UE_API UAF_API

class UAbstractSkeletonSetCollection;
class USkeleton;

// TODO: Merge FAbstractSkeleton_BoneBinding and FAbstractSkeleton_AttributeBinding
USTRUCT()
struct FAbstractSkeleton_BoneBinding
{
	GENERATED_BODY()

	UPROPERTY()
	FUAFSetGuid SetGuid;

	UPROPERTY()
	FName BoneName;
};

// TODO: Merge FAbstractSkeleton_BoneBinding and FAbstractSkeleton_AttributeBinding
// Curves are represented as float attributes detached from any bone
USTRUCT()
struct FAbstractSkeleton_AttributeBinding
{
	GENERATED_BODY()

	UPROPERTY()
	FUAFSetGuid SetGuid;

	// TODO: Don't use FAnimationAttributeIdentifier
	UPROPERTY()
	FAnimationAttributeIdentifier Attribute;
};

UCLASS(MinimalAPI, BlueprintType)
class UAbstractSkeletonSetBinding : public UObject
{
	GENERATED_BODY()

public:
	// UObject implementation
#if WITH_EDITOR
	virtual void PostLoad() override;
	virtual void PreEditUndo() override;
	virtual void PostEditUndo() override;
	virtual void PreEditChange(FProperty* PropertyAboutToChange) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	virtual void GetPreloadDependencies(TArray<UObject*>& OutDeps) override;

	UE_API bool SetSkeleton(const TObjectPtr<USkeleton> InSkeleton);

	UE_API TObjectPtr<USkeleton> GetSkeleton() const;

	UE_API bool SetSetCollection(const TObjectPtr<UAbstractSkeletonSetCollection> InSetCollection);
	
	UE_API TObjectPtr<const UAbstractSkeletonSetCollection> GetSetCollection() const;
	
	// Bone Bindings

	UE_API bool AddBoneToSet(const FName BoneName, const FUAFSetGuid& SetGuid);

	UE_API bool RemoveBoneFromSet(const FName BoneName);

	UE_API bool IsBoneInSet(const FName BoneName) const;

	UE_API bool IsBoneInSet(const FName BoneName, const FUAFSetGuid& SetGuid) const;

	// Returns the name of the set that the provided bone is in or NAME_None if bone is unbound.
	UE_API FUAFSetGuid GetBoneSet(const FName BoneName);

	UE_API const TConstArrayView<FAbstractSkeleton_BoneBinding> GetBoneBindings() const;
		
	// Attribute Bindings

	// Adds all the default attributes that should always be present
	UE_API void AddDefaultAttributes();

	UE_API bool AddAttributeToSet(const FAnimationAttributeIdentifier Attribute, const FUAFSetGuid& SetGuid);

	// Note this function does two different things depending on the type of attribute provided.
	// If the attribute is bound then it is unbound from its set. This does not remove it from the
	// set binding and instead just assigns it to the NANE_None set.
	// If the attribute is unbound then it is completely removed from the set binding.
	// TODO: This function needs to be changed to avoid confusion
	UE_API bool RemoveAttributeFromSet(const FAnimationAttributeIdentifier Attribute);

	// Unbinds all attributes bound to a set. Returns whether or not any attributes were removed.
	UE_API bool RemoveAllFromSet(const FUAFSetGuid& SetGuid);
	
	// Returns if an attribute with the given name is currently stored in this set binding.
	// Note that an attribute existing does not mean it is bound to a set.
	[[nodiscard]] UE_API bool ContainsAttribute(const FName AttributeName) const;
	
	// Returns true if the provided attribute is in ANY set
	UE_API bool IsAttributeInSet(const FAnimationAttributeIdentifier Attribute) const;

	// Returns true if the provided attribute is in the provided set
	UE_API bool IsAttributeInSet(const FAnimationAttributeIdentifier Attribute, const FUAFSetGuid& SetGuid) const;

	UE_API const TConstArrayView<FAbstractSkeleton_AttributeBinding> GetAttributeBindings() const;

#if WITH_EDITOR
	[[nodiscard]] UE_API FDelegateHandle RegisterOnBindingsChanged(FSimpleMulticastDelegate::FDelegate&& InDelegate);
	UE_API bool UnregisterOnBindingsChanged(const FDelegateHandle InHandle);

	// Delegate to allow external systems to respond to whenever the skeleton this set binding is bound to changes
	[[nodiscard]] UE_API FDelegateHandle RegisterOnSkeletonChanged(FSimpleMulticastDelegate::FDelegate&& InDelegate);
	UE_API bool UnregisterOnSkeletonChanged(const FDelegateHandle InHandle);
#endif

private:
#if WITH_EDITOR
	// Called whenever the skeleton asset we are bound to is changed to another skeleton
	// or if the skeleton's hierarchy is changed.
	void OnSkeletonChanged();

	void OnSetCollectionChanged();

	// If a change is made to the set collection while we are loaded/unloaded we need
	// to remove any bindings that are bound to invalid sets
	void FilterOrphanedBindings();
#endif

	void ClearBindings();

	// Called internally whenever a change is made to the attribute bindings (bones + attributes)
	void OnBindingsChanged();

	void RebuildBindingData();

#if WITH_EDITOR
	void RegisterSkeletonDelegates();
	void UnregisterSkeletonDelegates();

	void RegisterSetCollectionDelegates();
	void UnregisterSetCollectionDelegates();
#endif

	UPROPERTY(EditAnywhere, Category = Default, meta = (NoResetToDefault))
	TObjectPtr<UAbstractSkeletonSetCollection> SetCollection;
	
	UPROPERTY(EditAnywhere, Category = Default, meta = (NoResetToDefault), AssetRegistrySearchable)
	TObjectPtr<USkeleton> Skeleton;

	UPROPERTY()
	TArray<FAbstractSkeleton_BoneBinding> BoneBindings;

	UPROPERTY()
	TArray<FAbstractSkeleton_AttributeBinding> AttributeBindings;

	// TODO: Cache sets in PostLoad for cooked builds

#if WITH_EDITOR
	FDelegateHandle SetCollectionChangedHandle;

	FSimpleMulticastDelegate OnBindingsChangedDelegate;

	// Called to notify external systems when the skeleton asset this set binding links to changes
	// OR if the bound skeleton's hierarchy changes
	FSimpleMulticastDelegate OnSkeletonChangedDelegate;
#endif
};

#undef UE_API
