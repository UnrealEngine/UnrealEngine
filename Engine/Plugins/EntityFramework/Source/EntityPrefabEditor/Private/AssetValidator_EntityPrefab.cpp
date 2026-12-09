// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetValidator_EntityPrefab.h"

#include "AssetRegistry/AssetDataToken.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "DataValidationFixers.h"
#include "EntityPrefab.h"
#include "FileHelpers.h"
#include "IAssetTools.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/PackageName.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetValidator_EntityPrefab)

#define LOCTEXT_NAMESPACE "AssetValidator_EntityPrefab"

namespace AssetValidator_EntityPrefab
{
	static bool bValidatePrefabAccess = false;
	static FAutoConsoleVariableRef ValidatePrefabAccessCVar(
		TEXT("Entity.ValidatePrefabAccess"),
		bValidatePrefabAccess,
		TEXT("Whether to validate access specifier of referenced entity prefabs"));

	static bool bValidateStrayPackageObjects = true;
	static FAutoConsoleVariableRef ValidateStrayPackageObjectsCVar(
		TEXT("EntityPrefab.ValidateStrayPackageObjects"),
		bValidateStrayPackageObjects,
		TEXT("Whether to flag entity prefab packages containing other prefabs or generated classes other than their own"));

	TSharedRef<UE::DataValidation::IFixer> CreateAccessFixer(FAssetData InAssetData, EAssetAccessSpecifier NewAccess)
	{
		return UE::DataValidation::MakeFix([AssetData = MoveTemp(InAssetData), NewAccess]()
		{
			const FText AssetPath = FText::AsCultureInvariant(IAssetTools::Get().GetUserFacingPathName(AssetData));

			if (UPackage* Package = AssetData.GetPackage())
			{
				Package->SetAssetAccessSpecifier(NewAccess);
				return FFixResult::Success(FText::Format(LOCTEXT("AccessFixer.Success", "{0} access set to {1}"), AssetPath, AssetAccessSpecifierAsText(NewAccess)));
			}
			else
			{
				return FFixResult::Failure(FText::Format(LOCTEXT("AccessFixer.NoAsset", "Could not load asset to update: {0}"), AssetPath));
			}
		});
	}

	TSharedRef<UE::DataValidation::IFixer> CreateStrayObjectsFixer(FAssetData InAssetData)
	{
		return UE::DataValidation::MakeFix([AssetData = MoveTemp(InAssetData)]()
		{
			const FText AssetPath = FText::AsCultureInvariant(IAssetTools::Get().GetUserFacingPathName(AssetData));

			UEntityPrefab* Prefab = Cast<UEntityPrefab>(AssetData.GetAsset());
			if (Prefab == nullptr)
			{
				return FFixResult::Failure(FText::Format(LOCTEXT("StrayFixer.NoAsset", "Could not load prefab to repair: {0}"), AssetPath));
			}

			const int32 NumRemoved = Prefab->RemoveStrayPackageObjects();
			if (!UEditorLoadingAndSavingUtils::SavePackages({ Prefab->GetPackage() }, /*bOnlyDirty*/ false))
			{
				return FFixResult::Failure(FText::Format(LOCTEXT("StrayFixer.SaveFailed", "Could not save {0}. Its stray objects are already out of the package in memory, so saving it later writes the repaired file."), AssetPath));
			}
			return FFixResult::Success(FText::Format(LOCTEXT("StrayFixer.Success", "{0} saved without its {1} stray object(s)"), AssetPath, FText::AsNumber(NumRemoved)));
		});
	}
}

bool UAssetValidator_EntityPrefab::CanValidateAsset_Implementation(const FAssetData& AssetData, UObject* InAsset, FDataValidationContext& /*InContext*/) const
{
	return Cast<UEntityPrefab>(InAsset) != nullptr;
}

EDataValidationResult UAssetValidator_EntityPrefab::ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& /*InContext*/)
{
	if (AssetValidator_EntityPrefab::bValidatePrefabAccess)
	{
		const EAssetAccessSpecifier PrefabAccess = InAssetData.GetAssetAccessSpecifier();
		if (PrefabAccess != EAssetAccessSpecifier::Private)
		{
			IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

			TArray<FName> Dependencies;
			AssetRegistry.GetDependencies(InAssetData.PackageName, Dependencies);

			if (!Dependencies.IsEmpty())
			{
				FARFilter Filter;
				Filter.PackageNames = MoveTemp(Dependencies);
				Filter.bIncludeOnlyOnDiskAssets = true; // Data validation runs on saved assets so we don't need to check in-memory references
				Filter.ClassPaths.Add(UEntityPrefab::StaticClass()->GetClassPathName());

				TArray<FAssetData> Assets;
				AssetRegistry.GetAssets(Filter, Assets);

				for (FAssetData& DepAsset : Assets)
				{
					FText ErrorMsg;
					EAssetAccessSpecifier NewAccess = EAssetAccessSpecifier::Private;

					const EAssetAccessSpecifier DepPrefabAccess = DepAsset.GetAssetAccessSpecifier();
					if (PrefabAccess == EAssetAccessSpecifier::Public)
					{
						if (DepPrefabAccess != EAssetAccessSpecifier::Public)
						{
							ErrorMsg = FText::Format(LOCTEXT("PublicPrefabRefError", "{0} prefab may only reference {0} prefabs but"),
								AssetAccessSpecifierAsText(EAssetAccessSpecifier::Public));
							NewAccess = EAssetAccessSpecifier::Public;
						}
					}
					else if (PrefabAccess == EAssetAccessSpecifier::EpicInternal)
					{
						if (DepPrefabAccess != EAssetAccessSpecifier::Public && DepPrefabAccess != EAssetAccessSpecifier::EpicInternal)
						{
							ErrorMsg = FText::Format(LOCTEXT("EpicInternalPrefabRefError", "{0} prefab may only reference {0} or {1} prefabs but"),
								AssetAccessSpecifierAsText(EAssetAccessSpecifier::EpicInternal),
								AssetAccessSpecifierAsText(EAssetAccessSpecifier::Public));
							NewAccess = EAssetAccessSpecifier::EpicInternal;
						}
					}
					else
					{
						ensureMsgf(false, TEXT("UAssetValidator_EntityPrefab: Unsupported EAssetAccessSpecifier value"));
					}

					if (!ErrorMsg.IsEmpty())
					{
						TSharedRef<FTokenizedMessage> Error = AssetMessage(InAssetData, EMessageSeverity::Error, ErrorMsg);
						Error->AddToken(FAssetDataToken::Create(DepAsset));
						Error->AddToken(FTextToken::Create(FText::Format(LOCTEXT("DepAssetAccessIs", "is {0}"), AssetAccessSpecifierAsText(DepPrefabAccess))));

						const FText DepAssetPath = FText::AsCultureInvariant(IAssetTools::Get().GetUserFacingPathName(DepAsset));
						const FText FixMsg = FText::Format(LOCTEXT("SetPrefabAccess", "Set {0} to {1}"), DepAssetPath, AssetAccessSpecifierAsText(NewAccess));
						Error->AddToken(AssetValidator_EntityPrefab::CreateAccessFixer(MoveTemp(DepAsset), NewAccess)->CreateToken(FixMsg));
					}
				}
			}
		}
	}

	// The registry lists an embedded prefab as an asset of its own, so the validator runs on it as well as on the package's main prefab
	if (AssetValidator_EntityPrefab::bValidateStrayPackageObjects)
	{
		if (!UEntityPrefab::IsPackageMainAsset(InAssetData.AssetName, InAssetData.PackageName))
		{
			AssetMessage(InAssetData, EMessageSeverity::Error, FText::Format(
				LOCTEXT("EmbeddedPrefabRepairError", "Prefab is embedded in the package of prefab '{0}', which can break cooking and loading of the project. Validate '{0}' and apply its fix to remove this prefab from the file. To keep its content first, duplicate it under a different name and point references to the duplicate."),
				FText::AsCultureInvariant(FPackageName::GetShortName(InAssetData.PackageName))));
		}
		else
		{
			const TArray<UObject*> StrayObjects = CastChecked<UEntityPrefab>(InAsset)->FindStrayPackageObjects();
			if (!StrayObjects.IsEmpty())
			{
				TArray<FString> StrayNames;
				StrayNames.Reserve(StrayObjects.Num());
				for (const UObject* StrayObject : StrayObjects)
				{
					StrayNames.Add(StrayObject->GetName());
				}

				TSharedRef<FTokenizedMessage> Error = AssetMessage(InAssetData, EMessageSeverity::Error, FText::Format(
					LOCTEXT("StrayPackageObjectsError", "Prefab package contains stray objects ({0}), which can break cooking and loading of the project."),
					FText::AsCultureInvariant(FString::Join(StrayNames, TEXT(", ")))));
				Error->AddToken(AssetValidator_EntityPrefab::CreateStrayObjectsFixer(InAssetData)->CreateToken(LOCTEXT("StrayFixer.Action", "Remove stray objects and save")));
			}
		}
	}

	if (GetValidationResult() != EDataValidationResult::Invalid)
	{
		AssetPasses(InAsset);
	}
	return GetValidationResult();
}

#undef LOCTEXT_NAMESPACE
