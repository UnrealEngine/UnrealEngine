// Copyright Epic Games, Inc. All Rights Reserved.


#include "Layers/UAFBaseLayer.h"

#include "ISinglePropertyView.h"
#include "UAFLayeringStyle.h"
#include "Components/HorizontalBox.h"
#include "Layers/UAFLayerAssetProvider.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FUAFLayeringEditorModule"

UUAFBaseLayer::UUAFBaseLayer()
{
	SetLayerContentProvider(TInstancedStruct<FUAFLayerAssetProvider>::Make());
	LayerBlendProvider.Reset();
}

TSharedRef<SWidget> UUAFBaseLayer::CreateLayerWidget(TWeakPtr<const UE::UAF::Layering::SLayerStack> WeakLayerStackWidget)
{
	FSinglePropertyParams DefaultPropertyArgs;
	DefaultPropertyArgs.NamePlacement = EPropertyNamePlacement::Hidden;
	DefaultPropertyArgs.bHideResetToDefault = true;
	DefaultPropertyArgs.bHideAssetThumbnail = true;
	
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	const TSharedPtr<ISinglePropertyView> LayerCachedPoseNamePropertyView = PropertyEditorModule.CreateSingleProperty(this, GET_MEMBER_NAME_CHECKED(UUAFBaseLayer, LayerCachedPoseName), DefaultPropertyArgs);
	
	return SNew(SOverlay)
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		[
			SNew(SBorder)
				.BorderImage(FUAFLayeringStyle::Get().GetBrush(TEXT("Layer.Background")))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(5.0f, 10.f)
						[
							SNew(SVerticalBox)
								+ SVerticalBox::Slot()
								.AutoHeight()
								.Padding(10.0f, 0.0f)
								[
									SNew(STextBlock)
									.Text_Lambda([this]() -> FText
									{
										return FText::FromName(LayerName);
									})
								]
								+ SVerticalBox::Slot()
								.AutoHeight()
								.Padding(10.0f, 5.0f)
								[
									LayerContentProvider.IsValid() ? LayerContentProvider.GetMutable().CreateLayerContentWidget(this) : SNullWidget::NullWidget
								]
						]
					+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SVerticalBox)
							+SVerticalBox::Slot()
							.Padding(20.0f, 30.0f, 10.0f, 5.0f)
							.AutoHeight()
								[
									// Base Layer Cached Pose
									SNew(STextBlock)
										.Text(FText::FromString(TEXT("Base Cached Pose")))
								]
							+SVerticalBox::Slot()
							.Padding(20.0f, 2.0f)
							.AutoHeight()
								[
									SNew(SHorizontalBox)
									.Clipping(EWidgetClipping::ClipToBounds)
									+SHorizontalBox::Slot()
									.Padding(0.0f, 2.0f)
									.AutoWidth()
									[
										SNew(SImage)
										.Image(FUAFLayeringStyle::Get().GetBrush(TEXT("Layer.PoseIconSmall")))
									]
									+SHorizontalBox::Slot()
									.Padding(5.0f, 0.0f)
									[
										LayerCachedPoseNamePropertyView ? LayerCachedPoseNamePropertyView.ToSharedRef() : SNullWidget::NullWidget
									]
								]
						]
				]
		];
}

#undef LOCTEXT_NAMESPACE
