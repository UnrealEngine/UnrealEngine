// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorWardrobeToolView.h"

#include "Algo/Find.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ClassIconFinder.h"
#include "Engine/Texture2D.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/SToolBarButtonBlock.h"
#include "IDetailsView.h"
#include "ImageCoreUtils.h"
#include "ImageUtils.h"
#include "InteractiveToolManager.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Logging/StructuredLog.h"
#include "MetaHumanCharacterAssetObserver.h"
#include "MetaHumanCharacterEditorCommands.h"
#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCharacterEditorWardrobeSettings.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanWardrobeItem.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "PropertyEditorModule.h"
#include "Slate/DeferredCleanupSlateBrush.h"
#include "Tools/MetaHumanCharacterEditorWardrobeTools.h"
#include "UI/Widgets/SMetaHumanCharacterEditorAssetViewsPanel.h"
#include "UI/Widgets/SMetaHumanCharacterEditorToolPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "SWarningOrErrorBox.h"
#include "Tools/MetaHumanCharacterEditorToolTargetUtil.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Editor/EditorEngine.h"

extern UNREALED_API UEditorEngine* GEditor;

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorWardrobeToolView"

void SMetaHumanCharacterEditorWardrobeToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorWardrobeTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);
}

UInteractiveToolPropertySet* SMetaHumanCharacterEditorWardrobeToolView::GetToolProperties() const
{
	const UMetaHumanCharacterEditorWardrobeTool* WardrobeTool = Cast<UMetaHumanCharacterEditorWardrobeTool>(Tool);
	return IsValid(WardrobeTool) ? WardrobeTool->GetWardrobeToolProperties() : nullptr;
}

void SMetaHumanCharacterEditorWardrobeToolView::MakeToolView()
{
	if(ToolViewScrollBox.IsValid())
	{
		ToolViewScrollBox->AddSlot()
			.VAlign(VAlign_Top)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateWardrobeToolViewAssetViewsPanelSection()
				]
			];
	}

	if (ToolViewMainBox.IsValid())
	{
		ToolViewMainBox->AddSlot()
			.Padding(0.f, 4.f, 0.f, 0.f)
			.AutoHeight()
			[
				CreateWardrobeToolViewToolbarSection()
			];
	}
}

void SMetaHumanCharacterEditorWardrobeToolView::NotifyPreChange(FProperty* PropertyAboutToChange)
{
	OnPreEditChangeProperty(PropertyAboutToChange, PropertyAboutToChange->GetName());
}

void SMetaHumanCharacterEditorWardrobeToolView::NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged)
{
	const bool bIsInteractive = PropertyChangedEvent.ChangeType & EPropertyChangeType::Interactive;
	OnPostEditChangeProperty(PropertyThatChanged, bIsInteractive);
}

TSharedRef<SWidget> SMetaHumanCharacterEditorWardrobeToolView::CreateWardrobeToolViewAssetViewsPanelSection()
{
	UMetaHumanCharacterEditorWardrobeTool* WardrobeTool = Cast<UMetaHumanCharacterEditorWardrobeTool>(Tool);
	UMetaHumanCharacterEditorWardrobeToolProperties* WardrobeToolProperties = Cast<UMetaHumanCharacterEditorWardrobeToolProperties>(GetToolProperties());
	const UMetaHumanCharacter* Character = WardrobeTool ? UE::ToolTarget::GetTargetMetaHumanCharacter(WardrobeTool->GetTarget()) : nullptr;
	if (!IsValid(Character) || !WardrobeToolProperties)
	{
		return SNullWidget::NullWidget;
	}

	UMetaHumanCharacterEditorSettings* MetaHumanEditorSettings = GetMutableDefault<UMetaHumanCharacterEditorSettings>();
	if (!MetaHumanEditorSettings->OnWardrobePathsChanged.IsBoundToObject(this))
	{
		MetaHumanEditorSettings->OnWardrobePathsChanged.AddSP(this, &SMetaHumanCharacterEditorWardrobeToolView::OnWardrobePathsChanged);
	}

	const UMetaHumanCharacterPipelineSpecification* Specification = WardrobeToolProperties->Collection->GetPipeline()->GetSpecification();
	const TArray<FMetaHumanCharacterAssetsSection> Sections = GetWardrobeAssetViewsSections(Character, Specification);
	const TSharedRef<SWidget> AssetsViewSectionWidget =
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.Padding(4.f)
		.AutoHeight()
		[
			SAssignNew(AssetViewsPanel, SMetaHumanCharacterEditorAssetViewsPanel)
			.AssetViewSections(this, &SMetaHumanCharacterEditorWardrobeToolView::GetWardrobeAssetViewsSections, Character, Specification)
			.VirtualFolderClassesToFilter({ UMetaHumanWardrobeItem::StaticClass() })
			.AllowDragging(true)
			.AllowSlots(true)
			.AllowMultiSelection(true)
			.AllowSlotMultiSelection(true)
			.IsItemCompatible(this, &SMetaHumanCharacterEditorWardrobeToolView::IsItemCompatible)
			.IsItemChecked(this, &SMetaHumanCharacterEditorWardrobeToolView::IsItemChecked)
			.IsItemAvailable(this, &SMetaHumanCharacterEditorWardrobeToolView::IsItemAvailable)
			.IsItemActive(this, &SMetaHumanCharacterEditorWardrobeToolView::IsItemActive)
			.OnOverrideSlotName(this, &SMetaHumanCharacterEditorWardrobeToolView::OnOverrideSlotName)
			.OnOverrideThumbnail(this, &SMetaHumanCharacterEditorWardrobeToolView::OnOverrideItemThumbnailBrush)
			.OnProcessDroppedItem(this, &SMetaHumanCharacterEditorWardrobeToolView::OnProcessDroppedItem)
			.OnPopulateAssetViewsItems(this, &SMetaHumanCharacterEditorWardrobeToolView::OnPopulateAssetViewsItems)
			.OnItemActivated(this, &SMetaHumanCharacterEditorWardrobeToolView::OnWardrobeToolItemActivated)
		];

	return AssetsViewSectionWidget;
}

TSharedRef<SWidget> SMetaHumanCharacterEditorWardrobeToolView::CreateWardrobeToolViewToolbarSection()
{
	RegisterToolbarCommands();

	const TSharedRef<FSlimHorizontalUniformToolBarBuilder> ToolbarBuilder = MakeShareable(new FSlimHorizontalUniformToolBarBuilder(CommandList, FMultiBoxCustomization(TEXT("SlimHorizontal"))));
	ToolbarBuilder->SetStyle(&FAppStyle::Get(), "SlimPaletteToolBar");

	const FMetaHumanCharacterEditorToolCommands& Commands = FMetaHumanCharacterEditorToolCommands::Get();
	FButtonArgs PrepareAccessoryArgs;
	PrepareAccessoryArgs.CommandList = CommandList;
	PrepareAccessoryArgs.Command = Commands.PrepareAccessory;
	ToolbarBuilder->AddToolBarButton(PrepareAccessoryArgs);

	FButtonArgs UnprepareAccessoryArgs;
	UnprepareAccessoryArgs.CommandList = CommandList;
	UnprepareAccessoryArgs.Command = Commands.UnprepareAccessory;
	ToolbarBuilder->AddToolBarButton(UnprepareAccessoryArgs);

	FButtonArgs WearAccessoryArgs;
	WearAccessoryArgs.CommandList = CommandList;
	WearAccessoryArgs.Command = Commands.WearAcceessory;
	ToolbarBuilder->AddToolBarButton(WearAccessoryArgs);

	FButtonArgs RemoveAccessoryArgs;
	RemoveAccessoryArgs.CommandList = CommandList;
	RemoveAccessoryArgs.Command = Commands.RemoveAccessory;
	ToolbarBuilder->AddToolBarButton(RemoveAccessoryArgs);

	FButtonArgs AccessoryPropertiesArgs;
	AccessoryPropertiesArgs.CommandList = CommandList;
	AccessoryPropertiesArgs.Command = Commands.AccessoryProperties;
	ToolbarBuilder->AddToolBarButton(AccessoryPropertiesArgs);

	const TSharedRef<SWidget> ToolbarSectionWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("WardrobeToolbarSectionLabel", "Accessory"))
		.Padding(-4.f)
		.RoundedBorders(false)
		.Content()
		[
			SNew(SVerticalBox)

			// Toolbar buttons section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(4.f, 4.f, 4.f, 8.f)
			.AutoHeight()
			[
				ToolbarBuilder->MakeWidget()
			]
		];

	return ToolbarSectionWidget;
}

void SMetaHumanCharacterEditorWardrobeToolView::RegisterToolbarCommands()
{
	const FMetaHumanCharacterEditorToolCommands& Commands = FMetaHumanCharacterEditorToolCommands::Get();
	CommandList = MakeShareable(new FUICommandList);

	CommandList->MapAction
	(
		Commands.PrepareAccessory,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorWardrobeToolView::OnPrepareAccessory)
	);

	CommandList->MapAction
	(
		Commands.UnprepareAccessory,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorWardrobeToolView::OnUnprepareAccessory)
	);

	CommandList->MapAction
	(
		Commands.WearAcceessory,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorWardrobeToolView::OnWearAccessory)
	);

	CommandList->MapAction
	(
		Commands.RemoveAccessory,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorWardrobeToolView::OnRemoveAccessory)
	);

	CommandList->MapAction
	(
		Commands.AccessoryProperties,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorWardrobeToolView::OnOpenAccessoryProperties)
	);
}

TArray<FMetaHumanCharacterAssetsSection> SMetaHumanCharacterEditorWardrobeToolView::GetWardrobeAssetViewsSections(const UMetaHumanCharacter* InCharacter, const UMetaHumanCharacterPipelineSpecification* InSpec) const
{
	// TODO: Sort this by targeted filter, if possible.
	TArray<FMetaHumanCharacterAssetsSection> Sections;

	const UMetaHumanCharacterEditorWardrobeSettings* WardrobeSettings = GetDefault<UMetaHumanCharacterEditorWardrobeSettings>();

	// Add editor predefined paths
	for (const FMetaHumanCharacterAssetsSection& InSection : WardrobeSettings->Sections)
	{
		Sections.AddUnique(InSection);
	}

	// Add sections from the character
	for (const FMetaHumanCharacterAssetsSection& InSection : InCharacter->WardrobePaths)
	{
		Sections.AddUnique(InSection);
	}

	// Append user sections from project settings
	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();

	for (const FMetaHumanCharacterAssetsSection& InSection : Settings->WardrobePaths)
	{
		Sections.AddUnique(InSection);
	}

	// Filter valid section settings
	TArray<FName> SpecificationSlotNames;
	InSpec->Slots.GetKeys(SpecificationSlotNames);
	return Sections.FilterByPredicate([InSpec, SpecificationSlotNames](const FMetaHumanCharacterAssetsSection& Section)
		{
			if (Section.ClassesToFilter.IsEmpty())
			{
				return false;
			}

			FString LongPackageName;
			// Check if we provided the long package name
			if (!FPackageName::TryConvertLongPackageNameToFilename(
				Section.ContentDirectoryToMonitor.Path,
				LongPackageName))
			{
				return false;
			}

			if (Section.SlotName == NAME_None)
			{
				return true;
			}

			const FMetaHumanCharacterPipelineSlot* SlotSpec = InSpec->Slots.Find(Section.SlotName);
			if (!SlotSpec)
			{
				return false;
			}

			if (!SpecificationSlotNames.Contains(Section.SlotName))
			{
				return false;
			}

			// Check if filter classes are supported
			for (const TSubclassOf<UObject>& FilterClass : Section.ClassesToFilter)
			{
				if (!FilterClass || !SlotSpec->SupportsAssetType(FilterClass))
				{
					return false;
				}
			}

			return true;
		});
}

bool SMetaHumanCharacterEditorWardrobeToolView::IsItemCompatible(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item, const FMetaHumanCharacterAssetsSection& Section) const
{
	bool bIsCompatible = false;
	const UObject* AssetObject = Item.IsValid() ? Item->AssetData.GetAsset() : nullptr;
	if (!IsValid(AssetObject))
	{
		return bIsCompatible;
	}

	const UMetaHumanWardrobeItem* WardrobeItem = Cast<UMetaHumanWardrobeItem>(AssetObject);
	if (!IsValid(WardrobeItem))
	{
		return bIsCompatible;
	}

	if (Section.ClassesToFilter.Contains(WardrobeItem->StaticClass()) ||
		Section.ClassesToFilter.Contains(WardrobeItem->PrincipalAsset->GetClass()))
	{
		bIsCompatible = true;
	}

	return bIsCompatible;
}

bool SMetaHumanCharacterEditorWardrobeToolView::IsItemChecked(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item) const
{
	return false;
}

bool SMetaHumanCharacterEditorWardrobeToolView::IsItemAvailable(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item) const
{
	return true;
}

bool SMetaHumanCharacterEditorWardrobeToolView::IsItemActive(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item) const
{
	return false;
}

FName SMetaHumanCharacterEditorWardrobeToolView::OnOverrideSlotName(const FName& SlotName)
{
	const UMetaHumanCharacterEditorWardrobeSettings* WardrobeSettings = GetDefault<UMetaHumanCharacterEditorWardrobeSettings>();
	if (WardrobeSettings)
	{
		return *WardrobeSettings->SlotNameToCategoryName(SlotName).ToString();
	}

	return SlotName;
}

void SMetaHumanCharacterEditorWardrobeToolView::OnOverrideItemThumbnailBrush(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item) const
{
	if (!Item.IsValid())
	{
		return;
	}

	UMetaHumanWardrobeItem* WardrobeItem = Cast<UMetaHumanWardrobeItem>(Item->AssetData.GetAsset());
	if (!WardrobeItem)
	{
		return;
	}

	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	FAssetData AssetData;
	if (AssetRegistry.TryGetAssetByObjectPath(WardrobeItem->PrincipalAsset.ToSoftObjectPath(), AssetData) != UE::AssetRegistry::EExists::Exists)
	{
		return;
	}

	const bool bIsLoaded = AssetData.IsAssetLoaded();
	if (!bIsLoaded)
	{
		const UClass* AssetClass = FClassIconFinder::GetIconClassForAssetData(AssetData);
		const FSlateBrush* ClassThumbBrush = FClassIconFinder::FindThumbnailForClass(AssetClass);
		Item->ThumbnailImageOverride = FDeferredCleanupSlateBrush::CreateBrush(*ClassThumbBrush);
		return;
	}

	const FObjectThumbnail* AssetThumbnail = ThumbnailTools::GenerateThumbnailForObjectToSaveToDisk(AssetData.GetAsset());
	if (AssetThumbnail)
	{
		UTexture2D* Texture = UTexture2D::CreateTransient(
			AssetThumbnail->GetImageWidth(),
			AssetThumbnail->GetImageHeight(),
			FImageCoreUtils::GetPixelFormatForRawImageFormat(AssetThumbnail->GetImage().Format),
			NAME_None,
			AssetThumbnail->GetUncompressedImageData());

		if (Texture)
		{
			Texture->UpdateResource();
			Item->ThumbnailImageOverride = FDeferredCleanupSlateBrush::CreateBrush(Texture);
		}
	}
}

UObject* SMetaHumanCharacterEditorWardrobeToolView::OnProcessDroppedItem(const FAssetData& AssetData)
{
	UObject* AssetObject = AssetData.GetAsset();
	if (!AssetObject || Cast<UMetaHumanWardrobeItem>(AssetObject))
	{
		return AssetObject;
	}

	UMetaHumanCharacterEditorWardrobeToolProperties* WardrobeToolProperties = Cast<UMetaHumanCharacterEditorWardrobeToolProperties>(GetToolProperties());
	
	for (const TPair<FName, FMetaHumanCharacterPipelineSlot>& SlotIt : WardrobeToolProperties->Collection->GetPipeline()->GetSpecification()->Slots)
	{
		if (SlotIt.Value.SupportsAssetType(AssetObject->GetClass()))
		{
			const FString ObjectName = TEXT("WI_") + AssetObject->GetName();
			UMetaHumanWardrobeItem* NewWardrobeItem = NewObject<UMetaHumanWardrobeItem>(GetTransientPackage(), *ObjectName);
			NewWardrobeItem->PrincipalAsset = AssetObject;

			return NewWardrobeItem;
		}
	}

	return nullptr;
}

TArray<FMetaHumanCharacterAssetViewItem> SMetaHumanCharacterEditorWardrobeToolView::OnPopulateAssetViewsItems(const FMetaHumanCharacterAssetsSection& InSection, const FMetaHumanObserverChanges& InChanges)
{
	TArray<FMetaHumanCharacterAssetViewItem> Items;
	UMetaHumanCharacterEditorWardrobeToolProperties* WardrobeToolProperties = Cast<UMetaHumanCharacterEditorWardrobeToolProperties>(GetToolProperties());
	UMetaHumanCollection* Collection = WardrobeToolProperties ? WardrobeToolProperties->Collection : nullptr;
	if (!IsValid(Collection))
	{
		return Items;
	}

	const TArray<FMetaHumanCharacterPaletteItem>& PaletteItems = Collection->GetItems();
	const FName SlotName = InSection.SlotName;

	// Remove items from palette that were just deleted
	if (const TArray<TSoftObjectPtr<UObject>>* DeletedAssets = InChanges.Changes.Find(FMetaHumanObserverChanges::EChangeType::Removed))
	{
		for (int32 Index = 0; Index < DeletedAssets->Num(); Index++)
		{
			const TSoftObjectPtr<UObject>& Asset = DeletedAssets->operator[](Index);

			// Remove all items that reference this principal asset
			for (int32 ItemIndex = PaletteItems.Num() - 1; ItemIndex >= 0; ItemIndex--)
			{
				const FMetaHumanCharacterPaletteItem& Item = PaletteItems[ItemIndex];

				if (Item.SlotName == InSection.SlotName && 
					Item.WardrobeItem && 
					Item.WardrobeItem->PrincipalAsset == Asset)
				{
					ensure(Collection->TryRemoveItem(Item.GetItemKey()));
				}
			}
		}
	}

	const FMetaHumanCharacterPipelineSlot* Slot = Collection->GetPipeline()->GetSpecification()->Slots.Find(SlotName);
	// Slot not supported
	if (!Slot && SlotName != NAME_None)
	{
		return Items;
	}

	TArray<FAssetData> FoundAssets;
	if (SlotName == NAME_None)
	{
		FMetaHumanCharacterAssetObserver::Get().GetAssets(
			FName(InSection.ContentDirectoryToMonitor.Path),
			TSet(InSection.ClassesToFilter),
			FoundAssets);
	}
	else
	{
		FMetaHumanCharacterAssetObserver::Get().GetWardrobeAssets(
			FName(InSection.ContentDirectoryToMonitor.Path),
			TSet(InSection.ClassesToFilter),
			FoundAssets);
	}

	// Sort assets by name
	FoundAssets.Sort([](const FAssetData& AssetA, const FAssetData& AssetB)
		{
			return AssetA.AssetName.Compare(AssetB.AssetName) < 0;
		});

	for (const FAssetData& Asset : FoundAssets)
	{
		FMetaHumanPaletteItemKey PaletteItemKey;

		const FMetaHumanCharacterPaletteItem* FoundItem = PaletteItems.FindByPredicate(
			[&Asset, SlotName](const FMetaHumanCharacterPaletteItem& Item)
			{
				return 
					Item.SlotName == SlotName && 
					Item.WardrobeItem && 
					Item.WardrobeItem->IsExternal()	&& 
					FSoftObjectPath(Item.WardrobeItem) == Asset.ToSoftObjectPath();
			});

		if (FoundItem)
		{
			PaletteItemKey = FoundItem->GetItemKey();
		}

		Items.Add(FMetaHumanCharacterAssetViewItem(Asset, InSection.SlotName, PaletteItemKey, nullptr));
	}

	return Items;
}

void SMetaHumanCharacterEditorWardrobeToolView::OnWardrobeToolItemActivated(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item)
{
	if (AssetViewsPanel.IsValid())
	{
		if (ApplyWearRequest({ Item }, EWearRequest::Toggle))
		{
			AssetViewsPanel->RequestRefresh();
		}
	}
}

bool SMetaHumanCharacterEditorWardrobeToolView::ApplyWearRequest(const TArray<TSharedPtr<FMetaHumanCharacterAssetViewItem>>& Items, EWearRequest WearRequest)
{
	UMetaHumanCharacterEditorWardrobeToolProperties* WardrobeToolProperties = Cast<UMetaHumanCharacterEditorWardrobeToolProperties>(GetToolProperties());

	if (!WardrobeToolProperties)
	{
		return false;
	}

	UMetaHumanCollection* Collection = WardrobeToolProperties ? WardrobeToolProperties->Collection : nullptr;

	if (!Collection)
	{
		return false;
	}

	const UMetaHumanCharacterPipelineSpecification* Specification = WardrobeToolProperties->Collection->GetPipeline()->GetSpecification();

	if (!Specification)
	{
		return false;
	}
	
	// Items to process sorted by slot
	TMap<FName, TArray<TSharedRef<FMetaHumanCharacterAssetViewItem>>> ItemsPerSlot;

	for (const TSharedPtr<FMetaHumanCharacterAssetViewItem>& Item : Items)
	{
		const UMetaHumanWardrobeItem* WardrobeItem = Cast<UMetaHumanWardrobeItem>(Item->AssetData.GetAsset());

		// Check if we can use this slot
		if (!WardrobeItem
			|| !Collection->GetEditorPipeline()->IsWardrobeItemCompatibleWithSlot(Item->SlotName, WardrobeItem))
		{
			continue;
		}

		ItemsPerSlot.FindOrAdd(Item->SlotName).Add(Item.ToSharedRef());
	}

	if (ItemsPerSlot.IsEmpty())
	{
		return false;
	}

	auto TryPrepareItem = [this](const TSharedRef<FMetaHumanCharacterAssetViewItem>& ItemToPrepare)
	{
		if (ItemToPrepare->PaletteItemKey.IsNull())
		{
			// This item isn't in the palette yet, so add it now
			PrepareAsset(ItemToPrepare);

			if (ItemToPrepare->PaletteItemKey.IsNull())
			{
				UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "Failed to prepare item {WardrobeItem}",
					GetFullNameSafe(ItemToPrepare->AssetData.GetAsset()));
			}
		}
	};

	TNotNull<UMetaHumanCharacterInstance*> Instance = Collection->GetMutableDefaultInstance();
	bool bCollectionUpdated = false;

	for (const TPair<FName, TArray<TSharedRef<FMetaHumanCharacterAssetViewItem>>>& Kvp : ItemsPerSlot)
	{
		const FName SlotName = Kvp.Key;

		if (const FMetaHumanCharacterPipelineSlot* SlotSpec = Specification->Slots.Find(SlotName))
		{
			if (SlotSpec->bAllowsMultipleSelection)
			{
				for (const TSharedRef<FMetaHumanCharacterAssetViewItem>& Item : Kvp.Value)
				{
					const FMetaHumanPipelineSlotSelection SlotSelectionItem(SlotName, Item->PaletteItemKey);

					switch (WearRequest)
					{
						case EWearRequest::Wear:
						{
							TryPrepareItem(Item);
							if (Instance->TryAddSlotSelection(SlotSelectionItem))
							{
								bCollectionUpdated = true;
							}
							break;
						}
						case EWearRequest::Unwear:
						{
							if (Instance->TryRemoveSlotSelection(SlotSelectionItem))
							{
								bCollectionUpdated = true;
							}
							break;
						}
						case EWearRequest::Toggle:
						{
							TryPrepareItem(Item);
							if (!Instance->TryRemoveSlotSelection(SlotSelectionItem))
							{
								// If the item couldn't be removed, adding it should succeed
								if (!Instance->TryAddSlotSelection(SlotSelectionItem))
								{
									UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "Failed to add item {WardrobeItem} to slot {SlotName}",
										GetFullNameSafe(Item->AssetData.GetAsset()), SlotName.ToString());
								}
								else
								{
									bCollectionUpdated = true;
								}
							}
							else
							{
								bCollectionUpdated = true;
							}
							break;
						}
					}
				}
			}
			else
			{
				switch (WearRequest)
				{
					case EWearRequest::Wear:
					{
						// Single slot selection, so just pick the last item and skip the rest
						TSharedRef<FMetaHumanCharacterAssetViewItem> Item = Kvp.Value.Last();
						TryPrepareItem(Item);
						Instance->SetSingleSlotSelection(SlotName, Item->PaletteItemKey);
						bCollectionUpdated = true;

						break;
					}
					case EWearRequest::Unwear:
					{
						FMetaHumanPaletteItemKey CurrentSelectionItemKey;

						if (Instance->TryGetAnySlotSelection(SlotName, CurrentSelectionItemKey))
						{
							const bool bHasItem = Kvp.Value.ContainsByPredicate(
								[CurrentSelectionItemKey](const TSharedRef<FMetaHumanCharacterAssetViewItem>& Item)
								{
									return CurrentSelectionItemKey == Item->PaletteItemKey;
								});

							if (bHasItem)
							{
								Instance->SetSingleSlotSelection(SlotName, FMetaHumanPaletteItemKey());
								bCollectionUpdated = true;
								break;
							}
						}
						break;
					}
					case EWearRequest::Toggle:
					{
						// Single slot selection, so just pick the last item and skip the rest
						TSharedRef<FMetaHumanCharacterAssetViewItem> Item = Kvp.Value.Last();
						const FMetaHumanPipelineSlotSelection SlotSelectionItem(SlotName, Item->PaletteItemKey);

						if (!Instance->TryRemoveSlotSelection(SlotSelectionItem))
						{
							TryPrepareItem(Item);
							Instance->SetSingleSlotSelection(SlotName, Item->PaletteItemKey);
						}

						bCollectionUpdated = true;

						break;
					}
				}
			}
		}
	}

	if (!bCollectionUpdated)
	{
		return false;
	}

	BuildCollection();

	return true;
}

void SMetaHumanCharacterEditorWardrobeToolView::BuildCollection()
{
	UMetaHumanCharacterEditorWardrobeToolProperties* WardrobeToolProperties = Cast<UMetaHumanCharacterEditorWardrobeToolProperties>(GetToolProperties());
	UMetaHumanCollection* Collection = WardrobeToolProperties ? WardrobeToolProperties->Collection : nullptr;

	if (!Collection)
	{
		return;
	}

	FInstancedStruct BuildInput;
	if (const UMetaHumanCharacter* MetaHumanCharacter = Collection->GetTypedOuter<UMetaHumanCharacter>())
	{
		const TObjectPtr<UScriptStruct> BuildInputStruct = MetaHumanCharacter->GetInternalCollection()->GetEditorPipeline()->GetSpecification()->BuildInputStruct;
		if (BuildInputStruct
			&& BuildInputStruct->IsChildOf(FMetaHumanBuildInputBase::StaticStruct()))
		{
			// Initialize to the struct that the pipeline is expecting.
			//
			// Any properties defined in sub-structs of FMetaHumanBuildInputBase will be left as
			// their default values.
			BuildInput.InitializeAs(BuildInputStruct);

			FMetaHumanBuildInputBase& TypedBuildInput = BuildInput.GetMutable<FMetaHumanBuildInputBase>();
			TypedBuildInput.EditorPreviewCharacter = MetaHumanCharacter->GetInternalCollectionKey();
		}
	}

	Collection->Build(
		BuildInput,
		EMetaHumanCharacterPaletteBuildQuality::Preview,
		GetTargetPlatformManagerRef().GetRunningTargetPlatform(),
		UMetaHumanCollection::FOnBuildComplete(),
		Collection->GetDefaultInstance()->ToPinnedSlotSelections());

	Collection->GetMutableDefaultInstance()->Assemble();
}

void SMetaHumanCharacterEditorWardrobeToolView::PrepareAsset(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item)
{
	UMetaHumanCharacterEditorWardrobeToolProperties* WardrobeToolProperties = Cast<UMetaHumanCharacterEditorWardrobeToolProperties>(GetToolProperties());
	UMetaHumanCollection* Collection = WardrobeToolProperties ? WardrobeToolProperties->Collection : nullptr;
	if (!Collection || !Item.IsValid())
	{
		return;
	}

	const FName SlotName = Item->SlotName;

	// First check if the asset is already prepared
	const FMetaHumanCharacterPaletteItem* FoundItem = Collection->GetItems().FindByPredicate(
		[&WardrobeItemAssetData = Item->AssetData, SlotName](const FMetaHumanCharacterPaletteItem& Item)
		{
			return Item.SlotName == SlotName
				&& Item.WardrobeItem
				&& Item.WardrobeItem->IsExternal()
				&& FSoftObjectPath(Item.WardrobeItem) == WardrobeItemAssetData.ToSoftObjectPath();
		});

	if (FoundItem)
	{
		// Found an existing prepared asset
		Item->PaletteItemKey = FoundItem->GetItemKey();
		return;
	}

	UMetaHumanWardrobeItem* WardrobeItem = Cast<UMetaHumanWardrobeItem>(Item->AssetData.GetAsset());
	if (!WardrobeItem)
	{
		return;
	}

	if (!Collection->TryAddItemFromWardrobeItem(SlotName, WardrobeItem, Item->PaletteItemKey))
	{
		UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "Failed to prepare asset {WardrobeItem}", GetFullNameSafe(WardrobeItem));
	}
}

void SMetaHumanCharacterEditorWardrobeToolView::UnprepareAsset(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item)
{
	UMetaHumanCharacterEditorWardrobeToolProperties* WardrobeToolProperties = Cast<UMetaHumanCharacterEditorWardrobeToolProperties>(GetToolProperties());
	UMetaHumanCollection* Collection = WardrobeToolProperties ? WardrobeToolProperties->Collection : nullptr;
	if (!Collection || !Item.IsValid() || Item->PaletteItemKey.IsNull() )
	{
		return;
	}
	
	TNotNull<UMetaHumanCharacterInstance*> Instance = Collection->GetMutableDefaultInstance();

	FMetaHumanPaletteItemKey CurrentSelectionItemKey;

	// Don't allow asset unprepare if character is wearing that item
	if (Instance->TryGetAnySlotSelection(Item->SlotName, CurrentSelectionItemKey))
	{
		if (CurrentSelectionItemKey == Item->PaletteItemKey)
		{
			return;
		}
	}

	ensure(Collection->TryRemoveItem(Item->PaletteItemKey));

	Instance->TryRemoveSlotSelection(
		FMetaHumanPipelineSlotSelection(
			Item->SlotName,
			Item->PaletteItemKey));

	Item->PaletteItemKey.Reset();
}

void SMetaHumanCharacterEditorWardrobeToolView::OnWardrobePathsChanged()
{
	if (AssetViewsPanel.IsValid())
	{
		AssetViewsPanel->RequestRefresh();
	}
}

void SMetaHumanCharacterEditorWardrobeToolView::OnPrepareAccessory()
{
	if (!AssetViewsPanel.IsValid())
	{
		return;
	}

	bool bShouldUpdate = false;
	const TArray<TSharedPtr<FMetaHumanCharacterAssetViewItem>> SelectedItems = AssetViewsPanel->GetSelectedItems();
	for (const TSharedPtr<FMetaHumanCharacterAssetViewItem>& SelectedItem : SelectedItems)
	{
		if (SelectedItem.IsValid() && SelectedItem->PaletteItemKey.IsNull())
		{
			PrepareAsset(SelectedItem);
			bShouldUpdate |= !SelectedItem->PaletteItemKey.IsNull();
		}
	}

	if (bShouldUpdate)
	{
		BuildCollection();

		AssetViewsPanel->RequestRefresh();
	}
}

void SMetaHumanCharacterEditorWardrobeToolView::OnUnprepareAccessory()
{
	if (!AssetViewsPanel.IsValid())
	{
		return;
	}

	bool bShouldUpdate = false;
	const TArray<TSharedPtr<FMetaHumanCharacterAssetViewItem>> SelectedItems = AssetViewsPanel->GetSelectedItems();
	for (const TSharedPtr<FMetaHumanCharacterAssetViewItem>& SelectedItem : SelectedItems)
	{
		if (SelectedItem.IsValid() && !SelectedItem->PaletteItemKey.IsNull())
		{
			UnprepareAsset(SelectedItem);
			bShouldUpdate |= SelectedItem->PaletteItemKey.IsNull();
		}
	}

	if (bShouldUpdate)
	{
		BuildCollection();
		
		AssetViewsPanel->RequestRefresh();
	}
}

void SMetaHumanCharacterEditorWardrobeToolView::OnWearAccessory()
{
	if (AssetViewsPanel.IsValid())
	{
		if (ApplyWearRequest(AssetViewsPanel->GetSelectedItems(), EWearRequest::Wear))
		{
			AssetViewsPanel->RequestRefresh();
		}
	}
}

void SMetaHumanCharacterEditorWardrobeToolView::OnRemoveAccessory()
{
	if (AssetViewsPanel.IsValid())
	{
		if (ApplyWearRequest(AssetViewsPanel->GetSelectedItems(), EWearRequest::Unwear))
		{
			AssetViewsPanel->RequestRefresh();
		}
	}
}

void SMetaHumanCharacterEditorWardrobeToolView::OnOpenAccessoryProperties()
{
	if (!AssetViewsPanel.IsValid())
	{
		return;
	}

	TArray<UObject*> Assets;

	Algo::Transform(
		AssetViewsPanel->GetSelectedItems(),
		Assets,
		[](const TSharedPtr<FMetaHumanCharacterAssetViewItem>& Item)
		{
			return Item->AssetData.GetAsset();
		});

	GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAssets(Assets);
}

#undef LOCTEXT_NAMESPACE
