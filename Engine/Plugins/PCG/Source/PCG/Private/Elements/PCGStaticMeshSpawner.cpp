// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGStaticMeshSpawner.h"

#include "PCGCustomVersion.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"

#include "GameFramework/Actor.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGStaticMeshSpawner)

#define LOCTEXT_NAMESPACE "PCGStaticMeshSpawnerElement"

#if WITH_EDITOR
FText UPCGStaticMeshSpawnerSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Static Mesh Spawner");
}

void UPCGStaticMeshSpawnerSettings::ApplyDeprecation(UPCGNode* InOutNode)
{
	check(InOutNode);

	if (DataVersion < FPCGCustomVersion::StaticMeshSpawnerApplyMeshBoundsToPointsByDefault)
	{
		UE_LOGF(LogPCG, Log, "Static Mesh Spawner node migrated from an older version. Disabling 'ApplyMeshBoundsToPoints' by default to match previous behavior.");
		bApplyMeshBoundsToPoints = false;
	}

	Super::ApplyDeprecation(InOutNode);
}
#endif

void UPCGStaticMeshSpawnerSettings::PostLoad()
{
	Super::PostLoad();

	const EObjectFlags Flags = GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional;

#if WITH_EDITOR
	MigrateLegacyMeshSelector();
#endif // WITH_EDITOR

	PostLoadMeshSelector();

	if (!InstancePackerParameters)
	{
		RefreshInstancePacker();
	}
	else
	{
		InstancePackerParameters->SetFlags(Flags);
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (!StaticMeshComponentPropertyOverrides.IsEmpty())
	{
		ComponentPropertyOverrides = MoveTemp(StaticMeshComponentPropertyOverrides);
		StaticMeshComponentPropertyOverrides.Reset();
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

AActor* UPCGStaticMeshSpawnerSettings::GetTargetActor() const
{
	return TargetActor.Get();
}

void UPCGStaticMeshSpawnerSettings::RefreshMeshSelectorState()
{
	Super::RefreshMeshSelectorState();

#if WITH_EDITOR
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	// The legacy object only backs the legacy selector, so picking any other selector drops it.
	if (MeshSelectorParameters && !MeshSelector.GetPtr<FPCGMeshSelectorLegacyObjectStruct>())
	{
		MeshSelectorParameters = nullptr;
		MeshSelectorType = nullptr;
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif // WITH_EDITOR
}

#if WITH_EDITOR
TArray<FPCGSettingsOverridableParam> UPCGStaticMeshSpawnerSettings::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> OverridableParams = Super::GatherOverridableParams();
	OverridableParams.RemoveAll([](const FPCGSettingsOverridableParam& Param)
	{
		return !Param.PropertiesNames.IsEmpty() && Param.PropertiesNames[0] == GET_MEMBER_NAME_CHECKED(UPCGMeshSpawnerSettingsBase, SequenceIndexAttribute);
	});
	return OverridableParams;
}

void UPCGStaticMeshSpawnerSettings::MigrateLegacyMeshSelector()
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (!MeshSelectorParameters)
	{
		return;
	}

	// PostLoad order between an object and its subobjects is not guaranteed, and the selector applies its own deprecations to the data read below.
	MeshSelectorParameters->ConditionalPostLoad();

	if (MeshSelectorParameters->MigrateToMeshSelectorStruct(MeshSelector))
	{
		MeshSelectorParameters = nullptr;
		MeshSelectorType = nullptr;
		return;
	}

	// Selectors with no shared equivalent have nothing to migrate to, so they stay on the deprecated property and keep running.
	UE_LOGF(LogPCG, Warning, "[%ls] Mesh selector '%ls' has no struct equivalent and keeps running through the deprecated selector path. Rebuild the selection using one of the built-in mesh selectors or implement a struct equivalent of the desired selector.",
		*GetPathName(), *MeshSelectorParameters->GetClass()->GetName());

	if (!MeshSelector.GetPtr<FPCGMeshSelectorLegacyObjectStruct>())
	{
		MeshSelector.InitializeAs<FPCGMeshSelectorLegacyObjectStruct>();
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}
#endif // WITH_EDITOR

PRAGMA_DISABLE_DEPRECATION_WARNINGS
void UPCGStaticMeshSpawnerSettings::SetMeshSelectorType(TSubclassOf<UPCGMeshSelectorBase> InMeshSelectorType)
{
	if (!InMeshSelectorType)
	{
		return;
	}

	if (GetDefault<UPCGMeshSelectorBase>(InMeshSelectorType)->MigrateToMeshSelectorStruct(MeshSelector))
	{
		RefreshMeshSelectorState();
	}
	else
	{
		UE_LOGF(LogPCG, Warning, "[%ls] Mesh selector type '%ls' has no shared equivalent, the mesh selector was left unchanged.", *GetName(), *InMeshSelectorType->GetName());
	}
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

#undef LOCTEXT_NAMESPACE
