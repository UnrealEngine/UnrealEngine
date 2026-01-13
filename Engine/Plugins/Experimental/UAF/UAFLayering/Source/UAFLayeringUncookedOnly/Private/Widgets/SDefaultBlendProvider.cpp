// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SDefaultBlendProvider.h"

#include "ISinglePropertyView.h"
#include "SlateOptMacros.h"
#include "Layers/UAFLayer.h"
#include "Layers/UAFLayerDefaultBlendProvider.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "UAFDefaultBlendProvider"

namespace UE::UAF::Layering
{
void SDefaultBlendProvider::Construct(const FArguments& InArgs)
{
	WeakLayer = InArgs._Layer;
	if (!ensureMsgf(WeakLayer.IsValid(), TEXT("Tried to create a SDefaultBlendProvider without a valid Layer")))
	{
		return;
	}
	
	FSinglePropertyParams DefaultPropertyArgs;
	DefaultPropertyArgs.NamePlacement = EPropertyNamePlacement::Hidden;
	DefaultPropertyArgs.bHideResetToDefault = true;
	DefaultPropertyArgs.bHideAssetThumbnail = true;
	
	TSharedRef<FDefaultLayerBlendStructureDataProvider> LayerBlendDataProvider = MakeShared<FDefaultLayerBlendStructureDataProvider>(&WeakLayer->GetLayerBlendProvider());
	
	// Generate single property views to display blend properties within the layer widget 
	TSharedPtr<ISinglePropertyView> LayerBlendModePropertyView = GenerateSinglePropertyView(GET_MEMBER_NAME_CHECKED(FUAFDefaultBlendProvider, BlendMode), LayerBlendDataProvider, DefaultPropertyArgs);
	TSharedPtr<ISinglePropertyView> LayerWeightPropertyView = GenerateSinglePropertyView(GET_MEMBER_NAME_CHECKED(FUAFDefaultBlendProvider, LayerWeight), LayerBlendDataProvider, DefaultPropertyArgs);

	TSharedPtr<ISinglePropertyView> LayerMaskPropertyView = GenerateSinglePropertyView(GET_MEMBER_NAME_CHECKED(FUAFDefaultBlendProvider, BlendMask), LayerBlendDataProvider, DefaultPropertyArgs);
	TSharedPtr<ISinglePropertyView> BlendCurvePropertyView = GenerateSinglePropertyView(GET_MEMBER_NAME_CHECKED(FUAFDefaultBlendProvider, BlendCurve), LayerBlendDataProvider, DefaultPropertyArgs);

	// Display the name for the following property views
	DefaultPropertyArgs.NamePlacement = EPropertyNamePlacement::Left;
	TSharedPtr<ISinglePropertyView> LayerEnabledPropertyView = GenerateSinglePropertyView(GET_MEMBER_NAME_CHECKED(FUAFDefaultBlendProvider, bLayerEnabled), LayerBlendDataProvider, DefaultPropertyArgs);
	TSharedPtr<ISinglePropertyView> LayerBlendInTimePropertyView = GenerateSinglePropertyView(GET_MEMBER_NAME_CHECKED(FUAFDefaultBlendProvider, LayerBlendInTime), LayerBlendDataProvider, DefaultPropertyArgs);
	TSharedPtr<ISinglePropertyView> LayerBlendOutTimePropertyView = GenerateSinglePropertyView(GET_MEMBER_NAME_CHECKED(FUAFDefaultBlendProvider, LayerBlendOutTime), LayerBlendDataProvider, DefaultPropertyArgs);

	ChildSlot
	[
		SNew(SSplitter)
		.Orientation(Orient_Horizontal)
		.PhysicalSplitterHandleSize(4.0f)
		.HitDetectionSplitterHandleSize(6.0f)
		+ SSplitter::Slot()
		.Value(0.3f)
		[
			SNew(SBox)
			.Padding(10.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.Padding(5.0f, 2.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("BlendModeLabel", "Blend Mode"))
				]
				+ SVerticalBox::Slot()
				.Padding(0.0f, 2.0f)
				[
					LayerBlendModePropertyView.ToSharedRef()
				]
				+ SVerticalBox::Slot()
				.Padding(0.0f, 2.0f)
				[
					LayerMaskPropertyView.ToSharedRef()
				]
			]

		]
		+ SSplitter::Slot()
		.Value(0.3f)
		[
			SNew(SBox)
			.Padding(10.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.Padding(5.0f, 2.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("WeightLabel", "Weight"))
				]
				+ SVerticalBox::Slot()
				.Padding(0.0f, 2.0f)
				[
					LayerWeightPropertyView.ToSharedRef()
				]
				+ SVerticalBox::Slot()
				.Padding(5.0f, 2.0f)
				[
					SNew(SEditableTextBox)
					.Text(FText::FromString(TEXT("Layer Debug Weight")))
					.IsEnabled(false)
				]
			]

		]
		+ SSplitter::Slot()
		.Value(0.4f)
		[
			SNew(SBox)
			.Padding(10.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.Padding(5.0f, 2.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("BlendSettingLabel", "Blend Settings"))
				]
				+ SVerticalBox::Slot()
				.Padding(0.0f, 2.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					[
						LayerEnabledPropertyView.ToSharedRef()
					]
					+ SHorizontalBox::Slot()
					[
						BlendCurvePropertyView.ToSharedRef()
					]

				]
				+ SVerticalBox::Slot()
				.Padding(0.0f, 2.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					[
						LayerBlendInTimePropertyView.ToSharedRef()
					]
					+ SHorizontalBox::Slot()
					[
						LayerBlendOutTimePropertyView.ToSharedRef()
					]

				]
			]

		]
	];
}

TSharedPtr<ISinglePropertyView> SDefaultBlendProvider::GenerateSinglePropertyView(const FName PropertyName, const TSharedRef<FDefaultLayerBlendStructureDataProvider> StructDataProvider, const FSinglePropertyParams& Params) const
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	TSharedPtr<ISinglePropertyView> GeneratedPropertyView = PropertyEditorModule.CreateSingleProperty(StructDataProvider.ToSharedPtr(), PropertyName, Params);
	GeneratedPropertyView->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda([this]
		{
			if (WeakLayer.IsValid())
			{
				WeakLayer->BroadcastModified(EAnimNextEditorDataNotifType::PropertyChanged);
			}
		}));

	return GeneratedPropertyView;
}
}

#undef LOCTEXT_NAMESPACE //UAFDefaultBlendProvider