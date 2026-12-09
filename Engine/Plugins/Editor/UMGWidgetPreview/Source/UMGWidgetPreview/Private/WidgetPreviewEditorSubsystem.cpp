// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WidgetPreviewEditorSubsystem.h"

#include "AssetScriptingUtils.h"
#include "Blueprint/UserWidget.h"
#include "Editor.h"
#include "IAssetTools.h"
#include "Kismet/KismetSystemLibrary.h"
#include "PackageTools.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "WidgetBlueprint.h"
#include "WidgetPreview.h"
#include "WidgetPreviewToolkit.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WidgetPreviewEditorSubsystem)

UWidgetPreview* UWidgetPreviewEditorSubsystem::CreateWidgetPreview(UWidgetBlueprint* WidgetBlueprint)
{
	if (!WidgetBlueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CreateWidgetPreview: WidgetBlueprint is required."));
		return nullptr;
	}

	const AssetScriptingUtils::EAssetAccess Access = AssetScriptingUtils::GetAssetAccess(*WidgetBlueprint, /*bRequireWritable*/ true);
	if (Access == AssetScriptingUtils::EAssetAccess::ReadOnly)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("CreateWidgetPreview: '%s' is read-only. The Content Browser does not preview read-only widget blueprints either."),
			*AssetScriptingUtils::ConvertToVirtualPath(*WidgetBlueprint)));
		return nullptr;
	}
	if (Access != AssetScriptingUtils::EAssetAccess::Allowed)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("CreateWidgetPreview: No widget blueprint '%s'."),
			*AssetScriptingUtils::ConvertToVirtualPath(*WidgetBlueprint)));
		return nullptr;
	}

	const UUserWidget* WidgetCDO = WidgetBlueprint->GeneratedClass ? WidgetBlueprint->GeneratedClass->GetDefaultObject<UUserWidget>() : nullptr;
	if (!WidgetCDO)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("CreateWidgetPreview: '%s' has no generated class. Compile it, and check that its parent class still exists."),
			*WidgetBlueprint->GetName()));
		return nullptr;
	}

	FString WidgetAssetPath;
	FString WidgetAssetName;
	WidgetBlueprint->GetPackage()->GetName().Split(TEXT("/"), &WidgetAssetPath, &WidgetAssetName, ESearchCase::IgnoreCase, ESearchDir::FromEnd);

	// Unique next to the blueprint, not in the transient package, so a second preview of the blueprint reuses the first.
	const FString DesiredPackagePath = UPackageTools::SanitizePackageName(WidgetAssetPath + TEXT("/") + WidgetAssetName + TEXT("_Preview"));
	FString AssetName;
	FString PackageName;
	IAssetTools::Get().CreateUniqueAssetName(DesiredPackagePath, FString(), PackageName, AssetName);

	UWidgetPreview* NewWidgetPreview = NewObject<UWidgetPreview>(GetTransientPackage(), *AssetName, RF_Public | RF_Standalone);
	NewWidgetPreview->SetWidgetType(FPreviewableWidgetVariant(WidgetCDO->GetClass()));
	NewWidgetPreview->MarkPackageDirty();
	return NewWidgetPreview;
}

UUserWidget* UWidgetPreviewEditorSubsystem::ResetWidgetPreview(UWidgetPreview* WidgetPreview)
{
	if (!WidgetPreview)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("ResetWidgetPreview: WidgetPreview is required."));
		return nullptr;
	}

	// Permission lists do not cover the transient package of unsaved previews.
	if (WidgetPreview->GetPackage() != GetTransientPackage()
		&& AssetScriptingUtils::GetAssetAccess(*WidgetPreview, /*bRequireWritable*/ false) != AssetScriptingUtils::EAssetAccess::Allowed)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("ResetWidgetPreview: No widget preview '%s'."),
			*AssetScriptingUtils::ConvertToVirtualPath(*WidgetPreview)));
		return nullptr;
	}

	constexpr bool bFocusIfOpen = false;
	IAssetEditorInstance* Editor = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->FindEditorForAsset(WidgetPreview, bFocusIfOpen);
	if (!Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("ResetWidgetPreview: Open '%s' in the Widget Preview editor first. Reset rebuilds the editor's preview."),
			*WidgetPreview->GetName()));
		return nullptr;
	}

	if (!WidgetPreview->GetWidgetCDO())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("ResetWidgetPreview: '%s' has no widget to show. Set its widget_type first."),
			*WidgetPreview->GetName()));
		return nullptr;
	}

	TArray<const UUserWidget*> UnsupportedWidgets;
	if (!WidgetPreview->CanCallInitializedWithoutPlayerContext(/*bInRecursive*/ true, UnsupportedWidgets))
	{
		TArray<FString> UnsupportedPaths;
		for (const UUserWidget* UnsupportedWidget : UnsupportedWidgets)
		{
			UnsupportedPaths.Add(AssetScriptingUtils::ConvertToVirtualPath(*UnsupportedWidget));
		}
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("ResetWidgetPreview: The Widget Preview editor cannot build these widgets because \"Can Call Initialized Without Player Context\" ")
			TEXT("is off in their class settings: %s."),
			*FString::Join(UnsupportedPaths, TEXT(", "))));
		return nullptr;
	}

	// Only the Widget Preview editor opens as the primary editor of a WidgetPreview (UAssetDefinition_WidgetPreview::OpenAssets).
	UE::UMGWidgetPreview::Private::FWidgetPreviewToolkit* Toolkit = static_cast<UE::UMGWidgetPreview::Private::FWidgetPreviewToolkit*>(Editor);
	UUserWidget* WidgetInstance = WidgetPreview->GetOrCreateWidgetInstance(Toolkit->GetPreviewWorld(), /*bInForceRecreate*/ true);
	if (!WidgetInstance)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("ResetWidgetPreview: The preview of '%s' could not be rebuilt."),
			*WidgetPreview->GetName()));
		return nullptr;
	}
	return WidgetInstance;
}

UObject* UWidgetPreviewEditorSubsystem::ResolveToolDispatchTarget() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UWidgetPreviewEditorSubsystem>() : nullptr;
}
