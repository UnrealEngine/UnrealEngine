// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WidgetPreviewEditor.h"

#include "Algo/AllOf.h"
#include "WidgetBlueprint.h"
#include "WidgetPreview.h"
#include "WidgetPreviewToolkit.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WidgetPreviewEditor)

void UWidgetPreviewEditor::Initialize(const TObjectPtr<UWidgetPreview>& InWidgetPreview)
{
	WidgetPreview = InWidgetPreview;

	UAssetEditor::Initialize();
}

void UWidgetPreviewEditor::GetObjectsToEdit(TArray<UObject*>& InObjectsToEdit)
{
	InObjectsToEdit.Emplace(WidgetPreview);
}

TSharedPtr<FBaseAssetToolkit> UWidgetPreviewEditor::CreateToolkit()
{
	return MakeShared<UE::UMGWidgetPreview::Private::FWidgetPreviewToolkit>(this);
}

void UWidgetPreviewEditor::FocusWindow(UObject* ObjectToFocusOn)
{
	if (ToolkitInstance)
	{
		ToolkitInstance->FocusWindow(ObjectToFocusOn);
	}
}

UWidgetPreview* UWidgetPreviewEditor::GetObjectToEdit() const
{
	return WidgetPreview;
}

bool UWidgetPreviewEditor::AreObjectsValidTargets(const TArray<UObject*>& InObjects)
{
	if (InObjects.IsEmpty())
	{
		return false;
	}

	return Algo::AllOf(InObjects, [](const UObject* InObject)
	{
		return InObject->IsA<UWidgetBlueprint>();
	});
}

bool UWidgetPreviewEditor::AreAssetsValidTargets(const TArray<FAssetData>& InAssets)
{
	if (InAssets.IsEmpty())
	{
		return false;
	}

	return Algo::AllOf(InAssets, [](const FAssetData& InAsset)
	{
		return InAsset.IsInstanceOf<UWidgetBlueprint>();
	});
}
