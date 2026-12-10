// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseAssetPropertyEntryBox.h"

#include "Assets/AssetTypes.h"
#include "AssetThumbnail.h"
#include "AssetToolsModule.h"
#include "Editor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "FileHelpers.h"
#include "IAssetTypeActions.h"
#include "PropertyCustomizationHelpers.h"
#include "SAssetDropTarget.h"
#include "ScopedTransaction.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/UObjectGlobals.h"
#include "VerseVM/VVMNames.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "VerseAssetPropertyEntryBox"

void SVerseAssetPropertyEntryBox::Construct(const FArguments& InArgs)
{
	OnAssetChanged = InArgs._OnAssetChanged;
	AllowedClass = InArgs._AllowedClass;
	UEAssetClass = AllowedClass.Get()->GetDefaultObject<verse::asset>()->GetAssetClass();

	if (InArgs._PropertyHandle.IsValid() && InArgs._PropertyHandle->IsValidHandle())
	{
		PropertyHandle = InArgs._PropertyHandle;

		// if being used with an object property, check the allowed class is valid for the property
		FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(PropertyHandle->GetProperty());
		if (ObjectProperty != NULL)
		{
			checkSlow(InArgs._AllowedClass->IsChildOf(ObjectProperty->PropertyClass));
		}
	}

	TSharedPtr<SHorizontalBox> ValueContentBox = nullptr;
	ChildSlot
		[
			SNew(SAssetDropTarget)
				.OnAreAssetsAcceptableForDropWithReason(this, &SVerseAssetPropertyEntryBox::OnAssetDraggedOver)
				.OnAssetsDropped(this, &SVerseAssetPropertyEntryBox::OnAssetDropped)
				[
					SAssignNew(ValueContentBox, SHorizontalBox)
				]
		];

	TAttribute<FText> TooltipAttribute(this, &SVerseAssetPropertyEntryBox::OnGetToolTip);

	AssetComboButton = SNew(SComboButton)
		.ToolTipText(TooltipAttribute)
		.OnGetMenuContent(this, &SVerseAssetPropertyEntryBox::OnGetMenuContent)
		.ButtonContent()
		[
			SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1)
				.VAlign(VAlign_Center)
				[
					// Show the name of the asset
					SNew(STextBlock)
						.Font(FAppStyle::GetFontStyle(TEXT("NormalFont")))
						.Text(this, &SVerseAssetPropertyEntryBox::OnGetAssetName)
				]
		];

	FAssetData AssetData = GetAssetData();

	AssetThumbnail = MakeShareable(new FAssetThumbnail(AssetData, InArgs._ThumbnailSize.X, InArgs._ThumbnailSize.Y, InArgs._ThumbnailPool));

	FAssetThumbnailConfig AssetThumbnailConfig;
	TSharedPtr<IAssetTypeActions> AssetTypeActions;
	if (UEAssetClass != nullptr)
	{
		FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools"));
		AssetTypeActions = AssetToolsModule.Get().GetAssetTypeActionsForClass(UEAssetClass).Pin();

		if (AssetTypeActions.IsValid())
		{
			AssetThumbnailConfig.AssetTypeColorOverride = AssetTypeActions->GetTypeColor();
		}
	}

	ValueContentBox->AddSlot()
		.Padding(0, 3, 5, 0)
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SBorder)
				.Visibility(EVisibility::SelfHitTestInvisible)
				.Padding(FMargin(0, 0, 4, 4))
				.BorderImage(FAppStyle::Get().GetBrush("PropertyEditor.AssetTileItem.DropShadow"))
				[
					SNew(SOverlay)
						+ SOverlay::Slot()
						.Padding(1)
						[
							SAssignNew(ThumbnailBorder, SBorder)
								.Padding(0)
								.BorderImage(FStyleDefaults::GetNoBrush())
								.OnMouseDoubleClick(this, &SVerseAssetPropertyEntryBox::OnAssetThumbnailDoubleClick)
								[
									SNew(SBox)
										.ToolTipText(TooltipAttribute)
										.WidthOverride(InArgs._ThumbnailSize.X)
										.HeightOverride(InArgs._ThumbnailSize.Y)
										[
											AssetThumbnail->MakeThumbnailWidget(AssetThumbnailConfig)
										]
								]
						]
						+ SOverlay::Slot()
						[
							SNew(SImage)
								.Image(this, &SVerseAssetPropertyEntryBox::GetThumbnailBorder)
								.Visibility(EVisibility::SelfHitTestInvisible)
						]
				]
		];

	ValueContentBox->AddSlot()
		.Padding(0)
		.VAlign(VAlign_Center)
		[
			SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.VAlign(VAlign_Center)
				.AutoHeight()
				[
					AssetComboButton.ToSharedRef()
				]
				+ SVerticalBox::Slot()
				.VAlign(VAlign_Center)
				.AutoHeight()
		];

	FCoreUObjectDelegates::OnObjectsReplaced.AddSP(this, &SVerseAssetPropertyEntryBox::HandleObjectsReplaced);
	FCoreUObjectDelegates::OnObjectsReinstanced.AddSP(this, &SVerseAssetPropertyEntryBox::HandleObjectsReplaced);
	bHandleObjectsReplacedRegistered = true;
}

SVerseAssetPropertyEntryBox::~SVerseAssetPropertyEntryBox()
{
	if (bHandleObjectsReplacedRegistered)
	{
		FCoreUObjectDelegates::OnObjectsReplaced.RemoveAll(this);
		FCoreUObjectDelegates::OnObjectsReinstanced.RemoveAll(this);
	}
}

void SVerseAssetPropertyEntryBox::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	if (AssetThumbnail.IsValid() && !UE::IsSavingPackage() && !IsGarbageCollecting())
	{
		// Ensure the thumbnail is up to date
		FAssetData AssetData = GetAssetData();

		// If the thumbnail is not the same as the object value set the thumbnail to the new value
		if (!(AssetThumbnail->GetAssetData() == AssetData))
		{
			AssetThumbnail->SetAsset(AssetData);
		}
	}
}

TSharedRef<SWidget> SVerseAssetPropertyEntryBox::OnGetMenuContent()
{
	// Build a map of verse assets and the UE asset they point to
	VerseToUE.Reset();
	UEToVerse.Reset();

	const UClass* FilterClass = AllowedClass.Get();
	TArray<UObject*> Objects;
	GetObjectsOfClass(FilterClass, Objects, true);

	for (UObject* Object : Objects)
	{
		if (verse::asset* VerseAsset = Cast<verse::asset>(Object))
		{
			// The best would be to not call Get, which will load the asset
			// Check with the UE Editor framework team if there is a way to make the asset be discovered without loading it
			// Ideally we would work only with the softobjectptr
			if (UObject* UEAsset = VerseAsset->Get())
			{
				FAssetData UEAssetData(UEAsset);

				VerseToUE.Add(VerseAsset, UEAsset);
				UEToVerse.Add(UEAssetData, VerseAsset);
			}
		}
	}

	FAssetData CurrentAssetData = GetAssetData();
	TArray<const UClass*> AllowedClasses;

	AllowedClasses.Add(UEAssetClass);

	// Invoke the asset picker
	return PropertyCustomizationHelpers::MakeAssetPickerWithMenu(CurrentAssetData,
		false,
		AllowedClasses,
		PropertyCustomizationHelpers::GetNewAssetFactoriesForClasses(AllowedClasses),
		FOnShouldFilterAsset::CreateSP(this, &SVerseAssetPropertyEntryBox::ShouldFilterAsset),
		FOnAssetSelected::CreateSP(this, &SVerseAssetPropertyEntryBox::OnAssetSelected),
		FSimpleDelegate());
}

FAssetData SVerseAssetPropertyEntryBox::GetAssetData() const
{
	FAssetData Ret;

	if (verse::asset* SelectedAsset = GetSelectedAsset())
	{
		if (UObject* UEAsset = SelectedAsset->Get())
		{
			Ret = FAssetData(UEAsset);
		}
	}

	return Ret;
}

verse::asset* SVerseAssetPropertyEntryBox::GetSelectedAsset() const
{
	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	for (int32 Index = 0; Index < RawData.Num(); Index++)
	{
		if (UObject** VerseAssetRawData = static_cast<UObject**>(RawData[Index]))
		{
			if (UObject* VerseAsset = *VerseAssetRawData)
			{
				return Cast<verse::asset>(VerseAsset);
			}
		}
	}

	return nullptr;
}

const FSlateBrush* SVerseAssetPropertyEntryBox::GetThumbnailBorder() const
{
	static const FName HoveredBorderName("PropertyEditor.AssetThumbnailBorderHovered");
	static const FName RegularBorderName("PropertyEditor.AssetThumbnailBorder");

	return ThumbnailBorder->IsHovered() ? FAppStyle::Get().GetBrush(HoveredBorderName) : FAppStyle::Get().GetBrush(RegularBorderName);
}

FText SVerseAssetPropertyEntryBox::OnGetAssetName() const
{
	// If would be better here if we could have the fully qualified Verse path
	if ( UObject* SelectedObject = GetSelectedAsset())
	{
		FString VerseName = Verse::Names::UEPropToVerseName(SelectedObject->GetFName());
		return FText::AsCultureInvariant(VerseName);
	}

	return LOCTEXT("None", "None");
}

void SVerseAssetPropertyEntryBox::OnSetAsset(const verse::asset* Asset)
{
	const FScopedTransaction Transaction(LOCTEXT("SetAssetTransaction", "Edit Asset"));

	if (PropertyHandle.IsValid() && PropertyHandle->IsValidHandle())
	{
		PropertyHandle->SetValueFromFormattedString(Asset->GetPathName());
	}

	OnAssetChanged.ExecuteIfBound(Asset);
}

bool SVerseAssetPropertyEntryBox::IsEnabled() const
{
	bool IsEnabled = true;
	if (PropertyHandle.IsValid())
	{
		IsEnabled &= PropertyHandle->IsEditable();
	}

	return IsEnabled;
}

bool SVerseAssetPropertyEntryBox::ShouldFilterAsset(const FAssetData& AssetData) const
{
	// If it's not one of the verse assets we skip it
	return UEToVerse.Contains(AssetData) == false;
}

FText SVerseAssetPropertyEntryBox::OnGetToolTip() const
{
	FAssetData AssetData = GetAssetData();
	FText ToolTipText = FText::GetEmpty();

	if (UObject* Object = AssetData.GetAsset())
	{
		ToolTipText = FText::AsCultureInvariant(AssetData.GetAsset()->GetPathName());
	}

	return ToolTipText;
}

void SVerseAssetPropertyEntryBox::OnAssetSelected(const FAssetData& AssetData)
{
	// Set the verse version of the asset
	if (const verse::asset** Found = UEToVerse.Find(AssetData))
	{
		OnSetAsset(*Found);
	}
}

bool SVerseAssetPropertyEntryBox::OnAssetDraggedOver(TArrayView<FAssetData> InAssets, FText& OutReason) const
{
	UObject* AssetObject = InAssets[0].GetAsset();
	if (AssetObject != nullptr && AssetObject->IsA(UEAssetClass))
	{
		FAssetData AssetData(InAssets[0]);
		// Check against custom asset filter
		return !ShouldFilterAsset(AssetData);
	}

	return false;
}

void SVerseAssetPropertyEntryBox::OnAssetDropped(const FDragDropEvent&, TArrayView<FAssetData> InAssets)
{
	OnAssetSelected(InAssets[0]);
}

FReply SVerseAssetPropertyEntryBox::OnAssetThumbnailDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	OnOpenAssetEditor();
	return FReply::Handled();
}

void SVerseAssetPropertyEntryBox::OnOpenAssetEditor()
{
	FAssetData AssetData = GetAssetData();

	UObject* ObjectToEdit = AssetData.GetAsset();
	if (ObjectToEdit)
	{
		if (UWorld* World = Cast<UWorld>(ObjectToEdit))
		{
			constexpr bool bPromptUserToSave = true;
			constexpr bool bSaveMapPackages = true;
			constexpr bool bSaveContentPackages = true;
			if (!FEditorFileUtils::SaveDirtyPackages(bPromptUserToSave, bSaveMapPackages, bSaveContentPackages))
			{
				return;
			}
		}

		UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();

		if (AssetEditorSubsystem)
		{
			FText ErrorMsg;
			if (AssetEditorSubsystem->CanOpenEditorForAsset(ObjectToEdit, EAssetTypeActivationOpenedMethod::Edit, &ErrorMsg))
			{
				AssetEditorSubsystem->OpenEditorForAsset(ObjectToEdit); // Default opens in Edit Mode
			}
			else if (AssetEditorSubsystem->CanOpenEditorForAsset(ObjectToEdit, EAssetTypeActivationOpenedMethod::View, &ErrorMsg))
			{
				AssetEditorSubsystem->OpenEditorForAsset(ObjectToEdit, EToolkitMode::Standalone /* default */, TSharedPtr<IToolkitHost>() /* default */, true /* default */, EAssetTypeActivationOpenedMethod::View);
			}
		}
	}
}

void SVerseAssetPropertyEntryBox::HandleObjectsReplaced(const TMap<UObject*, UObject*>& OldToNewInstanceMap)
{
	// Support reinstancing
	if (OldToNewInstanceMap.Contains(AllowedClass.Get()))
	{
		AllowedClass = OldToNewInstanceMap.FindRef(AllowedClass.Get());
	}

	TArray<const verse::asset*> ToDeleteAsset;

	for (TTuple<const verse::asset*, const UObject*>& KV : VerseToUE)
	{
		if (UObject* const* Found = OldToNewInstanceMap.Find(KV.Key))
		{
			if (*Found)
			{
				KV.Key = Cast<verse::asset>(*Found);
			}
			else
			{
				ToDeleteAsset.Add(KV.Key);
			}
		}
	}

	for (const verse::asset* DeleteKey : ToDeleteAsset)
	{
		VerseToUE.Remove(DeleteKey);
	}

	TArray<FAssetData> ToDeleteAssetData;

	for (TTuple<FAssetData, const verse::asset*>& KV : UEToVerse)
	{
		if (UObject* const* Found = OldToNewInstanceMap.Find(KV.Value))
		{
			if (*Found)
			{
				KV.Value = Cast<verse::asset>(*Found);
			}
			else
			{
				ToDeleteAssetData.Add(KV.Key);
			}
		}
	}

	for (const FAssetData& DeleteKey : ToDeleteAssetData)
	{
		UEToVerse.Remove(DeleteKey);
	}
}

#undef LOCTEXT_NAMESPACE