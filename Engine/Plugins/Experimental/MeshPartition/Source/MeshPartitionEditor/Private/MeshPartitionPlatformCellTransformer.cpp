// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionPlatformCellTransformer.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Interfaces/ITargetPlatform.h"

#include "Engine/Level.h"
#include "GameFramework/Actor.h"
#include "Editor/EditorEngine.h"
#include "Algo/Transform.h"
#include "Algo/AnyOf.h"
#include "WorldPartition/DataLayer/DataLayerInstance.h"
#include "WorldPartition/DataLayer/DataLayerManager.h"
#include "WorldPartition/WorldPartitionRuntimeCell.h"
#include "MeshPartitionDataLayerContainer.h"
#include "MeshPartitionEditorModule.h"
#include "MeshPartitionDefinition.h"
#include "WorldPartition/HLOD/HLODActor.h"
#include "MeshPartitionEditorUtils.h"

#include "MeshPartitionCompiledSection.h"

extern UNREALED_API UEditorEngine* GEditor;

namespace UE::MeshPartition
{

void UPlatformCellTransformer::TransformRuntimeCell(UWorldPartitionRuntimeCell* InCell)
{
	// Whenever a build variant set of CompiledSections are generated, they are assigned a unique data layer each.
	// A "build variant" is a set of compiled sections which can be enabled or disabled for specific target platforms.
	// sections per build variant may also have completely different bounds and generate completely different numbers of compiled section actors.
	// (you might want compiled sections with nanite enabled for PC and a set with nanite disabled and traditional LODs for switch).
	// (for servers we have a "Common" build variant which contains only the runtime gameplay data and rendering is split off into their own variants)
	//
	// This data layer is used to allow us to separate the compiled sections (and derived HLODs) into their own streaming cells. This prevents all compiled
	// sections across build variants being included in a single HLOD and it prevents the larger high end platform actor sizes from polluting the streaming
	// grids of lower end platforms.
	//
	// During Transform(UWPRuntimeCell*) we need to strip these data layer so that we can achieve normal data layer loading properties for compiled sections.
	// This is necessary to solve the following cases:
	// 1. User assigned a "classic" runtime data layer to their compiled section actors and triggered it to load.
	//		this would enable loading of _all_ mesh partition build variants due to the OR nature of DLs.
	// 2. User assigned a "classic" runtime data layer to their compiled section actors and expects it to remain unloaded (Eg. AncientGame nighttime scene)
	//		When the mesh partition system tries to load the active platform data layer it would unintentionally load data which was intended to be unloaded.

	TArray<const UDataLayerInstance*> CellDataLayers = InCell->GetDataLayerInstances();

	TArray<TObjectPtr<const UDataLayerAsset>> StrippedDataLayers;
	for (auto It = CellDataLayers.CreateIterator(); It; ++It)
	{
		const UDataLayerInstance* Instance = *It;
		if (const UDataLayerAsset* Asset = Instance->GetAsset())
		{
			if (const MeshPartition::AMeshPartitionDataLayerContainer* Container = Asset->GetTypedOuter<MeshPartition::AMeshPartitionDataLayerContainer>())
			{
				if (Container->IsDataLayerOwnedByContainer(Asset))
				{
					StrippedDataLayers.Add(Asset);
					It.RemoveCurrentSwap();
				}
			}
		}
	}

	if (StrippedDataLayers.Num())
	{
		MeshPartition::FStrippedDataLayerList& CellStrippedDataLayers = CellToStrippedDataLayers.FindOrAdd(InCell->GetGuid());
		CellStrippedDataLayers.List = MoveTemp(StrippedDataLayers);
	}
	
	InCell->SetDataLayers(CellDataLayers);
}

void UPlatformCellTransformer::Transform(ULevel* InLevel)
{
	// During Transform(ULevel*) we have to strip all the actors which are not relevant for the current cook platform
	// so they do not end up in the final packaged data.

	// #TODO [roey]: How to handle cooks with -TargetPlatform=WindowsServer+Linux+MacOS?
	// For now it will probably be fine if those actors just end up in the game and are not loaded due to
	// AActor::NeedsLoadForTargetPlatform -> false.
	// Since the streaming grids are split by the data layers already it isn't such a big deal as they will not
	// be able to affect each other's streaming cells. The main downside is package size. There don't seem to be
	// any cooks with multiple target platforms in the same process so maybe this is fine for now.
	// Ideally this stripping per-platform would be handled by the WP system internally but it's not clear how that can be
	// done with the current cook architecture. I believe that each invocation of the cook commandlet will only generate a
	// single set of package via the WP package splitter for each world.
	
	const TArray<ITargetPlatform*> TargetPlatforms = UE::MeshPartition::EditorUtils::GetTargetPlatforms();

	const UWorldPartitionRuntimeCell* Cell = CastChecked<UWorldPartitionRuntimeCell>(InLevel->GetWorldPartitionRuntimeCell());

	const MeshPartition::AMeshPartitionDataLayerContainer* Container = GetDataLayerContainerForCell(Cell);

	// if the map has no data layer container there is nothing for us to do.
	if (!Container)
	{
		return;
	}

	// If the current cell has any MeshPartition Data Layers which were stripped out we need to inspect the contents
	// and determine if we should wipe this cell or retain it.
	if (const MeshPartition::FStrippedDataLayerList* DataLayers = CellToStrippedDataLayers.Find(Cell->GetGuid()))
	{
		bool bKeepCellContents = false;
		for (TObjectPtr<const UDataLayerAsset> DataLayer : DataLayers->List)
		{
			if (bKeepCellContents)
			{
				break;
			}

			for (ITargetPlatform* TargetPlatform : TargetPlatforms)
			{
				if (Container->IsDataLayerRelevantForPlatform(DataLayer, TargetPlatform))
				{
					bKeepCellContents = true;
					break;
				}
			}
		}

		if (!bKeepCellContents)
		{
			// if the cell contained any removed compiled sections it implies that this cell is for a build config which should not be loaded
			// for the target platform. In this case, we must clear the entire cell contents.
			// This keeps derived actors such as HLODs from the cells.
			// There is also no other valid way for non-compiled section actors to enter the cell.
			UE_LOG(LogMegaMeshEditor, Verbose, TEXT("Stripped all actos from WPRuntimeCell (%s) due to cell not being relevant for target platform."), *InLevel->GetWorldPartitionRuntimeCell()->GetDebugName());
			InLevel->Actors.Empty();
		}
	}
}

const MeshPartition::AMeshPartitionDataLayerContainer* UPlatformCellTransformer::GetDataLayerContainerForCell(const UWorldPartitionRuntimeCell* InCell)
{
	// Retrieve the data layer container from the **cell**'s outer world. This is the main partition. Trying to find it in
	// `InLevel->GetWorld()` will fail since the streaming level is not yet linked to the main world.
	return AMeshPartitionDataLayerContainer::Get(InCell->GetOuterWorld());
}

}
