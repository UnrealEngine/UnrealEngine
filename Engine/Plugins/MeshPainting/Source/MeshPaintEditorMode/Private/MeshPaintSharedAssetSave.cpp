// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintSharedAssetSave.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Components/StaticMeshComponent.h"
#include "Dialogs/DlgPickAssetPath.h"
#include "EditorDirectories.h"
#include "GameFramework/Actor.h"
#include "MeshPaintSelection.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "VT/MeshPaintVirtualTexture.h"

namespace UE::MeshPaintEditorMode
{
	void SaveMeshPaintTextureToSharedAsset(UStaticMeshComponent* StaticMeshComponent)
	{
		if (StaticMeshComponent->MeshPaintTextureAsset != nullptr)
		{
			return;
		}

		UMeshPaintVirtualTexture* ExistingTexture = Cast<UMeshPaintVirtualTexture>(StaticMeshComponent->GetMeshPaintTexture());
		if (ExistingTexture == nullptr)
		{
			return;
		}

		const FString NewNameSuggestion = FString(TEXT("MPT_")) + (StaticMeshComponent->GetOwner() ? StaticMeshComponent->GetOwner()->GetActorLabel() : StaticMeshComponent->GetName());
		FString DefaultPath;
		const FString DefaultDirectory = FEditorDirectories::Get().GetLastDirectory(ELastDirectory::NEW_ASSET);
		FPackageName::TryConvertFilenameToLongPackageName(DefaultDirectory, DefaultPath);
		if (DefaultPath.IsEmpty())
		{
			DefaultPath = TEXT("/Game/MeshPaintTextures");
		}

		FString PackageName = DefaultPath / NewNameSuggestion;
		FString AssetName;
		const FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools");
		AssetToolsModule.Get().CreateUniqueAssetName(PackageName, TEXT(""), PackageName, AssetName);

		const TSharedPtr<SDlgPickAssetPath> PickAssetPathWidget =
			SNew(SDlgPickAssetPath)
			.Title(NSLOCTEXT("MeshPaintMode", "SaveMeshPaintTextureAsSharedAssetPickName", "Choose Shared Mesh Paint Texture Location"))
			.DefaultAssetPath(FText::FromString(PackageName));

		if (PickAssetPathWidget->ShowModal() != EAppReturnType::Ok)
		{
			return;
		}

		FString UserPackageName = PickAssetPathWidget->GetFullAssetPath().ToString();
		FName TextureName(*FPackageName::GetLongPackageAssetName(UserPackageName));
		if (TextureName == NAME_None)
		{
			UserPackageName = PackageName;
			TextureName = *AssetName;
		}

		FScopedTransaction Transaction(NSLOCTEXT("MeshPaintMode", "LevelMeshPainter_TransactionSaveMeshPaintTextureAsSharedAsset", "Save Mesh Paint Texture As Shared Asset"));
		StaticMeshComponent->Modify();

		UPackage* Package = CreatePackage(*UserPackageName);
		check(Package);

		UMeshPaintVirtualTexture* NewAsset = DuplicateObject<UMeshPaintVirtualTexture>(ExistingTexture, Package, TextureName);
		NewAsset->SetFlags(RF_Public | RF_Standalone);
		NewAsset->UpdateResource();

		FAssetRegistryModule::AssetCreated(NewAsset);
		Package->MarkPackageDirty();

		StaticMeshComponent->SetMeshPaintTextureAsset(NewAsset);
		StaticMeshComponent->SetMeshPaintTexture(nullptr);

		if (UE::MeshPaintingToolset::FMeshPaintSelection* Selection = UE::MeshPaintingToolset::FMeshPaintSelection::GetActive())
		{
			Selection->SetNeedsRecache();
		}
	}
}
