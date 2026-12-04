// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraAssetCreation.h"

#include "AssetToolsModule.h"
#include "AssetViewUtils.h"
#include "IAssetTools.h"
#include "Misc/NamePermissionList.h"
#include "Misc/PackageName.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterFactoryNew.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "NiagaraAssetCreation"

namespace UE::Niagara::AssetOperations::AssetCreationPrivate
{
	template<typename AssetType, typename FactoryType>
	AssetType* CreateAsset(const FString& AssetName, const FString& PackagePath, FText& OutError)
	{
		if (!ValidateNewAssetDestination(AssetName, PackagePath, OutError))
		{
			return nullptr;
		}

		FactoryType* Factory = NewObject<FactoryType>();
		AssetType* Asset = Cast<AssetType>(IAssetTools::Get().CreateAsset(AssetName, PackagePath, AssetType::StaticClass(), Factory));
		if (Asset == nullptr)
		{
			OutError = FText::Format(LOCTEXT("CreateFailed", "Could not create Niagara asset '{0}/{1}'."), FText::FromString(PackagePath), FText::FromString(AssetName));
		}
		return Asset;
	}
}

bool UE::Niagara::AssetOperations::ValidateNewAssetDestination(const FString& AssetName, const FString& PackagePath, FText& OutError)
{
	OutError = FText::GetEmpty();
	if (AssetName.IsEmpty() || AssetName.Equals(TEXT("None"), ESearchCase::IgnoreCase))
	{
		OutError = FText::Format(LOCTEXT("InvalidAssetName", "'{0}' is not a valid asset name."), FText::FromString(AssetName));
		return false;
	}

	const FString PackageName = PackagePath + TEXT("/") + AssetName;
	const FString ObjectPath = PackageName + TEXT(".") + AssetName;
	if (!FPackageName::IsValidLongPackageName(PackageName, false, &OutError) || !AssetViewUtils::IsValidObjectPathForCreate(ObjectPath, OutError))
	{
		return false;
	}

	IAssetTools& AssetTools = IAssetTools::Get();
	if (!AssetTools.IsObjectPathAllowed(ObjectPath, &OutError))
	{
		return false;
	}
	if (!AssetTools.GetWritableFolderPermissionList()->PassesStartsWithFilter(PackagePath))
	{
		OutError = FText::Format(LOCTEXT("FolderNotWritable", "Assets can't be created in '{0}'."), FText::FromString(PackagePath));
		return false;
	}

	// AssetTools can offer to replace a loaded asset. Scripted creation must never enter that path.
	if (FindPackage(nullptr, *PackageName) != nullptr || FPackageName::DoesPackageExist(PackageName))
	{
		OutError = FText::Format(LOCTEXT("PackageExists", "Package '{0}' already exists."), FText::FromString(PackageName));
		return false;
	}
	return true;
}

UNiagaraSystem* UE::Niagara::AssetOperations::CreateSystemAsset(const FString& AssetName, const FString& PackagePath, FText& OutError)
{
	return AssetCreationPrivate::CreateAsset<UNiagaraSystem, UNiagaraSystemFactoryNew>(AssetName, PackagePath, OutError);
}

UNiagaraEmitter* UE::Niagara::AssetOperations::CreateEmitterAsset(const FString& AssetName, const FString& PackagePath, FText& OutError)
{
	return AssetCreationPrivate::CreateAsset<UNiagaraEmitter, UNiagaraEmitterFactoryNew>(AssetName, PackagePath, OutError);
}

#undef LOCTEXT_NAMESPACE
