// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGEditorCommon.h"

#include "PCGModule.h"

#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGEditorCommon)

namespace FPCGEditorCommon
{
	TAutoConsoleVariable<bool> CVarShowAdvancedAttributesFields(
		TEXT("pcg.graph.ShowAdvancedAttributes"),
		false,
		TEXT("Control whether advanced attributes/properties are shown in the PCG graph editor"));

	void Helpers::DispatchEditorToast(const FText& Text, const FText& SubText, const float Duration, TOptional<ELogVerbosity::Type> AlsoLogWithType)
	{
		FNotificationInfo ToastInfo(Text);
		ToastInfo.ExpireDuration = Duration;
		ToastInfo.bFireAndForget = true;
		ToastInfo.SubText = SubText;

		FSlateNotificationManager::Get().AddNotification(ToastInfo);
		
		if (AlsoLogWithType.IsSet() && GLog)
		{
			GLog->Serialize(*FText::Format(INVTEXT("{0}: {1}"), Text, SubText).ToString(), *AlsoLogWithType, LogPCG.GetCategoryName());
		}
	}
}
