// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BrushSettingsCustomization.h"

#include "DetailLayoutBuilder.h"
#include "PropertyRestriction.h"
#include "Engine/Texture2D.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "PropertyCustomizationHelpers.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Images/SImage.h"
#include "Styling/AppStyle.h"
#include "SWarningOrErrorBox.h"
#include "ScopedTransaction.h"
#include "InteractiveToolManager.h"
#include "MeshPaintMode.h"
#include "Components/SkeletalMeshComponent.h"
#include "MeshPaintHelpers.h"
#include "MeshPaintModeHelpers.h"
#include "MeshPaintingToolsetTypes.h"
#include "IDetailPropertyRow.h"
#include "MeshPaintStrokeToolBase.h"
#include "MeshTextureAssetStrokeTool.h"
#include "MeshTextureStrokeTool.h"
#include "AssetRegistry/AssetData.h"
#include "MeshVertexStrokeTool.h"
#include "MeshWorldChannelStrokeTool.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/NumericTypeInterface.h"
#include "ContentBrowserDelegates.h"
#include "GeometryCollection/GeometryCollectionComponent.h"

#define LOCTEXT_NAMESPACE "MeshPaintCustomization"

TSharedRef<SHorizontalBox> CreateColorChannelWidget(TSharedRef<IPropertyHandle> ChannelProperty)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			ChannelProperty->CreatePropertyValueWidget()
		]
	+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			ChannelProperty->CreatePropertyNameWidget()
		];
}


TSharedRef<IDetailCustomization> FMeshPaintModeSettingsCustomization::MakeInstance()
{
	return MakeShareable(new FMeshPaintModeSettingsCustomization);
}

void FMeshPaintModeSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	// A world channel view shows the channel being painted, the channel choices of the other tools don't apply to it.
	TSharedRef<IPropertyHandle> ColorViewMode = DetailLayout.GetProperty(TEXT("ColorViewMode"));
	const TFunction<bool()> IsWorldChannelTool = []()
	{
		UMeshPaintMode* Mode = UMeshPaintMode::GetMeshPaintMode();
		return Mode != nullptr && Cast<UMeshWorldChannelStrokeTool>(Mode->GetToolManager()->GetActiveTool(EToolSide::Left)) != nullptr;
	};
	if (IDetailPropertyRow* ColorViewModeRow = DetailLayout.EditDefaultProperty(ColorViewMode))
	{
		ColorViewModeRow->Visibility(TAttribute<EVisibility>::CreateLambda([IsWorldChannelTool]()
		{
			return IsWorldChannelTool() ? EVisibility::Collapsed : EVisibility::Visible;
		}));
	}
	DetailLayout.EditCategory(TEXT("Visualization")).AddCustomRow(LOCTEXT("ShowWorldChannelRow", "Show Channel"))
		.Visibility(TAttribute<EVisibility>::CreateLambda([IsWorldChannelTool]()
		{
			return IsWorldChannelTool() ? EVisibility::Visible : EVisibility::Collapsed;
		}))
		.NameContent()
		[
			SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(LOCTEXT("ShowWorldChannel", "Show Channel"))
				.ToolTipText(LOCTEXT("ShowWorldChannelTooltip", "Shows the channel being painted on every surface."))
		]
		.ValueContent()
		[
			SNew(SCheckBox)
				.IsChecked_Lambda([ColorViewMode]()
				{
					uint8 Value = 0;
					ColorViewMode->GetValue(Value);
					return Value != (uint8)EMeshPaintDataColorViewMode::Normal ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([ColorViewMode](const ECheckBoxState InState)
				{
					ColorViewMode->SetValue((uint8)(InState == ECheckBoxState::Checked ? EMeshPaintDataColorViewMode::RGB : EMeshPaintDataColorViewMode::Normal));
				})
		];

	IDetailCategoryBuilder& ResourceCategory = DetailLayout.EditCategory(TEXT("ResourceUsage"));
	ResourceCategory.SetSortOrder(0);

	ResourceCategory.AddCustomRow(LOCTEXT("SelectionStateRow", "Selection State"))
		.NameContent()
		[
			SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(LOCTEXT("SelectedComponentsName", "Selected Components"))
		]
		.ValueContent()
		[
			SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				[
					SNew(STextBlock)
						.Font(IDetailLayoutBuilder::GetDetailFont())
						.Text_Lambda([]() -> FText
						{
							const int32 NumSelectedComponents = UMeshPaintMode::GetMeshPaintMode()->GetSelectedComponents<UMeshComponent>().Num();
							return FText::Format(LOCTEXT("SelectionCount", "{0}"), FText::AsNumber(NumSelectedComponents));
						})
				]
				+ SHorizontalBox::Slot()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
				[
					SNew(SImage)
						.Image(FCoreStyle::Get().GetBrush("Icons.Warning"))
						.ColorAndOpacity(FLinearColor::Yellow)
						.Visibility_Lambda([this]()
						{
							FText Message;
							return UMeshPaintMode::GetMeshPaintMode()->GetSelectionWarning(Message) ? EVisibility::Visible : EVisibility::Hidden;
						})
						.ToolTipText_Lambda([this]()
						{
							FText Message;
							UMeshPaintMode::GetMeshPaintMode()->GetSelectionWarning(Message);
							return Message;
						})
				]
		];

	ResourceCategory.AddCustomRow(NSLOCTEXT("VertexPaintSettings", "VertexColorSizeRow", "Vertex Color Size"))
		.NameContent()
		[
			SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(NSLOCTEXT("VertexPaintSettings", "VertexColorSize", "Instance vertex color size"))
		]
		.ValueContent()
		[
			SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text_Lambda([]() -> FText
				{
					const uint32 SizeInKB = FMath::DivideAndRoundNearest(UMeshPaintMode::GetMeshPaintMode()->GetVertexDataSizeInBytes(), 1024u);
					return FText::Format(NSLOCTEXT("VertexPaintSettings", "VertexColorSizeValue", "{0} KB"), FText::AsNumber(SizeInKB));
				})
		];

	ResourceCategory.AddCustomRow(NSLOCTEXT("VertexPaintSettings", "TextureColorSizeRow", "Texture Resource Size"))
		.NameContent()
		[
			SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(NSLOCTEXT("VertexPaintSettings", "TextureColorSize", "Texture resource size"))
		]
		.ValueContent()
		[
			SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text_Lambda([]() -> FText
				{
					const uint32 SizeInKB = FMath::DivideAndRoundNearest(UMeshPaintMode::GetMeshPaintMode()->GetMeshPaintTextureResourceSizeInBytes(), 1024u);
					return FText::Format(NSLOCTEXT("VertexPaintSettings", "TextureColorSizeValue", "{0} KB"), FText::AsNumber(SizeInKB));
				})
		];

	ResourceCategory.AddCustomRow(NSLOCTEXT("VertexPaintSettings", "SharedAssetUsageRow", "Shared Asset Usage"))
		.Visibility(TAttribute<EVisibility>::CreateLambda([]() -> EVisibility
		{
			return UMeshPaintMode::GetMeshPaintMode()->GetMeshPaintTextureAssetUsageCount() > 0 ? EVisibility::Visible : EVisibility::Collapsed;
		}))
		.NameContent()
		[
			SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(NSLOCTEXT("VertexPaintSettings", "SharedAssetUsage", "Shared usage"))
		]
		.ValueContent()
		[
			SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text_Lambda([]() -> FText
				{
					const int32 UsageCount = UMeshPaintMode::GetMeshPaintMode()->GetMeshPaintTextureAssetUsageCount();
					return FText::Format(NSLOCTEXT("VertexPaintSettings", "SharedAssetUsageValue", "{0} components"), FText::AsNumber(UsageCount));
				})
		];
}


/** Adds the paint and erase color rows to a category, with a button on the paint row that swaps the two colors. */
static void AddPaintAndEraseColorRows(IDetailCategoryBuilder& InOutColorCategory, TSharedRef<IPropertyHandle> InPaintColor, TSharedRef<IPropertyHandle> InEraseColor, FOnClicked InOnSwapClicked)
{
	{
		TSharedPtr<SWidget> NameWidget;
		TSharedPtr<SWidget> ValueWidget;

		IDetailPropertyRow& PaintColorProp = InOutColorCategory.AddProperty(InPaintColor);
		PaintColorProp.GetDefaultWidgets(NameWidget, ValueWidget, false);
		FDetailWidgetRow& PaintRow = PaintColorProp.CustomWidget(true);
		PaintRow.NameContent()
		[
			NameWidget.ToSharedRef()
		];

		PaintRow.ValueContent()
		.MinDesiredWidth(250)
		.MaxDesiredWidth(0)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0)
			.HAlign(HAlign_Left)
			[
				SNew(SBox)
				.WidthOverride(250.f)
				[
					ValueWidget.ToSharedRef()
				]
			]
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Center)
			.AutoWidth()
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "HoverHintOnly")
				.ToolTipText(NSLOCTEXT("VertexPaintSettings", "SwapColors", "Swap Paint and Erase Colors"))
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.OnClicked(InOnSwapClicked)
				.ContentPadding(0)
				[
					SNew(SImage).Image(FAppStyle::GetBrush("MeshPaint.Swap"))
				]
			]
		];
	}
	{
		IDetailPropertyRow& EraseColorProp = InOutColorCategory.AddProperty(InEraseColor);

		TSharedPtr<SWidget> NameWidget;
		TSharedPtr<SWidget> ValueWidget;

		FDetailWidgetRow& Row = EraseColorProp.CustomWidget(true);
		Row.ValueContent().MinDesiredWidth(250 - 16.f);
		EraseColorProp.GetDefaultWidgets(NameWidget, ValueWidget, Row, false);
	}
}


/** Adds a row with a checkbox for each color channel a brush writes. */
static void AddColorChannelsRow(IDetailCategoryBuilder& InOutColorCategory, TConstArrayView<TSharedRef<IPropertyHandle>> InChannels)
{
	TSharedPtr<SHorizontalBox> ChannelsWidget;

	InOutColorCategory.AddCustomRow(NSLOCTEXT("VertexPaintSettings", "ChannelLabel", "Channels"))
	.NameContent()
	[
		SNew(STextBlock)
		.Text(NSLOCTEXT("VertexPaintSettings", "ChannelsLabel", "Channels"))
		.ToolTipText(NSLOCTEXT("VertexPaintSettings", "ChannelsToolTip", "Colors Channels which should be influenced during Painting."))
		.Font(IDetailLayoutBuilder::GetDetailFont())
	]
	.ValueContent()
	.MaxDesiredWidth(250.0f)
	[
		SAssignNew(ChannelsWidget, SHorizontalBox)
	];

	for (TSharedRef<IPropertyHandle> Channel : InChannels)
	{
		ChannelsWidget->AddSlot()
		.AutoWidth()
		.Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			CreateColorChannelWidget(Channel)
		];
	}
}


TSharedRef<IDetailCustomization> FTextureStrokePaintingSettingsCustomization::MakeInstance()
{
	return MakeShareable(new FTextureStrokePaintingSettingsCustomization);
}

void FTextureStrokePaintingSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	IDetailCategoryBuilder& ColorCategory = DetailLayout.EditCategory(TEXT("ColorPainting"));
	ColorCategory.SetSortOrder(1);
	IDetailCategoryBuilder& BrushCategory = DetailLayout.EditCategory(TEXT("Brush"));
	BrushCategory.SetSortOrder(2);
	IDetailCategoryBuilder& TextureCategory = DetailLayout.EditCategory(TEXT("TexturePainting"));
	TextureCategory.SetSortOrder(4);

	AddColorRows(DetailLayout, ColorCategory, UMeshTextureStrokeToolProperties::StaticClass());
	OverrideRadiusReset(DetailLayout);
}

TSharedRef<IDetailCustomization> FVertexColorStrokePaintingSettingsCustomization::MakeInstance()
{
	return MakeShareable(new FVertexColorStrokePaintingSettingsCustomization);
}

void FVertexColorStrokePaintingSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	IDetailCategoryBuilder& ColorCategory = DetailLayout.EditCategory(TEXT("ColorPainting"));
	ColorCategory.SetSortOrder(1);
	IDetailCategoryBuilder& BrushCategory = DetailLayout.EditCategory(TEXT("Brush"));
	BrushCategory.SetSortOrder(2);
	IDetailCategoryBuilder& VertexCategory = DetailLayout.EditCategory(TEXT("VertexPainting"));
	VertexCategory.SetSortOrder(3);

	AddColorRows(DetailLayout, ColorCategory, UMeshVertexColorStrokeToolProperties::StaticClass());
	OverrideRadiusReset(DetailLayout);
}

TSharedRef<IDetailCustomization> FVertexWeightStrokePaintingSettingsCustomization::MakeInstance()
{
	return MakeShareable(new FVertexWeightStrokePaintingSettingsCustomization);
}

void FVertexWeightStrokePaintingSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	IDetailCategoryBuilder& WeightCategory = DetailLayout.EditCategory(TEXT("WeightPainting"));
	WeightCategory.SetSortOrder(1);
	IDetailCategoryBuilder& BrushCategory = DetailLayout.EditCategory(TEXT("Brush"));
	BrushCategory.SetSortOrder(2);
	IDetailCategoryBuilder& VertexCategory = DetailLayout.EditCategory(TEXT("VertexPainting"));
	VertexCategory.SetSortOrder(3);

	OverrideRadiusReset(DetailLayout);
}

/** Shows and takes a radius for a value that is a logarithmic slider position. */
class FWorldChannelRadiusTypeInterface : public TDefaultNumericTypeInterface<float>
{
public:
	FWorldChannelRadiusTypeInterface(TFunction<float(float)> InRadiusToSlider, TFunction<float(float)> InSliderToRadius)
		: RadiusToSlider(MoveTemp(InRadiusToSlider))
		, SliderToRadius(MoveTemp(InSliderToRadius))
	{
	}

	virtual FString ToString(const float& InSlider) const override
	{
		return TDefaultNumericTypeInterface<float>::ToString(SliderToRadius(InSlider));
	}

	virtual TOptional<float> FromString(const FString& InString, const float& InExistingSlider) override
	{
		const TOptional<float> Typed = TDefaultNumericTypeInterface<float>::FromString(InString, SliderToRadius(InExistingSlider));
		return Typed.IsSet() ? TOptional<float>(RadiusToSlider(Typed.GetValue())) : Typed;
	}

private:
	TFunction<float(float)> RadiusToSlider;
	TFunction<float(float)> SliderToRadius;
};

TSharedRef<IDetailCustomization> FWorldChannelStrokePaintingSettingsCustomization::MakeInstance()
{
	return MakeShareable(new FWorldChannelStrokePaintingSettingsCustomization);
}

void FWorldChannelStrokePaintingSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	IDetailCategoryBuilder& ChannelCategory = DetailLayout.EditCategory(TEXT("Channel"));
	ChannelCategory.SetSortOrder(1);
	IDetailCategoryBuilder& BrushCategory = DetailLayout.EditCategory(TEXT("Brush"));
	BrushCategory.SetSortOrder(2);

	// The radius can go from small to very large on a large map. 
	//The number box works on a logarithmic slider position and shows and takes the radius.
	TArray<TWeakObjectPtr<UObject>> CustomizedObjects;
	DetailLayout.GetObjectsBeingCustomized(CustomizedObjects);
	UMeshWorldChannelStrokeToolProperties const* Properties = (CustomizedObjects.Num() == 1) ? Cast<UMeshWorldChannelStrokeToolProperties>(CustomizedObjects[0].Get()) : nullptr;
	TSharedRef<IPropertyHandle> Radius = DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UMeshPaintStrokeBrushProperties, Radius), UMeshPaintStrokeBrushProperties::StaticClass());
	IDetailPropertyRow* RadiusRow = DetailLayout.EditDefaultProperty(Radius);
	if (Properties != nullptr && RadiusRow != nullptr)
	{
		const float MaxRadius = Properties->MaxRadius;
		const float MinSliderRadius = FMath::Clamp(Properties->MinRadius, 0.1f, MaxRadius);
		// SetValue clamps to these, the class ones are the range of the mesh tools.
		Radius->SetInstanceMetaData(TEXT("ClampMin"), FString::SanitizeFloat(MinSliderRadius));
		Radius->SetInstanceMetaData(TEXT("ClampMax"), FString::SanitizeFloat(MaxRadius));

		const double LogRange = FMath::Loge((double)MaxRadius / (double)MinSliderRadius);
		const TFunction<float(float)> RadiusToSlider = [MinSliderRadius, LogRange](const float InRadius)
		{
			return LogRange > 0.0 ? (float)FMath::Clamp(FMath::Loge(FMath::Max((double)InRadius, (double)MinSliderRadius) / MinSliderRadius) / LogRange, 0.0, 1.0) : 1.0f;
		};
		const TFunction<float(float)> SliderToRadius = [MinSliderRadius, LogRange](const float InSlider)
		{
			return (float)(MinSliderRadius * FMath::Exp(LogRange * FMath::Clamp((double)InSlider, 0.0, 1.0)));
		};

		RadiusRow->CustomWidget()
			.NameContent()
			[
				Radius->CreatePropertyNameWidget()
			]
			.ValueContent()
			[
				SNew(SNumericEntryBox<float>)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.AllowSpin(true)
					.MinValue(0.0f)
					.MaxValue(1.0f)
					.MinSliderValue(0.0f)
					.MaxSliderValue(1.0f)
					.TypeInterface(MakeShared<FWorldChannelRadiusTypeInterface>(RadiusToSlider, SliderToRadius))
					.Value_Lambda([Radius, RadiusToSlider]()
					{
						float Value = 0.0f;
						return Radius->GetValue(Value) == FPropertyAccess::Success ? TOptional<float>(RadiusToSlider(Value)) : TOptional<float>();
					})
					.OnValueChanged_Lambda([Radius, SliderToRadius](const float InSlider)
					{
						Radius->SetValue(SliderToRadius(InSlider), EPropertyValueSetFlags::InteractiveChange);
					})
					.OnEndSliderMovement_Lambda([Radius, SliderToRadius](const float InSlider)
					{
						Radius->SetValue(SliderToRadius(InSlider));
					})
					.OnValueCommitted_Lambda([Radius, SliderToRadius](const float InSlider, ETextCommit::Type)
					{
						Radius->SetValue(SliderToRadius(InSlider));
					})
			];
	}

	// A warning icon beside the Trace Filter while it can't accept any hit, the tooltip says why.
	TSharedRef<IPropertyHandle> TraceFilter = DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UMeshWorldChannelStrokeToolProperties, TraceFilter));
	IDetailPropertyRow* TraceFilterRow = DetailLayout.EditDefaultProperty(TraceFilter);
	if (Properties != nullptr && TraceFilterRow != nullptr)
	{
		const TWeakObjectPtr<const UMeshWorldChannelStrokeToolProperties> WeakProperties(Properties);
		const TAttribute<FText> Warning = TAttribute<FText>::CreateLambda([WeakProperties]()
		{
			UMeshWorldChannelStrokeToolProperties const* Current = WeakProperties.Get();
			return Current != nullptr ? Current->TraceFilterWarning : FText::GetEmpty();
		});
		TraceFilterRow->CustomWidget()
			.NameContent()
			[
				TraceFilter->CreatePropertyNameWidget()
			]
			.ValueContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						TraceFilter->CreatePropertyValueWidget()
					]
				+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(SImage)
							.Image(FAppStyle::GetBrush(TEXT("Icons.WarningWithColor")))
							.ToolTipText(Warning)
							.Visibility_Lambda([Warning]()
							{
								return Warning.Get().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
							})
					]
			];
	}

	// Erase always goes to 0 and Smooth blurs, only Paint uses the target.
	TSharedRef<IPropertyHandle> Operation = DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UMeshWorldChannelStrokeToolProperties, Operation));
	TSharedRef<IPropertyHandle> TargetValue = DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UMeshWorldChannelStrokeToolProperties, TargetValue));
	if (IDetailPropertyRow* TargetValueRow = DetailLayout.EditDefaultProperty(TargetValue))
	{
		TargetValueRow->IsEnabled(TAttribute<bool>::CreateLambda([Operation]()
		{
			uint8 Value = 0;
			return Operation->GetValue(Value) == FPropertyAccess::Success && Value == (uint8)EMeshWorldChannelBrushOp::Paint;
		}));
	}

	OverrideRadiusReset(DetailLayout);
}

void FStrokePaintingSettingsCustomization::AddColorRows(IDetailLayoutBuilder& DetailLayout, IDetailCategoryBuilder& InOutColorCategory, UClass* InPropertiesClass)
{
	TSharedRef<IPropertyHandle> PaintColor = DetailLayout.GetProperty(TEXT("PaintColor"), InPropertiesClass);
	PaintColor->MarkHiddenByCustomization();
	TSharedRef<IPropertyHandle> EraseColor = DetailLayout.GetProperty(TEXT("EraseColor"), InPropertiesClass);
	EraseColor->MarkHiddenByCustomization();
	AddPaintAndEraseColorRows(InOutColorCategory, PaintColor, EraseColor, FOnClicked::CreateSP(this, &FStrokePaintingSettingsCustomization::OnSwapColorsClicked, PaintColor, EraseColor));

	TArray<TSharedRef<IPropertyHandle>> Channels;
	for (const FName ChannelName : { FName(TEXT("bWriteRed")), FName(TEXT("bWriteGreen")), FName(TEXT("bWriteBlue")), FName(TEXT("bWriteAlpha")) })
	{
		TSharedRef<IPropertyHandle> Channel = DetailLayout.GetProperty(ChannelName, InPropertiesClass);
		Channel->MarkHiddenByCustomization();
		Channels.Add(Channel);
	}
	AddColorChannelsRow(InOutColorCategory, Channels);
}

void FStrokePaintingSettingsCustomization::OverrideRadiusReset(IDetailLayoutBuilder& DetailLayout)
{
	// The reset of Radius sets the radius suggested for the current targets, which the tool keeps in SuggestedRadius.
	TSharedRef<IPropertyHandle> Radius = DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UMeshPaintStrokeBrushProperties, Radius), UMeshPaintStrokeBrushProperties::StaticClass());
	if (IDetailPropertyRow* RadiusRow = DetailLayout.EditDefaultProperty(Radius))
	{
		TArray<TWeakObjectPtr<UObject>> CustomizedObjects;
		DetailLayout.GetObjectsBeingCustomized(CustomizedObjects);
		TWeakObjectPtr<UMeshPaintStrokeBrushProperties> WeakProperties = CustomizedObjects.Num() == 1 ? Cast<UMeshPaintStrokeBrushProperties>(CustomizedObjects[0].Get()) : nullptr;

		RadiusRow->OverrideResetToDefault(FResetToDefaultOverride::Create(
			FIsResetToDefaultVisible::CreateLambda([WeakProperties](TSharedPtr<IPropertyHandle> InHandle)
			{
				UMeshPaintStrokeBrushProperties const* Properties = WeakProperties.Get();
				float Value = 0.0f;
				if (Properties == nullptr || !InHandle.IsValid() || InHandle->GetValue(Value) != FPropertyAccess::Success)
				{
					return false;
				}
				return !FMath::IsNearlyEqual(Value, Properties->SuggestedRadius, 1.e-3f);
			}),
			FResetToDefaultHandler::CreateLambda([WeakProperties](TSharedPtr<IPropertyHandle> InHandle)
			{
				UMeshPaintStrokeBrushProperties const* Properties = WeakProperties.Get();
				if (Properties == nullptr || !InHandle.IsValid())
				{
					return;
				}
				InHandle->SetValue(Properties->SuggestedRadius);
			})));
	}
}

FReply FStrokePaintingSettingsCustomization::OnSwapColorsClicked(TSharedRef<IPropertyHandle> InPaintColor, TSharedRef<IPropertyHandle> InEraseColor)
{
	// Through the property handles, so the swap is undoable and the details panel shows it at once.
	FString PaintValue;
	FString EraseValue;
	if (InPaintColor->GetValueAsFormattedString(PaintValue) == FPropertyAccess::Success && InEraseColor->GetValueAsFormattedString(EraseValue) == FPropertyAccess::Success)
	{
		const FScopedTransaction Transaction(NSLOCTEXT("MeshPaintSettings", "SwapColorsTransation", "Swap paint and erase colors"));
		InPaintColor->SetValueFromFormattedString(EraseValue);
		InEraseColor->SetValueFromFormattedString(PaintValue);
	}
	return FReply::Handled();
}


/**
 * Adds the UV channel row and the paint texture row of a texture asset paint tool, for the brush tool and the stroke tool alike.
 * @param InGetUVChannel			UV channel shown in the row.
 * @param InSetUVChannel			Writes a UV channel typed in the row. The bool is true when the value is committed.
 * @param InGetMinMaxUVChannels		X: UV channels every target has. Y: UV channels the target with the most has.
 */
static void AddTextureAssetRows(
	IDetailLayoutBuilder& InOutDetailLayout,
	IDetailCategoryBuilder& InOutTextureCategory,
	TSharedRef<IPropertyHandle> const& InUVChannel,
	TSharedRef<IPropertyHandle> const& InPaintTexture,
	FOnShouldFilterAsset const& InShouldFilterAsset,
	TFunction<int32()> InGetUVChannel,
	TFunction<void(int32, bool)> InSetUVChannel,
	TFunction<FIntPoint()> InGetMinMaxUVChannels)
{
	InOutDetailLayout.EditDefaultProperty(InUVChannel)->CustomWidget()
	.NameContent()
	[
		InUVChannel->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			SNew(SNumericEntryBox<int32>)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.AllowSpin(true)
			.Value_Lambda([InGetUVChannel]() -> int32
			{
				return InGetUVChannel();
			})
			.MinValue(0)
			.MaxValue_Lambda([InGetMinMaxUVChannels]() -> int32
			{
				return FMath::Max(0, InGetMinMaxUVChannels().Y - 1);
			})
			.OnValueChanged(SNumericEntryBox<int32>::FOnValueChanged::CreateLambda([InSetUVChannel](int32 Value)
			{
				InSetUVChannel(Value, false);
			}))
			.OnValueCommitted(SNumericEntryBox<int32>::FOnValueCommitted::CreateLambda([InSetUVChannel](int32 Value, ETextCommit::Type CommitType)
			{
				InSetUVChannel(Value, true);
			}))
		]
		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		[
			SNew(SImage)
			.Image(FCoreStyle::Get().GetBrush("Icons.Warning"))
			.ColorAndOpacity(FLinearColor::Yellow)
			.Visibility_Lambda([InGetUVChannel, InGetMinMaxUVChannels]()
			{
				const int32 UVChannel = InGetUVChannel();
				const int32 NumSafeUVChannels = InGetMinMaxUVChannels().X;
				const bool bIsSafe = UVChannel < NumSafeUVChannels;
				return bIsSafe ? EVisibility::Hidden : EVisibility::Visible;
			})
			.ToolTipText_Lambda([]()
			{
				return LOCTEXT("UVChannelWarning", "Some selected components do not support the selected UV channel.\nThey will not receive painting.");
			})
		]
	];

	InPaintTexture->MarkHiddenByCustomization();

	TSharedPtr<SHorizontalBox> TextureWidget;
	InOutTextureCategory.AddCustomRow(NSLOCTEXT("TexturePaintSetting", "TextureSearchString", "Texture"))
	.NameContent()
	[
		SNew(STextBlock)
		.Text(NSLOCTEXT("TexturePaintSettings", "PaintTextureLabel", "Paint Texture"))
		.ToolTipText(NSLOCTEXT("TexturePaintSettings", "PaintTextureToolTip", "Texture to Apply Painting to."))
		.Font(IDetailLayoutBuilder::GetDetailFont())
	]
	.ValueContent()
	.MaxDesiredWidth(250.0f)
	[
		SAssignNew(TextureWidget, SHorizontalBox)
	];

	/** Use a SObjectPropertyEntryBox to benefit from its functionality */
	TextureWidget->AddSlot()
	[
		SNew(SObjectPropertyEntryBox)
		.PropertyHandle(InPaintTexture)
		.AllowedClass(UTexture2D::StaticClass())
		.OnShouldFilterAsset(InShouldFilterAsset)
		.DisplayUseSelected(false)
		.ThumbnailPool(InOutDetailLayout.GetThumbnailPool())
	];
}

TSharedRef<IDetailCustomization> FTextureAssetStrokePaintingSettingsCustomization::MakeInstance()
{
	return MakeShareable(new FTextureAssetStrokePaintingSettingsCustomization);
}

void FTextureAssetStrokePaintingSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	// The color, brush and texture painting rows come from the customization of UMeshTextureStrokeToolProperties.
	IDetailCategoryBuilder& TextureCategory = DetailLayout.EditCategory(TEXT("TexturePainting"));

	// Vertex colors can only mirror mesh texture color painting.
	DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UMeshTextureStrokeToolProperties, bPropagateToVertexColor), UMeshTextureStrokeToolProperties::StaticClass())->MarkHiddenByCustomization();

	// The properties can be shown outside the mode, from a script for example. The rows then filter every asset out.
	TWeakObjectPtr<UMeshTextureAssetStrokeTool> WeakTool;
	UMeshPaintMode const* Mode = UMeshPaintMode::GetMeshPaintMode();
	if (Mode != nullptr && Mode->GetToolManager() != nullptr)
	{
		WeakTool = Cast<UMeshTextureAssetStrokeTool>(Mode->GetToolManager()->GetActiveTool(EToolSide::Left));
	}

	TSharedRef<IPropertyHandle> UVChannel = DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UMeshTextureAssetStrokeToolProperties, UVChannel));
	TSharedRef<IPropertyHandle> TextureProperty = DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UMeshTextureAssetStrokeToolProperties, PaintTexture));
	AddTextureAssetRows(
		DetailLayout,
		TextureCategory,
		UVChannel,
		TextureProperty,
		FOnShouldFilterAsset::CreateLambda([WeakTool](FAssetData const& InAssetData)
		{
			UMeshTextureAssetStrokeTool const* Tool = WeakTool.Get();
			return Tool == nullptr || Tool->ShouldFilterTextureAsset(InAssetData);
		}),
		[WeakTool]() -> int32
		{
			UMeshTextureAssetStrokeTool const* Tool = WeakTool.Get();
			return Tool != nullptr ? Tool->GetUVChannel() : 0;
		},
		[UVChannel](int32 Value, bool bInCommitted)
		{
			// Through the handle, so the change is undoable and the tool hears of it.
			UVChannel->SetValue(Value, bInCommitted ? EPropertyValueSetFlags::DefaultFlags : EPropertyValueSetFlags::InteractiveChange);
		},
		[WeakTool]() -> FIntPoint
		{
			UMeshTextureAssetStrokeTool const* Tool = WeakTool.Get();
			return Tool != nullptr ? Tool->GetMinMaxUVChannels() : FIntPoint::ZeroValue;
		});
}


#undef LOCTEXT_NAMESPACE
