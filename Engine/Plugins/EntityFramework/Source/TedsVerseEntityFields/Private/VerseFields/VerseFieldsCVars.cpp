// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseFields/VerseFieldsAPI.h"

#include "HAL/IConsoleManager.h"

namespace UE::EntityEditor::VerseFields
{
	namespace Private
	{
		static TAutoConsoleVariable<int32> CVarEnable(
			TEXT("teds.VerseEntityFields.Enable"),
			1,
			TEXT("0: disable all VerseEntityFields behavior, 1: enable TEDS Verse DynamicField model."),
			ECVF_Default);

	}

	bool IsEnabled()
	{
		return Private::CVarEnable.GetValueOnAnyThread() != 0;
	}
}
