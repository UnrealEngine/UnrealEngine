// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicEditorUserSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubsonicEditorUserSettings)

namespace UE::Subsonic
{
	void USubsonicEditorUserSettings::SetActionEventViewMode(FName ActionStructName, ESubsonicActionEventViewMode Mode)
	{
		if (Mode == ESubsonicActionEventViewMode::Simple)
		{
			AdvancedActionEventViewStructs.Remove(ActionStructName);
		}
		else
		{
			AdvancedActionEventViewStructs.AddUnique(ActionStructName);
		}
		SaveConfig();
	}
} // namespace UE::Subsonic
