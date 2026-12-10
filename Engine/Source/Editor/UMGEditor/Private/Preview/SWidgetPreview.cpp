// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Preview/SWidgetPreview.h"

#include "Preview/WidgetPreviewLifecycle.h"

#include "Blueprint/UserWidget.h"
#include "Engine/World.h"
#include "UObject/UObjectGlobals.h"

#include "Preview/PreviewMode.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintEditor.h"

namespace UE::UMG::Editor
{

namespace Private
{

FName MakeWidgetPreviewInstanceName(UObject* Outer, const UClass* WidgetClass)
{
	check(Outer);
	check(WidgetClass);
	return MakeUniqueObjectName(Outer, WidgetClass, WidgetClass->GetFName());
}

} // namespace Private

void SWidgetPreview::Construct(const FArguments& Args, TSharedPtr<FWidgetBlueprintEditor> InWidgetBlueprintEditor)
{
	WeakEditor = InWidgetBlueprintEditor;

	TSharedPtr<SWidget> SlateWidget;

	UWidgetBlueprint* WidgetBlueprint = InWidgetBlueprintEditor->GetWidgetBlueprintObj();
	UWorld* World = GEditor->GetEditorWorldContext().World();
	if (WidgetBlueprint && WidgetBlueprint->GeneratedClass && World)
	{
		if (UWidgetBlueprintGeneratedClass* WidgetClass = Cast<UWidgetBlueprintGeneratedClass>(WidgetBlueprint->GeneratedClass))
		{
			CreatedWidget.Reset(CreateWidget(World, WidgetClass, Private::MakeWidgetPreviewInstanceName(World, WidgetClass)));
			if (CreatedWidget.Get())
			{
				CreatedWidget->SetDesignerFlags(EWidgetDesignFlags::Previewing);
				SlateWidget = CreatedWidget->TakeWidget();
			}
		}
	}

	if (InWidgetBlueprintEditor->GetPreviewMode())
	{
		InWidgetBlueprintEditor->GetPreviewMode()->SetPreviewWidget(CreatedWidget.Get());
	}
	//Editor->GetDebugStuff()->SetPreviewWidget(CreateWidget);
	// if widget compiled, (it could be the parent), need to clean this up like with widget blutility

	ChildSlot
	[
		SlateWidget.IsValid() ? SlateWidget.ToSharedRef() : SNullWidget::NullWidget
	];
}

SWidgetPreview::~SWidgetPreview()
{
	if (TSharedPtr<FWidgetBlueprintEditor> Editor = WeakEditor.Pin())
	{
		if (Editor->GetPreviewMode())
		{
			Editor->GetPreviewMode()->SetPreviewWidget(nullptr);
		}
	}
}

} // namespace UE::UMG
