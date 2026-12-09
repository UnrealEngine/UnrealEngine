// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PresetBrowser/SPVGrowthPresetBrowser.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetThumbnail.h"
#include "Containers/Map.h"
#include "DataAssets/ProceduralVegetationGrowerPreset.h"
#include "DetailsViewArgs.h"
#include "IDetailPropertyExtensionHandler.h"
#include "IDetailsView.h"
#include "Layout/Visibility.h"
#include "Math/Box.h"
#include "Modules/ModuleManager.h"
#include "PresetBrowser/PVGrowthPresetPreviewBuilder.h"
#include "PresetBrowser/SPVGrowthPresetTile.h"
#include "PresetBrowser/SPVGrowthPresetViewport.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "Styling/AppStyle.h"
#include "Templates/UnrealTemplate.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SPVGrowthPresetBrowser"

namespace PV::PresetBrowser
{
	/**
	 * Upper bound on the compare set. Each pane owns a full preview scene and a grown skeleton, so the cost
	 * is linear in the selection - without a cap, Ctrl+A grows every preset in the project at once.
	 */
	constexpr int32 MaxComparePanes = 4;

	/**
	 * Annotates every parameter row whose value differs from the grower's default with that default value,
	 * so the panel shows both what the preset set and what it overrode.
	 */
	class FPVPresetDefaultValueExtension : public IDetailPropertyExtensionHandler
	{
	public:
		virtual bool IsPropertyExtendable(const UClass* InObjectClass, const IPropertyHandle& PropertyHandle) const override
		{
			if (!InObjectClass || !InObjectClass->IsChildOf(UProceduralVegetationGrowerPreset::StaticClass()))
			{
				return false;
			}

			// Struct rows are covered member-by-member by their children, and dynamic containers have no
			// element-wise default to compare against - only annotate plain leaf values.
			const FProperty* Property = PropertyHandle.GetProperty();
			if (!Property
				|| CastField<FStructProperty>(Property)
				|| CastField<FArrayProperty>(Property)
				|| CastField<FSetProperty>(Property)
				|| CastField<FMapProperty>(Property))
			{
				return false;
			}

			return PropertyHandle.DiffersFromDefault();
		}

		virtual void ExtendWidgetRow(FDetailWidgetRow& InWidgetRow, const IDetailLayoutBuilder& InDetailBuilder, const UClass* InObjectClass, TSharedPtr<IPropertyHandle> PropertyHandle) override
		{
			FString DefaultValue;
			if (!GetDefaultValueString(InObjectClass, PropertyHandle, DefaultValue))
			{
				return;
			}

			const FText FullText = FText::Format(LOCTEXT("DefaultValueLabel", "Default: {0}"), FText::FromString(DefaultValue));

			constexpr int32 MaxShownLen = 48;
			const FText ShownText = DefaultValue.Len() > MaxShownLen
				? FText::Format(LOCTEXT("DefaultValueLabelTruncated", "Default: {0}..."), FText::FromString(DefaultValue.Left(MaxShownLen)))
				: FullText;

			InWidgetRow.ExtensionContent()
			[
				SNew(STextBlock)
				.Text(ShownText)
				.ToolTipText(FullText)
				.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			];
		}

	private:
		/** Resolves the row's value inside the preset class CDO (= the grower node's in-header defaults) and exports it as display text. */
		static bool GetDefaultValueString(const UClass* ObjectClass, const TSharedPtr<IPropertyHandle>& PropertyHandle, FString& OutValue)
		{
			struct FLink
			{
				const FProperty* Property = nullptr;
				int32 ArrayIndex = 0;
			};

			// Collect the property chain leaf-first; the walk stops at the root object handle (no FProperty).
			TArray<FLink, TInlineAllocator<8>> Chain;
			for (TSharedPtr<IPropertyHandle> Handle = PropertyHandle; Handle.IsValid() && Handle->GetProperty(); Handle = Handle->GetParentHandle())
			{
				Chain.Add({Handle->GetProperty(), FMath::Max(Handle->GetIndexInArray(), 0)});
			}

			if (Chain.IsEmpty())
			{
				return false;
			}

			// Replay the chain outermost-first through the CDO. Any non-struct parent (dynamic container,
			// static-array header) has no aligned default to walk into - skip the annotation for those rows.
			const void* Container = ObjectClass->GetDefaultObject();
			for (int32 Index = Chain.Num() - 1; Index >= 1; --Index)
			{
				const FStructProperty* StructParent = CastField<FStructProperty>(Chain[Index].Property);
				if (!StructParent)
				{
					return false;
				}
				Container = StructParent->ContainerPtrToValuePtr<void>(Container, Chain[Index].ArrayIndex);
			}

			OutValue.Reset();
			Chain[0].Property->ExportText_InContainer(Chain[0].ArrayIndex, OutValue, Container, /*Delta*/nullptr, /*Parent*/nullptr, PPF_PropertyWindow);
			return !OutValue.IsEmpty();
		}
	};
}

void SPVGrowthPresetBrowser::Construct(const FArguments& InArgs)
{
	ThumbnailPool = MakeShared<FAssetThumbnailPool>(64);

	RefreshPresetList();

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = true;
	DetailsViewArgs.bShowOptions = true;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView->SetIsPropertyEditingEnabledDelegate(FIsPropertyEditingEnabled::CreateLambda([]() { return false; }));
	DetailsView->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateSP(this, &SPVGrowthPresetBrowser::IsParameterRowVisible));
	DetailsView->SetExtensionHandler(MakeShared<PV::PresetBrowser::FPVPresetDefaultValueExtension>());

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			BuildToolbar()
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SSplitter)
			+ SSplitter::Slot()
			.Value(0.4f)
			[
				SAssignNew(TileView, STileView<FPresetAssetPtr>)
				.ListItemsSource(&PresetAssets)
				.OnGenerateTile(this, &SPVGrowthPresetBrowser::OnGenerateTile)
				.OnSelectionChanged(this, &SPVGrowthPresetBrowser::OnSelectionChanged)
				.ItemWidth(148.0f)
				.ItemHeight(164.0f)
				.SelectionMode(ESelectionMode::Multi)
			]
			+ SSplitter::Slot()
			.Value(0.6f)
			[
				SNew(SSplitter)
				.Orientation(Orient_Vertical)
				+ SSplitter::Slot()
				.Value(0.5f)
				[
					SAssignNew(ViewportPaneBox, SHorizontalBox)
				]
				+ SSplitter::Slot()
				.Value(0.5f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(4.0f, 4.0f, 4.0f, 2.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(SCheckBox)
							.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
							.IsChecked_Lambda([this]() { return bShowChangedOnly ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
							.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
							{
								bShowChangedOnly = (NewState == ECheckBoxState::Checked);
								if (DetailsView.IsValid())
								{
									DetailsView->ForceRefresh();
								}
							})
							.ToolTipText(LOCTEXT("ChangedFromDefaultTooltip", "Show only the parameters this preset changes from the Grower node's defaults; each changed row also shows the default value."))
							[
								SNew(STextBlock).Text(LOCTEXT("ChangedFromDefaultToggle", "Changed from Default"))
							]
						]
					]
					+ SVerticalBox::Slot()
					.FillHeight(1.0f)
					[
						DetailsView.ToSharedRef()
					]
				]
			]
		]
	];

	// Materialize the first (empty) pane so the viewport area is never a bare box before any selection.
	UpdateViewportPanes();

	BindAssetRegistryDelegates();
}

SPVGrowthPresetBrowser::~SPVGrowthPresetBrowser()
{
	UnbindAssetRegistryDelegates();
}

void SPVGrowthPresetBrowser::SelectPreset(const FSoftObjectPath& PresetPath)
{
	for (const FPresetAssetPtr& Asset : PresetAssets)
	{
		if (Asset.IsValid() && Asset->GetSoftObjectPath() == PresetPath)
		{
			TileView->SetSelection(Asset, ESelectInfo::Direct);
			TileView->RequestScrollIntoView(Asset);
			// SetSelection with ESelectInfo::Direct still fires OnSelectionChanged, which updates the
			// viewport and details panel - no extra plumbing needed here.
			return;
		}
	}
}

FReply SPVGrowthPresetBrowser::OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent)
{
	if (TileView.IsValid())
	{
		return FReply::Handled().SetUserFocus(TileView.ToSharedRef(), InFocusEvent.GetCause(), false);
	}

	return FReply::Unhandled();
}

void SPVGrowthPresetBrowser::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	SyncPaneCameras();
}

void SPVGrowthPresetBrowser::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObjects(SelectedPresets);
}

TSharedRef<SWidget> SPVGrowthPresetBrowser::BuildToolbar()
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(4.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("Refresh", "Refresh"))
			.ToolTipText(LOCTEXT("RefreshTooltip", "Re-scan the project for growth presets, re-grow every preview from current preset values, and re-render every thumbnail."))
			.OnClicked_Lambda([this]()
			{
				FPVGrowthPresetPreview::ClearCache();
				RefreshPresetList();
				// Re-drive every pane right away: their visualizers still point at collections the cache
				// just released and must not rebuild from them.
				UpdateViewportPanes();
				RefreshThumbnails();
				return FReply::Handled();
			})
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(4.0f)
		[
			SNew(SCheckBox)
			.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
			.IsChecked_Lambda([this]() { return IsMeshPreviewEnabled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState) { SetMeshPreviewEnabled(NewState == ECheckBoxState::Checked); })
			.ToolTipText(LOCTEXT("MeshPreviewTooltip", "Toggle the preview viewport between the fast branch-skeleton view and the solid mesh view. Grid thumbnails always show the mesh."))
			[
				SNew(STextBlock).Text(LOCTEXT("MeshPreviewToggle", "Mesh Preview"))
			]
		];
}

TSharedRef<ITableRow> SPVGrowthPresetBrowser::OnGenerateTile(FPresetAssetPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow<FPresetAssetPtr>, OwnerTable)
		.Padding(4.0f)
		[
			SNew(SPVGrowthPresetTile)
			.PresetAsset(Item.IsValid() ? *Item : FAssetData())
			.ThumbnailPool(ThumbnailPool)
		];
}

void SPVGrowthPresetBrowser::OnSelectionChanged(FPresetAssetPtr Item, ESelectInfo::Type SelectInfo)
{
	// Item is only the last tile toggled; rebuild from the whole selection, in grid order rather than click
	// order so the compare panes always line up with the tiles.
	SelectedPresets.Reset();
	if (TileView.IsValid())
	{
		const TArray<FPresetAssetPtr> SelectedItems = TileView->GetSelectedItems();
		SelectedPresets.Reserve(FMath::Min(SelectedItems.Num(), PV::PresetBrowser::MaxComparePanes));

		for (const FPresetAssetPtr& Asset : PresetAssets)
		{
			// Loading and growing is per-preset work, so stop at the cap rather than paying for a
			// selection the compare view cannot show anyway.
			if (SelectedPresets.Num() >= PV::PresetBrowser::MaxComparePanes)
			{
				break;
			}

			if (Asset.IsValid() && SelectedItems.Contains(Asset))
			{
				if (UProceduralVegetationGrowerPreset* Preset = Cast<UProceduralVegetationGrowerPreset>(Asset->GetAsset()))
				{
					SelectedPresets.Add(Preset);
				}
			}
		}
	}

	UpdateViewportPanes();

	if (DetailsView.IsValid())
	{
		TArray<UObject*> DetailObjects;
		DetailObjects.Reserve(SelectedPresets.Num());
		for (const TObjectPtr<UProceduralVegetationGrowerPreset>& Preset : SelectedPresets)
		{
			DetailObjects.Add(Preset);
		}
		DetailsView->SetObjects(DetailObjects);
	}
}

void SPVGrowthPresetBrowser::UpdateViewportPanes()
{
	if (!ViewportPaneBox.IsValid())
	{
		return;
	}

	// Even with nothing selected one pane stays visible (with a hidden preview), so the viewport area never
	// collapses to a bare panel.
	const int32 NumUsedPanes = SelectedPresets.Num();
	const int32 NumVisiblePanes = FMath::Max(NumUsedPanes, 1);

	while (ViewportPanes.Num() < NumVisiblePanes)
	{
		FComparePane& Pane = ViewportPanes.AddDefaulted_GetRef();
		Pane.Viewport = SNew(SPVGrowthPresetViewport);

		TSharedRef<SVerticalBox> Wrapper = SNew(SVerticalBox);
		Wrapper->AddSlot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.Padding(2.0f)
		[
			SAssignNew(Pane.Label, STextBlock)
		];
		Wrapper->AddSlot()
		.FillHeight(1.0f)
		[
			Pane.Viewport.ToSharedRef()
		];
		Pane.Wrapper = Wrapper;

		ViewportPaneBox->AddSlot()
		.Padding(2.0f, 0.0f)
		[
			Wrapper
		];
	}

	const bool bComparing = NumUsedPanes >= 2;
	for (int32 Index = 0; Index < ViewportPanes.Num(); ++Index)
	{
		FComparePane& Pane = ViewportPanes[Index];
		const UProceduralVegetationGrowerPreset* Preset = SelectedPresets.IsValidIndex(Index) ? SelectedPresets[Index].Get() : nullptr;

		// Framing is deferred to ReframeAllPanes so every pane gets the same union box.
		Pane.Viewport->SetPreset(Preset, bUseMeshPreview, /*bAutoFrame*/false);
		Pane.Wrapper->SetVisibility(Index < NumVisiblePanes ? EVisibility::Visible : EVisibility::Collapsed);
		Pane.Label->SetText(Preset ? FText::FromString(Preset->GetName()) : FText::GetEmpty());
		Pane.Label->SetVisibility(bComparing ? EVisibility::Visible : EVisibility::Collapsed);
	}

	ReframeAllPanes();
}

void SPVGrowthPresetBrowser::ReframeAllPanes()
{
	// Every pane's tree sits at its own scene origin, so framing them all on the union of their bounds gives
	// every pane an identical camera - relative tree sizes stay truthful even across separate scenes.
	const int32 NumUsedPanes = FMath::Min(SelectedPresets.Num(), ViewportPanes.Num());

	FBox UnionBox(ForceInit);
	for (int32 Index = 0; Index < NumUsedPanes; ++Index)
	{
		UnionBox += ViewportPanes[Index].Viewport->GetPreviewBounds();
	}

	if (!UnionBox.IsValid)
	{
		return;
	}

	for (int32 Index = 0; Index < NumUsedPanes; ++Index)
	{
		ViewportPanes[Index].Viewport->FrameBox(UnionBox);
	}
}

void SPVGrowthPresetBrowser::SyncPaneCameras()
{
	const int32 NumUsedPanes = FMath::Min(SelectedPresets.Num(), ViewportPanes.Num());
	if (NumUsedPanes < 2)
	{
		return;
	}

	// Exactly one moved pane means the user drove it; zero or several means a programmatic move (e.g. the
	// shared re-framing) that must not be echoed around, only recorded.
	int32 MovedPaneIndex = INDEX_NONE;
	bool bMultipleMoved = false;
	for (int32 Index = 0; Index < NumUsedPanes; ++Index)
	{
		FComparePane& Pane = ViewportPanes[Index];
		FVector Location = Pane.LastCameraLocation;
		FRotator Rotation = Pane.LastCameraRotation;
		Pane.Viewport->GetCameraTransform(Location, Rotation);

		if (!Location.Equals(Pane.LastCameraLocation) || !Rotation.Equals(Pane.LastCameraRotation))
		{
			bMultipleMoved = MovedPaneIndex != INDEX_NONE;
			MovedPaneIndex = Index;
		}
	}

	if (MovedPaneIndex != INDEX_NONE && !bMultipleMoved)
	{
		FVector Location = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;
		ViewportPanes[MovedPaneIndex].Viewport->GetCameraTransform(Location, Rotation);

		for (int32 Index = 0; Index < NumUsedPanes; ++Index)
		{
			if (Index != MovedPaneIndex)
			{
				ViewportPanes[Index].Viewport->SetCameraTransform(Location, Rotation);
			}
		}
	}

	for (int32 Index = 0; Index < NumUsedPanes; ++Index)
	{
		FComparePane& Pane = ViewportPanes[Index];
		Pane.Viewport->GetCameraTransform(Pane.LastCameraLocation, Pane.LastCameraRotation);
	}
}

void SPVGrowthPresetBrowser::RefreshPresetList()
{
	TArray<FAssetData> Assets;
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	// Subclasses too, matching the asset definition, which registers for the whole hierarchy.
	AssetRegistryModule.Get().GetAssetsByClass(UProceduralVegetationGrowerPreset::StaticClass()->GetClassPathName(), Assets, /*bSearchSubClasses*/true);

	// STileView keys its selection on item pointer identity, so a preset that survives the rescan has to keep
	// the exact FPresetAssetPtr it had - reallocating silently clears the user's selection on the next tick.
	TMap<FSoftObjectPath, FPresetAssetPtr> ExistingByPath;
	ExistingByPath.Reserve(PresetAssets.Num());
	for (const FPresetAssetPtr& Existing : PresetAssets)
	{
		if (Existing.IsValid())
		{
			ExistingByPath.Add(Existing->GetSoftObjectPath(), Existing);
		}
	}

	// Paths, because preserving identity is necessary but not sufficient: it is what the grid is asked to
	// select afterwards, and it survives a reallocated item, a reorder and a RebuildList alike.
	TSet<FSoftObjectPath> SelectedPaths;
	if (TileView.IsValid())
	{
		for (const FPresetAssetPtr& Selected : TileView->GetSelectedItems())
		{
			if (Selected.IsValid())
			{
				SelectedPaths.Add(Selected->GetSoftObjectPath());
			}
		}
	}

	TArray<FPresetAssetPtr> RescannedAssets;
	RescannedAssets.Reserve(Assets.Num());
	for (const FAssetData& Asset : Assets)
	{
		if (const FPresetAssetPtr* Existing = ExistingByPath.Find(Asset.GetSoftObjectPath()))
		{
			**Existing = Asset;
			RescannedAssets.Add(*Existing);
		}
		else
		{
			RescannedAssets.Add(MakeShared<FAssetData>(Asset));
		}
	}

	if (RescannedAssets != PresetAssets)
	{
		PresetAssets = MoveTemp(RescannedAssets);

		if (TileView.IsValid())
		{
			TileView->RequestListRefresh();
		}
	}

	RestoreSelection(SelectedPaths);
}

void SPVGrowthPresetBrowser::RestoreSelection(const TSet<FSoftObjectPath>& SelectedPaths)
{
	if (!TileView.IsValid() || SelectedPaths.IsEmpty())
	{
		return;
	}

	TArray<FPresetAssetPtr> ItemsToSelect;
	ItemsToSelect.Reserve(SelectedPaths.Num());
	for (const FPresetAssetPtr& Asset : PresetAssets)
	{
		if (Asset.IsValid() && SelectedPaths.Contains(Asset->GetSoftObjectPath()))
		{
			ItemsToSelect.Add(Asset);
		}
	}

	bool bSelectionIntact = TileView->GetSelectedItems().Num() == ItemsToSelect.Num();
	for (const FPresetAssetPtr& Item : ItemsToSelect)
	{
		bSelectionIntact = bSelectionIntact && TileView->IsItemSelected(Item);
	}

	// Re-selecting reloads and regrows every pane, so leave an intact selection alone.
	if (!bSelectionIntact)
	{
		TileView->SetItemSelection(ItemsToSelect, true, ESelectInfo::Direct);
	}
}

void SPVGrowthPresetBrowser::BindAssetRegistryDelegates()
{
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	OnAssetAddedHandle = AssetRegistry.OnAssetAdded().AddSP(this, &SPVGrowthPresetBrowser::OnPresetAssetChanged);
	OnAssetRemovedHandle = AssetRegistry.OnAssetRemoved().AddSP(this, &SPVGrowthPresetBrowser::OnPresetAssetChanged);
	OnAssetRenamedHandle = AssetRegistry.OnAssetRenamed().AddSP(this, &SPVGrowthPresetBrowser::OnPresetAssetRenamed);

	// A tab restored from the saved layout can be built before the initial scan finishes, in which case
	// the first RefreshPresetList found nothing.
	if (AssetRegistry.IsLoadingAssets())
	{
		OnFilesLoadedHandle = AssetRegistry.OnFilesLoaded().AddSP(this, &SPVGrowthPresetBrowser::RefreshPresetList);
	}
}

void SPVGrowthPresetBrowser::UnbindAssetRegistryDelegates()
{
	FAssetRegistryModule* AssetRegistryModule = FModuleManager::GetModulePtr<FAssetRegistryModule>("AssetRegistry");
	if (!AssetRegistryModule)
	{
		return;
	}

	IAssetRegistry& AssetRegistry = AssetRegistryModule->Get();
	AssetRegistry.OnAssetAdded().Remove(OnAssetAddedHandle);
	AssetRegistry.OnAssetRemoved().Remove(OnAssetRemovedHandle);
	AssetRegistry.OnAssetRenamed().Remove(OnAssetRenamedHandle);
	AssetRegistry.OnFilesLoaded().Remove(OnFilesLoadedHandle);
}

void SPVGrowthPresetBrowser::OnPresetAssetChanged(const FAssetData& AssetData)
{
	// These fire for every asset in the project, so filter before doing the (project-wide) rescan.
	if (AssetData.IsInstanceOf(UProceduralVegetationGrowerPreset::StaticClass()))
	{
		RefreshPresetList();
	}
}

void SPVGrowthPresetBrowser::OnPresetAssetRenamed(const FAssetData& AssetData, const FString& OldObjectPath)
{
	OnPresetAssetChanged(AssetData);
}

void SPVGrowthPresetBrowser::RefreshThumbnails()
{
	// FAssetThumbnailPool::RefreshThumbnailsFor is private; every pool (including this one) subscribes to
	// UThumbnailManager's dirtied event in its constructor, so broadcasting there is the public way in.
	UThumbnailManager* ThumbnailManager = UThumbnailManager::TryGet();
	if (!ThumbnailManager)
	{
		return;
	}

	for (const FPresetAssetPtr& Asset : PresetAssets)
	{
		if (Asset.IsValid())
		{
			ThumbnailManager->GetOnThumbnailDirtied().Broadcast(Asset->GetSoftObjectPath());
		}
	}
}

void SPVGrowthPresetBrowser::SetMeshPreviewEnabled(bool bEnabled)
{
	bUseMeshPreview = bEnabled;
	UpdateViewportPanes();
}

bool SPVGrowthPresetBrowser::IsMeshPreviewEnabled() const
{
	return bUseMeshPreview;
}

namespace PV::PresetBrowser
{
	/** True when the row's value inside Object differs from the class default (the Grower node's in-header defaults). */
	static bool IsRowChangedFromDefault(const UObject& Object, const FPropertyAndParent& PropertyAndParent)
	{
		// The preset class CDO's GrowthParams is a default-constructed FPVGrowerParams, i.e. exactly the
		// Grower node's in-header defaults - that is the baseline "unchanged" means here.
		const UObject* Default = Object.GetClass()->GetDefaultObject();

		// Walk the parent chain outermost-first (ParentProperties[0] is the immediate parent) to locate this
		// row's value in both the preset and the default object.
		const void* Container = &Object;
		const void* DefaultContainer = Default;
		for (int32 Index = PropertyAndParent.ParentProperties.Num() - 1; Index >= 0; --Index)
		{
			const FStructProperty* StructParent = CastField<FStructProperty>(PropertyAndParent.ParentProperties[Index]);
			if (!StructParent)
			{
				// Rows inside dynamic containers (arrays/sets/maps, e.g. ColliderSettings entries) can't be
				// aligned element-wise against the default (which is empty) - by definition they're changed.
				return true;
			}

			const int32 ParentArrayIndex = FMath::Max(PropertyAndParent.ParentArrayIndices[Index], 0);
			Container = StructParent->ContainerPtrToValuePtr<void>(Container, ParentArrayIndex);
			DefaultContainer = StructParent->ContainerPtrToValuePtr<void>(DefaultContainer, ParentArrayIndex);
		}

		// A struct row (e.g. a whole category like Phototropism) compares recursively, so it stays visible
		// when any of its members differ and its children are then filtered individually.
		const FProperty& Property = PropertyAndParent.Property;
		for (int32 Index = 0; Index < Property.ArrayDim; ++Index)
		{
			if (!Property.Identical_InContainer(Container, DefaultContainer, Index, PPF_None))
			{
				return true;
			}
		}

		return false;
	}
}

bool SPVGrowthPresetBrowser::IsParameterRowVisible(const FPropertyAndParent& PropertyAndParent) const
{
	if (!bShowChangedOnly)
	{
		return true;
	}

	// With several presets selected for comparison, a parameter changed in ANY of them stays visible.
	bool bAnyObjectResolved = false;
	for (const TWeakObjectPtr<UObject>& WeakObject : PropertyAndParent.Objects)
	{
		if (const UObject* Object = WeakObject.Get())
		{
			bAnyObjectResolved = true;
			if (PV::PresetBrowser::IsRowChangedFromDefault(*Object, PropertyAndParent))
			{
				return true;
			}
		}
	}

	return !bAnyObjectResolved;
}

#undef LOCTEXT_NAMESPACE
