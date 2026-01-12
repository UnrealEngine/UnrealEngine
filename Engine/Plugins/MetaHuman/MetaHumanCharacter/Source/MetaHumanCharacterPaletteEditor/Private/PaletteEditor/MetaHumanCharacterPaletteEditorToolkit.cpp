// Copyright Epic Games, Inc. All Rights Reserved.

#include "PaletteEditor/MetaHumanCharacterPaletteEditorToolkit.h"
#include "PaletteEditor/MetaHumanCharacterPaletteEditorViewportClient.h"
#include "PaletteEditor/SMetaHumanCharacterPaletteEditorViewport.h"
#include "PaletteEditor/MetaHumanCharacterPaletteAssetEditor.h"
#include "PaletteEditor/MetaHumanCharacterPaletteEditorCommands.h"
#include "Framework/Docking/LayoutExtender.h"
#include "MetaHumanCharacterActorInterface.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPaletteItemWrapper.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "AdvancedPreviewScene.h"
#include "AssetEditorModeManager.h"
#include "EditorViewportTabContent.h"
#include "Selection.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "ToolMenus.h"
#include "Editor/EditorEngine.h"
#include "Widgets/SCollectionSlotArrayView.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterPaletteEditor"

static const FName PartsViewTabID("PartsView");
static const FName ItemDetailsTabID("ItemDetails");
static const FName ItemInstanceParametersTabID("ItemInstanceParameters");


FMetaHumanCharacterPaletteEditorToolkit::FMetaHumanCharacterPaletteEditorToolkit(UMetaHumanCharacterPaletteAssetEditor* InOwningAssetEditor)
	: FBaseAssetToolkit{ InOwningAssetEditor }
{
	ItemWrapper = TStrongObjectPtr(NewObject<UMetaHumanCharacterPaletteItemWrapper>());
	InstanceParameterWrapper = TStrongObjectPtr(NewObject<UMetaHumanPaletteEditorCollectionInstanceParameters>());

	StandaloneDefaultLayout = FTabManager::NewLayout(TEXT("MetaHumanCharacterPaletteEditorLayout_3"))
		->AddArea
		(
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Vertical)
			->Split
			(
				FTabManager::NewSplitter()->SetOrientation(Orient_Horizontal)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.2f)
					->AddTab(PartsViewTabID, ETabState::OpenedTab)
					->SetExtensionId("PartsView")
					->SetHideTabWell(true)
				)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.5f)
					->AddTab(ViewportTabID, ETabState::OpenedTab)
					->SetExtensionId(TEXT("ViewportArea"))
					->SetHideTabWell(true)
				)
				->Split
				(
					FTabManager::NewSplitter()->SetOrientation(Orient_Vertical)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.5f)
						->AddTab(ItemDetailsTabID, ETabState::OpenedTab)
						->SetExtensionId(TEXT("ItemDetailsArea"))
					)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.5f)
						->AddTab(ItemInstanceParametersTabID, ETabState::OpenedTab)
						->SetExtensionId(TEXT("ItemInstanceParametersArea"))
					)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.5f)
						->AddTab(DetailsTabID, ETabState::OpenedTab)
						->SetExtensionId(TEXT("DetailsArea"))
					)
				)
			)
		);

	LayoutExtender = MakeShared<FLayoutExtender>();

	PreviewScene = MakeUnique<FAdvancedPreviewScene>(FPreviewScene::ConstructionValues{});
}

void FMetaHumanCharacterPaletteEditorToolkit::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	FBaseAssetToolkit::RegisterTabSpawners(InTabManager);

	InTabManager->RegisterTabSpawner(PartsViewTabID, FOnSpawnTab::CreateSP(this, &FMetaHumanCharacterPaletteEditorToolkit::SpawnTab_PartsView))
		.SetDisplayName(LOCTEXT("PartsViewTab", "Character Parts"));

	InTabManager->RegisterTabSpawner(ItemInstanceParametersTabID, FOnSpawnTab::CreateSP(this, &FMetaHumanCharacterPaletteEditorToolkit::SpawnTab_ItemInstanceParameters))
		.SetDisplayName(LOCTEXT("ItemInstanceParametersTab", "Item Instance Parameters"));

	if (GetCharacterEditor()->IsCollectionEditable())
	{
		// This tab edits build parameters of a part, so is only visible if the Character is editable
		InTabManager->RegisterTabSpawner(ItemDetailsTabID, FOnSpawnTab::CreateSP(this, &FMetaHumanCharacterPaletteEditorToolkit::SpawnTab_ItemDetails))
			.SetDisplayName(LOCTEXT("ItemDetailsTab", "Item Details"));
	}
}

void FMetaHumanCharacterPaletteEditorToolkit::UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	FBaseAssetToolkit::UnregisterTabSpawners(InTabManager);

	InTabManager->UnregisterTabSpawner(PartsViewTabID);
	if (GetCharacterEditor()->IsCollectionEditable())
	{
		InTabManager->UnregisterTabSpawner(ItemDetailsTabID);
	}
}

TSharedRef<SDockTab> FMetaHumanCharacterPaletteEditorToolkit::SpawnTab_PartsView(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("PartsViewTab", "Character Parts"))
		.ToolTipText(LOCTEXT("PartsViewTabTooltip", "Shows the parts currently imported into this Character"))
		[
			SAssignNew(PartsViewWidget, SCollectionSlotArrayView)
			.MetaHumanInstance(GetCharacterEditor()->GetMetaHumanInstance())
			.ActiveBuildQuality(this, &FMetaHumanCharacterPaletteEditorToolkit::GetActiveBuildQuality)
			.OnSelectionChanged(this, &FMetaHumanCharacterPaletteEditorToolkit::OnPartsViewSelectionChanged)
			.OnMouseButtonDoubleClick(this, &FMetaHumanCharacterPaletteEditorToolkit::OnPartsViewDoubleClick)
			.IsCollectionEditable(GetCharacterEditor()->IsCollectionEditable())
			.OnCollectionModified(this, &FMetaHumanCharacterPaletteEditorToolkit::OnCollectionModified)
		];
}

TSharedRef<SDockTab> FMetaHumanCharacterPaletteEditorToolkit::SpawnTab_ItemDetails(const FSpawnTabArgs& Args)
{
	if (!ItemDetailsView.IsValid())
	{
		ItemDetailsView = CreateDetailsView();
		ItemDetailsView->OnFinishedChangingProperties().AddSP(this, &FMetaHumanCharacterPaletteEditorToolkit::OnFinishedChangingItemProperties);
	}

	return SNew(SDockTab)
		.Label(LOCTEXT("ItemDetailsTab", "Item Details"))
		.ToolTipText(LOCTEXT("ItemDetailsTabTooltip", "The details of the currently selected item in the Character Parts view"))
		[
			ItemDetailsView.ToSharedRef()
		];
}

TSharedRef<SDockTab> FMetaHumanCharacterPaletteEditorToolkit::SpawnTab_ItemInstanceParameters(const FSpawnTabArgs& Args)
{
	if (!ItemInstanceParametersDetailsView.IsValid())
	{
		ItemInstanceParametersDetailsView = CreateDetailsView();
		ItemInstanceParametersDetailsView->OnFinishedChangingProperties().AddSP(this, &FMetaHumanCharacterPaletteEditorToolkit::OnFinishedChangingInstanceParameters);
	}

	return SNew(SDockTab)
		.Label(LOCTEXT("ItemInstanceParametersTab", "Item Instance Parameters"))
		.ToolTipText(LOCTEXT("ItemInstanceParametersTabTooltip", "The Instance Parameters for the currently selected item in the Character Parts view"))
		[
			ItemInstanceParametersDetailsView.ToSharedRef()
		];
}

void FMetaHumanCharacterPaletteEditorToolkit::OnPartsViewSelectionChanged(TSharedPtr<FMetaHumanCharacterPaletteItem> NewSelectedItem, ESelectInfo::Type SelectInfo)
{
	if (NewSelectedItem.IsValid())
	{
		ItemWrapper->Item = *NewSelectedItem;

		if (ItemDetailsView)
		{
			const bool bForceRefresh = true;
			ItemDetailsView->SetObject(ItemWrapper.Get(), bForceRefresh);
		}
	}
	else
	{
		if (ItemDetailsView)
		{
			ItemDetailsView->SetObject(nullptr);
		}
	}

	CurrentlySelectedItem = NewSelectedItem;
	CurrentlySelectedItemKey = NewSelectedItem ? NewSelectedItem->GetItemKey() : FMetaHumanPaletteItemKey();
}

void FMetaHumanCharacterPaletteEditorToolkit::OnPartsViewDoubleClick(TSharedPtr<FMetaHumanCharacterPaletteItem> Item, FName SlotName)
{
	if (SlotName == NAME_None)
	{
		return;
	}

	// If Item is null, the slot selection will be cleared
	const FMetaHumanPaletteItemKey NewItemKey = Item.IsValid() ? Item->GetItemKey() : FMetaHumanPaletteItemKey();

	GetCharacterEditor()->GetMetaHumanInstance()->SetSingleSlotSelection(SlotName, NewItemKey);
	UpdatePreviewActor();

	GetCharacterEditor()->GetMetaHumanInstance()->Modify();
}

void FMetaHumanCharacterPaletteEditorToolkit::OnFinishedChangingItemProperties(const FPropertyChangedEvent& Event)
{
	if (!CurrentlySelectedItem.IsValid()
		|| !GetCharacterEditor()->IsCollectionEditable())
	{
		return;
	}

	if (ItemWrapper->Item.GetItemKey() != CurrentlySelectedItemKey
		&& GetCharacterEditor()->GetMetaHumanCollection()->ContainsItem(ItemWrapper->Item.GetItemKey()))
	{
		// The user has modified the properties of the item such that its key conflicts with 
		// another item.
		//
		// For now we adjust the item's Variation to make it unique. In future, we may pop up a 
		// dialog to explain the problem.
		ItemWrapper->Item.Variation = GetCharacterEditor()->GetMetaHumanCollection()->GenerateUniqueVariationName(ItemWrapper->Item.GetItemKey());
		check(!GetCharacterEditor()->GetMetaHumanCollection()->ContainsItem(ItemWrapper->Item.GetItemKey()));
	}

	// Save off the key so that we can update CurrentlySelectedItemKey before calling 
	// WriteItemToCollection, in case that call triggers another function on this object.
	//
	// This ensures that CurrentlySelectedItem and CurrentlySelectedItemKey are guaranteed to be in
	// sync when any function is called.
	const FMetaHumanPaletteItemKey OldItemKey = CurrentlySelectedItemKey;

	// Copy property values from wrapper object back to actual selected item
	*CurrentlySelectedItem = ItemWrapper->Item;
	CurrentlySelectedItemKey = ItemWrapper->Item.GetItemKey();

	// Commit the change back to the MetaHuman Collection asset as well
	PartsViewWidget->WriteItemToCollection(OldItemKey, CurrentlySelectedItem.ToSharedRef());
}

void FMetaHumanCharacterPaletteEditorToolkit::OnFinishedChangingInstanceParameters(const FPropertyChangedEvent& Event)
{
	TMap<FString, int32> ArrayIndicesPerObject;
	if (!Event.GetArrayIndicesPerObject(0, ArrayIndicesPerObject))
	{
		// TODO: log
		return;
	}

	const FName PropertyName = GET_MEMBER_NAME_CHECKED(UMetaHumanPaletteEditorCollectionInstanceParameters, UMetaHumanPaletteEditorCollectionInstanceParameters_Items);
	const int32* ArrayIndexPtr = ArrayIndicesPerObject.Find(PropertyName.ToString());
	if (!ArrayIndexPtr)
	{
		// TODO: log
		return;
	}

	if (!InstanceParameterWrapper->UMetaHumanPaletteEditorCollectionInstanceParameters_Items.IsValidIndex(*ArrayIndexPtr))
	{
		// TODO: log
		return;
	}

	const FMetaHumanPaletteEditorItemInstanceParameters& EditedParameters = InstanceParameterWrapper->UMetaHumanPaletteEditorCollectionInstanceParameters_Items[*ArrayIndexPtr];
	
	// TODO: Override only the property that has changed
	GetCharacterEditor()->GetMetaHumanInstance()->OverrideInstanceParameters(EditedParameters.ItemPath, EditedParameters.InstanceParameters);
}

void FMetaHumanCharacterPaletteEditorToolkit::OnCollectionModified()
{
	if (IsAutoBuildForPreviewEnabled())
	{
		BuildForPreview();
	}

	GetCharacterEditor()->GetMetaHumanCollection()->Modify();
}

AssetEditorViewportFactoryFunction FMetaHumanCharacterPaletteEditorToolkit::GetViewportDelegate()
{
	AssetEditorViewportFactoryFunction ViewportDelegateFunction = [this](FAssetEditorViewportConstructionArgs InArgs)
	{
		return SNew(SMetaHumanCharacterPaletteEditorViewport, InArgs)
			.EditorViewportClient(ViewportClient);
	};

	return ViewportDelegateFunction;
}

TSharedPtr<FEditorViewportClient> FMetaHumanCharacterPaletteEditorToolkit::CreateEditorViewportClient() const
{
	return MakeShared<FMetaHumanCharacterPaletteViewportClient>(EditorModeManager.Get(), PreviewScene.Get());
}

void FMetaHumanCharacterPaletteEditorToolkit::RegisterToolbar()
{
	ToolkitCommands->MapAction(FMetaHumanCharacterPaletteEditorCommands::Get().AutoBuildPreview,
							FExecuteAction::CreateSP(this, &FMetaHumanCharacterPaletteEditorToolkit::ToggleAutoBuildForPreview),
							FCanExecuteAction(),
							FIsActionChecked::CreateSP(this, &FMetaHumanCharacterPaletteEditorToolkit::IsAutoBuildForPreviewEnabled));

	ToolkitCommands->MapAction(FMetaHumanCharacterPaletteEditorCommands::Get().BuildPreview,
							FExecuteAction::CreateSP(this, &FMetaHumanCharacterPaletteEditorToolkit::BuildForPreview));

	ToolkitCommands->MapAction(FMetaHumanCharacterPaletteEditorCommands::Get().BuildProduction,
							FExecuteAction::CreateSP(this, &FMetaHumanCharacterPaletteEditorToolkit::BuildForProduction));

	ToolkitCommands->MapAction(FMetaHumanCharacterPaletteEditorCommands::Get().ViewProductionAssets,
							FExecuteAction::CreateSP(this, &FMetaHumanCharacterPaletteEditorToolkit::ToggleViewProductionAssets),
							FCanExecuteAction(),
							FIsActionChecked::CreateSP(this, &FMetaHumanCharacterPaletteEditorToolkit::IsViewProductionAssetsEnabled));

	FName ParentToolbarName;
	const FName ToolbarName = GetToolMenuToolbarName(ParentToolbarName);
	UToolMenu* AssetToolbar = UToolMenus::Get()->ExtendMenu(ToolbarName);
	FToolMenuSection& Section = AssetToolbar->FindOrAddSection(TEXT("Asset"));

	Section.AddEntry(FToolMenuEntry::InitToolBarButton(FMetaHumanCharacterPaletteEditorCommands::Get().AutoBuildPreview));
	Section.AddEntry(FToolMenuEntry::InitToolBarButton(FMetaHumanCharacterPaletteEditorCommands::Get().BuildPreview));
	Section.AddEntry(FToolMenuEntry::InitToolBarButton(FMetaHumanCharacterPaletteEditorCommands::Get().BuildProduction));
	Section.AddEntry(FToolMenuEntry::InitToolBarButton(FMetaHumanCharacterPaletteEditorCommands::Get().ViewProductionAssets));
}

void FMetaHumanCharacterPaletteEditorToolkit::PostInitAssetEditor()
{
	// TODO: Currently we do this even when editing an Instance to ensure the Palette is built.
	// In future, we should only build here if the Palette is not already built.
	if (IsAutoBuildForPreviewEnabled())
	{
		BuildForPreview();
	}
	else
	{
		OnMetaHumanCharacterAssembled(EMetaHumanCharacterAssemblyResult::Succeeded);
	}

	// We need the viewport client to start out focused, or else it won't get ticked until
	// we click inside it. This makes sure streaming of assets will actually finish before
	// the user clicks on the viewport
	if (ViewportClient->Viewport)
	{
		ViewportClient->ReceivedFocus(ViewportClient->Viewport);
	}

	// TODO: hard-coded values to set the camera in a sensible initial location.
	// This should really be handled by a focus viewport to selection
	ViewportClient->SetViewLocation(FVector{ 0, 80, 143 });
	ViewportClient->SetViewRotation(FRotator{ 0, -90, 0 });
	ViewportClient->SetLookAtLocation(FVector{ 0, 0, 143 });
	ViewportClient->ViewFOV = 18.001738f; // Same FoV used in MHC

	// Enable the orbit camera by default
	ViewportClient->ToggleOrbitCamera(true);
}

void FMetaHumanCharacterPaletteEditorToolkit::ToggleAutoBuildForPreview()
{
	UMetaHumanCollection* Collection = GetCharacterEditor()->GetMetaHumanCollection();
	check(Collection);

	Collection->bAutoBuildForPreview = !Collection->bAutoBuildForPreview;
	Collection->MarkPackageDirty();
}

bool FMetaHumanCharacterPaletteEditorToolkit::IsAutoBuildForPreviewEnabled() const
{
	return GetCharacterEditor()->GetMetaHumanCollection()->bAutoBuildForPreview;
}

void FMetaHumanCharacterPaletteEditorToolkit::ToggleViewProductionAssets()
{
	bShouldDisplayProductionAssetsInPreviewViewport = !bShouldDisplayProductionAssetsInPreviewViewport;

	UpdatePreviewActor();
}

bool FMetaHumanCharacterPaletteEditorToolkit::IsViewProductionAssetsEnabled() const
{
	return bShouldDisplayProductionAssetsInPreviewViewport;
}

EMetaHumanCharacterPaletteBuildQuality FMetaHumanCharacterPaletteEditorToolkit::GetActiveBuildQuality() const
{
	return IsViewProductionAssetsEnabled() ? EMetaHumanCharacterPaletteBuildQuality::Production : EMetaHumanCharacterPaletteBuildQuality::Preview;
}

void FMetaHumanCharacterPaletteEditorToolkit::BuildForPreview()
{
	UMetaHumanCollection* Collection = GetCharacterEditor()->GetMetaHumanCollection();
	if (!Collection->GetEditorPipeline())
	{
		if (PreviewActor.IsValid())
		{
			PreviewActor->Destroy();
			PreviewActor = nullptr;
		}

		return;
	}

	Collection->Build(
		FInstancedStruct(),
		EMetaHumanCharacterPaletteBuildQuality::Preview,
		GetTargetPlatformManagerRef().GetRunningTargetPlatform(),
		UMetaHumanCollection::FOnBuildComplete::CreateLambda(
			[Toolkit = SharedThis(this)](EMetaHumanBuildStatus Status)
			{
				if (Toolkit->GetActiveBuildQuality() != EMetaHumanCharacterPaletteBuildQuality::Preview)
				{
					// This build quality is not being used for preview, so don't refresh the preview actor
					return;
				}

				if (Status == EMetaHumanBuildStatus::Succeeded)
				{
					Toolkit->UpdatePreviewActor();
				}
				else
				{
					if (Toolkit->PreviewActor.IsValid())
					{
						Toolkit->PreviewActor->Destroy();
						Toolkit->PreviewActor = nullptr;
					}
				}
			}));
}

void FMetaHumanCharacterPaletteEditorToolkit::BuildForProduction()
{
	UMetaHumanCollection* Collection = GetCharacterEditor()->GetMetaHumanCollection();
	if (!Collection->GetEditorPipeline())
	{
		return;
	}

	Collection->Build(
		FInstancedStruct(),
		EMetaHumanCharacterPaletteBuildQuality::Production,
		GetTargetPlatformManagerRef().GetRunningTargetPlatform(),
		UMetaHumanCollection::FOnBuildComplete::CreateLambda(
			[Toolkit = SharedThis(this)](EMetaHumanBuildStatus Status)
			{
				if (Toolkit->GetActiveBuildQuality() != EMetaHumanCharacterPaletteBuildQuality::Production)
				{
					// This build quality is not being used for preview, so don't refresh the preview actor
					return;
				}

				// Update the preview actor in case it's using the Production assets
				if (Status == EMetaHumanBuildStatus::Succeeded)
				{
					Toolkit->UpdatePreviewActor();
				}
				else
				{
					if (Toolkit->PreviewActor.IsValid())
					{
						Toolkit->PreviewActor->Destroy();
						Toolkit->PreviewActor = nullptr;
					}
				}
			}));
}

void FMetaHumanCharacterPaletteEditorToolkit::UpdatePreviewActor()
{
	UMetaHumanCharacterInstance* Instance = GetCharacterEditor()->GetMetaHumanInstance();

	Instance->Assemble(
		GetActiveBuildQuality(),
		FMetaHumanCharacterAssembledNative::CreateSP(this, &FMetaHumanCharacterPaletteEditorToolkit::OnMetaHumanCharacterAssembled));
}

void FMetaHumanCharacterPaletteEditorToolkit::OnMetaHumanCharacterAssembled(EMetaHumanCharacterAssemblyResult Status)
{
	if (PreviewActor.IsValid())
	{
		PreviewActor->Destroy();
		PreviewActor = nullptr;
	}

	{
		InstanceParameterWrapper->UMetaHumanPaletteEditorCollectionInstanceParameters_Items.Empty();

		if (ItemInstanceParametersDetailsView)
		{
			ItemInstanceParametersDetailsView->SetObject(nullptr);
		}
	}

	if (Status != EMetaHumanCharacterAssemblyResult::Succeeded)
	{
		return;
	}

	UMetaHumanCollection* Collection = GetCharacterEditor()->GetMetaHumanCollection();
	if (!Collection
		|| !Collection->GetPipeline()
		|| !Collection->GetPipeline()->GetActorClass()
		|| !Collection->GetPipeline()->GetActorClass()->ImplementsInterface(UMetaHumanCharacterActorInterface::StaticClass()))
	{
		return;
	}

	{
		for (const TPair<FMetaHumanPaletteItemPath, FInstancedPropertyBag>& Pair : GetCharacterEditor()->GetMetaHumanInstance()->GetAssemblyInstanceParameters())
		{
			FMetaHumanPaletteEditorItemInstanceParameters& ItemParameters = InstanceParameterWrapper->UMetaHumanPaletteEditorCollectionInstanceParameters_Items.AddDefaulted_GetRef();

			ItemParameters.ItemPath = Pair.Key;
			ItemParameters.InstanceParameters = GetCharacterEditor()->GetMetaHumanInstance()->GetCurrentInstanceParametersForItem(Pair.Key);
		}
		
		if (ItemInstanceParametersDetailsView)
		{
			const bool bForceRefresh = true;
			ItemInstanceParametersDetailsView->SetObject(InstanceParameterWrapper.Get(), bForceRefresh);
		}
	}

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	PreviewActor = TWeakObjectPtr(PreviewScene->GetWorld()->SpawnActor<AActor>(Collection->GetPipeline()->GetActorClass(), SpawnParameters));
	if (!PreviewActor.IsValid())
	{
		// Failed to spawn
		return;
	}

	check(PreviewActor->Implements<UMetaHumanCharacterActorInterface>());

	IMetaHumanCharacterActorInterface::Execute_SetCharacterInstance(PreviewActor.Get(), GetCharacterEditor()->GetMetaHumanInstance(), GetActiveBuildQuality());
}

UMetaHumanCharacterPaletteAssetEditor* FMetaHumanCharacterPaletteEditorToolkit::GetMutableCharacterEditor()
{
	return Cast<UMetaHumanCharacterPaletteAssetEditor>(OwningAssetEditor);
}

const UMetaHumanCharacterPaletteAssetEditor* FMetaHumanCharacterPaletteEditorToolkit::GetCharacterEditor() const
{
	return Cast<UMetaHumanCharacterPaletteAssetEditor>(OwningAssetEditor);
}

bool FMetaHumanCharacterPaletteEditorToolkit::IsCollectionEditable() const
{
	return GetCharacterEditor() && GetCharacterEditor()->IsCollectionEditable();
}

#undef LOCTEXT_NAMESPACE
