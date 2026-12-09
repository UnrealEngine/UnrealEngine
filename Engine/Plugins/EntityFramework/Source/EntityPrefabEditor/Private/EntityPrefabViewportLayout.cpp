// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabViewportLayout.h"

#include "DataStorage/Features.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "EditorViewportTabContent.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "EntityPrefabViewportLayoutEntity.h"
#include "SAssetEditorViewport.h"
#include "SEntityPrefabViewport.h"
#include "PrefabEditorViewportCapabilityColumns.h"
#include "PrefabEditorViewportContextColumns.h"
#include "PrefabEditorViewportPrivateColumns.h"
#include "PrefabEditorViewportPurpose.h"

FEntityPrefabViewportLayout::FEntityPrefabViewportLayout()
	: FAssetEditorViewportLayout()
{}

TSharedRef<SWidget> FEntityPrefabViewportLayout::FactoryViewport(FName InTypeName, const FAssetEditorViewportConstructionArgs& ConstructionArgs)
{
	using namespace UE::Editor::DataStorage;

	TSharedPtr<SWidget> ViewportWidget;
	RowHandle WidgetRow = InvalidRowHandle;

	// Whichever widget the "PrefabEditor.Viewport" purpose resolves to is this pane's viewport.
	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	IUiProvider* StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
	if (Storage && StorageUi)
	{
		IUiProvider::FWidgetConstructorPtr ViewportWidgetConstructor;
		auto TakeFirstConstructor = [&ViewportWidgetConstructor](IUiProvider::FWidgetConstructorPtr Constructor,
			TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
			{
				ViewportWidgetConstructor = MoveTemp(Constructor);
				// The purpose is UniqueByName, so the first constructor is the only one that matters.
				return false;
			};

		WidgetRow = Storage->AddRow(Storage->FindTable(FName("Editor_WidgetTable")));

		// The construction args carry a strong pointer back to this layout, which transitively owns the widget that
		// owns this row, so the column has to go away again as soon as the widget has been built.
		Storage->AddColumn(WidgetRow, FPrefabEditorViewportConstructionColumn{ .Args = ConstructionArgs });

		// Everything that comes from the editor rather than from the layout, including the scope the widget belongs
		// under. This happens before ConstructWidget so that the widget can read it all while constructing, and
		// it also setup the proper scope tree to query.
		ConfigureWidgetRowDelegate.ExecuteIfBound(WidgetRow);

		const RowHandle WidgetScopeRow = Storage->GetRelationObject(Storage->FindRelationType(IUiProvider::WidgetScopeRelationName), WidgetRow);
		const FPrefabEditorWidgetsPurposeScopeInfo* WidgetsPurposeNamespace = Storage->GetScopeData<FPrefabEditorWidgetsPurposeScopeInfo>(WidgetScopeRow);
		const FName PurposeNamespace = WidgetsPurposeNamespace ? WidgetsPurposeNamespace->PurposeNamespace : NAME_None;
		
		RowHandle PurposeRow = StorageUi->FindPurpose(UE::EntityPrefabEditor::GetViewportPurposeID(PurposeNamespace));
		if (!Storage->IsRowAvailable(PurposeRow))
		{
			PurposeRow = StorageUi->FindPurpose(UE::EntityPrefabEditor::GetViewportPurposeID());
		}
		check(PurposeRow != FTedsRowHandle{});

		StorageUi->CreateWidgetConstructors(PurposeRow, FMetaDataView(), TakeFirstConstructor);

		if (ViewportWidgetConstructor)
		{
			ViewportWidget = StorageUi->ConstructWidget(WidgetRow, *ViewportWidgetConstructor, FMetaDataView());
		}

		if (ViewportWidget)
		{
			Storage->RemoveColumn<FPrefabEditorViewportConstructionColumn>(WidgetRow);
		}
		else
		{
			// Nothing owns the row if there is no widget to delete it, so clean it up here.
			Storage->RemoveRow(WidgetRow);
			WidgetRow = InvalidRowHandle;
		}
	}

	if (!ViewportWidget)
	{
		// A broken or missing registration degrades to a plain viewport rather than an empty tab. Note that this widget
		// has no widget row, so the capability columns are absent and the toolkit will skip it - it renders and can be
		// navigated, but it is not wired into the editor.
		TSharedPtr<FEditorViewportTabContent> PinnedTabContent = ParentTabContent.Pin();
		if (PinnedTabContent.IsValid())
		{
			ViewportWidget = PinnedTabContent->CreateSlateViewport(InTypeName, ConstructionArgs);
		}
		else
		{
			ViewportWidget = SNew(SAssetEditorViewport, ConstructionArgs);
		}
	}

	TSharedRef<IEditorViewportLayoutEntity> LayoutEntity =
		MakeShareable(new FEntityPrefabViewportLayoutEntity(ViewportWidget.ToSharedRef(), WidgetRow));
	Viewports.Add(ConstructionArgs.ConfigKey, LayoutEntity);

	return LayoutEntity->AsWidget();
}

void FEntityPrefabViewportLayout::LoadConfig(const FString& LayoutString)
{
	FAssetEditorViewportLayout::LoadConfig(LayoutString);
	if (!LayoutConfiguration.IsValid())
	{
		return;
	}

	LayoutConfiguration->LoadConfig(LayoutString,
		[this](const FString& SpecificLayoutString, const FName PerspectiveViewportName)
		{
			InitCommonLayoutFromString(SpecificLayoutString, PerspectiveViewportName);
		});
}

void FEntityPrefabViewportLayout::SaveConfig(const FString& LayoutString) const
{
	FAssetEditorViewportLayout::SaveConfig(LayoutString);
	if (IsTransitioning() || !LayoutConfiguration.IsValid())
	{
		return;
	}

	LayoutConfiguration->SaveConfig(LayoutString,
		[this](const FString& SpecificLayoutString)
		{
			SaveCommonLayoutString(SpecificLayoutString);
		});
}

void FEntityPrefabViewportLayout::InvalidateViewports()
{
	using namespace UE::Editor::DataStorage;

	const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!Storage)
	{
		return;
	}

	const TMap<FName, TSharedPtr<IEditorViewportLayoutEntity>>& ViewportLayoutEntityMap = GetViewports();
	for (const TPair<FName, TSharedPtr<IEditorViewportLayoutEntity>>& ViewportPair : ViewportLayoutEntityMap)
	{
		TSharedPtr<IEditorViewportLayoutEntity> LayoutEntityInterface = ViewportPair.Value;
		if (!LayoutEntityInterface.IsValid())
		{
			continue;
		}

		// Every entity in this layout was created by FactoryViewport above, so this cast is on our own type.
		TSharedPtr<FEntityPrefabViewportLayoutEntity> EntityPrefabLayoutEntity =
			StaticCastSharedPtr<FEntityPrefabViewportLayoutEntity>(LayoutEntityInterface);

		const RowHandle WidgetRow = EntityPrefabLayoutEntity->GetWidgetRow();

		const FViewportInvalidationColumn* InvalidationColumn = Storage->GetColumn<FViewportInvalidationColumn>(WidgetRow);
		if (InvalidationColumn && InvalidationColumn->OnInvalidate)
		{
			InvalidationColumn->OnInvalidate->Broadcast();
		}
	}
}