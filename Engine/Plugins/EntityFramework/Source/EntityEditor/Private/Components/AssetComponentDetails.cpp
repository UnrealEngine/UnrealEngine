// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/AssetComponentDetails.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetThumbnail.h"
#include "CardLayoutCvar.h"
#include "Component.h"
#include "Components/AssetComponentHelpers.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "Entity.h"
#include "IPropertyUtilities.h"
#include "PropertyHandle.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "Selection.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<IDetailCustomization> FAssetComponentDetails::MakeInstance()
{
	return MakeShared<FAssetComponentDetails>();
}

using FReplaceAssetComponentFunction = FReply(*)(TWeakObjectPtr<verse::component> TargetComponentWeak, TWeakObjectPtr<UClass> TargetClassWeak, TWeakPtr<IPropertyUtilities> PropertyUtilitiesWeak);

class SAssetComponentPreviewRow;

template <>
struct TWidgetTypeTraits<SAssetComponentPreviewRow>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

class SAssetComponentPreviewRow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAssetComponentPreviewRow) {}
		SLATE_ARGUMENT(TArray<TWeakObjectPtr<UObject>>, ObjectsBeingCustomized)
		SLATE_ARGUMENT(TSharedPtr<IPropertyUtilities>, PropertyUtilities)
		SLATE_ARGUMENT(FReplaceAssetComponentFunction, ReplaceComponentFunction)
		SLATE_ARGUMENT(TSharedPtr<FAssetThumbnailPool>, ThumbnailPool)
		SLATE_ARGUMENT(FTopLevelAssetPath, TopLevelAssetPath)
		SLATE_ARGUMENT(TWeakObjectPtr<UObject>, AssetObject)
		SLATE_ARGUMENT(TObjectPtr<UClass>, AssetComponentBaseClass)
		SLATE_ARGUMENT(TObjectPtr<UClass>, AssetComponentClass)
		SLATE_ARGUMENT(TObjectPtr<UClass>, AssetClass)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:

	const UClass* GetAssetComponentBaseClass() const { return AssetComponentBaseClass; }
	const UClass* GetAssetComponentClass() const { return AssetComponentClass; }
	const FSlateBrush* GetThumbnailBorderBrush() const;

	FReply OnAssetThumbnailDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) const;
	void OnRequestBrowseToAsset() const;
	void OnRequestOpenAsset() const;
	void OnRequestUseSelectedAsset();

	void ReplaceComponentWithNewAssetClass(const UClass* NewAssetClass);

	TArray<TWeakObjectPtr<verse::component>> ComponentsBeingCustomized;
	TWeakPtr<IPropertyUtilities> PropertyUtilities;
	FReplaceAssetComponentFunction ReplaceComponentFunction = nullptr;
	TSharedPtr<FAssetThumbnail>	AssetThumbnail;
	TSharedPtr<SBorder> AssetThumbnailBorder;
	FTopLevelAssetPath AssetPath;
	TWeakObjectPtr<UObject> AssetObject;
	TObjectPtr<UClass> AssetComponentBaseClass;
	TObjectPtr<UClass> AssetComponentClass;
	TObjectPtr<UClass> AssetClass;
};

void SAssetComponentPreviewRow::Construct(const FArguments& InArgs)
{
	ComponentsBeingCustomized.Reserve(InArgs._ObjectsBeingCustomized.Num());
	for (TWeakObjectPtr<UObject> ObjectBeingCustomized : InArgs._ObjectsBeingCustomized)
	{
		if (verse::component* ComponentBeingCustomized = Cast<verse::component>(ObjectBeingCustomized.Get()))
		{
			ComponentsBeingCustomized.Add(ComponentBeingCustomized);
		}
	}

	PropertyUtilities = InArgs._PropertyUtilities;
	ReplaceComponentFunction = InArgs._ReplaceComponentFunction;
	AssetPath = InArgs._TopLevelAssetPath;
	AssetObject = InArgs._AssetObject;
	AssetComponentBaseClass = InArgs._AssetComponentBaseClass;
	AssetComponentClass = InArgs._AssetComponentClass;
	AssetClass = InArgs._AssetClass;

	// This is 2x the default size of a thumbnail (see SObjectPropertyEntryBox::Construct for details)
	constexpr uint32 ThumbnailWidth = 96;
	constexpr uint32 ThumbnailHeight = 96;

	TSharedPtr<SWidget> ThumbnailWidget = SNullWidget::NullWidget;
	const FAssetData AssetData = [this]()
	{
		if (AssetPath.IsValid())
		{
			const FAssetData RegistryAssetData = IAssetRegistry::Get()->GetAssetByObjectPath(FSoftObjectPath{ AssetPath });
			if (RegistryAssetData.IsValid())
			{
				return RegistryAssetData;
			}
		}
		if (const UObject* Object = AssetObject.Get())
		{
			return FAssetData(Object);
		}
		return FAssetData();
	}();

	TSharedPtr<FAssetThumbnailPool> ThumbnailPool = InArgs._ThumbnailPool;
	if (ensureAlways(ThumbnailPool.IsValid()))
	{
		constexpr float ThumbnailPadding = 1.0f;

		FAssetThumbnailConfig AssetThumbnailConfig;
		AssetThumbnailConfig.BorderPadding = FMargin{ ThumbnailPadding };
		AssetThumbnailConfig.AssetBorderImageOverride = TAttribute<const FSlateBrush*>::CreateSP(this, &SAssetComponentPreviewRow::GetThumbnailBorderBrush);

		AssetThumbnail = MakeShared<FAssetThumbnail>(AssetData, ThumbnailWidth, ThumbnailHeight, ThumbnailPool);
		ThumbnailWidget = AssetThumbnail->MakeThumbnailWidget(AssetThumbnailConfig);
	}

	constexpr bool bEnableSelectorDropdown = false;
	constexpr bool bEnableUseSelectedButton = false;
	const bool bEnableShowInBrowserButton = AssetPath.IsValid();

	// TODO See SPropertyEditorAsset::Construct for how to implement SAssetDropTarget
	ChildSlot
	.VAlign(VAlign_Fill)
	.HAlign(HAlign_Fill)
	[
		SNew(SHorizontalBox)

		// Thumbnail widget
		+SHorizontalBox::Slot()
		.Padding(0.0f, 3.0f, 5.0f, 0.0f)
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SBorder)
			.Visibility(EVisibility::SelfHitTestInvisible)
			.Padding(FMargin(0.0f, 0.0f, 4.0f, 4.0f))
			.BorderImage(FAppStyle::Get().GetBrush("PropertyEditor.AssetTileItem.DropShadow"))
			[
				SNew(SOverlay)
				+SOverlay::Slot()
				.Padding(0.0f)
				[
					SAssignNew(AssetThumbnailBorder, SBorder)
					.Padding(0.0f)
					.BorderImage(this, &SAssetComponentPreviewRow::GetThumbnailBorderBrush)
					.OnMouseDoubleClick(this, &SAssetComponentPreviewRow::OnAssetThumbnailDoubleClick)
					[
						SNew(SBox)
						.WidthOverride(static_cast<float>(ThumbnailWidth))
						.HeightOverride(static_cast<float>(ThumbnailHeight))
						[
							ThumbnailWidget.ToSharedRef()
						]
					]
				]
			]
		]

		// Class dropdown selector and content buttons
		+SHorizontalBox::Slot()
		.Padding(0.0f)
		.VAlign(VAlign_Center)
		[
			SNew(SVerticalBox)

			// Class dropdown selector
			+SVerticalBox::Slot()
			.VAlign(VAlign_Center)
			.AutoHeight()
			[
				SNew(SClassPropertyEntryBox)
				.MetaClass(AssetComponentBaseClass)
				.AllowAbstract(false)
				.IsBlueprintBaseOnly(false)
				.AllowNone(false)
				.SelectedClass(this, &SAssetComponentPreviewRow::GetAssetComponentClass)
				.OnSetClass(this, &SAssetComponentPreviewRow::ReplaceComponentWithNewAssetClass)
				.IsEnabled(bEnableSelectorDropdown)
			]

			// Content buttons
			+SVerticalBox::Slot()
			.VAlign(VAlign_Center)
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBox)
					.Padding(FMargin(0.0f, 2.0f, 4.0f, 2.0f))
					[
						SNew(SHorizontalBox)

						// "Use Selected" button
						+SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(2.0f, 0.0f)
						.VAlign(VAlign_Center)
						[
							PropertyCustomizationHelpers::MakeUseSelectedButton(
								FSimpleDelegate::CreateSP(this, &SAssetComponentPreviewRow::OnRequestUseSelectedAsset),
								/* OptionalToolTipText */ FText{},
								/* IsEnabled */ bEnableUseSelectedButton,
								/* bIsActor */ false
							)
						]

						// "Browse to Asset" button
						+SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(2.0f, 0.0f)
						.VAlign(VAlign_Center)
						[
							PropertyCustomizationHelpers::MakeBrowseButton(
								FSimpleDelegate::CreateSP(this, &SAssetComponentPreviewRow::OnRequestBrowseToAsset),
								/* OptionalToolTipText */ FText{},
								/* IsEnabled */ bEnableShowInBrowserButton,
								/* bIsActor */ false,
								/* IconOverride */ TAttribute<const FSlateBrush*>{}
							)
						]
					]
				]
			]
		]
	];
}

const FSlateBrush* SAssetComponentPreviewRow::GetThumbnailBorderBrush() const
{
	static const FName HoveredBorderName("PropertyEditor.AssetThumbnailBorderHovered");
	static const FName RegularBorderName("PropertyEditor.AssetThumbnailBorder");

	return AssetThumbnailBorder->IsHovered() ? FAppStyle::Get().GetBrush(HoveredBorderName) : FAppStyle::Get().GetBrush(RegularBorderName);
}

FReply SAssetComponentPreviewRow::OnAssetThumbnailDoubleClick(const FGeometry& /*InMyGeometry*/, const FPointerEvent& /*InMouseEvent*/) const
{
	OnRequestOpenAsset();
	return FReply::Handled();
}

void SAssetComponentPreviewRow::OnRequestBrowseToAsset() const
{
	TArray<FAssetData> AssetDataList;

	FAssetData AssetData = IAssetRegistry::Get()->GetAssetByObjectPath(FSoftObjectPath{ AssetPath });
	if (AssetData.IsValid())
	{
		AssetDataList.Add(MoveTemp(AssetData));
	}

	GEditor->SyncBrowserToObjects(AssetDataList);
}

void SAssetComponentPreviewRow::OnRequestOpenAsset() const
{
	const FAssetData AssetData = IAssetRegistry::Get()->GetAssetByObjectPath(FSoftObjectPath{ AssetPath });
	UObject* ObjectToEdit = AssetData.IsValid() ? AssetData.GetAsset() : AssetObject.Get();
	if (IsValid(ObjectToEdit))
	{
		GEditor->EditObject(ObjectToEdit);
	}
}

void SAssetComponentPreviewRow::OnRequestUseSelectedAsset()
{
	// Load selected assets
	FEditorDelegates::LoadSelectedAssetsIfNeeded.Broadcast();

	const UObject* SelectedObject = nullptr;
	if (IsValid(AssetClass) && ensure(IsValid(GEditor)))
	{
		SelectedObject = GEditor->GetSelectedObjects()->GetTop(AssetClass);
	}
	if (IsValid(SelectedObject) == false)
	{
		// Selected asset is not of the expected class
		return;
	}

	// Try to get the asset component class for the selected object
	const FAssetData SelectedAssetData { SelectedObject };
	const TSubclassOf<verse::component> SelectedAssetClass = FAssetComponentHelpers::FindAssetComponentChildClassForAssetData(SelectedAssetData);
	if (IsValid(SelectedAssetClass) == false)
	{
		// Selected asset does not have a Verse generated class
		return;
	}

	ReplaceComponentWithNewAssetClass(SelectedAssetClass.Get());
}

void SAssetComponentPreviewRow::ReplaceComponentWithNewAssetClass(const UClass* NewAssetClass)
{
	if (IsValid(NewAssetClass) && ReplaceComponentFunction != nullptr)
	{
		for (TWeakObjectPtr<verse::component> ComponentBeingCustomized : ComponentsBeingCustomized)
		{
			ReplaceComponentFunction(ComponentBeingCustomized, const_cast<UClass*>(NewAssetClass), PropertyUtilities);
		}
	}
}

struct FAssetComponentCustomizationInfo
{
	FTopLevelAssetPath AssetPath;
	UObject* AssetObject = nullptr;
	UClass* AssetComponentBaseClass = UObject::StaticClass();
	UClass* AssetComponentClass = UObject::StaticClass();
	UClass* AssetClass = UObject::StaticClass();
	FName AssetPropertyName = NAME_None;

	bool Equals(const FAssetComponentCustomizationInfo& Other) const
	{
		return AssetPath == Other.AssetPath && AssetObject == Other.AssetObject && AssetComponentClass == Other.AssetComponentClass && AssetPropertyName == Other.AssetPropertyName;
	}

	bool IsValid() const
	{
		return AssetPath.IsValid() && ::IsValid(AssetComponentBaseClass) && AssetPropertyName != NAME_None;
	}

	bool operator==(const FAssetComponentCustomizationInfo& Other) const
	{
		return Equals(Other);
	}

	bool operator!=(const FAssetComponentCustomizationInfo& Other) const
	{
		return !Equals(Other);
	}
};

static FAssetComponentCustomizationInfo GetCustomizationInfoForAssetObject(const TWeakObjectPtr<UObject>& ObjectBeingCustomized)
{
	verse::component* ComponentBeingCustomized = Cast<verse::component>(ObjectBeingCustomized.Get());
	if (IsValid(ComponentBeingCustomized) == false)
	{
		return {};
	}

	UClass* ComponentClass = ComponentBeingCustomized->GetClass();

	FAssetComponentCustomizationInfo Result;
	Result.AssetPath = FAssetComponentHelpers::GetAssetPathFromComponent(ComponentBeingCustomized);
	Result.AssetObject = FAssetComponentHelpers::GetAssetObjectFromComponent(ComponentBeingCustomized);
	Result.AssetComponentBaseClass = FAssetComponentHelpers::ResolveAssetComponentBaseClass(ComponentBeingCustomized);
	Result.AssetComponentClass = ComponentClass;
	Result.AssetClass = FAssetComponentHelpers::GetFirstAssetClassForAssetComponentBaseClass(Result.AssetComponentBaseClass);
	Result.AssetPropertyName = FAssetComponentHelpers::GetAssetPropertyNameFromAssetComponentBaseClass(Result.AssetComponentBaseClass);

	return Result;
}

static FAssetComponentCustomizationInfo GetSharedCustomizationInfoForAssetObjects(const TArray<TWeakObjectPtr<UObject>>& ObjectsBeingCustomized)
{
	if (ObjectsBeingCustomized.IsEmpty())
	{
		return {};
	}

	FAssetComponentCustomizationInfo CommonInfo = GetCustomizationInfoForAssetObject(ObjectsBeingCustomized[0]);
	for (int32 Idx = 1; Idx < ObjectsBeingCustomized.Num(); ++Idx)
	{
		FAssetComponentCustomizationInfo ThisObjectsAsset = GetCustomizationInfoForAssetObject(ObjectsBeingCustomized[Idx]);
		if (ThisObjectsAsset != CommonInfo)
		{
			return {};
		}
	}

	return CommonInfo;
}

void FAssetComponentDetails::CustomizeDetails(IDetailLayoutBuilder& DetailLayoutBuilder)
{
	TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
	DetailLayoutBuilder.GetObjectsBeingCustomized(ObjectsBeingCustomized);

	if (UE::Editor::SceneGraph::IsCardlayoutEnabled())
	{
		if (ObjectsBeingCustomized.Num() != 1)
		{
			return;
		}

		verse::component* VerseComponentBeingCustomized = Cast<verse::component>(ObjectsBeingCustomized[0].Get());
		if (VerseComponentBeingCustomized == nullptr)
		{
			return;
		}

		if (FAssetComponentHelpers::IsAssetComponentBaseClass(VerseComponentBeingCustomized->GetClass()))
		{
			CustomizeDetailsForBaseAssetComponent(VerseComponentBeingCustomized, DetailLayoutBuilder);
		}
		else if (FAssetComponentHelpers::IsAssetComponent(VerseComponentBeingCustomized))
		{
			CustomizeDetailsForChildAssetComponent(VerseComponentBeingCustomized, DetailLayoutBuilder);
		}
	}
	else
	{
		IDetailCategoryBuilder& AssetCategoryBuilder = DetailLayoutBuilder.EditCategory(TEXT("Asset"), FText::GetEmpty(), ECategoryPriority::Important);
		AssetCategoryBuilder.HeaderContent(SNullWidget::NullWidget, /* bWholeRowContent */ true);

		FAssetComponentCustomizationInfo SharedCustomizationInfo = GetSharedCustomizationInfoForAssetObjects(ObjectsBeingCustomized);
		if (ObjectsBeingCustomized.Num() > 1 && UE::Editor::SceneGraph::IsBulkEditWorkflowEnabled() == false)
		{
			SharedCustomizationInfo = {};
		}

		AssetCategoryBuilder.AddCustomRow(FText::GetEmpty())
			.ValueContent()
			[
				SNew(SAssetComponentPreviewRow)
					.ObjectsBeingCustomized(ObjectsBeingCustomized)
					.PropertyUtilities(DetailLayoutBuilder.GetPropertyUtilities())
					.ReplaceComponentFunction(&FAssetComponentDetails::ReplaceComponent)
					.ThumbnailPool(DetailLayoutBuilder.GetThumbnailPool())
					.TopLevelAssetPath(SharedCustomizationInfo.AssetPath)
					.AssetObject(SharedCustomizationInfo.AssetObject)
					.AssetComponentBaseClass(SharedCustomizationInfo.AssetComponentBaseClass)
					.AssetComponentClass(SharedCustomizationInfo.AssetComponentClass)
					.AssetClass(SharedCustomizationInfo.AssetClass)
			];
	}
}

void FAssetComponentDetails::CustomizeDetailsForBaseAssetComponent(TNotNull<verse::component*> BaseAssetComponent, IDetailLayoutBuilder& DetailLayoutBuilder) const
{
	TSubclassOf<verse::component> TargetAssetComponentClass;
	FTopLevelAssetPath TargetAssetPath = FAssetComponentHelpers::GetAssetPathFromComponent(BaseAssetComponent);
	UClass* TargetAssetClass = FAssetComponentHelpers::GetFirstAssetClassForAssetComponentBaseClass(BaseAssetComponent->GetClass());
	if (TargetAssetPath.IsValid() && TargetAssetClass != nullptr)
	{
		TargetAssetComponentClass = FAssetComponentHelpers::FindAssetComponentChildClassForAssetPath(TargetAssetPath);
	}

	FText RowFilterText = NSLOCTEXT("AssetComponentDetails", "DeprecatedFilterText", "Deprecated Component");
	FText DeprecatedHeaderText = NSLOCTEXT("AssetComponentDetails", "DeprecatedComponentHeader", "Direct use of this component has been deprecated");

	const FText& ParentCategoryName = TargetAssetClass->GetDisplayNameText();
	IDetailCategoryBuilder& DetailCategoryBuilder = DetailLayoutBuilder.EditCategory(*ParentCategoryName.ToString(), ParentCategoryName);
	
	if (TargetAssetComponentClass.Get() != nullptr)
	{
		DetailCategoryBuilder.AddCustomRow(RowFilterText)
			.WholeRowContent()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0, 5)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0, 0, 5, 0)
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.WarningWithColor"))
					]
					+ SHorizontalBox::Slot()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.BoldFont"))
						.Text(DeprecatedHeaderText)
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0, 0, 0, 5)
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
					.AutoWrapText(true)
					.Text(NSLOCTEXT("AssetComponentDetails", "ReplaceLabel", "This component is deprecated and it should be replaced with its derived asset component using the button below. The derived component represents the same asset, but other property changes may be lost."))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0, 0, 0, 5)
				.HAlign(HAlign_Left)
				[
					SNew(SButton)
					.OnClicked_Static(&FAssetComponentDetails::ReplaceComponent, TWeakObjectPtr<verse::component>(BaseAssetComponent),
						TWeakObjectPtr<UClass>(TargetAssetComponentClass.Get()), TWeakPtr<IPropertyUtilities>(DetailLayoutBuilder.GetPropertyUtilities()))
					.Content()
					[	
						SNew(STextBlock)
						.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.BoldFont"))
						.Text(NSLOCTEXT("AssetComponentDetails", "ReplaceButtonLabel", "Replace with Derived Component"))
					]
				]
			];
	}
	else
	{
		DetailCategoryBuilder.AddCustomRow(RowFilterText)
			.WholeRowContent()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0, 5)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0, 0, 5, 0)
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.WarningWithColor"))
					]
					+ SHorizontalBox::Slot()
					[
						SNew(STextBlock)
						.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.BoldFont"))
						.Text(DeprecatedHeaderText)
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0, 0, 0, 5)
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
					.AutoWrapText(true)
					.Text(NSLOCTEXT("AssetComponentDetails", "ReplacementNotFoundLabel",
						"This component is deprecated and it should be replaced with a derived asset component.  A derived component for the referenced asset could not be found.  Possible reasons for this are that the asset isn't in your user content folder, or you may need to build verse code."))
				]
			];
	}
}

void FAssetComponentDetails::CustomizeDetailsForChildAssetComponent(TNotNull<verse::component*> ChildAssetComponent, IDetailLayoutBuilder& DetailLayoutBuilder) const
{
	UClass* AssetComponentBaseClass = FAssetComponentHelpers::GetAssetComponentBaseClass(ChildAssetComponent);
	FName AssetPropertyName = FAssetComponentHelpers::GetAssetPropertyNameFromAssetComponentBaseClass(AssetComponentBaseClass);
	if (AssetPropertyName != NAME_None)
	{
		TSharedRef<IPropertyHandle> AssetPropertyHandle = DetailLayoutBuilder.GetProperty(AssetPropertyName);
		if (AssetPropertyHandle->IsValidHandle())
		{
			DetailLayoutBuilder.HideProperty(AssetPropertyName);
		}
	}
}

FReply FAssetComponentDetails::ReplaceComponent(TWeakObjectPtr<verse::component> TargetComponentWeak, TWeakObjectPtr<UClass> TargetClassWeak, TWeakPtr<IPropertyUtilities> PropertyUtilitiesWeak)
{
	verse::component* TargetComponent = TargetComponentWeak.Get();
	UClass* TargetClass = TargetClassWeak.Get();
	TSharedPtr<IPropertyUtilities> PropertyUtilities = PropertyUtilitiesWeak.Pin();
	if (TargetComponent == nullptr || TargetClass == nullptr || PropertyUtilities.IsValid() == false)
	{
		return FReply::Unhandled();
	}

	verse::entity* TargetEntity = TargetComponent->GetEntity();
	if (TargetEntity == nullptr)
	{
		return FReply::Unhandled();
	}

	const FScopedTransaction Transaction(NSLOCTEXT("AssetComponentDetails", "ReplaceComponentTransaction", "Replace component"));
	UE::SceneGraphAPI::RemoveComponent(TargetEntity, TargetComponent);
	UE::SceneGraphAPI::CreateComponent(TargetEntity, TargetClass);
	PropertyUtilities->RequestForceRefresh();

	return FReply::Handled();
}
