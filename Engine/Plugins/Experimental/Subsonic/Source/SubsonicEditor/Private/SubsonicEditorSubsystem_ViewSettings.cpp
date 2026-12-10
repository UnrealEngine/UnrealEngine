// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicEditorSubsystem.h"

#include "SubsonicEditorUserSettings.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionEditorSubsystemPrivate.h"

namespace UE::Subsonic::EditorSubsystemViewSettingsPrivate
{
	using namespace EventCollectionEditorSubsystemPrivate;

	bool ValidateIsActionType(const TCHAR* FunctionName, const UScriptStruct* ActionType)
	{
		if (!ActionType || !ActionType->IsChildOf(Core::FSubsonicEventActionBase::StaticStruct()))
		{
			RaiseError(FunctionName, FString::Printf(TEXT("'%s' is not a Subsonic action type (see GetActionTypes)"), *GetNameSafe(ActionType)));
			return false;
		}
		return true;
	}
} // namespace UE::Subsonic::EditorSubsystemViewSettingsPrivate

namespace UE::Subsonic
{
	ESubsonicEventPickerOrganization USubsonicEditorSubsystem::GetEventPickerOrganization() const
	{
		const USubsonicEditorUserSettings* Settings = GetDefault<USubsonicEditorUserSettings>();
		return Settings->EventPickerOrganization;
	}

	void USubsonicEditorSubsystem::SetEventPickerOrganization(ESubsonicEventPickerOrganization Organization)
	{
		USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>();
		Settings->EventPickerOrganization = Organization;
		Settings->SaveConfig();
	}

	ESubsonicActionEventViewMode USubsonicEditorSubsystem::GetActionEventViewMode(UScriptStruct* ActionType) const
	{
		using namespace EditorSubsystemViewSettingsPrivate;

		if (!ValidateIsActionType(TEXT("GetActionEventViewMode"), ActionType))
		{
			return ESubsonicActionEventViewMode::Simple;
		}

		const USubsonicEditorUserSettings* Settings = GetDefault<USubsonicEditorUserSettings>();
		const bool bIsAdvanced = Settings->AdvancedActionEventViewStructs.Contains(ActionType->GetFName());
		return bIsAdvanced ? ESubsonicActionEventViewMode::Advanced : ESubsonicActionEventViewMode::Simple;
	}

	void USubsonicEditorSubsystem::SetActionEventViewMode(UScriptStruct* ActionType, ESubsonicActionEventViewMode Mode)
	{
		using namespace EditorSubsystemViewSettingsPrivate;

		if (!ValidateIsActionType(TEXT("SetActionEventViewMode"), ActionType))
		{
			return;
		}

		USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>();
		Settings->SetActionEventViewMode(ActionType->GetFName(), Mode);
	}
} // namespace UE::Subsonic
