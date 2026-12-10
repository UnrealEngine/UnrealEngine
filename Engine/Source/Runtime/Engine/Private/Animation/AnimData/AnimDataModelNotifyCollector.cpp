// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
