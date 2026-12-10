// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialCacheVirtualTextureTagDetailsCustomization.h"

#include "AssetRegistry/AssetRegistryHelpers.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "EditorSupportDelegates.h"
#include "FileHelpers.h"
#include "IMaterialEditor.h"
#include "MaterialCache/MaterialCacheVirtualTextureTag.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionMaterialCache.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopedSlowTask.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "VirtualTexturingEditorModule"

DEFINE_LOG_CATEGORY_STATIC(LogMaterialCacheTagRecompile, Log, Log);

namespace MaterialCacheVirtualTextureTagDetails
{
	template <class T>
	void GetReferencersOfType(UObject* Object, TArray<T*>& OutObjects)
	{
		TArray<FAssetData> AssetDatas;
		UAssetRegistryHelpers::FindReferencersOfAssetOfClass(Object, { T::StaticClass() }, AssetDatas);

		for (const FAssetData& Data : AssetDatas)
		{
			if (T* TypedAsset = Cast<T>(Data.GetAsset()))
			{
				OutObjects.AddUnique(TypedAsset);
			}
		}
	}

	bool RefreshExpressions(TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions, const UMaterialCacheVirtualTextureTag* InTag)
	{
		bool bRefreshed = false;

		for (const TObjectPtr<UMaterialExpression>& Expression : Expressions)
		{
			UMaterialExpressionMaterialCache* CacheExpression = Cast<UMaterialExpressionMaterialCache>(Expression);

			if (CacheExpression && CacheExpression->Tag == InTag)
			{
				CacheExpression->Modify();
				CacheExpression->RefreshFromTag();
				bRefreshed = true;
			}
		}

		return bRefreshed;
	}

	void RefreshOpenMaterialEditors(const UMaterialCacheVirtualTextureTag* InTag)
	{
		if (!GEditor)
		{
			return;
		}

		UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		if (!AssetEditorSubsystem)
		{
			return;
		}

		for (UObject* EditedAsset : AssetEditorSubsystem->GetAllEditedAssets())
		{
			IAssetEditorInstance* EditorInstance = AssetEditorSubsystem->FindEditorForAsset(EditedAsset, false);
			if (!EditorInstance || EditorInstance->GetEditorName() != FName(TEXT("MaterialEditor")))
			{
				continue;
			}

			IMaterialEditor* MaterialEditor = static_cast<IMaterialEditor*>(EditorInstance);

			UMaterial* WorkingMaterial = Cast<UMaterial>(MaterialEditor->GetMaterialInterface());
			if (!WorkingMaterial)
			{
				continue;
			}

			if (RefreshExpressions(WorkingMaterial->GetPartial<FMaterialBuildData>().GetExpressions(), InTag))
			{
				MaterialEditor->UpdateMaterialAfterGraphChange();
			}
		}
	}
}

FMaterialCacheVirtualTextureTagDetailsCustomization::FMaterialCacheVirtualTextureTagDetailsCustomization()
{
}

TSharedRef<IDetailCustomization> FMaterialCacheVirtualTextureTagDetailsCustomization::MakeInstance()
{
	return MakeShareable(new FMaterialCacheVirtualTextureTagDetailsCustomization);
}

void FMaterialCacheVirtualTextureTagDetailsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
	DetailBuilder.GetObjectsBeingCustomized(ObjectsBeingCustomized);
	if (ObjectsBeingCustomized.Num() != 1)
	{
		return;
	}

	Tag = Cast<UMaterialCacheVirtualTextureTag>(ObjectsBeingCustomized[0].Get());
	if (Tag == nullptr)
	{
		return;
	}

	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory("Material Cache", FText::GetEmpty());

	Category.AddCustomRow(LOCTEXT("Row_DependentMaterials", "Dependent Materials"))
		.NameContent()
		[
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text(LOCTEXT("Button_RecompileDependentMaterials_Name", "Dependent Materials"))
			.ToolTipText(LOCTEXT("Button_RecompileDependentMaterials_Name_Tooltip", "Changing the attributes or packing of this tag gives it a new layout, and every material compiled against the old one is stale until it is recompiled."))
		]
		.ValueContent()
		.MinDesiredWidth(150.f)
		[
			SNew(SButton)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ContentPadding(2.f)
			.Text(LOCTEXT("Button_RecompileDependentMaterials", "Recompile & Save"))
			.ToolTipText(LOCTEXT("Button_RecompileDependentMaterials_Tooltip", "Find all materials and material functions using this tag, refresh their Material Cache nodes against the current layout, recompile them, and save them together with this tag."))
			.OnClicked(this, &FMaterialCacheVirtualTextureTagDetailsCustomization::RecompileDependentMaterials)
			.IsEnabled(this, &FMaterialCacheVirtualTextureTagDetailsCustomization::IsRecompileDependentMaterialsEnabled)
		];
}

bool FMaterialCacheVirtualTextureTagDetailsCustomization::IsRecompileDependentMaterialsEnabled() const
{
	return Tag.IsValid();
}

void FMaterialCacheVirtualTextureTagDetailsCustomization::FindDependents(UMaterialCacheVirtualTextureTag* InTag, TArray<UMaterial*>& OutMaterials, TArray<UMaterialFunctionInterface*>& OutFunctions) const
{
	TArray<UMaterialInterface*> MaterialInterfaces;
	MaterialCacheVirtualTextureTagDetails::GetReferencersOfType(InTag, MaterialInterfaces);

	for (UMaterialInterface* MaterialInterface : MaterialInterfaces)
	{
		if (UMaterial* Material = MaterialInterface->GetMaterial())
		{
			OutMaterials.AddUnique(Material);
		}
	}

	MaterialCacheVirtualTextureTagDetails::GetReferencersOfType(InTag, OutFunctions);
}

FReply FMaterialCacheVirtualTextureTagDetailsCustomization::RecompileDependentMaterials() const
{
	UMaterialCacheVirtualTextureTag* TagObject = Tag.Get();
	if (TagObject == nullptr)
	{
		return FReply::Unhandled();
	}

	UE_LOGF(LogMaterialCacheTagRecompile, Log, "Begin recompiling materials dependent on '%ls' ...", *TagObject->GetName());

	TArray<UMaterial*> Materials;
	TArray<UMaterialFunctionInterface*> Functions;
	FindDependents(TagObject, Materials, Functions);

	FScopedSlowTask Task(static_cast<float>(Materials.Num() + Functions.Num()), LOCTEXT("RecompileDependentMaterials_Progress", "Recompiling materials dependent on the Material Cache tag..."));
	Task.MakeDialog();

	TArray<UPackage*> PackagesToSave;
	PackagesToSave.Add(TagObject->GetOutermost());

	for (UMaterialFunctionInterface* Function : Functions)
	{
		Task.EnterProgressFrame(1.f, FText::AsCultureInvariant(Function->GetName()));

		UE_LOGF(LogMaterialCacheTagRecompile, Log, "  Update function '%ls' ...", *Function->GetName());

		MaterialCacheVirtualTextureTagDetails::RefreshExpressions(Function->GetExpressions(), TagObject);
		UMaterialEditingLibrary::UpdateMaterialFunction(Function, nullptr);

		PackagesToSave.Add(Function->GetOutermost());
	}

	for (UMaterial* Material : Materials)
	{
		Task.EnterProgressFrame(1.f, FText::AsCultureInvariant(Material->GetName()));

		UE_LOGF(LogMaterialCacheTagRecompile, Log, "  Recompile material '%ls' ...", *Material->GetName());

		MaterialCacheVirtualTextureTagDetails::RefreshExpressions(Material->GetPartial<FMaterialBuildData>().GetExpressions(), TagObject);
		UMaterialEditingLibrary::RecompileMaterial(Material);

		PackagesToSave.Add(Material->GetOutermost());
	}

	MaterialCacheVirtualTextureTagDetails::RefreshOpenMaterialEditors(TagObject);

	UE_LOGF(LogMaterialCacheTagRecompile, Log, "End recompiling materials dependent on '%ls': %d materials, %d functions", *TagObject->GetName(), Materials.Num(), Functions.Num());

	FEditorFileUtils::PromptForCheckoutAndSave(PackagesToSave, false, true);

	FEditorDelegates::RefreshEditor.Broadcast();
	FEditorSupportDelegates::RedrawAllViewports.Broadcast();

	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
