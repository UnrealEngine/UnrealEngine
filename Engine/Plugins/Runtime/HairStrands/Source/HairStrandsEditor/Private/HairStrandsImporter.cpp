// Copyright Epic Games, Inc. All Rights Reserved.

#include "HairStrandsImporter.h"

#include "HairDescription.h"
#include "GroomAsset.h"
#include "GroomBuilder.h"
#include "GroomImportOptions.h"

DEFINE_LOG_CATEGORY_STATIC(LogHairImporter, Log, All);

static int32 GHairStrandsReimportGroupRemapping = 1;
static FAutoConsoleVariableRef CVarHairStrandsLoadAsset(TEXT("r.HairStrands.ReimportGroupRemapping"), GHairStrandsReimportGroupRemapping, TEXT("Remap hair group settings/parameters when reimporting a groom asset (experimental)"));

///////////////////////////////////////////////////////////////////////////////////////////////////
// Remapping of settings when reimporting groom asset

struct FHairGroupSettings
{
	//uint32 GroupIndex = 0;
	FHairGroupInfoWithVisibility Info;
	FHairGroupsRendering Rendering;
	FHairGroupsPhysics Physics;
	FHairGroupsInterpolation Interpolation;
	FHairGroupsLOD LOD;
	float EffectiveLODBias = 0;
};

static TArray<FHairGroupSettings> GetHairGroupSettings(const UGroomAsset* In)
{
	TArray<FHairGroupSettings> Out;
	for (uint32 GroupIndex = 0, GroupCount = In->GetNumHairGroups(); GroupIndex < GroupCount; ++GroupIndex)
	{
		FHairGroupSettings& OutGroup = Out.AddDefaulted_GetRef();
		OutGroup.Info				= In->GetHairGroupsInfo()[GroupIndex];
		OutGroup.Rendering			= In->GetHairGroupsRendering()[GroupIndex];
		OutGroup.Physics			= In->GetHairGroupsPhysics()[GroupIndex];
		OutGroup.Interpolation		= In->GetHairGroupsInterpolation()[GroupIndex];
		OutGroup.LOD				= In->GetHairGroupsLOD()[GroupIndex];
		OutGroup.EffectiveLODBias	= In->GetEffectiveLODBias()[GroupIndex];
		check(GroupIndex == OutGroup.Info.GroupIndex);
	}
	return Out;
}

static void SetHairGroupSettings(UGroomAsset* OutAsset, const TArray<FHairGroupSettings>& InSettings, const TArray<int32>& OldToNewGroupIndexMapping)
{
	for (uint32 GroupIndex = 0, GroupCount = OutAsset->GetNumHairGroups(); GroupIndex < GroupCount; ++GroupIndex)
	{
		const FHairGroupSettings& Settings = InSettings[GroupIndex];
		OutAsset->GetHairGroupsInfo()[GroupIndex]			= Settings.Info;
		OutAsset->GetHairGroupsRendering()[GroupIndex]		= Settings.Rendering;
		OutAsset->GetHairGroupsPhysics()[GroupIndex]		= Settings.Physics;
		OutAsset->GetHairGroupsInterpolation()[GroupIndex]	= Settings.Interpolation;
		OutAsset->GetHairGroupsLOD()[GroupIndex]			= Settings.LOD;
		OutAsset->GetEffectiveLODBias()[GroupIndex]			= Settings.EffectiveLODBias;
	}

	// Update cards description with new group index
	for (FHairGroupsCardsSourceDescription& Desc : OutAsset->GetHairGroupsCards())
	{
		Desc.GroupIndex = OldToNewGroupIndexMapping[Desc.GroupIndex];
	}

	// Update mesh description with new group index
	for (FHairGroupsMeshesSourceDescription& Desc : OutAsset->GetHairGroupsMeshes())
	{
		Desc.GroupIndex = OldToNewGroupIndexMapping[Desc.GroupIndex];
	}
}

static bool FindHairGroupSettings(uint32 InGroupID, const FName& InGroupName, const TArray<FHairGroupSettings>& InSettings, FHairGroupSettings& Out)
{
	for (const FHairGroupSettings& Group : InSettings)
	{
		// For now, only use GroupName, as if no group name is provided, the group name is built from the GroupID
		if (Group.Info.GroupName == InGroupName)
		{
			Out = Group;
			return true;
		}
	}
	return false;
}

static void RemapHairGroupSettings(
	const UGroomAsset* InGroomAsset, 
	const FHairDescriptionGroups& InHairDescriptionGroups, 
	const TArray<FHairGroupsInterpolation> ImportedInterpolationSettings,
	TArray<FHairGroupSettings>& OutNewSettings, 
	TArray<int32>& OutRemapping)
{
	const FHairGroupsLOD DefaultLOD = FHairGroupsLOD::GetDefault();

	const bool bUseGroupRemapping = GHairStrandsReimportGroupRemapping > 0;
	if (bUseGroupRemapping)
	{
		// 1. Extract existing settings from the old groom asset
		const TArray<FHairGroupSettings> OldSettings = GetHairGroupSettings(InGroomAsset);
		OutRemapping.Init(-1, OldSettings.Num());

		// 2. Remap old settings to the new asset (use GroupName/GroomID to do the remapping)	
		const uint32 GroupCount = InHairDescriptionGroups.HairGroups.Num();
		OutNewSettings.SetNum(GroupCount);
		for (const FHairDescriptionGroup& GroupDesc : InHairDescriptionGroups.HairGroups)
		{
			FHairGroupSettings OldGroup;
			FHairGroupSettings& NewGroup = OutNewSettings[GroupDesc.Info.GroupIndex];
			if (FindHairGroupSettings(GroupDesc.Info.GroupID, GroupDesc.Info.GroupName, OldSettings, OldGroup))
			{
				NewGroup = OldGroup;
				OutRemapping[OldGroup.Info.GroupIndex] = GroupDesc.Info.GroupIndex;
			}
			else
			{
				NewGroup.LOD = DefaultLOD;
			}

			// Preserve the new group GroupIndex/GroupID/GroupName
			NewGroup.Info.GroupIndex = GroupDesc.Info.GroupIndex;
			NewGroup.Info.GroupID    = GroupDesc.Info.GroupID;
			NewGroup.Info.GroupName  = GroupDesc.Info.GroupName;

			// Use import interpolation settings
			NewGroup.Interpolation   = ImportedInterpolationSettings[GroupDesc.Info.GroupIndex];
		}
	}
}

void RemapHairGroupInteprolationSettings(
	const UGroomAsset* InGroomAsset, 
	const FHairDescriptionGroups& InHairDescriptionGroups,
	TArray<FHairGroupsInterpolation>& OutInterpolationSettings)
{
	// Remap existing interpolation settings based on GroupName/GroupID if possible, otherwise initialize them to default
	// Populate the interpolation settings based on the group count from the description
	const uint32 GroupCount = InHairDescriptionGroups.HairGroups.Num();
	OutInterpolationSettings.Init(FHairGroupsInterpolation(), GroupCount);

	const bool bUseGroupRemapping = GHairStrandsReimportGroupRemapping > 0;
	if (bUseGroupRemapping)
	{
		const TArray<FHairGroupSettings> OldSettings = GetHairGroupSettings(InGroomAsset);
		for (const FHairDescriptionGroup& Group : InHairDescriptionGroups.HairGroups)
		{			
			FHairGroupSettings GroupSettings;
			if (FindHairGroupSettings(Group.Info.GroupID, Group.Info.GroupName, OldSettings, GroupSettings))
			{
				OutInterpolationSettings[Group.Info.GroupIndex] = GroupSettings.Interpolation;
			}
		}
	}
	else
	{
		// Old path
		for (uint32 GroupIndex = 0; GroupIndex < GroupCount; ++GroupIndex)
		{
			OutInterpolationSettings[GroupIndex] = InGroomAsset->GetHairGroupsInterpolation()[GroupIndex];
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////

FHairImportContext::FHairImportContext(UGroomImportOptions* InImportOptions, UObject* InParent, UClass* InClass, FName InName, EObjectFlags InFlags)
	: ImportOptions(InImportOptions)
	, Parent(InParent)
	, Class(InClass)
	, Name(InName)
	, Flags(InFlags)
{
}

UGroomAsset* FHairStrandsImporter::ImportHair(const FHairImportContext& ImportContext, FHairDescription& HairDescription, UGroomAsset* ExistingHair)
{
	const uint32 GroupCount = ImportContext.ImportOptions->InterpolationSettings.Num();
	UGroomAsset* OutHairAsset = nullptr;
	if (ExistingHair)
	{
		OutHairAsset = ExistingHair;
	}
	else
	{
		OutHairAsset = NewObject<UGroomAsset>(ImportContext.Parent, ImportContext.Class, ImportContext.Name, ImportContext.Flags);
		if (!OutHairAsset)
		{
			UE_LOG(LogHairImporter, Warning, TEXT("Failed to import hair: Could not allocate memory to create asset."));
			return nullptr;
		}
	}

	const bool bUseGroupRemapping = GHairStrandsReimportGroupRemapping > 0;
	if (ExistingHair && bUseGroupRemapping)
	{
		FHairDescriptionGroups HairDescriptionGroups;
		FGroomBuilder::BuildHairDescriptionGroups(HairDescription, HairDescriptionGroups);

		// Remap group settings when reimporting the asset and group number/order mismatch
		TArray<FHairGroupSettings> NewSettings;
		TArray<int32> OldToNewGroupIndexMapping;
		RemapHairGroupSettings(
			ExistingHair, 
			HairDescriptionGroups, 
			ImportContext.ImportOptions->InterpolationSettings,
			NewSettings, 
			OldToNewGroupIndexMapping);

		// 3. Apply new settings to the new asset
		OutHairAsset->ClearNumGroup(GroupCount);
		SetHairGroupSettings(OutHairAsset, NewSettings, OldToNewGroupIndexMapping);
	}
	else
	{
		OutHairAsset->SetNumGroup(GroupCount);

		// Populate the interpolation settings with the new settings from the importer	
		for (uint32 GroupIndex = 0; GroupIndex < GroupCount; ++GroupIndex)
		{
			// Insure the interpolation settings matches between the importer and the actual asset
			const FHairGroupsInterpolation& InterpolationSettings = ImportContext.ImportOptions->InterpolationSettings[GroupIndex];
			OutHairAsset->GetHairGroupsInterpolation()[GroupIndex] = InterpolationSettings;
		}
	}

	// Sanity check
	check(OutHairAsset->AreGroupsValid());
	check(uint32(OutHairAsset->GetNumHairGroups()) == GroupCount);

	OutHairAsset->CommitHairDescription(MoveTemp(HairDescription), UGroomAsset::EHairDescriptionType::Source);

	const bool bSucceeded = OutHairAsset->CacheDerivedDatas();
	if (!bSucceeded)
	{
		// Purge the newly created asset that failed to import
		if (OutHairAsset != ExistingHair)
		{
			OutHairAsset->ClearFlags(RF_Standalone);
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		}
		return nullptr;
	}

	return OutHairAsset;
}
