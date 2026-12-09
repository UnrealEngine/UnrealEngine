// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/Wardrobe/Widgets/SCharacterWardrobeDetailsView.h"

#include "Algo/Find.h"

#include "Tools/Wardrobe/CharacterWardrobeItemState.h"
#include "Wardrobe/CharacterWardrobeTool.h"
#include "Tools/Wardrobe/Customizations/CharacterWardrobeItemStateDetails.h"

// MetaHumanCharacterPalette
#include "MetaHumanPaletteItemKey.h"
#include "MetaHumanPaletteItemPath.h"
#include "MetaHumanWardrobeItem.h"

// CoreUObject
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

// StructUtils
#include "StructUtils/PropertyBag.h"

// PropertyEditor
#include "IDetailsView.h"
#include "PropertyEditorModule.h"

// UnrealEd
#include "ScopedTransaction.h"

// Slate
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCharacterWardrobeDetailsView"

SCharacterWardrobeDetailsView::SCharacterWardrobeDetailsView() = default;

SCharacterWardrobeDetailsView::~SCharacterWardrobeDetailsView()
{
	if (UCharacterWardrobeTool* WardrobeTool = WardrobeToolWeak.Get())
	{
		WardrobeTool->OnChanged.Remove(OnChangedHandle);
	}

	FCoreUObjectDelegates::OnPreObjectPropertyChanged.RemoveAll(this);
	FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
}

void SCharacterWardrobeDetailsView::Construct(const FArguments& InArgs, UCharacterWardrobeTool* InWardrobeTool)
{
	WardrobeToolWeak = InWardrobeTool;

	ChildSlot
	[
		SNew(SScrollBox)

		+ SScrollBox::Slot()
		[
			SAssignNew(PanelsBox, SVerticalBox)
		]
	];

	if (UCharacterWardrobeTool* WardrobeTool = WardrobeToolWeak.Get())
	{
		OnChangedHandle = WardrobeTool->OnChanged.AddSP(this, &SCharacterWardrobeDetailsView::RequestRefresh);
	}

	// Mid-drag edits are only reported through this delegate, so it drives the write-back rather than each
	// view's OnFinishedChangingProperties (which fires on mouse release alone).
	FCoreUObjectDelegates::OnPreObjectPropertyChanged.AddSP(this, &SCharacterWardrobeDetailsView::OnPreObjectPropertyChanged);
	FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &SCharacterWardrobeDetailsView::OnObjectPropertyChanged);

	RebuildPanels();
}

void SCharacterWardrobeDetailsView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (bRefreshRequested)
	{
		bRefreshRequested = false;
		RebuildPanels();
	}
}

void SCharacterWardrobeDetailsView::RequestRefresh(FConstStructView Payload)
{
	// Ignore the OnChanged broadcast caused by our own write-back: the edited value is already displayed and
	// refreshing here would destroy the widget the user is still using. An open transaction means an interaction
	// is still in progress, which covers the same hazard beyond the single write - a colour pick keeps one open
	// across ticks, and rebuilding the panel under it destroys the widget holding mouse capture.
	if (bIsApplyingEdit || ParameterEditTransaction.IsValid())
	{
		return;
	}

	bRefreshRequested = true;
}

void SCharacterWardrobeDetailsView::RebuildPanels()
{
	if (!PanelsBox.IsValid())
	{
		return;
	}

	UCharacterWardrobeTool* WardrobeTool = WardrobeToolWeak.Get();
	if (!WardrobeTool)
	{
		PanelsBox->ClearChildren();
		DetailViews.Reset();
		EditedParameterNames.Reset();
		BoundParameterLayouts.Reset();
		return;
	}

	// Refresh the item states from the currently worn items before binding views to them.
	WardrobeTool->UpdateItemStates();

	// The tool reuses its state objects for items that stay worn, so the existing panels remain bound to the
	// right objects and pick up new values on their own. Only a changed parameter layout needs a relayout,
	// and only a changed item set needs new panels - both are avoided while merely editing a value.
	if (WardrobeTool->ItemStates.Num() == DetailViews.Num())
	{
		bool bItemSetMatches = true;

		for (int32 Index = 0; Index < DetailViews.Num(); ++Index)
		{
			const UCharacterWardrobeItemState* ItemState = WardrobeTool->ItemStates[Index];
			const TArray<TWeakObjectPtr<UObject>>& BoundObjects = DetailViews[Index]->GetSelectedObjects();
			if (!ItemState || BoundObjects.Num() != 1 || BoundObjects[0].Get() != ItemState)
			{
				bItemSetMatches = false;
				break;
			}
		}

		if (bItemSetMatches)
		{
			for (int32 Index = 0; Index < DetailViews.Num(); ++Index)
			{
				const UPropertyBag* ParameterLayout = WardrobeTool->ItemStates[Index]->InstanceParameters.GetPropertyBagStruct();
				if (BoundParameterLayouts[Index].Get() != ParameterLayout)
				{
					BoundParameterLayouts[Index] = ParameterLayout;
					EditedParameterNames.Remove(WardrobeTool->ItemStates[Index].Get());
					DetailViews[Index]->ForceRefresh();
				}
			}

			return;
		}
	}

	// The worn item set changed (equip / unequip / undo): rebuild the panel hierarchy.
	PanelsBox->ClearChildren();
	DetailViews.Reset();
	EditedParameterNames.Reset();
	BoundParameterLayouts.Reset();

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	for (const TObjectPtr<UCharacterWardrobeItemState>& ItemStatePtr : WardrobeTool->ItemStates)
	{
		UCharacterWardrobeItemState* ItemState = ItemStatePtr;
		if (!ItemState)
		{
			continue;
		}

		FText AssetName;
		if (const UMetaHumanWardrobeItem* WardrobeItem = ItemState->WardrobeItem.Get())
		{
			AssetName = WardrobeItem->ThumbnailName.IsEmpty()
				? FText::FromString(WardrobeItem->PrincipalAsset.GetAssetName())
				: WardrobeItem->ThumbnailName;
		}

		const FText PanelLabel = FText::Format(LOCTEXT("ItemPanelLabel", "{0} ({1})"), AssetName, FText::FromName(ItemState->SlotName));

		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.bUpdatesFromSelection = false;
		DetailsViewArgs.bLockable = false;
		DetailsViewArgs.bAllowSearch = false;
		DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

		const TSharedRef<IDetailsView> DetailView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);

		// Registered before the object is set so the first layout already routes each parameter row's reset at the
		// item's assembly defaults. Without it the rows resolve their default from the class default object, whose
		// bag is empty, so nothing ever matches and a reset writes a zero-initialised value.
		DetailView->RegisterInstancedCustomPropertyLayout(
			UCharacterWardrobeItemState::StaticClass(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FCharacterWardrobeItemStateDetails::MakeInstance));

		DetailView->SetObject(ItemState);

		DetailViews.Add(DetailView);
		BoundParameterLayouts.Add(ItemState->InstanceParameters.GetPropertyBagStruct());

		PanelsBox->AddSlot()
			.AutoHeight()
			.Padding(2.f, 4.f)
			[
				SNew(SExpandableArea)
				.InitiallyCollapsed(false)
				.HeaderContent()
				[
					SNew(STextBlock)
					.Text(PanelLabel)
					.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.BoldFont"))
				]
				.BodyContent()
				[
					SNew(SBox)
					.Padding(6.f, 10.f)
					[
						DetailView
					]
				]
			];
	}
}

void SCharacterWardrobeDetailsView::OnPreObjectPropertyChanged(UObject* Object, const FEditPropertyChain& PropertyChain)
{
	const UCharacterWardrobeTool* WardrobeTool = WardrobeToolWeak.Get();
	UCharacterWardrobeItemState* ItemState = Cast<UCharacterWardrobeItemState>(Object);
	const bool bIsDisplayedItem = WardrobeTool && ItemState && WardrobeTool->ItemStates.Contains(ItemState);
	if (!bIsDisplayedItem)
	{
		return;
	}

	EditedParameterNames.Remove(ItemState);
	const UPropertyBag* BagStruct = ItemState->InstanceParameters.GetPropertyBagStruct();
	if (!BagStruct)
	{
		return;
	}

	for (const FProperty* Property : PropertyChain)
	{
		const FPropertyBagPropertyDesc* Desc = ItemState->InstanceParameters.FindPropertyDescByName(Property->GetFName());
		const bool bIsBagEntry = Desc && Desc->CachedProperty == Property;
		if (bIsBagEntry)
		{
			EditedParameterNames.Add(ItemState, Desc->Name);
			break;
		}
	}
}

void SCharacterWardrobeDetailsView::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent)
{
	// This delegate reports every property change in the editor, so ignore anything that isn't one of the
	// item states this view is currently showing.
	UCharacterWardrobeTool* WardrobeTool = WardrobeToolWeak.Get();
	UCharacterWardrobeItemState* ItemState = Cast<UCharacterWardrobeItemState>(Object);
	const bool bIsDisplayedItem = WardrobeTool && ItemState && WardrobeTool->ItemStates.Contains(ItemState);
	if (!bIsDisplayedItem)
	{
		EditedParameterNames.Remove(Object);
		return;
	}

	const FMetaHumanPaletteItemKey Key = ResolveItemKey(*ItemState);
	if (Key.IsNull())
	{
		EditedParameterNames.Remove(ItemState);
		return;
	}

	FInstancedPropertyBag ChangedParameter;
	FName ChangedParameterName;
	const bool bHasChangedParameter = BuildChangedParameterBag(*ItemState, PropertyChangedEvent, ChangedParameter, ChangedParameterName);
	if (!bHasChangedParameter)
	{
		EditedParameterNames.Remove(ItemState);
		return;
	}

	// Open one transaction for the whole interaction (held across a drag) so it collapses to a single undo
	// step. The tool intentionally opens none of its own.
	if (!ParameterEditTransaction.IsValid())
	{
		ParameterEditTransaction = MakeUnique<FScopedTransaction>(LOCTEXT("SetWardrobeParameter", "Set Wardrobe Parameter"));
	}

	// The guard stops the write-back's OnChanged from refreshing this view out from under the widget in use.
	bIsApplyingEdit = true;

	const bool bIsInteractive = (PropertyChangedEvent.ChangeType & EPropertyChangeType::Interactive) != 0;
	if (bIsInteractive)
	{
		// Mid-drag: preview into the assembled Collection for an immediate update. Parameters that would need
		// a reassembly can't be previewed (applying one discards the assembly), so they wait for the commit.
		if (WardrobeTool->IsInstanceParameterLivePreviewable(Key, ChangedParameterName))
		{
			WardrobeTool->PreviewInstanceParameters(Key, ChangedParameter);
		}
	}
	else
	{
		WardrobeTool->SetInstanceParameters(Key, ChangedParameter);
	}

	bIsApplyingEdit = false;

	// The final change ends the interaction, closing the undo step.
	if (!bIsInteractive)
	{
		ParameterEditTransaction.Reset();
		EditedParameterNames.Remove(ItemState);
	}
}

bool SCharacterWardrobeDetailsView::BuildChangedParameterBag(const UCharacterWardrobeItemState& ItemState, const FPropertyChangedEvent& PropertyChangedEvent, FInstancedPropertyBag& OutParameterBag, FName& OutParameterName) const
{
	const UPropertyBag* BagStruct = ItemState.InstanceParameters.GetPropertyBagStruct();
	if (!BagStruct || !PropertyChangedEvent.Property)
	{
		return false;
	}

	// Leaf struct types are shared by multiple parameters. Only the pre-edit chain identifies which
	// bag entry owns a nested texture/selection edit; matching the leaf's owner type is ambiguous.
	const FName* EditedParameterName = EditedParameterNames.Find(&ItemState);
	const FPropertyBagPropertyDesc* BagEntryDesc = EditedParameterName
		? ItemState.InstanceParameters.FindPropertyDescByName(*EditedParameterName)
		: nullptr;
	if (!BagEntryDesc)
	{
		const FProperty* LeafProperty = PropertyChangedEvent.Property;
		BagEntryDesc = Algo::FindBy(BagStruct->GetPropertyDescs(), LeafProperty, &FPropertyBagPropertyDesc::CachedProperty);
	}

	if (!BagEntryDesc || !BagEntryDesc->CachedProperty)
	{
		return false;
	}

	if (OutParameterBag.AddProperty(BagEntryDesc->Name, BagEntryDesc->CachedProperty) != EPropertyBagAlterationResult::Success)
	{
		return false;
	}

	if (OutParameterBag.SetValue(BagEntryDesc->Name, BagEntryDesc->CachedProperty, ItemState.InstanceParameters.GetValue().GetMemory()) != EPropertyBagResult::Success)
	{
		return false;
	}

	OutParameterName = BagEntryDesc->Name;
	return true;
}

FMetaHumanPaletteItemKey SCharacterWardrobeDetailsView::ResolveItemKey(const UCharacterWardrobeItemState& ItemState) const
{
	const int32 NumEntries = ItemState.ItemPath.GetNumPathEntries();
	return NumEntries > 0 ? ItemState.ItemPath.GetPathEntry(NumEntries - 1) : FMetaHumanPaletteItemKey();
}

#undef LOCTEXT_NAMESPACE
