// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AbstractSkeletonLabelCollection.h"

#include "LabelReference.generated.h"

USTRUCT()
struct FUAFLabelReference
{
	GENERATED_BODY()
		
	UPROPERTY(EditAnywhere, Category=Default)
	TWeakObjectPtr<UAbstractSkeletonLabelCollection> LabelCollection;
		
	UPROPERTY(EditAnywhere, Category=Default)
	FUAFLabelGuid LabelGuid;
	
	FUAFLabelReference() = default;
	
	// TODO: Only allow label collections to be able to construct FUAFLabelReferences
	FUAFLabelReference(TWeakObjectPtr<UAbstractSkeletonLabelCollection> InLabelCollection, FUAFLabelGuid InLabelGuid)
		: LabelCollection(InLabelCollection)
		, LabelGuid(InLabelGuid)
	{
	}
	
	FName FindName() const
	{
		return LabelCollection.IsValid() ? LabelCollection->FindLabelName(LabelGuid): NAME_None;
	}

	const UScriptStruct* FindType() const
	{
		return LabelCollection.IsValid() ? LabelCollection->FindLabelType(LabelGuid) : nullptr;
	}
	
	[[nodiscard]] bool IsValid() const
	{
		return LabelCollection.IsValid() && LabelGuid.IsValid();
	}
	
	bool operator==(const FUAFLabelReference& Other) const
	{
		return LabelCollection == Other.LabelCollection && LabelGuid == Other.LabelGuid;
	}
	
	bool operator!=(const FUAFLabelReference& Other) const
	{
		return !(*this == Other);
	}
};