// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionOutlinerFilter.h"

#include "ActorTreeItem.h"
#include "ComponentTreeItem.h"
#include "ActorDescTreeItem.h"
#include "GameFramework/Actor.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionOutlinerFilterUtils.h"

#define LOCTEXT_NAMESPACE "MegaMeshOutlinerFilter"

namespace UE::MeshPartition
{
FMeshPartitionOutlinerFilter::FMeshPartitionOutlinerFilter(TSharedPtr<FFilterCategory> InCategory)
	: FGenericFilter<const ISceneOutlinerTreeItem&>(InCategory, TEXT("MeshPartition"), LOCTEXT("MeshPartitionModifiers", "Mesh Partition"), FOnItemFiltered())
{
	SetToolTipText(LOCTEXT("MeshPartition_OutlinerFilter_ToolTip", "Only show actors which are relevant to the Mesh Partition system."));
}

bool FMeshPartitionOutlinerFilter::PassesFilter(const ISceneOutlinerTreeItem& InItem) const
{
	if (const FActorTreeItem* ActorItem = InItem.CastTo<FActorTreeItem>())
	{
		if (const AActor* Actor = ActorItem->Actor.Get())
		{
			return OutlinerFilterUtils::IsRelevantToMeshPartition(*Actor);
		}
	}
	else if (const FComponentTreeItem* ComponentItem = InItem.CastTo<FComponentTreeItem>())
	{
		if (const MeshPartition::UModifierComponent* Modifier = Cast<MeshPartition::UModifierComponent>(ComponentItem->Component.Get()))
		{
			return true;
		}
		return false;
	}
	else if (const FActorDescTreeItem* ActorDescItem = InItem.CastTo<FActorDescTreeItem>())
	{
		if (const FWorldPartitionActorDescInstance* ActorDescInstance = ActorDescItem->ActorDescHandle.GetInstance())
		{
			return OutlinerFilterUtils::IsRelevantToMeshPartition(*ActorDescInstance);
		}
		return false;
	}
	return true;
}


FBaseModifierFilter::FBaseModifierFilter(TSharedPtr<FFilterCategory> InCategory)
	: FGenericFilter<const ISceneOutlinerTreeItem&>(InCategory, TEXT("MeshPartition"), LOCTEXT("MeshPartitionBases", "Show Mesh Partition Bases"), FOnItemFiltered())
{
	SetToolTipText(LOCTEXT("MeshPartition_BaseModifierOutlinerFilter_ToolTip", "Show all actors with base mesh partition modifiers"));
}

bool FBaseModifierFilter::PassesFilter(const ISceneOutlinerTreeItem& InItem) const
{
	if (const FActorTreeItem* ActorItem = InItem.CastTo<FActorTreeItem>())
	{
		if (const AActor* Actor = ActorItem->Actor.Get())
		{
			// show the actor unless all of its modifiers are bases
			return !OutlinerFilterUtils::HasOnlyBaseModifiers(*Actor);
		}
	}
	else if (const FComponentTreeItem* ComponentItem = InItem.CastTo<FComponentTreeItem>())
	{
		if (const MeshPartition::UModifierComponent* Modifier = Cast<MeshPartition::UModifierComponent>(ComponentItem->Component.Get()))
		{
			if (Modifier->IsBase())
			{
				return false;
			}
		}
		return true;
	}
	else if (const FActorDescTreeItem* ActorDescItem = InItem.CastTo<FActorDescTreeItem>())
	{
		if (const FWorldPartitionActorDescInstance* ActorDescInstance = ActorDescItem->ActorDescHandle.GetInstance())
		{
			return !OutlinerFilterUtils::HasOnlyBaseModifiers(*ActorDescInstance);
		}
		return false;
	}
	return true;
}

FBuiltSectionFilter::FBuiltSectionFilter(TSharedPtr<FFilterCategory> InCategory)
	: FGenericFilter<const ISceneOutlinerTreeItem&>(InCategory, TEXT("MeshPartition"), LOCTEXT("MeshPartitionSections", "Show Built Mesh Partition Sections"), FOnItemFiltered())
{
	SetToolTipText(LOCTEXT("MeshPartition_BuiltSectionOutlinerFilter_ToolTip", "Show all built Mesh Partition sections"));
}

bool FBuiltSectionFilter::PassesFilter(const ISceneOutlinerTreeItem& InItem) const
{
	if (const FActorTreeItem* ActorItem = InItem.CastTo<FActorTreeItem>())
	{
		if (const AActor* Actor = ActorItem->Actor.Get())
		{
			return !OutlinerFilterUtils::IsBuiltSection(*Actor);
		}
	}
	else if (const FActorDescTreeItem* ActorDescItem = InItem.CastTo<FActorDescTreeItem>())
	{
		if (const FWorldPartitionActorDescInstance* ActorDescInstance = ActorDescItem->ActorDescHandle.GetInstance())
		{
			return !OutlinerFilterUtils::IsBuiltSection(*ActorDescInstance);
		}
	}

	return true;
}

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE

