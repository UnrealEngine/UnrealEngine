// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "SVerseTypeSelector.h"

#include "Algo/Count.h"
#include "Algo/RemoveIf.h"
#include "BlueprintEditorSettings.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDocumentation.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "PinTypeSelectorFilter.h"
#include "SListViewSelectorDropdownMenu.h"
#include "ScopedTransaction.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SSubMenuHandler.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SToolTip.h"

#include "Engine/Texture2D.h"
#include "InputAction.h"
#include "Materials/MaterialInterface.h"
#include "SpatialMath/Rotation_Deprecated.h"
#include "SpatialMath/Vector2_Deprecated.h"
#include "SpatialMath/Vector2i_Deprecated.h"
#include "SpatialMath/Vector3_Deprecated.h"

#define LOCTEXT_NAMESPACE "VerseTypeSelector"


namespace verse::Private
{
/** Manages items in the Object Reference Type list, the sub-menu of the PinTypeSelector */
struct FObjectReferenceType
{
	/** Item that is being referenced */
	FPinTypeTreeItem PinTypeItem;

	/** Widget to display for this item */
	TSharedPtr< SWidget > WidgetToDisplay;

	/** Category that should be used when this item is selected */
	FName PinCategory;

	FObjectReferenceType(FPinTypeTreeItem InPinTypeItem, TSharedRef< SWidget > InWidget, FName InPinCategory)
		: PinTypeItem(InPinTypeItem)
		, WidgetToDisplay(InWidget)
		, PinCategory(InPinCategory)
	{}
};
}

namespace PinTypeSelectorStatics
{
	static const FString BigTooltipDocLink = TEXT("Shared/Editor/Blueprint/VariableTypes");

	// SComboBox is a bit restrictive:
	static TArray<TSharedPtr<EPinContainerType>> PinTypes;

	static FName Images[] = {
		TEXT("Kismet.VariableList.TypeIcon"),
		TEXT("Kismet.VariableList.ArrayTypeIcon"),
	};

	static const FText Labels[] = {
		LOCTEXT("SingleVariable", "Single"),
		LOCTEXT("Array", "Array"),
	};

	static const FText Tooltips[] = {
		LOCTEXT("SingleVariableTooltip", "Single Variable"),
		LOCTEXT("ArrayTooltip", "Array"),
	};
}


/** Wraps a custom pin type filter provided at construction time. */
class FPinTypeSelectorCustomFilterProxy : public IPinTypeSelectorFilter
{
public:
	FPinTypeSelectorCustomFilterProxy(TSharedRef<IPinTypeSelectorFilter> InFilter, FSimpleDelegate InOnFilterChanged)
		:Filter(InFilter)
	{
		// Auto-register the given delegate to respond to any filter change event and refresh the filtered item list, etc.
		OnFilterChanged_DelegateHandle = Filter->RegisterOnFilterChanged(InOnFilterChanged);
	}

	virtual ~FPinTypeSelectorCustomFilterProxy()
	{
		// Auto-unregister the delegate that was previously registered at construction time.
		Filter->UnregisterOnFilterChanged(OnFilterChanged_DelegateHandle);
	}

	virtual FDelegateHandle RegisterOnFilterChanged(FSimpleDelegate InOnFilterChanged) override
	{
		return Filter->RegisterOnFilterChanged(InOnFilterChanged);
	}

	virtual void UnregisterOnFilterChanged(FDelegateHandle InDelegateHandle) override
	{
		Filter->UnregisterOnFilterChanged(InDelegateHandle);
	}

	virtual TSharedPtr<SWidget> GetFilterOptionsWidget() override
	{
		return Filter->GetFilterOptionsWidget();
	}

	virtual bool ShouldShowPinTypeTreeItem(FPinTypeTreeItem InItem) const override
	{
		return Filter->ShouldShowPinTypeTreeItem(InItem);
	}

private:
	/** The underlying filter for which we're acting as a proxy. */
	TSharedRef<IPinTypeSelectorFilter> Filter;

	/** A handle to a delegate that gets called whenever the custom filter changes. Will be unregistered automatically when the proxy is destroyed. */
	FDelegateHandle OnFilterChanged_DelegateHandle;
};


class SPinTypeRow : public SComboRow<FPinTypeTreeItem>
{
public:
	SLATE_BEGIN_ARGS( SPinTypeRow )
	{}
		SLATE_DEFAULT_SLOT( FArguments, Content )
		SLATE_EVENT( FOnGetContent, OnGetMenuContent )
	SLATE_END_ARGS()
public:
	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable, TWeakPtr<SMenuOwner> InMenuOwner)
	{
		bHovered = false;
		SetHover(TAttribute<bool>::CreateSP(this, &SPinTypeRow::ShouldAppearHovered));

		SComboRow<FPinTypeTreeItem>::Construct( SComboRow<FPinTypeTreeItem>::FArguments()
			.ToolTip(InArgs._ToolTip)
			[
				SAssignNew(SubMenuHandler, SSubMenuHandler, InMenuOwner)
				.OnGetMenuContent(InArgs._OnGetMenuContent)
				.MenuContent(nullptr)
				[
					InArgs._Content.Widget
				]
			],
			InOwnerTable);
	}

	virtual void OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
	{
		bHovered = true;
		SComboRow<FPinTypeTreeItem>::OnMouseEnter(MyGeometry, MouseEvent);
	}

	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override
	{
		bHovered = false;
		SComboRow<FPinTypeTreeItem>::OnMouseLeave(MouseEvent);
	}
	//~ End of SWidget interface

	/** Retuns TRUE if it should appear as hovered. */
	bool ShouldAppearHovered() const
	{
		return bHovered || SubMenuHandler.Pin()->ShouldSubMenuAppearHovered();
	}

	/** Returns TRUE if there is a Sub-Menu available to open */
	bool HasSubMenu() const
	{
		return SubMenuHandler.Pin()->HasSubMenu();
	}

	/** Returns TRUE if there is a Sub-Menu open */
	bool IsSubMenuOpen() const
	{
		return SubMenuHandler.Pin()->IsSubMenuOpen();
	}

	/** Forces the sub-menu open, clobbering any other open ones in the process */
	void RequestSubMenuToggle(bool bInImmediate = false)
	{
		SubMenuHandler.Pin()->RequestSubMenuToggle(true, true, bInImmediate);
	}

private:
	/** The Sub-MenuHandler which is managing the sub-menu content so that mousing over other rows will not close the sub-menus immediately */
	TWeakPtr<SSubMenuHandler> SubMenuHandler;
	/** Keep an internal IsHovered flag*/
	bool bHovered;
};

TSharedRef<SWidget> SVerseTypeSelector::ConstructPinTypeImage(const FSlateBrush* PrimaryIcon, const FSlateColor& PrimaryColor, TSharedPtr<SToolTip> InToolTip)
{
	return
		SNew(SImage)
		.Image(PrimaryIcon)
		.ToolTip(InToolTip)
		.ColorAndOpacity(PrimaryColor);
}

TSharedRef<SWidget> SVerseTypeSelector::ConstructPinTypeImage(TAttribute<const FSlateBrush*> PrimaryIcon, TAttribute<FSlateColor> PrimaryColor)
{
	return
		SNew(SImage)
		.Image(PrimaryIcon)
		.ColorAndOpacity(PrimaryColor);
}

TSharedRef<SWidget> SVerseTypeSelector::ConstructPinTypeImage(UEdGraphPin* Pin)
{
	// Color and image bindings:
	TAttribute<const FSlateBrush*> PrimaryIcon = TAttribute<const FSlateBrush*>::Create(
		TAttribute<const FSlateBrush*>::FGetter::CreateLambda(
			[Pin]() -> const FSlateBrush*
			{
				if(!Pin->IsPendingKill())
				{
					return FBlueprintEditorUtils::GetIconFromPin(Pin->PinType, /* bIsLarge = */true);
				}
				return nullptr;
			}
		)
	);

	TAttribute<FSlateColor> PrimaryColor = TAttribute<FSlateColor>::Create(
		TAttribute<FSlateColor>::FGetter::CreateLambda(
			[Pin]() -> FSlateColor
			{
				if(!Pin->IsPendingKill())
				{
					if(const UEdGraphSchema_K2* PCSchema = Cast<UEdGraphSchema_K2>(Pin->GetSchema()))
					{
						FLinearColor PrimaryLinearColor = PCSchema->GetPinTypeColor(Pin->PinType);
						PrimaryLinearColor.A = .25f;
						return PrimaryLinearColor;
					}
				}
				return FSlateColor(FLinearColor::White);
			}
		)
	);

	return ConstructPinTypeImage(PrimaryIcon, PrimaryColor);
}

void SVerseTypeSelector::Construct(const FArguments& InArgs, FGetPinVerseTypeTree GetPinTypeTreeFunc)
{
	SearchText = FText::GetEmpty();

	ReadOnly = InArgs._ReadOnly;

	OnTypeChanged = InArgs._OnPinTypeChanged;
	OnTypePreChanged = InArgs._OnPinTypePreChanged;

	check(GetPinTypeTreeFunc.IsBound());
	GetPinTypeTree = GetPinTypeTreeFunc;

	Schema = InArgs._Schema;
	SchemaAction = InArgs._SchemaAction;
	TypeTreeFilter = InArgs._TypeTreeFilter;
	TreeViewWidth = InArgs._TreeViewWidth;
	TreeViewHeight = InArgs._TreeViewHeight;

	TargetPinType = InArgs._TargetPinType;

	NumFilteredPinTypeItems = 0;
	NumValidPinTypeItems = 0;

	StructureDescriptions.Add(TBaseStructure<FVector2d>::Get(), LOCTEXT("Vector2Object", "vector2"));
	StructureDescriptions.Add(TBaseStructure<FInt64Vector2>::Get(), LOCTEXT("Vector2iObject", "vector2i"));
	StructureDescriptions.Add(TBaseStructure<FVector3d>::Get(), LOCTEXT("Vector3Object", "vector3"));
	StructureDescriptions.Add(TBaseStructure<FQuat>::Get(), LOCTEXT("QuaternionObject", "rotation"));
	StructureDescriptions.Add(TBaseStructure<FLinearColor>::Get(), LOCTEXT("LinearColorObject", "color"));
	StructureDescriptions.Add(UMaterialInterface::StaticClass(), LOCTEXT("MaterialObject", "material"));
	StructureDescriptions.Add(UTexture2D::StaticClass(), LOCTEXT("TextureObject", "texture"));
	StructureDescriptions.Add(UInputAction::StaticClass(), LOCTEXT("InputActionObject", "input_action"));

	if(InArgs._CustomFilters.Num() > 0)
	{
		for(const TSharedPtr<IPinTypeSelectorFilter>& Filter : InArgs._CustomFilters)
		{
			CustomFilters.Add(MakeShared<FPinTypeSelectorCustomFilterProxy>(Filter.ToSharedRef(), FSimpleDelegate::CreateSP(this, &SVerseTypeSelector::OnCustomFilterChanged)));
		}
	}
	else if (UClass* PinTypeSelectorFilterClass = GetDefault<UPinTypeSelectorFilter>()->FilterClass.LoadSynchronous() )
	{
		TSharedPtr<IPinTypeSelectorFilter> SelectorFilter = GetDefault<UPinTypeSelectorFilter>(PinTypeSelectorFilterClass)->GetPinTypeSelectorFilter();
		CustomFilters.Add(MakeShared<FPinTypeSelectorCustomFilterProxy>(SelectorFilter.ToSharedRef(), FSimpleDelegate::CreateSP(this, &SVerseTypeSelector::OnCustomFilterChanged)));
	}

	bIsRightMousePressed = false;

	TSharedPtr<SWidget> PrimaryTypeImage =
			SNew(SImage)
			.Image(this, &SVerseTypeSelector::GetTypeIconImage)
			.ColorAndOpacity(this, &SVerseTypeSelector::GetTypeIconColor);

	TSharedPtr<SWidget> Widget;
	const TSharedPtr<SWidget> ReadOnlyWidget = SNew(SHorizontalBox)
			.Clipping(EWidgetClipping::OnDemand)
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			.Padding(FMargin(2.0f, 3.0f, 2.0f, 3.0f))
			.AutoWidth()
			[
				// Read-only version does not display container separately, so we need to jam it all in the one image
				SNew(SImage)
				.Image(this, &SVerseTypeSelector::GetTypeIconImage)
				.ColorAndOpacity(this, &SVerseTypeSelector::GetTypeIconColor)
			]
			+ SHorizontalBox::Slot()
			.Padding(2.0f, 2.0f)
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			.AutoWidth()
			[
				SNew(STextBlock)
				.Text(this, &SVerseTypeSelector::GetTypeDescription, false)
				.Font(InArgs._Font)
				.ColorAndOpacity(FSlateColor::UseForeground())
			];

	// Traditional Pin Type Selector with a combo button, the icon, the current type name, and a toggle button for being an array
	TSharedPtr<SWidget> ContainerControl = SNew(SComboButton)
			.ComboButtonStyle(FAppStyle::Get(),"BlueprintEditor.CompactVariableTypeSelector")
			.MenuPlacement(EMenuPlacement::MenuPlacement_ComboBoxRight)
			.OnGetMenuContent(this, &SVerseTypeSelector::GetPinContainerTypeMenuContent)
			.ContentPadding(0.0f)
			.ToolTip(IDocumentation::Get()->CreateToolTip(TAttribute<FText>(this, &SVerseTypeSelector::GetToolTipForContainerWidget), NULL, *PinTypeSelectorStatics::BigTooltipDocLink, TEXT("Containers")))
			.Visibility(InArgs._bAllowArrays ? EVisibility::Visible : EVisibility::Collapsed)
			.ButtonContent()
			[
				SNew(SImage)
				.Image(this, &SVerseTypeSelector::GetTypeIconImage)
				.ColorAndOpacity(this, &SVerseTypeSelector::GetTypeIconColor)
			];

	TSharedRef<SHorizontalBox> HBox = SNew(SHorizontalBox).Clipping(EWidgetClipping::ClipToBoundsAlways);
	Widget = HBox;

	const float FullComboButtonWidth = 125.f;

	HBox->AddSlot()
	.HAlign(HAlign_Left)
	[
		SNew(SBox)
		.WidthOverride(FullComboButtonWidth)
		[
			SAssignNew(TypeComboButton, SComboButton)
			.ComboButtonStyle(FAppStyle::Get(), "ComboButton")
			.OnGetMenuContent(this, &SVerseTypeSelector::GetMenuContent)
			.ContentPadding(0.0f)
			.ToolTipText(this, &SVerseTypeSelector::GetToolTipForComboBoxType)
			.ForegroundColor(FSlateColor::UseForeground())
			.ButtonContent()
			[
				SNew(SHorizontalBox)
				.Clipping(EWidgetClipping::ClipToBoundsAlways)
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Left)
				.Padding(0.0f, 0.0f, 2.0f, 0.0f)
				.AutoWidth()
				[
					PrimaryTypeImage.ToSharedRef()
				]
				+ SHorizontalBox::Slot()
				.Padding(2.0f, 0.0f, 0.0f, 0.0f)
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Left)
				.AutoWidth()
				[
					SNew(STextBlock)
					.Text(this, &SVerseTypeSelector::GetTypeDescription, false)
					.Font(InArgs._Font)
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		]
	];

	HBox->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.HAlign(HAlign_Center)
		.Padding(2.0f)
		[
			ContainerControl.ToSharedRef()
		];

	this->ChildSlot
	[
		SNew(SWidgetSwitcher)
		.WidgetIndex_Lambda([this](){return ReadOnly.Get() ? 1 : 0; })
		+ SWidgetSwitcher::Slot() // editable version
		[
			Widget.ToSharedRef()
		]
		+ SWidgetSwitcher::Slot() // read-only version
		[
			ReadOnlyWidget.ToSharedRef()
		]	
	];
}

void SVerseTypeSelector::AddObjectDescription(UObject* Type, const FText& Description)
{
	StructureDescriptions.Add(Type, Description);
}

//=======================================================================
// Attribute Helpers

FText SVerseTypeSelector::GetTypeDescription(const bool bIncludeSubcategory) const
{
	const FEdGraphPinType& TargetPin = TargetPinType.Get();
	const FName PinSubCategory = TargetPin.PinSubCategory;
	const UObject* PinSubCategoryObject = TargetPin.PinSubCategoryObject.Get();
	if (PinSubCategory != UEdGraphSchema_K2::PSC_Bitmask && PinSubCategoryObject)
	{
		return GetSubCategoryObjectText(PinSubCategoryObject);
	}
	else if (TargetPin.ContainerType == EPinContainerType::Array)
	{
		FFormatNamedArguments Args;
		Args.Add(TEXT("CategoryText"), GetCategoryText(TargetPinType.Get().PinCategory));

		return FText::Format(LOCTEXT("VerseTypeSelectorArrayDescription", "[]{CategoryText}"), Args);
	}
	else if (TargetPin.ContainerType == EPinContainerType::Map)
	{
		FFormatNamedArguments Args;
		Args.Add(TEXT("KeyCategoryText"), GetCategoryText(TargetPinType.Get().PinCategory));
		Args.Add(TEXT("ValueCategoryText"), GetCategoryText(TargetPinType.Get().PinValueType.TerminalCategory));
		
		return FText::Format(LOCTEXT("VerseTypeSelectorMapDescription", "[{KeyCategoryText}]{ValueCategoryText}"), Args);
	}
	else
	{
		return GetCategoryText(TargetPinType.Get().PinCategory);
	}
}

const FSlateBrush* SVerseTypeSelector::GetTypeIconImage() const
{
	return FBlueprintEditorUtils::GetIconFromPin(TargetPinType.Get());
}

FSlateColor SVerseTypeSelector::GetTypeIconColor() const
{
	return Schema->GetPinTypeColor(TargetPinType.Get());
}

ECheckBoxState SVerseTypeSelector::IsArrayChecked() const
{
	return TargetPinType.Get().IsArray() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SVerseTypeSelector::OnArrayCheckStateChanged(ECheckBoxState NewState)
{
	FEdGraphPinType NewTargetPinType = TargetPinType.Get();
	NewTargetPinType.ContainerType = (NewState == ECheckBoxState::Checked) ? EPinContainerType::Array : EPinContainerType::None;

	OnTypeChanged.ExecuteIfBound(NewTargetPinType);
}

void SVerseTypeSelector::OnArrayStateToggled()
{
	OnArrayCheckStateChanged((IsArrayChecked() == ECheckBoxState::Checked)? ECheckBoxState::Unchecked : ECheckBoxState::Checked);
}

void SVerseTypeSelector::OnContainerTypeSelectionChanged(EPinContainerType PinContainerType)
{
	const FScopedTransaction Transaction(LOCTEXT("ChangeParam", "Change Parameter Type"));

	FEdGraphPinType NewTargetPinType = TargetPinType.Get();
	NewTargetPinType.ContainerType = PinContainerType;

	OnTypeChanged.ExecuteIfBound(NewTargetPinType);
}

FText SVerseTypeSelector::GetCategoryText(const FName Category)
{
	if (Category.IsNone())
	{
		return FText::GetEmpty();
	}

	static TMap<FName, FText> CategoryDescriptions;
	if (CategoryDescriptions.IsEmpty())
	{
		CategoryDescriptions.Add(UEdGraphSchema_K2::PC_Boolean, LOCTEXT("LogicCategory", "logic"));
		CategoryDescriptions.Add(UEdGraphSchema_K2::PC_Int64, LOCTEXT("IntCategory", "int"));
		CategoryDescriptions.Add(UEdGraphSchema_K2::PC_Real, LOCTEXT("FloatCategory", "float"));
		CategoryDescriptions.Add(UEdGraphSchema_K2::PC_String, LOCTEXT("StringCategory", "string"));
		CategoryDescriptions.Add(UEdGraphSchema_K2::PC_Text, LOCTEXT("TextCategory", "message"));
	}

	if (const FText* TypeDesc = CategoryDescriptions.Find(Category))
	{
		return *TypeDesc;
	}
	else
	{
		return FText::FromName(Category);
	}
}

FText SVerseTypeSelector::GetSubCategoryObjectText(const UObject* SubCategoryObject) const
{
	if (SubCategoryObject == nullptr)
	{
		return FText::GetEmpty();
	}

	if (const FText* TypeDesc = StructureDescriptions.Find(SubCategoryObject))
	{
		return *TypeDesc;
	}

	if (const UVerseStruct* VerseStruct = Cast<UVerseStruct>(SubCategoryObject))
	{
		return VerseStruct->GetDisplayNameText();
	}
	if (const UVerseClass* VerseClass = Cast<UVerseClass>(SubCategoryObject))
	{
		return VerseClass->GetDisplayNameText();
	}
	FString Result = SubCategoryObject->GetName();
	Result.RemoveFromEnd(TEXT("_C"));
	return FText::FromString(Result);
}

FText SVerseTypeSelector::GetPinDescription(const FPinTypeTreeItem& Pin) const
{
	const FEdGraphPinType& PinType = Pin->GetPinType(false);
	const FName PinSubCategory = PinType.PinSubCategory;
	const UObject* PinSubCategoryObject = PinType.PinSubCategoryObject.Get();

	if (PinSubCategory != UEdGraphSchema_K2::PSC_Bitmask && PinSubCategoryObject)
	{
		return GetSubCategoryObjectText(PinSubCategoryObject);
	}
	else
	{
		return Pin->GetDescription();
	}
}

//=======================================================================
// Type ListView Support
TSharedRef<ITableRow> SVerseTypeSelector::GenerateTypeTreeRow(FPinTypeTreeItem InItem, const TSharedRef<STableViewBase>& OwnerTree)
{
	const bool bHasChildren = (InItem->Children.Num() > 0);
	const FEdGraphPinType& PinType = InItem->GetPinType(false);

	FText Description = GetPinDescription(InItem);

	// Determine the best icon the to represents this item
	const FSlateBrush* IconBrush = FBlueprintEditorUtils::GetIconFromPin(PinType);

	// Use tooltip if supplied, otherwise just repeat description
	const FText OrgTooltip = InItem->GetToolTip();
	FText Tooltip = !OrgTooltip.IsEmpty() ? OrgTooltip : Description;

	// Switch to short tooltip based on settings
	UClass* ClassType = Cast<UClass>(PinType.PinSubCategoryObject);
	if (ClassType && ClassType->IsNative() && GetDefault<UBlueprintEditorSettings>()->bShowShortTooltips)
	{
		Tooltip = ClassType->GetToolTipText(true);
	}

	const FString PinTooltipExcerpt = ((PinType.PinCategory != UEdGraphSchema_K2::PC_Byte || PinType.PinSubCategoryObject == nullptr) ? PinType.PinCategory.ToString() : TEXT("Enum")); 

	// If there is a sub-menu for this pin type, we need to bind the function to handle the sub-menu
	FOnGetContent OnGetContent;
	//if (InItem->GetPossibleObjectReferenceTypes() != static_cast<uint8>(EObjectReferenceType::NotAnObject))
	//{
	//	OnGetContent.BindSP(this, &SVerseTypeSelector::GetAllowedObjectTypes, InItem);
	//}

	TSharedPtr< SHorizontalBox > HorizontalBox;
	TSharedRef< ITableRow > ReturnWidget = SNew( SPinTypeRow, OwnerTree, MenuContent )
		.ToolTip( IDocumentation::Get()->CreateToolTip( Tooltip, NULL, *PinTypeSelectorStatics::BigTooltipDocLink, PinTooltipExcerpt) )
		.OnGetMenuContent(OnGetContent)
		[
			SAssignNew(HorizontalBox, SHorizontalBox)
			+SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(1.f)
			[
				SNew(SImage)
					.Image(IconBrush)
					.ColorAndOpacity(Schema->GetPinTypeColor(PinType))
					.Visibility( InItem->bReadOnly ? EVisibility::Collapsed : EVisibility::Visible )
			]
			+SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(1.f)
			[
				SNew(STextBlock)
					.Text(Description)
					.HighlightText(SearchText)
					.Font( bHasChildren ? FAppStyle::GetFontStyle(TEXT("Kismet.TypePicker.CategoryFont")) : FAppStyle::GetFontStyle(TEXT("Kismet.TypePicker.NormalFont")) )
			]
		];

	// Add a sub-menu indicator arrow to inform the user that there are sub-items to be displayed
	if (OnGetContent.IsBound())
	{
		HorizontalBox->AddSlot()
			.FillWidth(1.0f)
			.VAlign( VAlign_Center )
			.HAlign( HAlign_Right )
			[
				SNew( SBox )
				.Padding(FMargin(7,0,0,0))
				[
					SNew( SImage )
					.Image( FAppStyle::Get().GetBrush( "Menu.SubMenuIndicator" ) )
				]
			];
	}

	return ReturnWidget;
}

TSharedRef<SWidget> SVerseTypeSelector::CreateObjectReferenceWidget(FPinTypeTreeItem InItem, FEdGraphPinType& InPinType, const FSlateBrush* InIconBrush, FText InSimpleTooltip) const
{
	return SNew(SHorizontalBox)
		.ToolTip(IDocumentation::Get()->CreateToolTip(InSimpleTooltip, nullptr, *PinTypeSelectorStatics::BigTooltipDocLink, InPinType.PinCategory.ToString()))
		+SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(1.f)
		[
			SNew(SImage)
			.Image(InIconBrush)
			.ColorAndOpacity(Schema->GetPinTypeColor(InPinType))
		]
		+SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(1.f)
		[
			SNew(STextBlock)
			.Text(GetCategoryText(InPinType.PinCategory))
			.Font(FAppStyle::GetFontStyle(TEXT("Kismet.TypePicker.NormalFont")) )
		];
}

class SObjectReferenceWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS( SObjectReferenceWidget )
	{}
		SLATE_DEFAULT_SLOT( FArguments, Content )
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TWeakPtr< SMenuOwner > InMenuOwner)
	{
		MenuOwner = InMenuOwner;

		this->ChildSlot
		[
			InArgs._Content.Widget
		];
	}

	// SWidget interface
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent) override
	{
		if (MenuOwner.IsValid() && (KeyEvent.GetKey() == EKeys::Left || KeyEvent.GetKey() == EKeys::Escape))
		{
			MenuOwner.Pin()->CloseSummonedMenus();
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}
	// End of SWidget interface

private:
	TWeakPtr< SMenuOwner > MenuOwner;
};

TSharedRef<ITableRow> SVerseTypeSelector::GenerateObjectReferenceTreeRow(verse::Private::FObjectReferenceListItem InItem, const TSharedRef<STableViewBase>& OwnerTree)
{
	return SNew(SComboRow<verse::Private::FObjectReferenceListItem>, OwnerTree)
		[
			InItem->WidgetToDisplay.ToSharedRef()
		];
}

void SVerseTypeSelector::OnObjectReferenceSelectionChanged(verse::Private::FObjectReferenceListItem InItem, ESelectInfo::Type SelectInfo)
{
	if (SelectInfo != ESelectInfo::OnNavigation)
	{
		OnSelectPinType(InItem->PinTypeItem, InItem->PinCategory);
	}
}

TSharedRef< SWidget > SVerseTypeSelector::GetAllowedObjectTypes(FPinTypeTreeItem InItem)
{
	GenerateAllowedObjectTypesList(AllowedObjectReferenceTypes, InItem);

	TSharedRef<SListView<verse::Private::FObjectReferenceListItem>> ListView = SNew(SListView<verse::Private::FObjectReferenceListItem>)
		.ListItemsSource(&AllowedObjectReferenceTypes)
		.SelectionMode(ESelectionMode::Single)
		.OnGenerateRow(this, &SVerseTypeSelector::GenerateObjectReferenceTreeRow)
		.OnSelectionChanged(this, &SVerseTypeSelector::OnObjectReferenceSelectionChanged);

	WeakListView = ListView;

	if (AllowedObjectReferenceTypes.Num())
	{
		ListView->SetSelection(AllowedObjectReferenceTypes[0], ESelectInfo::OnNavigation);
	}

	return 
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		[
			SNew(SObjectReferenceWidget, PinTypeSelectorMenuOwner)
			[
				SNew(SListViewSelectorDropdownMenu<verse::Private::FObjectReferenceListItem>, nullptr, ListView)
				[
					ListView
				]
			]
		];
}

void SVerseTypeSelector::GenerateAllowedObjectTypesList(TArray<verse::Private::FObjectReferenceListItem>& OutList, FPinTypeTreeItem InItem) const
{
	OutList.Reset();

	// Do not force the pin type here, that causes a load of the Blueprint (if unloaded)
	FEdGraphPinType PinType = InItem->GetPinType(false);
	const FSlateBrush* IconBrush = FBlueprintEditorUtils::GetIconFromPin(PinType);

	FFormatNamedArguments Args;
	bool bIsNative = false;

	if (PinType.PinSubCategory != UEdGraphSchema_K2::PSC_Bitmask && PinType.PinSubCategoryObject.IsValid())
	{
		bIsNative = PinType.PinSubCategoryObject->IsNative() && PinType.PinSubCategoryObject != UBlueprint::StaticClass();
		Args.Add(TEXT("TypeName"), InItem->GetDescription());
	}

	uint8 PossibleObjectReferenceTypes = InItem->GetPossibleObjectReferenceTypes();

	// Per each object reference type, change the category to the type and add a menu entry (this will get the color to be correct)

	if (PossibleObjectReferenceTypes & static_cast<uint8>(EObjectReferenceType::ObjectReference))
	{
		PinType.PinCategory = UEdGraphSchema_K2::PC_Object;
		TSharedRef<SWidget> Widget = CreateObjectReferenceWidget(InItem, PinType, IconBrush, FText::Format(LOCTEXT("ObjectTooltip", "Reference an instanced object of type \'{TypeName}\'"), Args));
		verse::Private::FObjectReferenceListItem ObjectReferenceType = MakeShareable(new verse::Private::FObjectReferenceType(InItem, Widget, PinType.PinCategory));
		OutList.Add(ObjectReferenceType);
	}

	if (PossibleObjectReferenceTypes & static_cast<uint8>(EObjectReferenceType::ClassReference))
	{
		PinType.PinCategory = UEdGraphSchema_K2::PC_Class;
		TSharedRef<SWidget> Widget = CreateObjectReferenceWidget(InItem, PinType, IconBrush, FText::Format(LOCTEXT("ClassTooltip", "Reference a class inheriting from type \'{TypeName}\'"), Args));
		verse::Private::FObjectReferenceListItem ObjectReferenceType = MakeShareable(new verse::Private::FObjectReferenceType(InItem, Widget, PinType.PinCategory));
		OutList.Add(ObjectReferenceType);
	}

	if (PossibleObjectReferenceTypes & static_cast<uint8>(EObjectReferenceType::SoftObject))
	{
		FText FormatString = LOCTEXT("AssetTooltip", "Path to an instanced object of type \'{TypeName}\' which may not be loaded. Can be used to asynchronously load the asset.");
		if (!bIsNative)
		{
			FormatString = LOCTEXT("AssetBPTooltip", "Path to an instanced object of type \'{TypeName}\' which may not be loaded. The blueprint type itself will always be loaded, which can be expensive.");
		}

		PinType.PinCategory = UEdGraphSchema_K2::PC_SoftObject;
		TSharedRef<SWidget> Widget = CreateObjectReferenceWidget(InItem, PinType, IconBrush, FText::Format(FormatString, Args));
		verse::Private::FObjectReferenceListItem ObjectReferenceType = MakeShareable(new verse::Private::FObjectReferenceType(InItem, Widget, PinType.PinCategory));
		OutList.Add(ObjectReferenceType);
	}

	if (PossibleObjectReferenceTypes & static_cast<uint8>(EObjectReferenceType::SoftClass))
	{
		FText FormatString = LOCTEXT("ClassAssetTooltip", "Path to a class inheriting from type \'{TypeName}\' which may not be loaded. Can be utilized to asynchronously load the class.");
		if (!bIsNative)
		{
			FormatString = LOCTEXT("ClassAssetBPTooltip", "Path to a class inheriting from type \'{TypeName}\' which may not be loaded. The blueprint type itself will always be loaded, which can be expensive.");
		}

		PinType.PinCategory = UEdGraphSchema_K2::PC_SoftClass;
		TSharedRef<SWidget> Widget = CreateObjectReferenceWidget(InItem, PinType, IconBrush, FText::Format(FormatString, Args));
		verse::Private::FObjectReferenceListItem ObjectReferenceType = MakeShareable(new verse::Private::FObjectReferenceType(InItem, Widget, PinType.PinCategory));
		OutList.Add(ObjectReferenceType);
	}
}

void SVerseTypeSelector::OnSelectPinType(FPinTypeTreeItem InItem, FName InPinCategory)
{
	const FScopedTransaction Transaction( LOCTEXT("ChangeParam", "Change Parameter Type") );

	FEdGraphPinType NewTargetPinType = TargetPinType.Get();
	//Call delegate in order to notify pin type change is about to happen
	OnTypePreChanged.ExecuteIfBound(NewTargetPinType);

	const FEdGraphPinType& SelectionPinType = InItem->GetPinType(true);

	NewTargetPinType.PinCategory = InPinCategory;
	NewTargetPinType.PinSubCategory = SelectionPinType.PinSubCategory;
	NewTargetPinType.PinSubCategoryObject = SelectionPinType.PinSubCategoryObject;

	TypeComboButton->SetIsOpen(false);

	if (!Schema->SupportsPinTypeContainer(SchemaAction, NewTargetPinType, NewTargetPinType.ContainerType))
	{
		NewTargetPinType.ContainerType = EPinContainerType::None;
	}

	OnTypeChanged.ExecuteIfBound(NewTargetPinType);
}

void SVerseTypeSelector::OnTypeSelectionChanged(FPinTypeTreeItem Selection, ESelectInfo::Type SelectInfo)
{
	// When the user is navigating, do not act upon the selection change
	if(SelectInfo == ESelectInfo::OnNavigation)
	{
		// Unless mouse clicking on an item with a sub-menu, all attempts to auto-select should open the sub-menu
		TSharedPtr<SPinTypeRow> PinRow = StaticCastSharedPtr<SPinTypeRow>(TypeTreeView->WidgetFromItem(Selection));
		if (PinRow.IsValid() && PinTypeSelectorMenuOwner.IsValid())
		{
			PinTypeSelectorMenuOwner.Pin()->CloseSummonedMenus();
		}
		return;
	}

	// Only handle selection for non-read only items, since STreeViewItem doesn't actually support read-only
	if( Selection.IsValid() )
	{
		if( !Selection->bReadOnly )
		{
			// Unless mouse clicking on an item with a sub-menu, all attempts to auto-select should open the sub-menu
			TSharedPtr<SPinTypeRow> PinRow = StaticCastSharedPtr<SPinTypeRow>(TypeTreeView->WidgetFromItem(Selection));
			if (SelectInfo != ESelectInfo::OnMouseClick && PinRow.IsValid() && PinRow->HasSubMenu() && !PinRow->IsSubMenuOpen())
			{
				PinRow->RequestSubMenuToggle(true);
				FSlateApplication::Get().SetKeyboardFocus(WeakListView.Pin(), EFocusCause::SetDirectly);
			}
			else
			{
				OnSelectPinType(Selection, Selection->GetPossibleObjectReferenceTypes() == static_cast<uint8>(EObjectReferenceType::AllTypes)? UEdGraphSchema_K2::PC_Object : Selection->GetPinType(false).PinCategory);
			}
		}
		else
		{
			// Expand / contract the category, if applicable
			if( Selection->Children.Num() > 0 )
			{
				const bool bIsExpanded = TypeTreeView->IsItemExpanded(Selection);
				TypeTreeView->SetItemExpansion(Selection, !bIsExpanded);

				if(SelectInfo == ESelectInfo::OnMouseClick)
				{
					TypeTreeView->ClearSelection();
				}
			}
		}
	}
}

void SVerseTypeSelector::GetTypeChildren(FPinTypeTreeItem InItem, TArray<FPinTypeTreeItem>& OutChildren)
{
	OutChildren = InItem->Children;
}

TSharedRef<SWidget>	SVerseTypeSelector::GetMenuContent()
{
	TArray<FPinTypeTreeItem> DefaultExpandedPins;
	GetPinTypeTree.Execute(TypeTreeRoot, TypeTreeFilter, DefaultExpandedPins);

	// Remove types not supported by schema
	FilterUnsupportedTypes(TypeTreeRoot);

	if( !MenuContent.IsValid())
	{
		// Pre-build the tree view and search box as it is needed as a parameter for the context menu's container.
		SAssignNew(TypeTreeView, SVerseTypeTreeView)
			.TreeItemsSource(&FilteredTypeTreeRoot)
			.SelectionMode(ESelectionMode::Single)
			.OnGenerateRow( this, &SVerseTypeSelector::GenerateTypeTreeRow )
			.OnSelectionChanged( this, &SVerseTypeSelector::OnTypeSelectionChanged )
			.OnGetChildren(this, &SVerseTypeSelector::GetTypeChildren);

		SAssignNew(FilterTextBox, SSearchBox)
			.OnTextChanged( this, &SVerseTypeSelector::OnFilterTextChanged )
			.OnTextCommitted( this, &SVerseTypeSelector::OnFilterTextCommitted );

		TArray<TSharedPtr<SWidget>> CustomFilterOptionsWidgets;
		for(const TSharedPtr<IPinTypeSelectorFilter>& CustomFilter : CustomFilters)
		{
			if(CustomFilter.IsValid())
			{
				TSharedPtr<SWidget> CustomWidget = CustomFilter->GetFilterOptionsWidget();
				if(CustomWidget.IsValid())
				{
					CustomFilterOptionsWidgets.Add(CustomWidget);
				}
			}
		}

		TSharedPtr<SHorizontalBox> CustomWidgetContainer;
		TSharedPtr<SVerticalBox> TreeWrapper;

		MenuContent = SAssignNew(PinTypeSelectorMenuOwner, SMenuOwner)
			[
				SAssignNew(TreeWrapper, SVerticalBox)
				+SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNew(SListViewSelectorDropdownMenu<FPinTypeTreeItem>, FilterTextBox, TypeTreeView)
					[
						SNew( SVerticalBox )
						+SVerticalBox::Slot()
						.AutoHeight()
						.Padding(4.f, 4.f, 4.f, 4.f)
						[
							FilterTextBox.ToSharedRef()
						]
						+SVerticalBox::Slot()
							.AutoHeight()
							.Padding(4.f, 4.f, 4.f, 4.f)
							[
								SNew(SBox)
								.HeightOverride(TreeViewHeight)
								.WidthOverride(TreeViewWidth)
								[
									TypeTreeView.ToSharedRef()
								]
							]
						+SVerticalBox::Slot()
						.AutoHeight()
						.Padding(8.f, 0.f, 8.f, 4.f)
						[
							SNew(SBox)
							.Visibility(CustomFilterOptionsWidgets.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed)
							[
								SAssignNew(CustomWidgetContainer, SHorizontalBox)
								+SHorizontalBox::Slot()
								.VAlign(VAlign_Center)
								.FillWidth(1.f)
								[
									SNew(STextBlock)
									.Text(this, &SVerseTypeSelector::GetPinTypeItemCountText)
								]
							]
						]
					]
				]
			];

		static auto FindTreeItemForSubCategoryObject = [](const TArray<FPinTypeTreeItem>& TreeItems, const UObject* SubCategoryObject) -> FPinTypeTreeItem
		{
			if (!SubCategoryObject)
			{
				return nullptr;
			}

			for (const FPinTypeTreeItem& TreeItemCategory : TreeItems)
			{
				if (TreeItemCategory->GetPinType(false).PinCategory == UEdGraphSchema_K2::AllObjectTypes)
				{
					for (const FPinTypeTreeItem& TreeItem : TreeItemCategory->Children)
					{
						// Don't force load subcategory object, since the current pin's class
						// should already have been loaded if we get to this point anyway
						const bool bForceLoadedSubCategoryObject = false;
						if (TreeItem->GetPinType(bForceLoadedSubCategoryObject).PinSubCategoryObject == SubCategoryObject)
						{
							return TreeItem;
						}
					}

					// Objects should only be under the AllObjectTypes category, so once we've found that no need to keep looking
					break;
				}
			}

			return nullptr;
		};

		// If this pin type is an object type, then try to find its tree item (i.e. one with the same SubCategoryObject),
		// since we need a tree item to know which available reference types it has, to then build the list from
		const UObject* CurrentSubObject = TargetPinType.Get().PinSubCategoryObject.Get();
		FPinTypeTreeItem CurrentPinInfo = FindTreeItemForSubCategoryObject(TypeTreeRoot, CurrentSubObject);

		if (CurrentPinInfo)
		{
			GenerateAllowedObjectTypesList(CurrentPinAllowedObjectReferenceTypes, CurrentPinInfo);
			if (CurrentPinAllowedObjectReferenceTypes.Num() > 0)
			{
				TSharedRef<SListView<verse::Private::FObjectReferenceListItem>> ListView = SNew(SListView<verse::Private::FObjectReferenceListItem>)
					.ListItemsSource(&CurrentPinAllowedObjectReferenceTypes)
					.SelectionMode(ESelectionMode::Single)
					.OnGenerateRow(this, &SVerseTypeSelector::GenerateObjectReferenceTreeRow)
					.OnSelectionChanged(this, &SVerseTypeSelector::OnObjectReferenceSelectionChanged);

				TreeWrapper->AddSlot()
				.AutoHeight()
				[
					SNew(SVerticalBox)
					.Visibility_Lambda([this](){ return SearchText.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
					+SVerticalBox::Slot()
					.AutoHeight()
					.Padding(6.f, 4.f, 4.f, 2.f)
					[
						SNew(STextBlock)
							.Text(LOCTEXT("PinTypeSelector_ChangeReferenceTypeHeading", "Change to:"))
							.Font(FAppStyle::GetFontStyle(TEXT("Kismet.TypePicker.CategoryFont")))
							.ColorAndOpacity(FSlateColor::UseForeground())
					]
					+SVerticalBox::Slot()
					.AutoHeight()
					.Padding(4.f, 0.f, 4.f, 4.f)
					[
						// This is the same setup/styling as GetAllowedObjectTypes()
						SNew(SBorder)
						.BorderImage(FAppStyle::GetBrush("Menu.Background"))
						[
							SNew(SObjectReferenceWidget, PinTypeSelectorMenuOwner)
							[
								SNew(SListViewSelectorDropdownMenu<verse::Private::FObjectReferenceListItem>, nullptr, ListView)
								[
									ListView
								]
							]
						]
					]
				];
			}
		}

		if(CustomWidgetContainer.IsValid())
		{
			for(const TSharedPtr<SWidget>& CustomFilterOptionsWidget : CustomFilterOptionsWidgets)
			{
				CustomWidgetContainer->AddSlot()
				.VAlign(VAlign_Center)
				.AutoWidth()
				[
					CustomFilterOptionsWidget.ToSharedRef()
				];
			}
		}

		TypeComboButton->SetMenuContentWidgetToFocus(FilterTextBox);
	}
	else
	{
		// Clear the selection in such a way as to also clear the keyboard selector
		TypeTreeView->SetSelection(NULL, ESelectInfo::OnNavigation);
		TypeTreeView->ClearExpandedItems();
	}

	for (const FPinTypeTreeItem& PinToExpand : DefaultExpandedPins)
	{
		TypeTreeView->SetItemExpansion(PinToExpand, true);
	}

	// Clear the filter text box with each opening
	if( FilterTextBox.IsValid() )
	{
		FilterTextBox->SetText( FText::GetEmpty() );
	}

	return MenuContent.ToSharedRef();
}

TSharedRef<SWidget> SVerseTypeSelector::GetPinContainerTypeMenuContent()
{
	FMenuBuilder MenuBuilder(true, nullptr, nullptr, /*bCloseSelfOnly*/true);

	PinTypeSelectorStatics::PinTypes.Reset();
	
	PinTypeSelectorStatics::PinTypes.Add(MakeShared<EPinContainerType>(EPinContainerType::None));
	PinTypeSelectorStatics::PinTypes.Add(MakeShared<EPinContainerType>(EPinContainerType::Array));

	for (int32 i = PinTypeSelectorStatics::PinTypes.Num()-1; i >= 0; --i)
	{
		if (!Schema->SupportsPinTypeContainer(SchemaAction, TargetPinType.Get(), *PinTypeSelectorStatics::PinTypes[i].Get()))
		{
			PinTypeSelectorStatics::PinTypes.RemoveAt(i);
		}
	}	

	for (const TSharedPtr<EPinContainerType>& PinType : PinTypeSelectorStatics::PinTypes)
	{
		EPinContainerType PinContainerType = *PinType;
		FUIAction Action;
		Action.ExecuteAction.BindSP(this, &SVerseTypeSelector::OnContainerTypeSelectionChanged, PinContainerType);

		TSharedRef<SWidget> Widget =
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush(PinTypeSelectorStatics::Images[(int32)PinContainerType]))
				.ToolTip(IDocumentation::Get()->CreateToolTip(PinTypeSelectorStatics::Tooltips[(int32)PinContainerType], nullptr, *PinTypeSelectorStatics::BigTooltipDocLink, TEXT("Containers")))
				.ColorAndOpacity(this, &SVerseTypeSelector::GetTypeIconColor)
			]
			+ SHorizontalBox::Slot()
			.Padding(4.0f, 2.0f)
			[
				SNew(STextBlock)
				.Text(PinTypeSelectorStatics::Labels[(int32)PinContainerType])
			];

		MenuBuilder.AddMenuEntry(Action, Widget);
	}

	return MenuBuilder.MakeWidget();
}

template<typename T>
TOptional<T> FindBestMatch(FStringView SearchText, TArrayView<T> Container, TFunctionRef<FString(const T& ContainerItem)> ContainerElementTextExtractor)
{
	if (SearchText.IsEmpty())
	{
		return TOptional<T>();
	}

	if (Container.Num() == 0)
	{
		return TOptional<T>();
	}

	// Multiple candidates, pick one that is closest match.
	auto CalculateScore = [](FStringView SearchValue, FStringView CandidateValue)
	{
		if (CandidateValue.IsEmpty())
		{
			return 0.0f;
		}
		const float WorstCase = static_cast<float>(SearchValue.Len() + CandidateValue.Len());
		return 1.0f - (Algo::LevenshteinDistance(SearchValue, CandidateValue) / WorstCase);
	};

	const FString ObjectNameLowerCase = FString(SearchText).ToLower();

	int32 HighestScoreIndex = 0;
	float HighestScore = CalculateScore(ObjectNameLowerCase, ContainerElementTextExtractor(Container[0]).ToLower());

	for (int32 Index = 1; Index < Container.Num(); Index++)
	{
		const float Score = CalculateScore(ObjectNameLowerCase, ContainerElementTextExtractor(Container[Index]).ToLower());
		if (Score > HighestScore)
		{
			HighestScore = Score;
			HighestScoreIndex = Index;
		}
	}

	return Container[HighestScoreIndex];
}

//=======================================================================
// Search Support
void SVerseTypeSelector::OnFilterTextChanged(const FText& NewText)
{
	SearchText = NewText;
	NumFilteredPinTypeItems = NewText.IsEmpty() ? NumValidPinTypeItems : 0;
	FilteredTypeTreeRoot.Reset();

	FTopLevenshteinResult<FPinTypeTreeItem> TopLevenshteinResult;
	GetChildrenMatchingSearch(NewText, TypeTreeRoot, FilteredTypeTreeRoot, TopLevenshteinResult);
	TypeTreeView->RequestTreeRefresh();
	
	if (TopLevenshteinResult.IsSet())
	{
		TypeTreeView->SetSelection(TopLevenshteinResult.Item, ESelectInfo::OnNavigation);
		TypeTreeView->RequestScrollIntoView(TopLevenshteinResult.Item);
	}
}

void SVerseTypeSelector::OnFilterTextCommitted(const FText& NewText, ETextCommit::Type CommitInfo)
{
	if (CommitInfo == ETextCommit::OnEnter)
	{
		auto SelectedItems = TypeTreeView->GetSelectedItems();
		if (SelectedItems.Num() > 0)
		{
			TypeTreeView->SetSelection(SelectedItems[0]);
		}
	}
}

// helpers for dealing with the UEdGraphSchema_K2::FPinTypeTreeInfo tree:
namespace PinTypeSelectorImpl
{
	static void FilterUnsupportedTypesImpl(TArray<FPinTypeTreeItem>& ToFilter, const UEdGraphSchema* Schema, TWeakPtr<const FEdGraphSchemaAction> SchemaAction, const TArray<TSharedPtr<class IPinTypeSelectorFilter>>& CustomFilters);
	static int32 CountValidTreeItemsImpl(const TArray<FPinTypeTreeItem>& ToCount);
}

static void PinTypeSelectorImpl::FilterUnsupportedTypesImpl(TArray<FPinTypeTreeItem>& ToFilter, const UEdGraphSchema* Schema, TWeakPtr<const FEdGraphSchemaAction> SchemaAction, const TArray<TSharedPtr<class IPinTypeSelectorFilter>>& CustomFilters)
{
	const auto FilterFunction = [Schema, SchemaAction, &CustomFilters = CustomFilters](const FPinTypeTreeItem& Item)
	{
		const auto DoCustomFilter = [&CustomFilters = CustomFilters](const FPinTypeTreeItem& Item)
		{
			bool bCustomFilterMatches = true;
			for (const TSharedPtr<IPinTypeSelectorFilter>& CustomFilter : CustomFilters)
			{
				if (CustomFilter.IsValid())
				{
					bCustomFilterMatches &= CustomFilter->ShouldShowPinTypeTreeItem(Item);
				}
			}
			return bCustomFilterMatches;
		};

		const bool bSupportsType = (Item->Children.Num() != 0 ||
			(Schema->SupportsPinType(SchemaAction, Item->GetPinTypeNoResolve()) &&
			 DoCustomFilter(Item)));
		return !bSupportsType;
	};

	for (const FPinTypeTreeItem& Item : ToFilter)
	{
		if (Item->Children.Num() > 0)
		{
			FilterUnsupportedTypesImpl(Item->Children, Schema, SchemaAction, CustomFilters);
		}
	}

	ToFilter.SetNum(Algo::StableRemoveIf(ToFilter, FilterFunction));
}

static int32 PinTypeSelectorImpl::CountValidTreeItemsImpl(const TArray<FPinTypeTreeItem>& ToCount)
{
	int32 Count = Algo::CountIf(ToCount, [](const FPinTypeTreeItem& Item) { return !Item->bReadOnly; });
	for (const FPinTypeTreeItem& Item : ToCount)
	{
		Count += CountValidTreeItemsImpl(Item->Children);
	}
	return Count;
}

void SVerseTypeSelector::FilterUnsupportedTypes(TArray<FPinTypeTreeItem>& ToFilter)
{
	// Remove read-only root items if they have no children; there will be no subtree to select non read-only items from in that case
	int32 RootItemIndex = 0;
	while (RootItemIndex < TypeTreeRoot.Num())
	{
		FPinTypeTreeItem TypeTreeItemPtr = TypeTreeRoot[RootItemIndex];
		if (TypeTreeItemPtr.IsValid()
			&& TypeTreeItemPtr->bReadOnly
			&& TypeTreeItemPtr->Children.Num() == 0)
		{
			TypeTreeRoot.RemoveAt(RootItemIndex);
		}
		else
		{
			++RootItemIndex;
		}
	}

	PinTypeSelectorImpl::FilterUnsupportedTypesImpl(ToFilter, Schema, SchemaAction, CustomFilters);

	// count items after filtering invalid ones, set up the 'filtered view' to default to all the valid items:
	NumValidPinTypeItems = PinTypeSelectorImpl::CountValidTreeItemsImpl(ToFilter);
	NumFilteredPinTypeItems = NumValidPinTypeItems;
	FilteredTypeTreeRoot = TypeTreeRoot;
}

bool SVerseTypeSelector::GetChildrenMatchingSearch(const FText& InSearchText, const TArray<FPinTypeTreeItem>& UnfilteredList, TArray<FPinTypeTreeItem>& OutFilteredList, FTopLevenshteinResult<FPinTypeTreeItem>& OutTopLevenshteinResult)
{
	const bool bIsEmptySearch = InSearchText.IsEmpty();
	if (bIsEmptySearch)
	{
		OutFilteredList = UnfilteredList;
		return true;
	}

	FString TrimmedFilterString;
	TArray<FString> FilterTerms;
	TArray<FString> SanitizedFilterTerms;

	// Trim and sanitized the filter text (so that it more likely matches the action descriptions)
	TrimmedFilterString = FText::TrimPrecedingAndTrailing(InSearchText).ToString();

	// Tokenize the search box text into a set of terms; all of them must be present to pass the filter
	TrimmedFilterString.ParseIntoArray(FilterTerms, TEXT(" "), true);

	// Generate a list of sanitized versions of the strings
	for (int32 iFilters = 0; iFilters < FilterTerms.Num(); iFilters++)
	{
		FString EachString = FName::NameToDisplayString(FilterTerms[iFilters], false);
		EachString = EachString.Replace(TEXT(" "), TEXT(""));
		SanitizedFilterTerms.Add(EachString);
	}

	// Both of these should match!
	ensure(SanitizedFilterTerms.Num() == FilterTerms.Num());

	bool bReturnVal = false;

	for( const FPinTypeTreeItem& Item : UnfilteredList)
	{
		TArray<FPinTypeTreeItem> ValidChildren;
		const bool bHasChildrenMatchingSearch = GetChildrenMatchingSearch(InSearchText, Item->Children, ValidChildren, OutTopLevenshteinResult);
		bool bFilterMatches = true;

		// If children match the search filter, there's no need to do any additional checks
		if (!bHasChildrenMatchingSearch)
		{
			// but if they don't, we need to match the terms:
			const FString& LocalizedDescriptionString = Item->GetCachedDescriptionString();
			const FString& SourceDescriptionString = FTextInspector::GetSourceStringRef(Item->GetDescription());

			// Test both the localized and source strings for a match
			const FString MangledLocalizedDescriptionString = LocalizedDescriptionString.Replace(TEXT(" "), TEXT(""));
			const FString MangledSourceDescriptionString = (SourceDescriptionString != LocalizedDescriptionString) ? SourceDescriptionString.Replace(TEXT(" "), TEXT("")) : FString();

			for (int32 FilterIndex = 0; FilterIndex < FilterTerms.Num() && bFilterMatches; ++FilterIndex)
			{
				const bool bMatchesLocalizedTerm = MangledLocalizedDescriptionString.Contains(FilterTerms[FilterIndex]) || MangledLocalizedDescriptionString.Contains(SanitizedFilterTerms[FilterIndex]);
				const bool bMatchesSourceTerm = !MangledSourceDescriptionString.IsEmpty() && (MangledSourceDescriptionString.Contains(FilterTerms[FilterIndex]) || MangledSourceDescriptionString.Contains(SanitizedFilterTerms[FilterIndex]));
				bFilterMatches &= (bMatchesLocalizedTerm || bMatchesSourceTerm);
			}
		}

		if(bFilterMatches)
		{
			FPinTypeTreeItem NewInfo = MakeShared<UEdGraphSchema_K2::FPinTypeTreeInfo>(Item);
			NewInfo->Children = MoveTemp(ValidChildren);
			OutFilteredList.Add(NewInfo);

			// Skip anything with children, those are categories and we don't care about those.
			if (Item->Children.Num() == 0)
			{
				OutTopLevenshteinResult.CompareAndUpdate(TrimmedFilterString, NewInfo, Item->GetCachedDescriptionString());
			}

			if (TypeTreeView.IsValid())
			{
				TypeTreeView->SetItemExpansion(NewInfo, !bIsEmptySearch);
			}

			if (!NewInfo->bReadOnly)
			{
				++NumFilteredPinTypeItems;
			}

			bReturnVal = true;
		}
	}

	return bReturnVal;
}

FText SVerseTypeSelector::GetToolTipForComboBoxType() const
{
	FText EditText;
	if(IsEnabled())
	{
		EditText = LOCTEXT("PinTypeSelector", "Select the variable's type.\n");
	}
	else
	{
		EditText = LOCTEXT("PinTypeSelector_Disabled", "Cannot edit variable type when they are inherited from parent.\n");
	}

	return FText::Format(LOCTEXT("PrimaryTypeTwoLines", "{0}Current: {1} type"), EditText, GetTypeDescription(true));
}

FText SVerseTypeSelector::GetToolTipForArrayWidget() const
{
	if(IsEnabled())
	{
		return LOCTEXT("ArrayCheckBox", "Make this variable an array of selected type.");
	}

	return LOCTEXT("ArrayCheckBox_Disabled", "Cannot edit variable type while the variable is placed in a graph or inherited from parent.");
}

FText SVerseTypeSelector::GetToolTipForContainerWidget() const
{
	FText EditText;
	if (IsEnabled())
	{
		EditText = LOCTEXT("ContainerType", "Make this variable an array of selected type.");
	}
	else
	{
		EditText = LOCTEXT("ContainerType_Disabled", "Cannot edit variable type while the variable is placed in a graph or inherited from parent.");
	}

	FText ContainerTypeText;
	switch (TargetPinType.Get().ContainerType)
	{
	case EPinContainerType::Array:
		ContainerTypeText = LOCTEXT("ContainerTypeTooltip_Array", "Array");
		break;
	}
	return ContainerTypeText.IsEmpty() ? EditText : FText::Format(LOCTEXT("ContainerTypeTwoLines", "{0}\nContainer Type: {1}"), EditText, ContainerTypeText);
}

FText SVerseTypeSelector::GetPinTypeItemCountText() const
{
	if (NumFilteredPinTypeItems == 1)
	{
		return FText::Format(LOCTEXT("PinTypeItemCount_Single", "{0} item"), FText::AsNumber(NumFilteredPinTypeItems));
	}
	else
	{
		return FText::Format(LOCTEXT("PinTypeItemCount_Plural", "{0} items"), FText::AsNumber(NumFilteredPinTypeItems));
	}
}

void SVerseTypeSelector::OnMouseLeave( const FPointerEvent& MouseEvent )
{
	SCompoundWidget::OnMouseLeave(MouseEvent);
	bIsRightMousePressed = false;
}

void SVerseTypeSelector::OnCustomFilterChanged()
{
	// regenerate clean type treeroot:
	TArray<FPinTypeTreeItem> DefaultExpandedPins;
	GetPinTypeTree.Execute(TypeTreeRoot, TypeTreeFilter, DefaultExpandedPins);

	// apply new filters
	FilterUnsupportedTypes(TypeTreeRoot);

	// if any search text is present, apply that to the new FilteredTypeTreeRoot
	if(!SearchText.IsEmpty())
	{
		NumFilteredPinTypeItems = 0;
		FilteredTypeTreeRoot.Reset();

		FTopLevenshteinResult<FPinTypeTreeItem> TopLevenshteinResult;
		GetChildrenMatchingSearch(SearchText, TypeTreeRoot, FilteredTypeTreeRoot, TopLevenshteinResult);
		
		// FilteredTypeTreeRoot now up to date, we can refresh
		if (TypeTreeView.IsValid())
		{
			TypeTreeView->RequestTreeRefresh();
		}

		// and update focus:
		if (TopLevenshteinResult.IsSet())
		{
			TypeTreeView->SetSelection(TopLevenshteinResult.Item, ESelectInfo::OnNavigation);
			TypeTreeView->RequestScrollIntoView(TopLevenshteinResult.Item);
		}
	}
	else if (TypeTreeView.IsValid())
	{
		TypeTreeView->RequestTreeRefresh();
	}

	if (TypeTreeView.IsValid())
	{
		for (const FPinTypeTreeItem& PinToExpand : DefaultExpandedPins)
		{
			TypeTreeView->SetItemExpansion(PinToExpand, true);
		}
	}
}

#undef LOCTEXT_NAMESPACE
