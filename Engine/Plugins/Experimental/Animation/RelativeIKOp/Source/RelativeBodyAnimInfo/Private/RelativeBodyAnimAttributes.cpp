// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativeBodyAnimAttributes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RelativeBodyAnimAttributes)

const FName& FRelativeBodyGraphData::GetAttributeName()
{
	static FName GraphAttribName = TEXT("RelativeGraphData");
	return GraphAttribName;
}

const FName& FRelativeBodyFrameData::GetAttributeName()
{
	static FName FrameAttribName = TEXT("RelativeFrameData");
	return FrameAttribName;
}
