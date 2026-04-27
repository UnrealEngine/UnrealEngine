// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "AbstractSkeletonLabelCollection.generated.h"

#define UE_API UAF_API

UCLASS(MinimalAPI, BlueprintType)
class UAbstractSkeletonLabelCollection : public UObject
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	// UObject implementation
	virtual void PostEditUndo() override;
	
	UE_API bool AddLabel(const FName InLabel);

	UE_API bool MoveLabelBefore(const FName LabelToMove, const FName ExistingLabel);
	
	UE_API bool MoveLabelAfter(const FName LabelToMove, const FName ExistingLabel);
	
	UE_API bool SwapLabels(const FName LabelA, const FName LabelB);
	
	UE_API bool RenameLabel(const FName OldLabel, const FName NewLabel);

	UE_API bool RemoveLabel(const FName InLabel);

	[[nodiscard]] UE_API FDelegateHandle RegisterOnLabelsChanged(FSimpleMulticastDelegate::FDelegate&& InDelegate);
	UE_API bool UnregisterOnLabelsChanged(const FDelegateHandle InHandle);
#endif // WITH_EDITOR

	UE_API bool HasLabel(const FName InLabel) const;

	UE_API TConstArrayView<FName> GetLabels() const;

private:
	// Called internally whenever a change is made to the labels
	void OnLabelsChanged() const;
	
	UPROPERTY()
	TArray<FName> Labels;

#if WITH_EDITOR
	FSimpleMulticastDelegate OnLabelsChangedDelegate;

	int32 SuppressOnLabelsChangedDelegate = 0;
#endif
};

#undef UE_API
