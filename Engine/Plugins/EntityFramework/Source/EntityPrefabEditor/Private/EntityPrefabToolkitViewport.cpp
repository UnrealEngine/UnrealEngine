// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabToolkit.h"

#include "AccessSpecifier/VerseAccessPreview.h"
#include "AccessSpecifier/VerseAccessUtil.h"
#include "Containers/VersePath.h"
#include "EditorModeManager.h"
#include "EditorViewportTabContent.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Entity.h"
#include "EntityPrefabViewportLayoutEntity.h"
#include "EntityPrefabViewportTabContent.h"
#include "Modules/ModuleManager.h"
#include "PrefabEditorViewportContextColumns.h"
#include "PrefabEditorViewportLocalCapabilityColumns.h"
#include "PrefabEditorViewportPrivateColumns.h"
#include "SceneGraphUtil.h"
#include "SEntityPrefabViewport.h"
#include "TedsTableViewerColumn.h"
#include "TedsTableViewerUtils.h"
#include "ToolMenus.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "ViewportInteractions/ViewportInteractionsUtilities.h"

namespace EntityPrefabToolkitLocals
{
	TAutoConsoleVariable<bool> CVarFocusTargetsSubtree(
		TEXT("EntityEditor.FocusTargetsSubtree"),
		true,
		TEXT("When focusing on selection in prefab editor, whether to focus on the individual selected entity, or its entire subtree."));

	TAutoConsoleVariable<float> CVarFocusPointExtents(
		TEXT("EntityEditor.FocusPointExtents"),
		200.f,
		TEXT("When focusing on a point (e.g., an entity without a mesh), the target box will be given extents of this size."));
}

void FEntityPrefabToolkit::FocusOnSelection()
{
	FocusOnSelection(EditorModeManager->GetFocusedViewportClient());
}

void FEntityPrefabToolkit::FocusOnSelection(FEditorViewportClient* TargetedClient)
{
	if (!TargetedClient)
	{
		return;
	}

	// Helper that falls back to a focus-on-point if the box is empty
	auto FocusOnBox = [this, TargetedClient](const FBoxSphereBounds& BoxSphere)
	{
		if (!TargetedClient)
		{
				return;
		}

		if (BoxSphere.BoxExtent.IsNearlyZero())
		{
			FocusOnClickedPoint(TargetedClient, BoxSphere.Origin);
			return;
		}

		TargetedClient->FocusViewportOnBox(BoxSphere.GetBox());
	};

	TArray<TWeakObjectPtr<verse::entity>> Entities = QuerySelectedEntities();

	if (Entities.IsEmpty())
	{
		// If we don't have a selection, try to focus on the whole prefab
		if (verse::entity* Entity = GetRootEntity())
		{
			FBoxSphereBounds Bounds;
			UE::SceneGraphUtil::FGetEntityBoundsOptions Options;
			Options.bIncludeOwnedEntities = true;

			if (UE::SceneGraphUtil::GetEntityBounds(Entity, Bounds, Options))
			{
				FocusOnBox(Bounds);
			}
		}
		return;
	}
	// If we got here, we have a selection

	// Use selection to try to get bounds to focus on. These might not exist if the selected entities 
	// didn't have meshes.
	FBoxSphereBounds CombinedBounds;
	bool bHaveBounds = false;
	for (TWeakObjectPtr<verse::entity>& Entity : Entities)
	{
		if (!Entity.IsValid())
		{
			continue;
		}

		FBoxSphereBounds EntityBounds;
		UE::SceneGraphUtil::FGetEntityBoundsOptions Options;
		Options.bIncludeOwnedEntities = EntityPrefabToolkitLocals::CVarFocusTargetsSubtree->GetBool();

		bool bSuccess = UE::SceneGraphUtil::GetEntityBounds(Entity.Get(), EntityBounds, Options);
		if (!bSuccess)
		{
			continue;
		}

		// If successful, merge in the bounds
		if (!bHaveBounds)
		{
			CombinedBounds = EntityBounds;
			bHaveBounds = true;
		}
		else
		{
			CombinedBounds = CombinedBounds + EntityBounds;
		}
	}

	if (bHaveBounds)
	{
		FocusOnBox(CombinedBounds);
	}
}

void FEntityPrefabToolkit::FocusOnClickedPoint(FEditorViewportClient* TargetedClient, const FVector3d& Location)
{
	if (!TargetedClient)
	{
		return;
	}

	float FocusBoxExtents = FMath::Max(0, EntityPrefabToolkitLocals::CVarFocusPointExtents->GetFloat());

	FBox FocusBox(Location - FocusBoxExtents, Location + FocusBoxExtents);
	TargetedClient->FocusViewportOnBox(FocusBox);
}

AssetEditorViewportFactoryFunction FEntityPrefabToolkit::GetViewportDelegate()
{
	return [this](const FAssetEditorViewportConstructionArgs& InArgs) -> TSharedRef<SAssetEditorViewport>
		{
			return SNew(SEntityPrefabViewport, InArgs)
				.AssetEditorToolkit(StaticCastSharedRef<FEntityPrefabToolkit>(AsShared()))
				.PreviewScene(AdvancedPreviewScene.Get());
		};
}

TSharedPtr<FEditorViewportClient> FEntityPrefabToolkit::CreateEditorViewportClient() const
{
	return nullptr;
}

TSharedPtr<FEditorViewportTabContent> FEntityPrefabToolkit::CreateEditorViewportTabContent() const
{
	return MakeShared<FEntityPrefabViewportTabContent>();
}

void FEntityPrefabToolkit::OnBuildViewportInteractions(UViewportInteractionsBehaviorSource* Source)
{
	FAssetEditorToolkit::OnBuildViewportInteractions(Source);
	UE::Editor::ViewportInteractions::AddDefaultDragToolsInteractions(Source);
}

void FEntityPrefabToolkit::AddViewportOverlayWidget(TSharedRef<SWidget> InViewportOverlayWidget, int32 ZOrder)
{
	using namespace UE::Editor::DataStorage;

	const RowHandle WidgetRow = FindOverlayTargetViewportRow();
	if (!DataStorage || !DataStorage->IsRowAvailable(WidgetRow))
	{
		return;
	}

	if (const FViewportOverlayColumn* OverlayColumn = DataStorage->GetColumn<FViewportOverlayColumn>(WidgetRow))
	{
		if (const TSharedPtr<FViewportAddOverlay> AddOverlay = OverlayColumn->AddOverlay)
		{
			AddOverlay->ExecuteIfBound(InViewportOverlayWidget, ZOrder);
		}
	}
}

void FEntityPrefabToolkit::RemoveViewportOverlayWidget(TSharedRef<SWidget> InViewportOverlayWidget)
{
	using namespace UE::Editor::DataStorage;

	const RowHandle WidgetRow = FindOverlayTargetViewportRow();
	if (!DataStorage || !DataStorage->IsRowAvailable(WidgetRow))
	{
		return;
	}

	if (const FViewportOverlayColumn* OverlayColumn = DataStorage->GetColumn<FViewportOverlayColumn>(WidgetRow))
	{
		if (const TSharedPtr<FViewportRemoveOverlay> RemoveOverlay = OverlayColumn->RemoveOverlay)
		{
			RemoveOverlay->ExecuteIfBound(InViewportOverlayWidget);
		}
	}
}

void FEntityPrefabToolkit::ForEachViewportWidgetRow(TFunctionRef<bool(UE::Editor::DataStorage::ICoreProvider&, UE::Editor::DataStorage::RowHandle)> Action) const
{
	using namespace UE::Editor::DataStorage;

	if (!ViewportTabContent || !DataStorage)
	{
		return;
	}

	const TMap<FName, TSharedPtr<IEditorViewportLayoutEntity>>* ViewportLayoutEntities = ViewportTabContent->GetViewports();
	if (!ViewportLayoutEntities)
	{
		return;
	}

	for (const TPair<FName, TSharedPtr<IEditorViewportLayoutEntity>>& ViewportPair : *ViewportLayoutEntities)
	{
		if (!ViewportPair.Value.IsValid())
		{
			continue;
		}

		// Every pane of this editor is created by FEntityPrefabViewportLayout::FactoryViewport, so this cast is on our
		// own layout entity type.
		const TSharedPtr<FEntityPrefabViewportLayoutEntity> LayoutEntity =
			StaticCastSharedPtr<FEntityPrefabViewportLayoutEntity>(ViewportPair.Value);

		const RowHandle WidgetRow = LayoutEntity->GetWidgetRow();
		if (DataStorage->IsRowAvailable(WidgetRow))
		{
			if (!Action(*DataStorage, WidgetRow))
			{
				return;
			}
		}
	}
}

void FEntityPrefabToolkit::ConfigureViewportWidgetRow(UE::Editor::DataStorage::RowHandle WidgetRow)
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage || !DataStorage->IsRowAvailable(WidgetRow))
	{
		return;
	}

	if (DataStorage->IsRowAvailable(PrefabEditorScopeRow))
	{
		DataStorage->CreateRelation(DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName), WidgetRow, PrefabEditorScopeRow);
	}

	// TODO: ModeManager should be stored on the scope row instead so all widgets can re-use it
	DataStorage->AddColumn(WidgetRow, FPrefabEditorModeManagerColumn{ .ModeManager = EditorModeManager.Get() });
	DataStorage->AddColumn(WidgetRow, FPrefabEditorPreviewSceneColumn{ .PreviewScene = AdvancedPreviewScene.Get() });

	// The private channel the built-in viewport uses, because FEntityPrefabEditorViewportClient's constructor needs the
	// concrete toolkit. A viewport from another plugin cannot see this column's type and does not need to.
	DataStorage->AddColumn(WidgetRow, FPrefabEditorToolkitColumn{ .Toolkit = StaticCastSharedRef<FEntityPrefabToolkit>(AsShared()) });

	// Lets a viewport ask this editor to frame something without needing to see FEntityPrefabToolkit.
	FPrefabEditorFocusRequestColumn FocusRequestColumn;
	
	FocusRequestColumn.OnRequestFocusOnSelection = MakeShared<FPrefabFocusOnSelection>(
		FPrefabFocusOnSelection::CreateSP(this,&FEntityPrefabToolkit::FocusOnSelection));
	FocusRequestColumn.OnRequestFocusOnPoint = MakeShared<FPrefabFocusOnPoint>(
		FPrefabFocusOnPoint::CreateSP(this, &FEntityPrefabToolkit::FocusOnClickedPoint));
	
	DataStorage->AddColumn(WidgetRow, MoveTemp(FocusRequestColumn));
	
	AddRootEntityColumnsToViewportWidgetRow(WidgetRow);
}

void FEntityPrefabToolkit::AddRootEntityColumnsToViewportWidgetRow(UE::Editor::DataStorage::RowHandle WidgetRow)
{
	using namespace UE::Editor::DataStorage;

	verse::entity* Entity = RootEntity.Get();
	if (!DataStorage || !Entity || !DataStorage->IsRowAvailable(WidgetRow))
	{
		return;
	}

	DataStorage->AddColumn(WidgetRow, FPrefabEditorRootEntityColumn{ .RootEntity = Entity });
}

UE::Editor::DataStorage::RowHandle FEntityPrefabToolkit::FindFocusedViewportWidgetRow() const
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage || !EditorModeManager)
	{
		return InvalidRowHandle;
	}

	const FEditorViewportClient* FocusedViewportClient = EditorModeManager->GetFocusedViewportClient();
	if (!FocusedViewportClient)
	{
		return InvalidRowHandle;
	}

	const TSharedPtr<SEditorViewport> FocusedViewportWidget = FocusedViewportClient->GetEditorViewportWidget();
	if (!FocusedViewportWidget)
	{
		return InvalidRowHandle;
	}

	RowHandle FocusedRow = InvalidRowHandle;
	ForEachViewportWidgetRow([&FocusedViewportWidget, &FocusedRow](ICoreProvider& Storage, RowHandle WidgetRow)
	{
		if (const FViewportEditorViewportColumn* EditorViewportColumn =
				Storage.GetColumn<FViewportEditorViewportColumn>(WidgetRow))
		{
			if (EditorViewportColumn->EditorViewport.Pin() == FocusedViewportWidget)
			{
				FocusedRow = WidgetRow;
				return false;
			}
		}
		return true;
	});

	return FocusedRow;
}

UE::Editor::DataStorage::RowHandle FEntityPrefabToolkit::FindOverlayTargetViewportRow() const
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage)
	{
		return InvalidRowHandle;
	}

	// Prefer the viewport the user is interacting with, as long as it can actually host an overlay.
	const RowHandle FocusedRow = FindFocusedViewportWidgetRow();
	if (DataStorage->GetColumn<FViewportOverlayColumn>(FocusedRow))
	{
		return FocusedRow;
	}

	RowHandle FirstOverlayRow = InvalidRowHandle;
	ForEachViewportWidgetRow([&FirstOverlayRow](ICoreProvider& Storage, RowHandle WidgetRow)
	{
		if (Storage.GetColumn<FViewportOverlayColumn>(WidgetRow))
		{
			FirstOverlayRow = WidgetRow;
			return false;
		}
		
		return true;
	});

	return FirstOverlayRow;
}

// This should be called after anything that requires a viewport redraw, including hitproxy redraws.
void FEntityPrefabToolkit::InvalidateViewport()
{
	bNeedsRefresh = true;
}
