// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseFields/VerseFieldsAPI.h"

#include "HAL/IConsoleManager.h"

namespace UE::EntityEditor::VerseFields
{
	namespace Private
	{
		static TAutoConsoleVariable<int32> CVarEnable(
			TEXT("teds.VerseEntityFields.Enable"),
			0,
			TEXT("0: disable all VerseEntityFields behavior, 1: enable TEDS Verse DynamicField model."),
			ECVF_Default);

	}

	bool IsEnabled()
	{
		return Private::CVarEnable.GetValueOnGameThread() != 0;
	}
}
