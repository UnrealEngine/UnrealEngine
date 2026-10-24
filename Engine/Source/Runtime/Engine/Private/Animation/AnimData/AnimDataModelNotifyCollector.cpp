// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/AnimData/AnimDataModelNotifyCollector.h"
#include "Animation/AnimData/AnimDataNotifications.h"

#if WITH_EDITORONLY_DATA
namespace UE
{
namespace Anim
{
void FAnimDataModelNotifyCollector::Handle(EAnimDataModelNotifyType NotifyType)
{
	if (BracketDepth == 0)
	{
		Reset();
		bDataModified = false;
	}

	NotifyTypes.Add(NotifyType);

	if (NotifyType == EAnimDataModelNotifyType::BracketOpened)
	{
		++BracketDepth;
	}
	else if (NotifyType == EAnimDataModelNotifyType::BracketClosed)
	{
		--BracketDepth;
	}
}
}
}
#endif
