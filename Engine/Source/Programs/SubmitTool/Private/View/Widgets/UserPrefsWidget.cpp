// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UserPrefsWidget.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Models/SubmitToolUserPrefsRegistry.h"
#include "Styling/AppStyle.h"
#include "UObject/EnumProperty.h"
#include "UObject/StructOnScope.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "UserPrefsWidget"

void* SUserPrefsWidget::FPrefRow::GetValuePtr() const
{
	return Property->ContainerPtrToValuePtr<void>(GetContainer());
}

const void* SUserPrefsWidget::FPrefRow::GetDefaultValuePtr() const
{
	return Property->ContainerPtrToValuePtr<void>(Defaults->GetStructMemory());
}

bool SUserPrefsWidget::FPrefRow::IsDefault() const
{
	return Property->Identical(GetValuePtr(), GetDefaultValuePtr());
}

void SUserPrefsWidget::FPrefRow::ResetToDefault() const
{
	Property->CopyCompleteValue(GetValuePtr(), GetDefaultValuePtr());
}

void SUserPrefsWidget::Construct(const FArguments& InArgs)
{
	TSharedRef<SVerticalBox> CategoriesBox = SNew(SVerticalBox);
	for (const FCategory& Category : GatherCategories())
	{
		CategoriesBox->AddSlot()
			.AutoHeight()
			.Padding(0, 0, 0, 6)
			[
				MakeCategoryWidget(Category)
			];
	}

	ChildSlot
		[
			SNew(SBox)
			.WidthOverride(560.0f)
			.MaxDesiredHeight(640.0f)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
				.Padding(12)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0, 0, 0, 8)
					[
						SNew(SSearchBox)
						.HintText(LOCTEXT("SearchHint", "Search settings"))
						.OnTextChanged_Lambda([this](const FText& InText) { FilterText = InText.ToString(); })
					]
					+ SVerticalBox::Slot()
					.FillHeight(1.0f)
					[
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						[
							CategoriesBox
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0, 8, 0, 0)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Font(FAppStyle::GetFontStyle("SmallFont"))
							.ColorAndOpacity(FSlateColor::UseSubduedForeground())
							.AutoWrapText(true)
							.Text(LOCTEXT("SaveNote", "Changes apply immediately and are saved when this window closes."))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(8, 0, 4, 0)
						[
							SNew(SButton)
							.Text(LOCTEXT("ResetAll", "Reset All"))
							.ToolTipText(LOCTEXT("ResetAllTooltip", "Reset every setting in this window to its default."))
							.IsEnabled_Lambda([this]() { return !AreAllDefault(); })
							.OnClicked_Lambda([this]() { ResetAll(); return FReply::Handled(); })
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(SButton)
							.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
							.Text(LOCTEXT("Close", "Close"))
							.OnClicked(this, &SUserPrefsWidget::CloseWindow)
						]
					]
				]
			]
		];
}

SUserPrefsWidget::~SUserPrefsWidget()
{
	FSubmitToolUserPrefsRegistry::SaveAll();
}

bool SUserPrefsWidget::IsNoDisplay(const FProperty* Property)
{
	return Property->HasAnyPropertyFlags(CPF_AdvancedDisplay);
}

TArray<SUserPrefsWidget::FCategory> SUserPrefsWidget::GatherCategories()
{
	TArray<FCategory> Categories;
	for (const FSubmitToolUserPrefsRegistry::FStructEntry& Entry : FSubmitToolUserPrefsRegistry::GetStructs())
	{
		const TSharedRef<FStructOnScope> Defaults = MakeShared<FStructOnScope>(Entry.Struct);
		for (TFieldIterator<FProperty> It(Entry.Struct); It; ++It)
		{
			const FProperty* Property = *It;
			if (IsNoDisplay(Property))
			{
				continue;
			}

			const FSubmitToolUserPrefInfo* Info = FSubmitToolUserPrefsRegistry::FindInfo(Entry.Struct, Property);
			const FString CategoryName = Info != nullptr ? Info->Category : TEXT("General");

			TSharedRef<FPrefRow> Row = MakeShared<FPrefRow>();
			Row->Property = Property;
			Row->GetContainer = Entry.GetInstance;
			Row->Defaults = Defaults;
			Row->DisplayName = FText::FromString(FName::NameToDisplayString(Property->GetName(), Property->IsA<FBoolProperty>()));
			Row->Description = Info != nullptr ? FText::FromString(Info->Description) : FText::GetEmpty();
			AllRows.Add(Row);

			FCategory* Category = Categories.FindByPredicate([&CategoryName](const FCategory& Existing) { return Existing.Name == CategoryName; });
			if (Category == nullptr)
			{
				Category = &Categories.AddDefaulted_GetRef();
				Category->Name = CategoryName;
			}
			Category->Rows.Add(Row);
		}
	}

	return Categories;
}

TSharedRef<SWidget> SUserPrefsWidget::MakeCategoryWidget(const FCategory& Category)
{
	TSharedRef<SVerticalBox> RowsBox = SNew(SVerticalBox);
	for (const TSharedRef<FPrefRow>& Row : Category.Rows)
	{
		RowsBox->AddSlot()
			.AutoHeight()
			[
				MakeRowWidget(Row)
			];
	}

	return SNew(SExpandableArea)
		.BorderImage(FAppStyle::GetBrush("Brushes.Header"))
		.BodyBorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
		.HeaderPadding(FMargin(4.0f, 2.0f))
		.Padding(1.0f)
		.Visibility_Lambda([this, Rows = Category.Rows]()
			{
				return Rows.ContainsByPredicate([this](const TSharedRef<FPrefRow>& Row) { return PassesFilter(*Row); }) ? EVisibility::Visible : EVisibility::Collapsed;
			})
		.HeaderContent()
		[
			SNew(STextBlock)
			.Text(FText::FromString(Category.Name))
		]
		.BodyContent()
		[
			RowsBox
		];
}

TSharedRef<SWidget> SUserPrefsWidget::MakeRowWidget(const TSharedRef<FPrefRow>& Row)
{
	TSharedRef<SBorder> RowBorder = SNew(SBorder)
		.Padding(FMargin(8, 6))
		.ToolTipText(Row->Description)
		.Visibility_Lambda([this, Row]() { return PassesFilter(*Row) ? EVisibility::Visible : EVisibility::Collapsed; })
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(Row->DisplayName)
					.Font_Lambda([Row]() { return FAppStyle::GetFontStyle(Row->IsDefault() ? "NormalFont" : "NormalFontBold"); })
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0, 2, 0, 0)
				[
					SNew(STextBlock)
					.Text(Row->Description)
					.Font(FAppStyle::GetFontStyle("SmallFont"))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.AutoWrapText(true)
					.Visibility(Row->Description.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(12, 0, 0, 0)
			[
				SNew(SBox)
				.WidthOverride(180.0f)
				.HAlign(HAlign_Right)
				[
					MakeValueWidget(Row)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4, 0, 0, 0)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ToolTipText(LOCTEXT("ResetTooltip", "Reset to default"))
				.Visibility_Lambda([Row]() { return Row->IsDefault() ? EVisibility::Hidden : EVisibility::Visible; })
				.OnClicked_Lambda([Row]() { Row->ResetToDefault(); return FReply::Handled(); })
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Refresh"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		];

	TWeakPtr<SBorder> WeakRowBorder = RowBorder;
	RowBorder->SetBorderImage(TAttribute<const FSlateBrush*>::CreateLambda([WeakRowBorder]()
		{
			const TSharedPtr<SBorder> Border = WeakRowBorder.Pin();
			return Border.IsValid() && Border->IsHovered() ? FAppStyle::Get().GetBrush("ValidatorRow.Hovered") : FAppStyle::GetNoBrush();
		}));

	return RowBorder;
}

bool SUserPrefsWidget::PassesFilter(const FPrefRow& Row) const
{
	return FilterText.IsEmpty() || Row.DisplayName.ToString().Contains(FilterText) || Row.Description.ToString().Contains(FilterText);
}

bool SUserPrefsWidget::AreAllDefault() const
{
	return !AllRows.ContainsByPredicate([](const TSharedRef<FPrefRow>& Row) { return !Row->IsDefault(); });
}

void SUserPrefsWidget::ResetAll()
{
	for (const TSharedRef<FPrefRow>& Row : AllRows)
	{
		Row->ResetToDefault();
	}
}

FReply SUserPrefsWidget::CloseWindow()
{
	if (const TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(AsShared()))
	{
		Window->RequestDestroyWindow();
	}

	return FReply::Handled();
}

TSharedRef<SWidget> SUserPrefsWidget::MakeValueWidget(const TSharedRef<FPrefRow>& Row)
{
	const FProperty* Property = Row->Property;

	if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
	{
		return SNew(SCheckBox)
			.IsChecked_Lambda([Row, BoolProperty]() { return BoolProperty->GetPropertyValue(Row->GetValuePtr()) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([Row, BoolProperty](ECheckBoxState NewState) { BoolProperty->SetPropertyValue(Row->GetValuePtr(), NewState == ECheckBoxState::Checked); });
	}

	if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
	{
		return MakeEnumWidget(Row, EnumProperty->GetEnum(), EnumProperty->GetUnderlyingProperty());
	}

	if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property))
	{
		if (const UEnum* Enum = NumericProperty->GetIntPropertyEnum())
		{
			return MakeEnumWidget(Row, Enum, NumericProperty);
		}

		return SNew(SNumericEntryBox<double>)
			.MinDesiredValueWidth(100.0f)
			.Value_Lambda([Row, NumericProperty]() -> TOptional<double>
				{
					const void* ValuePtr = Row->GetValuePtr();
					if (NumericProperty->IsFloatingPoint())
					{
						return NumericProperty->GetFloatingPointPropertyValue(ValuePtr);
					}

					return IsUnsignedInteger(NumericProperty)
						? static_cast<double>(NumericProperty->GetUnsignedIntPropertyValue(ValuePtr))
						: static_cast<double>(NumericProperty->GetSignedIntPropertyValue(ValuePtr));
				})
			.OnValueCommitted_Lambda([Row, NumericProperty](double NewValue, ETextCommit::Type)
				{
					if (!FMath::IsFinite(NewValue))
					{
						return;
					}

					void* ValuePtr = Row->GetValuePtr();
					if (NumericProperty->IsFloatingPoint())
					{
						// Narrowing a large double to float would store infinity.
						const double Limit = NumericProperty->IsA<FFloatProperty>() ? static_cast<double>(TNumericLimits<float>::Max()) : TNumericLimits<double>::Max();
						NumericProperty->SetFloatingPointPropertyValue(ValuePtr, FMath::Clamp(NewValue, -Limit, Limit));
					}
					else
					{
						double MinValue = 0.0;
						double MaxValue = 0.0;
						GetIntegerRange(NumericProperty, MinValue, MaxValue);
						NumericProperty->SetIntPropertyValue(ValuePtr, static_cast<int64>(FMath::Clamp(FMath::RoundToDouble(NewValue), MinValue, MaxValue)));
					}
				});
	}

	if (const FStrProperty* StrProperty = CastField<FStrProperty>(Property))
	{
		return MakeTextWidget(
			[Row, StrProperty]() { return StrProperty->GetPropertyValue(Row->GetValuePtr()); },
			[Row, StrProperty](const FString& NewValue) { StrProperty->SetPropertyValue(Row->GetValuePtr(), NewValue); });
	}

	if (const FNameProperty* NameProperty = CastField<FNameProperty>(Property))
	{
		return MakeTextWidget(
			[Row, NameProperty]() { return NameProperty->GetPropertyValue(Row->GetValuePtr()).ToString(); },
			[Row, NameProperty](const FString& NewValue) { NameProperty->SetPropertyValue(Row->GetValuePtr(), FName(*NewValue)); });
	}

	if (const FTextProperty* TextProperty = CastField<FTextProperty>(Property))
	{
		return MakeTextWidget(
			[Row, TextProperty]() { return TextProperty->GetPropertyValue(Row->GetValuePtr()).ToString(); },
			[Row, TextProperty](const FString& NewValue) { TextProperty->SetPropertyValue(Row->GetValuePtr(), FText::FromString(NewValue)); });
	}

	// Structs, containers and anything else are edited in the same text format as the prefs file.
	return MakeTextWidget(
		[Row]()
		{
			FString Value;
			Row->Property->ExportTextItem_Direct(Value, Row->GetValuePtr(), nullptr, nullptr, PPF_None);
			return Value;
		},
		[Row](const FString& NewValue)
		{
			// Import into a copy so a parse failure leaves the live value untouched.
			const FProperty* Property = Row->Property;
			void* ValuePtr = Row->GetValuePtr();
			void* Scratch = FMemory::Malloc(Property->GetSize(), Property->GetMinAlignment());
			Property->InitializeValue(Scratch);
			Property->CopyCompleteValue(Scratch, ValuePtr);
			const TCHAR* ParseEnd = Property->ImportText_Direct(*NewValue, Scratch, nullptr, PPF_None);
			while (ParseEnd != nullptr && FChar::IsWhitespace(*ParseEnd))
			{
				++ParseEnd;
			}

			// Anything left unparsed means the text was not a whole value.
			if (ParseEnd != nullptr && *ParseEnd == TEXT('\0'))
			{
				Property->CopyCompleteValue(ValuePtr, Scratch);
			}
			Property->DestroyValue(Scratch);
			FMemory::Free(Scratch);
		});
}

TSharedRef<SWidget> SUserPrefsWidget::MakeEnumWidget(const TSharedRef<FPrefRow>& Row, const UEnum* Enum, const FNumericProperty* UnderlyingProperty)
{
	return SNew(SComboButton)
		.ButtonContent()
		[
			SNew(STextBlock)
			.Text_Lambda([Row, Enum, UnderlyingProperty]() { return GetEnumDisplayText(Enum, Enum->GetIndexByValue(UnderlyingProperty->GetSignedIntPropertyValue(Row->GetValuePtr()))); })
		]
		.OnGetMenuContent_Lambda([Row, Enum, UnderlyingProperty]()
			{
				FMenuBuilder MenuBuilder(true, nullptr);
				const int32 NumValues = Enum->ContainsExistingMax() ? Enum->NumEnums() - 1 : Enum->NumEnums();
				for (int32 Index = 0; Index < NumValues; ++Index)
				{
					const int64 Value = Enum->GetValueByIndex(Index);
					MenuBuilder.AddMenuEntry(
						GetEnumDisplayText(Enum, Index),
						FText::GetEmpty(),
						FSlateIcon(),
						FUIAction(FExecuteAction::CreateLambda([Row, UnderlyingProperty, Value]() { UnderlyingProperty->SetIntPropertyValue(Row->GetValuePtr(), Value); })));
				}
				return MenuBuilder.MakeWidget();
			});
}

TSharedRef<SWidget> SUserPrefsWidget::MakeTextWidget(TFunction<FString()> GetValue, TFunction<void(const FString&)> SetValue)
{
	return SNew(SEditableTextBox)
		.MinDesiredWidth(180.0f)
		.Text_Lambda([GetValue = MoveTemp(GetValue)]() { return FText::FromString(GetValue()); })
		.OnTextCommitted_Lambda([SetValue = MoveTemp(SetValue)](const FText& NewText, ETextCommit::Type) { SetValue(NewText.ToString()); });
}

bool SUserPrefsWidget::IsUnsignedInteger(const FNumericProperty* Property)
{
	return Property->IsA<FByteProperty>() || Property->IsA<FUInt16Property>() || Property->IsA<FUInt32Property>() || Property->IsA<FUInt64Property>();
}

void SUserPrefsWidget::GetIntegerRange(const FNumericProperty* Property, double& OutMin, double& OutMax)
{
	// Past 2^53 a double no longer holds every integer, and past int64 the cast is undefined.
	constexpr double DoubleIntegerLimit = 9007199254740992.0;

	const bool bUnsigned = IsUnsignedInteger(Property);
	const int32 Bits = Property->GetElementSize() * 8;
	if (Bits >= 64)
	{
		OutMin = bUnsigned ? 0.0 : -DoubleIntegerLimit;
		OutMax = DoubleIntegerLimit;
		return;
	}

	const double Range = FMath::Pow(2.0, static_cast<double>(Bits));
	OutMin = bUnsigned ? 0.0 : -Range / 2.0;
	OutMax = bUnsigned ? Range - 1.0 : Range / 2.0 - 1.0;
}

FText SUserPrefsWidget::GetEnumDisplayText(const UEnum* Enum, int32 Index)
{
	// UMETA(DisplayName) is metadata, which Program builds do not have.
	return FText::FromString(FName::NameToDisplayString(Enum->GetNameStringByIndex(Index), false));
}

#undef LOCTEXT_NAMESPACE
