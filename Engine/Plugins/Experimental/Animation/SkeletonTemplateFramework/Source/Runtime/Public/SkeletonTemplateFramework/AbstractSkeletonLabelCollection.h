// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "AbstractSkeletonLabelCollection.generated.h"

UCLASS(MinimalAPI, BlueprintType)
class UAbstractSkeletonLabelCollection : public UObject
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool AddLabel(const FName InLabel);

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool RenameLabel(const FName InOldLabel, const FName InNewLabel);

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool RemoveLabel(const FName InLabel);

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API TArray<FName>& GetMutableLabels();
#endif // WITH_EDITOR

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API bool HasLabel(const FName InLabel) const;

	SKELETONTEMPLATEFRAMEWORKRUNTIME_API TConstArrayView<FName> GetLabels() const;

private:
	UPROPERTY()
	TArray<FName> Labels; 
};
