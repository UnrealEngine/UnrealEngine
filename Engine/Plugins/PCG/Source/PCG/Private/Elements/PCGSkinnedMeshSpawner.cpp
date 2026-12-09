// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGSkinnedMeshSpawner.h"

#include "PCGCustomVersion.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "InstanceDataPackers/PCGInstanceDataPackerByAttribute.h"
#include "InstanceDataPackers/PCGInstanceDataPackerByRegex.h"
#include "InstanceDataPackers/PCGSkinnedMeshInstanceDataPackerByAttribute.h"
#include "InstanceDataPackers/PCGSkinnedMeshInstanceDataPackerByRegex.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "MeshSelectors/PCGMeshSelectorByAttributeStruct.h"
#include "MeshSelectors/PCGSkinnedMeshSelector.h"

#include "GameFramework/Actor.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSkinnedMeshSpawner)

#define LOCTEXT_NAMESPACE "PCGSkinnedMeshSpawnerElement"

#if WITH_EDITOR
FText UPCGSkinnedMeshSpawnerSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Skinned Mesh Spawner");
}

void UPCGSkinnedMeshSpawnerSettings::ApplyDeprecation(UPCGNode* InOutNode)
{
	check(InOutNode);
	Super::ApplyDeprecation(InOutNode);
}
#endif

PRAGMA_DISABLE_DEPRECATION_WARNINGS
// deprecated
void FPCGSkinnedMeshSpawnerElement::SpawnSkinnedMeshInstances(FPCGMeshSpawnerContextBase* Context, const FPCGSkinnedMeshInstanceList& InstanceList, AActor* TargetActor, const FPCGSkinnedMeshPackedCustomData* InPackedCustomData) const
{
	FPCGMeshInstanceList ConvertedInstanceList(InstanceList.Descriptor);
	ConvertedInstanceList.AttributePartitionIndex = InstanceList.AttributePartitionIndex;
	ConvertedInstanceList.PointData = InstanceList.PointData;
	ConvertedInstanceList.InstancesIndices = InstanceList.InstancePointIndices;

	ConvertedInstanceList.Instances.Reserve(InstanceList.Instances.Num());
	ConvertedInstanceList.AnimationIndices.Reserve(InstanceList.Instances.Num());

	for (const FPCGSkinnedMeshInstance& Instance : InstanceList.Instances)
	{
		ConvertedInstanceList.Instances.Emplace(Instance.Transform);
		ConvertedInstanceList.AnimationIndices.Emplace(Instance.AnimationIndex);
	}

	FPCGPackedCustomData ConvertedPackedCustomData;

	if (InPackedCustomData)
	{
		ConvertedPackedCustomData.NumCustomDataFloats = InPackedCustomData->NumCustomDataFloats;
		ConvertedPackedCustomData.CustomData = InPackedCustomData->CustomData;
	}

	FPCGMeshSpawnerContextBase::FPackedInstanceListData InstanceListData;
	InstanceListData.TargetActor = TargetActor;
	// Callers without per-input identity can only participate in whole-execution reuse.
	InstanceListData.DataCrc = Context->DependenciesCrc;
	InstanceListData.bSkippedDueToReuse = Context->bSkippedDueToReuse;
	SpawnMeshInstances(Context, InstanceListData, ConvertedInstanceList, InPackedCustomData ? &ConvertedPackedCustomData : nullptr);
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

AActor* UPCGSkinnedMeshSpawnerSettings::GetTargetActor() const
{
	return TargetActor.Get();
}

void UPCGSkinnedMeshSpawnerSettings::PostLoad()
{
	Super::PostLoad();

	const EObjectFlags Flags = GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional;

#if WITH_EDITOR
	MigrateLegacyMeshSelector();
#endif // WITH_EDITOR

	PostLoadMeshSelector();

#if WITH_EDITOR
	MigrateLegacyInstancePacker();
#endif // WITH_EDITOR

	if (!InstancePackerParameters)
	{
		RefreshInstancePacker();
	}
	else
	{
		InstancePackerParameters->SetFlags(Flags);
	}

#if WITH_EDITOR
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (!SkinnedMeshComponentPropertyOverrides.IsEmpty())
	{
		ComponentPropertyOverrides = MoveTemp(SkinnedMeshComponentPropertyOverrides);
		SkinnedMeshComponentPropertyOverrides.Reset();
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif // WITH_EDITOR
}

#if WITH_EDITOR
void UPCGSkinnedMeshSpawnerSettings::MigrateLegacyMeshSelector()
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (!MeshSelectorParameters)
	{
		return;
	}

	FPCGMeshSelectorByAttributeStruct Selector;
	Selector.MeshAttribute = MeshSelectorParameters->MeshAttribute;
	Selector.bUseAttributeMaterialOverrides = MeshSelectorParameters->bUseAttributeMaterialOverrides;
	Selector.MaterialOverrideAttributes = MeshSelectorParameters->MaterialOverrideAttributes;
	Selector.TemplateDescriptor.InitializeAs<FPCGSkinnedMeshDescriptorWrapper>(MeshSelectorParameters->TemplateDescriptor);

	// Overwrites whatever selector the settings came up with: the legacy selector is the authored data.
	MeshSelector.InitializeAs<FPCGMeshSelectorByAttributeStruct>(MoveTemp(Selector));

	MeshSelectorParameters = nullptr;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void UPCGSkinnedMeshSpawnerSettings::MigrateLegacyInstancePacker()
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (InstancePackerType || !InstanceDataPackerType)
	{
		return;
	}

	if (InstanceDataPackerType == UPCGSkinnedMeshInstanceDataPackerByAttribute::StaticClass())
	{
		InstancePackerType = UPCGInstanceDataPackerByAttribute::StaticClass();
	}
	else if (InstanceDataPackerType == UPCGSkinnedMeshInstanceDataPackerByRegex::StaticClass())
	{
		InstancePackerType = UPCGInstanceDataPackerByRegex::StaticClass();
	}
	else
	{
		// Anything else is a user-authored subclass, which has no shared equivalent to map onto. Leaving the packer
		// unset spawns without custom data rather than silently packing something different.
		UE_LOGF(LogPCG, Warning, "[%ls] Instance data packer '%ls' has no shared equivalent and was cleared. Reparent it to a UPCGInstanceDataPackerBase subclass and set it again.",
			*GetPathName(), *InstanceDataPackerType->GetName());
	}

	RefreshInstancePacker();

	if (const UPCGSkinnedMeshInstanceDataPackerByAttribute* LegacyByAttribute = Cast<UPCGSkinnedMeshInstanceDataPackerByAttribute>(InstanceDataPackerParameters))
	{
		if (UPCGInstanceDataPackerByAttribute* ByAttribute = Cast<UPCGInstanceDataPackerByAttribute>(InstancePackerParameters))
		{
			ByAttribute->AttributeSelectors = LegacyByAttribute->AttributeSelectors;
		}
	}
	else if (const UPCGSkinnedMeshInstanceDataPackerByRegex* LegacyByRegex = Cast<UPCGSkinnedMeshInstanceDataPackerByRegex>(InstanceDataPackerParameters))
	{
		if (UPCGInstanceDataPackerByRegex* ByRegex = Cast<UPCGInstanceDataPackerByRegex>(InstancePackerParameters))
		{
			ByRegex->RegexPatterns = LegacyByRegex->RegexPatterns;
		}
	}

	InstanceDataPackerType = nullptr;
	InstanceDataPackerParameters = nullptr;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}
#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
