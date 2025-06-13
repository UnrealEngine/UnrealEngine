// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataLinkInstance.h"
#include "StructUtils/StructView.h"

bool FDataLinkInputData::SerializeFromMismatchedTag(const FPropertyTag& InPropertyTag, FStructuredArchive::FSlot InSlot)
{
	if (InPropertyTag.GetType().IsStruct(FInstancedStruct::StaticStruct()->GetFName()))
	{
		FInstancedStruct::StaticStruct()->SerializeItem(InSlot, &Payload, nullptr);
		return true;
	}
	return false;
}

TArray<FConstStructView> FDataLinkInstance::GetInputDataViews() const
{
	TArray<FConstStructView> StructViews;
	StructViews.Reserve(InputData.Num());

	for (const FDataLinkInputData& InputDataEntry : InputData)
	{
		StructViews.Emplace(InputDataEntry.Payload);
	}

	return StructViews;
}
