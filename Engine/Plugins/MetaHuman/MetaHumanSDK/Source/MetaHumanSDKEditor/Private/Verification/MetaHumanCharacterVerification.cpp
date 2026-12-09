// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Verification/MetaHumanCharacterVerification.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "MetaHumanAssetReport.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterVerification"

namespace UE::MetaHuman
{
// Wardrobe Items live in an optional plugin. Matching the class path lets the Asset Registry
// identify them without loading the class, which is what keeps this usable when the plugin is absent.
static const FTopLevelAssetPath WardrobeItemClassPath(FName("/Script/MetaHumanCharacterPalette"), FName("MetaHumanWardrobeItem"));

void FMetaHumanCharacterVerification::VerifyGroomWardrobeItem(TNotNull<const UObject*> Target, TNotNull<const UObject*> GroomBindingAsset, UMetaHumanAssetReport* Report) const
{
	if (ResolveExtension())
	{
		Extension->VerifyGroomWardrobeItem(Target, GroomBindingAsset, Report);
	}
}
void FMetaHumanCharacterVerification::VerifySkelMeshClothingWardrobeItem(TNotNull<const UObject*> Target, TNotNull<const UObject*> SkeletalMesh, UMetaHumanAssetReport* Report) const
{
	if (ResolveExtension())
	{
		Extension->VerifySkelMeshClothingWardrobeItem(Target, SkeletalMesh, Report);
	}
}

void FMetaHumanCharacterVerification::VerifyOutfitWardrobeItem(TNotNull<const UObject*> Target, TNotNull<const UObject*> OutfitAsset, UMetaHumanAssetReport* Report) const
{
	if (ResolveExtension())
	{
		Extension->VerifyOutfitWardrobeItem(Target, OutfitAsset, Report);
	}
}

void FMetaHumanCharacterVerification::VerifyOutfitAsset(const TNotNull<const UObject*> Target, UMetaHumanAssetReport* Report) const
{
	if (ResolveExtension())
	{
		Extension->VerifyOutfitAsset(Target, Report);
	}
}

void FMetaHumanCharacterVerification::VerifyMetaHumanCharacterAsset(TNotNull<const UObject*> Target, UMetaHumanAssetReport* Report) const
{
}

FClothingAssetDetails FMetaHumanCharacterVerification::GetDetailsForClothingAsset(TNotNull<const UObject*> Target) const
{
	if (ResolveExtension())
	{
		return Extension->GetDetailsForClothingAsset(Target);
	}
	return {};
}

// These methods are used by import to choose the correct Icons for display etc. and should work even if the Extension is not loaded, so use reflection
bool FMetaHumanCharacterVerification::IsWardrobeItem(TNotNull<const UObject*> Target)
{
	return Target->GetClass()->GetClassPathName() == WardrobeItemClassPath;
}

bool FMetaHumanCharacterVerification::IsCharacterAsset(TNotNull<const UObject*> Target)
{
	return Target->GetClass()->GetClassPathName() == FTopLevelAssetPath(FName("/Script/MetaHumanCharacter"), FName("MetaHumanCharacter"));
}

bool FMetaHumanCharacterVerification::IsOutfitAsset(TNotNull<const UObject*> Target)
{
	return Target->GetClass()->GetClassPathName() == FTopLevelAssetPath(FName("/Script/ChaosOutfitAssetEngine"), FName("ChaosOutfitAsset"));
}

bool FMetaHumanCharacterVerification::ResolveExtension() const
{
	if (Extension.IsValid())
	{
		return true;
	}

	if (!FModuleManager::Get().IsModuleLoaded(TEXT("MetaHumanCharacterEditor")))
	{
		return false;
	}

	for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
	{
		if (!(*ClassIt)->IsChildOf(UMetaHumanCharacterTypesVerificationExtensionBase::StaticClass()) || (*ClassIt)->HasAnyClassFlags(CLASS_Abstract))
		{
			continue;
		}

		Extension.Reset(Cast<UMetaHumanCharacterTypesVerificationExtensionBase>((*ClassIt)->GetDefaultObject()));
		return Extension.IsValid();
	}

	return false;
}

FName FMetaHumanCharacterVerification::FindWardrobeItemForPrincipal(FName FolderPath, FName MainAssetPackage)
{
	if (ResolveExtension())
	{
		return Extension->FindWardrobeItemForPrincipal(FolderPath, MainAssetPackage);
	}
	return FName();
}

bool FMetaHumanCharacterVerification::HasExtension() const
{
	return ResolveExtension();
}

FMetaHumanCharacterVerification& FMetaHumanCharacterVerification::Get()
{
	static FMetaHumanCharacterVerification TheInstance;
	return TheInstance;
}

TArray<FAssetData> FindWardrobeItemsInFolder(FName FolderPath)
{
	FARFilter Filter;
	Filter.PackagePaths.Add(FolderPath);
	Filter.ClassPaths.Add(WardrobeItemClassPath);

	TArray<FAssetData> WardrobeItems;
	IAssetRegistry::GetChecked().GetAssets(Filter, WardrobeItems);
	return WardrobeItems;
}

void VerifyWardrobeItemForMainAsset(
	TNotNull<const UObject*> MainAsset,
	TNotNull<UMetaHumanAssetReport*> Report,
	TFunctionRef<void(const UObject* WardrobeItem)> TypeVerifier)
{
	const UPackage* MainAssetPackage = MainAsset->GetPackage();
	check(MainAssetPackage);
	const FName MainAssetPackageName = MainAssetPackage->GetFName();
	const FName FolderPath(FPackageName::GetLongPackagePath(MainAssetPackageName.ToString()));

	const FString ExpectedName = FString::Printf(TEXT("WI_%s"), *MainAsset->GetName());

	// The PrincipalAsset reference is only readable with the MetaHuman Creator plugin enabled. Without
	// it, fall back to what the Asset Registry alone can establish.
	FMetaHumanCharacterVerification& Verification = FMetaHumanCharacterVerification::Get();
	const bool bCanReadWardrobeItems = Verification.HasExtension();
	const FName WardrobeItemPackage = bCanReadWardrobeItems ? Verification.FindWardrobeItemForPrincipal(FolderPath, MainAssetPackageName) : FName();

	if (!WardrobeItemPackage.IsNone())
	{
		const FString WardrobeItemName = FPackageName::GetShortName(WardrobeItemPackage);
		if (WardrobeItemName != ExpectedName)
		{
			// Convention is WI_<MainAssetName>; flag drift so packaging and discovery tools
			// that match by name don't surprise the user later. Not an error: the reference
			// is authoritative, but the convention exists to keep folders self-describing.
			FFormatNamedArguments Args;
			Args.Add(TEXT("ActualName"), FText::FromString(WardrobeItemName));
			Args.Add(TEXT("ExpectedName"), FText::FromString(ExpectedName));
			Report->AddWarning({FText::Format(LOCTEXT("WardrobeItemNameConventionMismatch", "Wardrobe Item {ActualName} references this asset but does not follow the WI_<AssetName> naming convention. Rename it to {ExpectedName} for consistency."), Args)});
		}

		if (UObject* WardrobeItemAsset = LoadObject<UObject>(nullptr, *WardrobeItemPackage.ToString()))
		{
			TypeVerifier(WardrobeItemAsset);
		}
		else
		{
			FFormatNamedArguments Args;
			Args.Add(TEXT("WardrobeItemPackage"), FText::FromName(WardrobeItemPackage));
			Report->AddError({FText::Format(LOCTEXT("WardrobeItemLoadFailed", "Wardrobe Item package {WardrobeItemPackage} could not be loaded for verification."), Args)});
		}
		return;
	}

	const TArray<FAssetData> FolderWardrobeItems = FindWardrobeItemsInFolder(FolderPath);
	const bool bExpectedWardrobeItemPresent = FolderWardrobeItems.ContainsByPredicate([&ExpectedName](const FAssetData& WardrobeItem)
	{
		return WardrobeItem.AssetName.ToString() == ExpectedName;
	});

	if (!bCanReadWardrobeItems && !FolderWardrobeItems.IsEmpty())
	{
		Report->AddError({LOCTEXT("WardrobeItemPluginsNotLoaded", "Wardrobe Items can not be verified without the MetaHuman Creator plugin enabled. Open the Plugin Editor and enable the \"MetaHuman Creator\" plugin to allow verification of this asset.")});
	}
	else if (bCanReadWardrobeItems && bExpectedWardrobeItemPresent)
	{
		// A common authoring mistake is renaming the main asset without updating the WI's PrincipalAsset.
		// Only the WI_<AssetName> convention evidences an intended pairing; any other Wardrobe Item in the
		// folder belongs to another asset in it.
		FFormatNamedArguments Args;
		Args.Add(TEXT("WardrobeItemName"), FText::FromString(ExpectedName));
		Args.Add(TEXT("MainAssetName"), FText::FromString(MainAsset->GetName()));
		Report->AddError({FText::Format(LOCTEXT("WardrobeItemPrincipalMismatch", "Wardrobe Item {WardrobeItemName} exists but does not reference {MainAssetName} as its Principal Asset."), Args)});
	}
	else
	{
		// 2008 Check for MetaHuman Wardrobe Item per asset
		Report->AddWarning({LOCTEXT("MissingWardrobeItem", "The package does not contain a Wardrobe Item. Certain features will not work or will be at default values")});
	}
}
} // namespace UE::MetaHuman

#undef LOCTEXT_NAMESPACE
