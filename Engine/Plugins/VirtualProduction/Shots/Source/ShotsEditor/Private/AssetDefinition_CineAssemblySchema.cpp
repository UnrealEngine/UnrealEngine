// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinition_CineAssemblySchema.h"

#include "CineAssemblySchema.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IMainFrameModule.h"
#include "Modules/ModuleManager.h"
#include "UI/CineAssembly/SCineAssemblySchemaWindow.h"

#define LOCTEXT_NAMESPACE "AssetTypeActions"

TSoftClassPtr<> UAssetDefinition_CineAssemblySchema::GetAssetClass() const
{
	return UCineAssemblySchema::StaticClass();
}

FText UAssetDefinition_CineAssemblySchema::GetAssetDisplayName() const
{
	return LOCTEXT("AssetTypeActions_CineAssemblySchema", "Cine Assembly Schema");
}

FLinearColor UAssetDefinition_CineAssemblySchema::GetAssetColor() const
{
	return FColor(176, 58, 104);
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_CineAssemblySchema::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = { EAssetCategoryPaths::Cinematics };
	return Categories;
}

const FSlateBrush* UAssetDefinition_CineAssemblySchema::GetThumbnailBrush(const FAssetData& InAssetData, const FName InClassName) const
{
	if (UCineAssemblySchema* CineAssemblySchema = Cast<UCineAssemblySchema>(InAssetData.GetAsset()))
	{
		return CineAssemblySchema->GetThumbnailBrush();
	}

	return nullptr;
}

FAssetSupportResponse UAssetDefinition_CineAssemblySchema::CanRename(const FAssetData& InAsset) const
{
	if (UCineAssemblySchema* CineAssemblySchema = Cast<UCineAssemblySchema>(InAsset.GetAsset()))
	{
		if (!CineAssemblySchema->SupportsRename())
		{
			return FAssetSupportResponse::NotSupported();
		}
	}

	return FAssetSupportResponse::Supported();
}

EAssetCommandResult UAssetDefinition_CineAssemblySchema::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	// We only support opening one asset at a time
	if (OpenArgs.Assets.Num() == 1)
	{
		const FAssetData& SchemaAssetData = OpenArgs.Assets[0];
		if (UCineAssemblySchema* CineAssemblySchema = Cast<UCineAssemblySchema>(SchemaAssetData.GetAsset()))
		{
			IMainFrameModule& MainFrame = FModuleManager::LoadModuleChecked<IMainFrameModule>("MainFrame");
			TSharedPtr<SWindow>	ParentWindow = MainFrame.GetParentWindow();

			TSharedRef<SCineAssemblySchemaWindow> CineAssemblySchemaWindow = SNew(SCineAssemblySchemaWindow, Cast<UCineAssemblySchema>(CineAssemblySchema), ESchemaConfigMode::Edit);
			FSlateApplication::Get().AddModalWindow(CineAssemblySchemaWindow, ParentWindow);
		}
	}

	return EAssetCommandResult::Handled;
}

#undef LOCTEXT_NAMESPACE
