// Copyright Epic Games, Inc. All Rights Reserved.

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
