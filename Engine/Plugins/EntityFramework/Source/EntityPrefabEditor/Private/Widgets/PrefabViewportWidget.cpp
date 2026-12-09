// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/PrefabViewportWidget.h"

#include "EntityPrefabToolkit.h"
#include "PrefabEditorViewportPrivateColumns.h"
#include "SEntityPrefabViewport.h"
#include "PrefabEditorViewportCapabilityColumns.h"
#include "PrefabEditorViewportLocalCapabilityColumns.h"
#include "PrefabEditorViewportContextColumns.h"
#include "PrefabEditorViewportPurpose.h"
#include "Widgets/SNullWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PrefabViewportWidget)

void UPrefabViewportWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	// Registered without column conditions: the viewport is a whole panel rather than a cell, so there is nothing to
	// match against.
	DataStorageUi.RegisterWidgetFactory<FPrefabViewportWidgetConstructor>(
		DataStorageUi.FindPurpose(UE::EntityPrefabEditor::GetViewportPurposeID()));
}

FPrefabViewportWidgetConstructor::FPrefabViewportWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

FPrefabViewportWidgetConstructor::FPrefabViewportWidgetConstructor(const UScriptStruct* TypeInfo)
	: FSimpleWidgetConstructor(TypeInfo)
{
}

TSharedPtr<SWidget> FPrefabViewportWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow, const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage)
	{
		return nullptr;
	}

	// The construction args are mandatory: a viewport pane cannot be built without its config key and parent layout.
	const FPrefabEditorViewportConstructionColumn* ConstructionColumn = DataStorage->GetColumn<FPrefabEditorViewportConstructionColumn>(WidgetRow);
	
	// FEntityPrefabEditorViewportClient's constructor requires the concrete toolkit, so the built-in viewport reads the
	// private column. Everything else it needs comes from the public context columns.
	const FPrefabEditorToolkitColumn* ToolkitColumn = DataStorage->GetColumn<FPrefabEditorToolkitColumn>(WidgetRow);
	
	const FPrefabEditorPreviewSceneColumn* PreviewSceneColumn = DataStorage->GetColumn<FPrefabEditorPreviewSceneColumn>(WidgetRow);
	
	if (!ConstructionColumn || !ToolkitColumn || !PreviewSceneColumn)
	{
		return nullptr;
	}

	const TSharedRef<SEntityPrefabViewport> Viewport = SNew(SEntityPrefabViewport, ConstructionColumn->Args)
		.AssetEditorToolkit(ToolkitColumn->Toolkit.Pin())
		.PreviewScene(PreviewSceneColumn->PreviewScene)
		.WidgetRow(WidgetRow);

	// Advertise what this viewport can do. 
	{
		FViewportInvalidationColumn InvalidationColumn;
		InvalidationColumn.OnInvalidate = MakeShared<FSimpleMulticastDelegate>();
		InvalidationColumn.OnInvalidate->AddSP(Viewport, &SEntityPrefabViewport::RequestRedraw);
		DataStorage->AddColumn(WidgetRow, MoveTemp(InvalidationColumn));
	}

	{
		FViewportInteractionSetupColumn InteractionColumn;
		InteractionColumn.OnInitializeInteraction =
			MakeShared<FSimpleDelegate>(FSimpleDelegate::CreateSP(Viewport, &SEntityPrefabViewport::InitializeViewportInteraction));
		DataStorage->AddColumn(WidgetRow, MoveTemp(InteractionColumn));
	}

	{
		FViewportKeyboardFocusColumn KeyboardFocusColumn;
		KeyboardFocusColumn.OnSetKeyboardFocus =
			MakeShared<FSimpleDelegate>(FSimpleDelegate::CreateSP(Viewport, &SEntityPrefabViewport::SetKeyboardFocusToThisViewport));
		DataStorage->AddColumn(WidgetRow, MoveTemp(KeyboardFocusColumn));
	}

	{
		FViewportOverlayColumn OverlayColumn;
		OverlayColumn.AddOverlay = MakeShared<FViewportAddOverlay>(FViewportAddOverlay::CreateSP(Viewport, &SEditorViewport::AddOverlayWidget));
		OverlayColumn.RemoveOverlay = MakeShared<FViewportRemoveOverlay>(FViewportRemoveOverlay::CreateSP(Viewport, &SEditorViewport::RemoveOverlayWidget));
		DataStorage->AddColumn(WidgetRow, MoveTemp(OverlayColumn));
	}

	{
		FViewportCommandListColumn CommandListColumn;
		CommandListColumn.CommandList = Viewport->GetCommandList();
		DataStorage->AddColumn(WidgetRow, MoveTemp(CommandListColumn));
	}

	{
		FViewportEditorViewportColumn EditorViewportColumn;
		EditorViewportColumn.EditorViewport = Viewport;
		DataStorage->AddColumn(WidgetRow, MoveTemp(EditorViewportColumn));
	}

	// Deliberately no FViewportScreenshotColumn: SEntityPrefabViewport does not implement high resolution screenshots today.
	return Viewport;
}
