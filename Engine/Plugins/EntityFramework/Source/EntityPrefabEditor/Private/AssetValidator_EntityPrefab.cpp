// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetValidator_EntityPrefab.h"

#include "AssetRegistry/AssetDataToken.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "DataValidationFixers.h"
#include "EntityPrefab.h"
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
				LOCTEXT("EmbeddedPrefabError", "Prefab is embedded in the package of prefab '{0}', which can break cooking and loading of the project. To fix it, duplicate prefab '{0}', delete the original, then rename the duplicate back to the original name."),
				FText::AsCultureInvariant(FPackageName::GetShortName(InAssetData.PackageName))));
		}
		else
		{
			for (const UObject* StrayObject : CastChecked<UEntityPrefab>(InAsset)->FindStrayPackageObjects())
			{
				AssetMessage(InAssetData, EMessageSeverity::Error, FText::Format(
					LOCTEXT("StrayPackageObjectError", "Prefab package contains stray object '{0}' of class '{1}', which can break cooking and loading of the project. To fix it, duplicate this prefab, delete the original, then rename the duplicate back to the original name."),
					FText::AsCultureInvariant(StrayObject->GetName()), FText::AsCultureInvariant(StrayObject->GetClass()->GetName())));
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
