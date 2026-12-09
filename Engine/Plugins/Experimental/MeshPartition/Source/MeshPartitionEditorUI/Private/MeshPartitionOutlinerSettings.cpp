// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionOutlinerSettings.h"

#include "HAL/IConsoleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPartitionOutlinerSettings)

namespace UE::MeshPartition
{

namespace OutlinerSettingsLocals
{
	IConsoleVariable* FindSelectOwningActorCVar()
	{
		return IConsoleManager::Get().FindConsoleVariable(TEXT("MeshPartitionOutliner.SelectOwningActor"));
	}
} // namespace OutlinerSettingsLocals

UMeshPartitionOutlinerSettings::UMeshPartitionOutlinerSettings()
{
	CategoryName = TEXT("Plugins");
	SectionName = TEXT("MeshPartitionOutliner");
}

void UMeshPartitionOutlinerSettings::PostInitProperties()
{
	Super::PostInitProperties();

	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	if (IConsoleVariable* const CVar = OutlinerSettingsLocals::FindSelectOwningActorCVar())
	{
		// Saved value applies at low priority, so a command line or ini override still wins for the session
		CVar->Set(bSelectOwningActor, ECVF_SetByProjectSetting);
		bSelectOwningActor = CVar->GetBool();

		CVar->OnChangedDelegate().AddUObject(this, &UMeshPartitionOutlinerSettings::OnSelectOwningActorCVarChanged);
	}
}

#if WITH_EDITOR
void UMeshPartitionOutlinerSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UMeshPartitionOutlinerSettings, bSelectOwningActor))
	{
		if (IConsoleVariable* const CVar = OutlinerSettingsLocals::FindSelectOwningActorCVar())
		{
			// Console priority, so this still applies after the cvar was set from the console
			CVar->Set(bSelectOwningActor, ECVF_SetByConsole);
		}
	}
}
#endif

void UMeshPartitionOutlinerSettings::OnSelectOwningActorCVarChanged(IConsoleVariable* CVar)
{
	const bool bCVarValue = CVar->GetBool();
	if (bCVarValue != bSelectOwningActor)
	{
		bSelectOwningActor = bCVarValue;
		SaveConfig();
	}
}

} // namespace UE::MeshPartition
