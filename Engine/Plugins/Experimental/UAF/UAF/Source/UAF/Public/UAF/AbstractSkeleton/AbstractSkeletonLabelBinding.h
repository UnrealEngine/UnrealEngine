// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "AbstractSkeletonLabelBinding.generated.h"

#define UE_API UAF_API

class UAbstractSkeletonLabelCollection;
class USkeleton;

USTRUCT()
struct FAbstractSkeleton_LabelBinding
{
	GENERATED_BODY()

	UPROPERTY()
	FName Label;

	UPROPERTY()
	FName BoneName;

	UPROPERTY()
	TObjectPtr<const UAbstractSkeletonLabelCollection> SourceCollection;
};

UCLASS(MinimalAPI, BlueprintType)
class UAbstractSkeletonLabelBinding : public UObject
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
#endif // WITH_EDITOR
	
#if WITH_EDITOR
	UE_API bool BindBoneToLabel(const TNonNullPtr<const UAbstractSkeletonLabelCollection> InCollection, const FName BoneName, const FName Label);

	UE_API bool UnbindBoneFromLabel(const TNonNullPtr<const UAbstractSkeletonLabelCollection> InCollection, const FName BoneName, const FName Label);

	UE_API bool AddLabelCollection(const TNonNullPtr<UAbstractSkeletonLabelCollection> InCollection);

	UE_API bool RemoveLabelCollection(const TNonNullPtr<UAbstractSkeletonLabelCollection> InCollection);
	
	UE_API bool SetSkeleton(const TObjectPtr<USkeleton> InSkeleton);

#endif // WITH_EDITOR
	
	UE_API bool IsLabelBound(const TNonNullPtr<const UAbstractSkeletonLabelCollection> InCollection, const FName LabelName) const;

	UE_API FName GetLabelBinding(const TNonNullPtr<const UAbstractSkeletonLabelCollection> InCollection, const FName LabelName) const;

	UE_API TConstArrayView<FAbstractSkeleton_LabelBinding> GetLabelBindings() const;
	
	UE_API TObjectPtr<USkeleton> GetSkeleton() const;

	UE_API TConstArrayView<TObjectPtr<UAbstractSkeletonLabelCollection>> GetLabelCollections() const;

#if WITH_EDITOR
	[[nodiscard]] UE_API FDelegateHandle RegisterOnBindingsChanged(FSimpleMulticastDelegate::FDelegate&& InDelegate);
	UE_API bool UnregisterOnBindingsChanged(const FDelegateHandle InHandle);

	// Delegate to allow external systems to respond to whenever the skeleton this set binding is bound to changes
	[[nodiscard]] UE_API FDelegateHandle RegisterOnSkeletonChanged(FSimpleMulticastDelegate::FDelegate&& InDelegate);
	UE_API bool UnregisterOnSkeletonChanged(const FDelegateHandle InHandle);
#endif
	
private:
	// Called internally whenever a change is made to the bindings
	void OnBindingsChanged() const;

#if WITH_EDITOR
	// Called whenever the skeleton asset we are bound to is changed to another skeleton
	// or if the skeleton's hierarchy is changed.
	void OnSkeletonChanged() const;

	// If a change is made to the label collection while we are loaded/unloaded we need
	// to remove any bindings that are bound to invalid labels
	void FilterOrphanedBindings();
	
	void OnLabelCollectionsChanged();
	
	void RegisterSkeletonDelegates();
	void UnregisterSkeletonDelegates();

	void RegisterLabelCollectionDelegates();
	void UnregisterLabelCollectionDelegates();
#endif

	void ClearBindings();
	
	UPROPERTY()
	TArray<TObjectPtr<UAbstractSkeletonLabelCollection>> LabelCollections;

	UPROPERTY(EditAnywhere, Category = Default, AssetRegistrySearchable)
	TObjectPtr<USkeleton> Skeleton;

	UPROPERTY()
	TArray<FAbstractSkeleton_LabelBinding> LabelBindings;

#if WITH_EDITOR
	FSimpleMulticastDelegate OnBindingsChangedDelegate;

	// Called to notify external systems when the skeleton asset this set binding links to changes
	// OR if the bound skeleton's hierarchy changes
	FSimpleMulticastDelegate OnSkeletonChangedDelegate;

	TArray<FDelegateHandle> OnLabelBindingChangedDelegates;
#endif
};

#undef UE_API
