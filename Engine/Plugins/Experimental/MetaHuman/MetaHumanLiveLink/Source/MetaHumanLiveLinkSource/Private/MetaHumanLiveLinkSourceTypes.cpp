// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanLiveLinkSourceTypes.h"

#define LOCTEXT_NAMESPACE "MetaHumanLiveLinkSource"



/**
 * UMetaHumanLiveLinkSourceRole interface
 */

UScriptStruct* UMetaHumanLiveLinkSourceRole::GetStaticDataStruct() const
{
	return FMetaHumanLiveLinkSourceStaticData::StaticStruct();
}

UScriptStruct* UMetaHumanLiveLinkSourceRole::GetFrameDataStruct() const
{
	return FMetaHumanLiveLinkSourceFrameData::StaticStruct();
}

UScriptStruct* UMetaHumanLiveLinkSourceRole::GetBlueprintDataStruct() const
{
	return FMetaHumanLiveLinkSourceBlueprintData::StaticStruct();
}

bool UMetaHumanLiveLinkSourceRole::InitializeBlueprintData(const FLiveLinkSubjectFrameData& InSourceData, FLiveLinkBlueprintDataStruct& OutBlueprintData) const
{
	bool bSuccess = false;

	FMetaHumanLiveLinkSourceBlueprintData* BlueprintData = OutBlueprintData.Cast<FMetaHumanLiveLinkSourceBlueprintData>();
	const FMetaHumanLiveLinkSourceStaticData* StaticData = InSourceData.StaticData.Cast<FMetaHumanLiveLinkSourceStaticData>();
	const FMetaHumanLiveLinkSourceFrameData* FrameData = InSourceData.FrameData.Cast<FMetaHumanLiveLinkSourceFrameData>();

	if (BlueprintData && StaticData && FrameData)
	{
		GetStaticDataStruct()->CopyScriptStruct(&BlueprintData->StaticData, StaticData);
		GetFrameDataStruct()->CopyScriptStruct(&BlueprintData->FrameData, FrameData);
		bSuccess = true;
	}

	return bSuccess;
}

FText UMetaHumanLiveLinkSourceRole::GetDisplayName() const
{
	return LOCTEXT("SourceRole", "MetaHuman");
}

bool UMetaHumanLiveLinkSourceRole::IsStaticDataValid(const FLiveLinkStaticDataStruct& InStaticData, bool& bOutShouldLogWarning) const
{
	bool bResult = Super::IsStaticDataValid(InStaticData, bOutShouldLogWarning);

	if (bResult)
	{
		const FMetaHumanLiveLinkSourceStaticData* StaticData = InStaticData.Cast<FMetaHumanLiveLinkSourceStaticData>();
		bResult = StaticData != nullptr;
	}

	return bResult;
}

bool UMetaHumanLiveLinkSourceRole::IsFrameDataValid(const FLiveLinkStaticDataStruct& InStaticData, const FLiveLinkFrameDataStruct& InFrameData, bool& bOutShouldLogWarning) const
{
	bool bResult = Super::IsFrameDataValid(InStaticData, InFrameData, bOutShouldLogWarning);

	if (bResult)
	{
		const FMetaHumanLiveLinkSourceFrameData* FrameData = InFrameData.Cast<FMetaHumanLiveLinkSourceFrameData>();
		bResult = IsStaticDataValid(InStaticData, bOutShouldLogWarning) && FrameData != nullptr;
	}

	return bResult;
}

#undef LOCTEXT_NAMESPACE
