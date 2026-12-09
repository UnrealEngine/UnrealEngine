// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PhysicsControlAsset.h"

#include "Algo/Reverse.h"
#include "Engine/SkeletalMesh.h"
#include "Logging/MessageLog.h"
#include "PhysicsEngine/PhysicsAsset.h"

#define LOCTEXT_NAMESPACE "PhysicsControlAsset"

//======================================================================================================================

#include UE_INLINE_GENERATED_CPP_BY_NAME(PhysicsControlAsset)
UPhysicsControlAsset::UPhysicsControlAsset()
{
}

#if WITH_EDITOR
//======================================================================================================================
void UPhysicsControlAsset::ShowCompiledData() const
{
	UE_LOGF(LogTemp, Log, "Character setup data:");
	for (const FPhysicsControlLimbSetupData& LimbSetupData : CharacterSetupData.LimbSetupData)
	{
		UE_LOGF(LogTemp, Log, "Limb %ls", *LimbSetupData.LimbName.ToString());
		UE_LOGF(LogTemp, Log, "  Start bone %ls", *LimbSetupData.StartBone.ToString());
		UE_LOGF(LogTemp, Log, "  Include parent bone %d", LimbSetupData.bIncludeParentBone);
		UE_LOGF(LogTemp, Log, "  Create world space controls %d", LimbSetupData.bCreateWorldSpaceControls);
		UE_LOGF(LogTemp, Log, "  Create parent space controls %d", LimbSetupData.bCreateParentSpaceControls);
		UE_LOGF(LogTemp, Log, "  Create body modifiers %d", LimbSetupData.bCreateBodyModifiers);
	}
	UE_LOGF(LogTemp, Log, "Additional controls and modifiers:");
	UE_LOGF(LogTemp, Log, "  Additional controls:");
	for (TMap<FName, FPhysicsControlCreationData>::ElementType ControlPair : AdditionalControlsAndModifiers.Controls)
	{
		UE_LOGF(LogTemp, Log, "    %ls:", *ControlPair.Key.ToString());
		UE_LOGF(LogTemp, Log, "      Parent bone %ls:", *ControlPair.Value.Control.ParentBoneName.ToString());
		UE_LOGF(LogTemp, Log, "      Child bone %ls:", *ControlPair.Value.Control.ChildBoneName.ToString());
	}
	UE_LOGF(LogTemp, Log, "  Additional modifiers:");
	for (TMap<FName, FPhysicsBodyModifierCreationData>::ElementType ModifierPair : AdditionalControlsAndModifiers.Modifiers)
	{
		UE_LOGF(LogTemp, Log, "    %ls:", *ModifierPair.Key.ToString());
		UE_LOGF(LogTemp, Log, "      Bone %ls:", *ModifierPair.Value.Modifier.BoneName.ToString());
	}
	UE_LOGF(LogTemp, Log, "Profiles:");
	for (TMap<FName, FPhysicsControlControlAndModifierUpdates>::ElementType ProfilePair : Profiles)
	{
		UE_LOGF(LogTemp, Log, "  %ls:", *ProfilePair.Key.ToString());
	}

}

//======================================================================================================================
void UPhysicsControlAsset::Compile()
{
	CharacterSetupData = GetCharacterSetupData();
	AdditionalControlsAndModifiers = GetAdditionalControlsAndModifiers();
	AdditionalSets = GetAdditionalSets();
	InitialControlAndModifierUpdates = GetInitialControlAndModifierUpdates();

	TArray<FName> OrigKeys;
	Profiles.GetKeys(OrigKeys);

	Profiles = GetProfiles();

	TArray<FName> NewKeys;
	Profiles.GetKeys(NewKeys);

	bool bProfileListChanged = (OrigKeys != NewKeys);

	OnControlAssetCompiledDelegate.Broadcast(bProfileListChanged);

	Modify();
}

//======================================================================================================================
bool UPhysicsControlAsset::IsCompilationNeeded() const
{
	if (CharacterSetupData != GetCharacterSetupData())
	{
		return true;
	}
	if (AdditionalControlsAndModifiers != GetAdditionalControlsAndModifiers())
	{
		return true;
	}
	if (AdditionalSets != GetAdditionalSets())
	{
		return true;
	}
	if (InitialControlAndModifierUpdates != GetInitialControlAndModifierUpdates())
	{
		return true;
	}
	if (!Profiles.OrderIndependentCompareEqual(GetProfiles()))
	{
		return true;
	}
	return false;
}

//======================================================================================================================
bool UPhysicsControlAsset::IsSetupDirty() const
{
	if (CharacterSetupData != GetCharacterSetupData())
	{
		return true;
	}
	if (AdditionalControlsAndModifiers != GetAdditionalControlsAndModifiers())
	{
		return true;
	}
	if (AdditionalSets != GetAdditionalSets())
	{
		return true;
	}
	if (InitialControlAndModifierUpdates != GetInitialControlAndModifierUpdates())
	{
		return true;
	}
	return false;
}

//======================================================================================================================
TArray<FName> UPhysicsControlAsset::GetDirtyProfiles() const
{
	TArray<FName> DirtyProfiles;

	TMap<FName, FPhysicsControlControlAndModifierUpdates> CompiledProfiles = GetProfiles();

	for (TMap<FName, FPhysicsControlControlAndModifierUpdates>::ElementType ProfilePair : Profiles)
	{
		FPhysicsControlControlAndModifierUpdates* Compiled = CompiledProfiles.Find(ProfilePair.Key);
		if (Compiled && *Compiled == ProfilePair.Value)
		{
			continue;
		}
		DirtyProfiles.Push(ProfilePair.Key);
	}
	return DirtyProfiles;
}


//======================================================================================================================
TArray<const UPhysicsControlAsset*> UPhysicsControlAsset::GetInheritanceChain() const
{
	TArray<const UPhysicsControlAsset*> Chain;
	for (const UPhysicsControlAsset* Asset = this; Asset; Asset = Asset->ParentAsset.LoadSynchronous())
	{
		if (Chain.Contains(Asset))
		{
			break;
		}
		Chain.Push(Asset);
	}
	Algo::Reverse(Chain);
	return Chain;
}

//======================================================================================================================
FPhysicsControlCharacterSetupData UPhysicsControlAsset::GetCharacterSetupData() const
{
	FPhysicsControlCharacterSetupData CompiledCharacterSetupData;
	for (const UPhysicsControlAsset* Asset : GetInheritanceChain())
	{
		CompiledCharacterSetupData += Asset->MyCharacterSetupData;
	}
	return CompiledCharacterSetupData;
}

//======================================================================================================================
FPhysicsControlAndBodyModifierCreationDatas UPhysicsControlAsset::GetAdditionalControlsAndModifiers() const
{
	FPhysicsControlAndBodyModifierCreationDatas CompiledAdditionalControlsAndModifiers;
	for (const UPhysicsControlAsset* Asset : GetInheritanceChain())
	{
		// this will overwrite duplicates with the value from the child asset
		CompiledAdditionalControlsAndModifiers += Asset->MyAdditionalControlsAndModifiers;
	}
	return CompiledAdditionalControlsAndModifiers;
}

//======================================================================================================================
FPhysicsControlSetUpdates UPhysicsControlAsset::GetAdditionalSets() const
{
	FPhysicsControlSetUpdates CompiledAdditionalSets;
	for (const UPhysicsControlAsset* Asset : GetInheritanceChain())
	{
		CompiledAdditionalSets += Asset->MyAdditionalSets;
	}
	return CompiledAdditionalSets;
}

//======================================================================================================================
TArray<FPhysicsControlControlAndModifierUpdates> UPhysicsControlAsset::GetInitialControlAndModifierUpdates() const
{
	TArray<FPhysicsControlControlAndModifierUpdates> CompiledInitialControlAndModifierUpdates;
	for (const UPhysicsControlAsset* Asset : GetInheritanceChain())
	{
		CompiledInitialControlAndModifierUpdates.Append(Asset->MyInitialControlAndModifierUpdates);
	}
	return CompiledInitialControlAndModifierUpdates;
}

//======================================================================================================================
TMap<FName, FPhysicsControlControlAndModifierUpdates> UPhysicsControlAsset::GetProfiles() const
{
	TArray<const UPhysicsControlAsset*> AssetPath;
	return GetProfiles(AssetPath);
}

//======================================================================================================================
TMap<FName, FPhysicsControlControlAndModifierUpdates> UPhysicsControlAsset::GetProfiles(
	TArray<const UPhysicsControlAsset*>& AssetPath) const
{
	TMap<FName, FPhysicsControlControlAndModifierUpdates> CompiledProfiles;
	if (AssetPath.Contains(this))
	{
		return CompiledProfiles;
	}
	AssetPath.Push(this);

	if (const UPhysicsControlAsset* Parent = ParentAsset.LoadSynchronous())
	{
		CompiledProfiles = Parent->GetProfiles(AssetPath);
	}
	for (const TSoftObjectPtr<UPhysicsControlAsset>& AdditionalProfileAsset : AdditionalProfileAssets)
	{
		if (const UPhysicsControlAsset* Additional = AdditionalProfileAsset.LoadSynchronous())
		{
			CompiledProfiles.Append(Additional->GetProfiles(AssetPath));
		}
	}
	CompiledProfiles.Append(MyProfiles); // this will overwrite duplicates with our value

	AssetPath.Pop();
	return CompiledProfiles;
}

//======================================================================================================================
// Returns true if Target can be reached from Start by following ParentAsset and AdditionalProfileAssets
static bool CanReachAsset(const UPhysicsControlAsset* Start, const UPhysicsControlAsset* Target)
{
	TSet<const UPhysicsControlAsset*> VisitedAssets;
	TArray<const UPhysicsControlAsset*> AssetsToVisit;
	AssetsToVisit.Push(Start);
	while (!AssetsToVisit.IsEmpty())
	{
		const UPhysicsControlAsset* Asset = AssetsToVisit.Pop();
		if (!Asset)
		{
			continue;
		}
		if (Asset == Target)
		{
			return true;
		}
		bool bIsAlreadyVisited = false;
		VisitedAssets.Add(Asset, &bIsAlreadyVisited);
		if (bIsAlreadyVisited)
		{
			continue;
		}
		AssetsToVisit.Push(Asset->ParentAsset.LoadSynchronous());
		for (const TSoftObjectPtr<UPhysicsControlAsset>& AdditionalProfileAsset : Asset->AdditionalProfileAssets)
		{
			AssetsToVisit.Push(AdditionalProfileAsset.LoadSynchronous());
		}
	}
	return false;
}

//======================================================================================================================
bool UPhysicsControlAsset::WouldCreateInheritanceCycle(const FAssetData& AssetData) const
{
	if (AssetData.GetSoftObjectPath() == FSoftObjectPath(this))
	{
		return true;
	}
	// This loads each candidate asset and the assets it refers to. The first time the asset picker opens, this can
	// cause a short stall. Each load is small, because all the references are soft pointers. In the editor, a loaded
	// asset has RF_Standalone, so garbage collection does not unload it. Later calls find the loaded asset and do not
	// load it again.
	return CanReachAsset(Cast<UPhysicsControlAsset>(AssetData.GetAsset()), this);
}

//======================================================================================================================
void UPhysicsControlAsset::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetMemberPropertyName();

	// The asset picker hides assets that would make a cycle, but a value can also be set in other ways (for
	// example from Python). If a cycle is made, clear the reference and tell the user.
	FMessageLog EditorErrors("EditorErrors");
	bool bClearedReference = false;

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UPhysicsControlAsset, ParentAsset))
	{
		if (CanReachAsset(ParentAsset.LoadSynchronous(), this))
		{
			EditorErrors.Warning(FText::Format(
				LOCTEXT("ParentAssetCycle",
					"Parent asset {0} was cleared because it makes a cycle in the references of {1}"),
				FText::FromString(ParentAsset.ToString()), FText::FromString(GetPathName())));
			ParentAsset.Reset();
			bClearedReference = true;
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UPhysicsControlAsset, AdditionalProfileAssets))
	{
		for (TSoftObjectPtr<UPhysicsControlAsset>& AdditionalProfileAsset : AdditionalProfileAssets)
		{
			if (CanReachAsset(AdditionalProfileAsset.LoadSynchronous(), this))
			{
				EditorErrors.Warning(FText::Format(
					LOCTEXT("AdditionalProfileAssetCycle",
						"Additional profile asset {0} was cleared because it makes a cycle in the references of {1}"),
					FText::FromString(AdditionalProfileAsset.ToString()), FText::FromString(GetPathName())));
				AdditionalProfileAsset.Reset();
				bClearedReference = true;
			}
		}
	}

	if (bClearedReference)
	{
		EditorErrors.Notify(LOCTEXT("InheritanceCycleNotify", "A Physics Control Asset reference was cleared"));
	}
}

#endif

#if WITH_EDITOR
//======================================================================================================================
UPhysicsAsset* UPhysicsControlAsset::GetPhysicsAsset() const
{
	return PhysicsAsset.LoadSynchronous();
}

//======================================================================================================================
void UPhysicsControlAsset::SetPhysicsAsset(UPhysicsAsset* InPhysicsAsset)
{
	PhysicsAsset = InPhysicsAsset;
}

//======================================================================================================================
const FName UPhysicsControlAsset::GetPreviewMeshPropertyName()
{
	return GET_MEMBER_NAME_STRING_CHECKED(UPhysicsAsset, PreviewSkeletalMesh);
};

#endif

//======================================================================================================================
void UPhysicsControlAsset::SetPreviewMesh(USkeletalMesh* PreviewMesh, bool bMarkAsDirty)
{
#if WITH_EDITOR
	if (UPhysicsAsset* PA = GetPhysicsAsset())
	{
		PA->SetPreviewMesh(PreviewMesh, bMarkAsDirty);
	}
#endif
}

//======================================================================================================================
USkeletalMesh* UPhysicsControlAsset::GetPreviewMesh() const
{
#if WITH_EDITOR
	if (UPhysicsAsset* PA = GetPhysicsAsset())
	{
		return PA->GetPreviewMesh();
	}
#endif
	return nullptr;
}

#undef LOCTEXT_NAMESPACE
