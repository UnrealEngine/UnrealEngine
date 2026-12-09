// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionOutlinerFilterUtils.h"

#include "GameFramework/Actor.h"
#include "MeshPartition.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionInteractiveSection.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionModifierComponentDesc.h"
#include "MeshPartitionModifierDescriptors.h"
#include "MeshPartitionPreviewSection.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"

namespace UE::MeshPartition::OutlinerFilterUtils
{

bool IsRelevantToMeshPartition(const AActor& InActor)
{
	const bool bHasModifier = InActor.GetComponentByClass<UModifierComponent>() != nullptr;
	return bHasModifier || InActor.IsA<AMeshPartition>() || IsBuiltSection(InActor);
}

bool IsRelevantToMeshPartition(const FWorldPartitionActorDescInstance& InActorDescInstance)
{
	if (IsBuiltSection(InActorDescInstance))
	{
		return true;
	}

	// check the unloaded actor's component descs for modifier components
	const FWorldPartitionActorDesc* const ActorDesc = InActorDescInstance.GetActorDesc();
	for (const TUniquePtr<FWorldPartitionComponentDesc>& ComponentDesc : ActorDesc->GetComponentDescs())
	{
		if (!ensure(ComponentDesc.IsValid()))
		{
			continue;
		}

		if (const UClass* const ComponentNativeClass = ComponentDesc->GetComponentNativeClass())
		{
			if (ComponentNativeClass->IsChildOf<UModifierComponent>())
			{
				return true;
			}
		}
	}

	return false;
}

bool HasOnlyBaseModifiers(const AActor& InActor)
{
	int32 NumBases = 0;
	TInlineComponentArray<const UModifierComponent*> Modifiers(&InActor);
	for (const UModifierComponent* const Modifier : Modifiers)
	{
		NumBases += static_cast<int32>(Modifier->IsBase());
	}
	return (Modifiers.Num() > 0) && (NumBases == Modifiers.Num());
}

bool HasOnlyBaseModifiers(const FWorldPartitionActorDescInstance& InActorDescInstance)
{
	int32 NumModifiers = 0;
	int32 NumBases = 0;
	const FWorldPartitionActorDesc* const ActorDesc = InActorDescInstance.GetActorDesc();
	for (const TUniquePtr<FWorldPartitionComponentDesc>& ComponentDesc : ActorDesc->GetComponentDescs())
	{
		if (!ensure(ComponentDesc.IsValid()))
		{
			continue;
		}

		if (const UClass* const ComponentNativeClass = ComponentDesc->GetComponentNativeClass())
		{
			if (ComponentNativeClass->IsChildOf<UModifierComponent>())
			{
				NumModifiers++;
				const FWorldPartitionModifierComponentDesc* const ModifierComponentDesc = static_cast<const FWorldPartitionModifierComponentDesc*>(ComponentDesc.Get());
				NumBases += static_cast<int32>(FModifierDesc(InActorDescInstance, *ModifierComponentDesc).IsBase());
			}
		}
	}
	return (NumModifiers > 0) && (NumBases == NumModifiers);
}

bool IsBuiltSection(const AActor& InActor)
{
	return InActor.IsA<APreviewSection>() || InActor.IsA<ACompiledSection>() || InActor.IsA<AInteractiveSection>();
}

bool IsBuiltSection(const FWorldPartitionActorDescInstance& InActorDescInstance)
{
	// only compiled sections persist; preview and interactive sections never appear as unloaded actor descs
	const UClass* const NativeClass = InActorDescInstance.GetActorNativeClass();
	return ensure(NativeClass) && NativeClass->IsChildOf<ACompiledSection>();
}

} // namespace UE::MeshPartition::OutlinerFilterUtils
