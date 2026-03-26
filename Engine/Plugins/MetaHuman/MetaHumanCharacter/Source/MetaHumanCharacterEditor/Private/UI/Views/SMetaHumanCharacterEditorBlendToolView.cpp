// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorBlendToolView.h"

#include "AssetThumbnail.h"
#include "ClassIconFinder.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Engine/Texture2D.h"
#include "ImageCoreUtils.h"
#include "ImageUtils.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "Slate/DeferredCleanupSlateBrush.h"
#include "Tools/MetaHumanCharacterEditorFaceEditingTools.h"
#include "Tools/MetaHumanCharacterEditorBodyEditingTools.h"
#include "Tools/MetaHumanCharacterEditorToolTargetUtil.h"
#include "UI/Widgets/SMetaHumanCharacterEditorBlendToolPanel.h"
#include "UI/Widgets/SMetaHumanCharacterEditorToolPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "SWarningOrErrorBox.h"
#include "ObjectTools.h"

#include "Misc/ObjectThumbnail.inl"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorBlendToolView"

namespace UE::MetaHuman::Private
{
	static const FName HeadAndBodyBlendToolViewNameID = FName(TEXT("HeadAndBodyBlendToolView"));

	UTexture2D* ThumbnailToTexture(const FObjectThumbnail* InThumbnailObject)
	{
		if (InThumbnailObject)
		{
			return UTexture2D::CreateTransient(
				InThumbnailObject->GetImageWidth(),
				InThumbnailObject->GetImageHeight(),
				FImageCoreUtils::GetPixelFormatForRawImageFormat(InThumbnailObject->GetImage().Format),
				NAME_None,
				InThumbnailObject->GetUncompressedImageData()); // This will decompress thumbnail image data, if necessary
		}

		return nullptr;
	}

	UTexture2D* LoadThumbnailAsTextureFromAssetData(const FAssetData& InAssetData, EMetaHumanCharacterThumbnailCameraPosition InCameraPosition)
	{
		UTexture2D* Texture = nullptr;
		const FString ObjectPath = InAssetData.GetObjectPathString();
		const FName ThumbnailPath = UMetaHumanCharacter::GetThumbnailPathInPackage(ObjectPath, InCameraPosition);
		FThumbnailMap ThumbnailMap;
		ThumbnailTools::ConditionallyLoadThumbnailsForObjects({ ThumbnailPath }, ThumbnailMap);

		if (FObjectThumbnail* ThumbnailObject = ThumbnailMap.Find(ThumbnailPath))
		{
			return ThumbnailToTexture(ThumbnailObject);
		}

		return Texture;
	}
}

FName SMetaHumanCharacterEditorHeadAndBodyBlendToolView::BodyBlendAssetsSlotName(TEXT("Body Blend"));

void SMetaHumanCharacterEditorBlendToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorMeshBlendTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);
}

FMetaHumanCharacterAssetViewsPanelStatus SMetaHumanCharacterEditorBlendToolView::GetAssetViewsPanelStatus() const
{
	FMetaHumanCharacterAssetViewsPanelStatus Status;

	const TSharedPtr<SMetaHumanCharacterEditorAssetViewsPanel> AssetViewsPanel = BlendToolPanel.IsValid() ? BlendToolPanel->GetAssetViewsPanel() : nullptr;
	if (AssetViewsPanel.IsValid())
	{
		Status = AssetViewsPanel->GetAssetViewsPanelStatus();
	}

	Status.ToolViewName = GetToolViewNameID();
	return Status;
}

void SMetaHumanCharacterEditorBlendToolView::SetAssetViewsPanelStatus(const FMetaHumanCharacterAssetViewsPanelStatus& Status)
{
	const TSharedPtr<SMetaHumanCharacterEditorAssetViewsPanel> AssetViewsPanel = BlendToolPanel.IsValid() ? BlendToolPanel->GetAssetViewsPanel() : nullptr;
	if (AssetViewsPanel.IsValid() && Status.ToolViewName == GetToolViewNameID())
	{
		AssetViewsPanel->UpdateAssetViewsPanelStatus(Status);
	}
}

TArray<FMetaHumanCharacterAssetViewStatus> SMetaHumanCharacterEditorBlendToolView::GetAssetViewsStatusArray() const
{
	TArray<FMetaHumanCharacterAssetViewStatus> StatusArray;
	
	const TSharedPtr<SMetaHumanCharacterEditorAssetViewsPanel> AssetViewsPanel = BlendToolPanel.IsValid() ? BlendToolPanel->GetAssetViewsPanel() : nullptr;
	if (AssetViewsPanel.IsValid())
	{
		StatusArray = AssetViewsPanel->GetAssetViewsStatusArray();
	}

	return StatusArray;
}

void SMetaHumanCharacterEditorBlendToolView::SetAssetViewsStatus(const TArray<FMetaHumanCharacterAssetViewStatus>& StatusArray)
{
	const TSharedPtr<SMetaHumanCharacterEditorAssetViewsPanel> AssetViewsPanel = BlendToolPanel.IsValid() ? BlendToolPanel->GetAssetViewsPanel() : nullptr;
	if (AssetViewsPanel.IsValid() && !StatusArray.IsEmpty())
	{
		AssetViewsPanel->UpdateAssetViewsStatus(StatusArray);
	}
}

UInteractiveToolPropertySet* SMetaHumanCharacterEditorBlendToolView::GetToolProperties() const
{
	if (const UMetaHumanCharacterEditorFaceTool* FaceTool = Cast<UMetaHumanCharacterEditorFaceTool>(Tool); IsValid(FaceTool))
	{
		return FaceTool->GetHeadAndBodyParameterProperties();
	}

	return nullptr;
}

void SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemDropped(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent, int32 InItemIndex)
{
	// TODO: implementing the logic to work when an item is dropped in the blend tool
	UMetaHumanCharacterEditorMeshBlendTool* BlendTool = Cast<UMetaHumanCharacterEditorMeshBlendTool>(Tool);
	TSharedPtr<FAssetDragDropOp> AssetDragDropOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
	if (AssetDragDropOperation.IsValid())
	{
		const TArray<FAssetData>& AssetsData = AssetDragDropOperation->GetAssets();
		if (!AssetsData.IsEmpty())
		{
			const FAssetData& DroppedAssetData = AssetsData[0];
			if (UMetaHumanCharacter* Character = Cast<UMetaHumanCharacter>(DroppedAssetData.GetAsset()))
			{
				BlendTool->AddMetaHumanCharacterPreset(Character, InItemIndex);
			}
		}
	}
}

void SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemDeleted(int32 InItemIndex)
{
	UMetaHumanCharacterEditorMeshBlendTool* BlendTool = Cast<UMetaHumanCharacterEditorMeshBlendTool>(Tool);
	if (BlendTool)
	{
		BlendTool->RemoveMetaHumanCharacterPreset(InItemIndex);
	}
}

void SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemActivated(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item)
{
	UMetaHumanCharacterEditorMeshBlendTool* BlendTool = Cast<UMetaHumanCharacterEditorMeshBlendTool>(Tool);
	if (BlendTool && Item.IsValid())
	{
		const FAssetData AssetData = Item->AssetData;
		if (UMetaHumanCharacter* Character = Cast<UMetaHumanCharacter>(AssetData.GetAsset()))
		{
			BlendTool->BlendToMetaHumanCharacterPreset(Character);
		}
	}
}

SLATE_IMPLEMENT_WIDGET(SMetaHumanCharacterEditorHeadAndBodyBlendToolView)
void SMetaHumanCharacterEditorHeadAndBodyBlendToolView::PrivateRegisterAttributes(FSlateAttributeInitializer& InAttributeInitializer)
{
}

void SMetaHumanCharacterEditorHeadAndBodyBlendToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorMeshBlendTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);
}

const FName& SMetaHumanCharacterEditorHeadAndBodyBlendToolView::GetToolViewNameID() const
{
	return UE::MetaHuman::Private::HeadAndBodyBlendToolViewNameID;
}

void SMetaHumanCharacterEditorHeadAndBodyBlendToolView::MakeToolView()
{
	if (ToolViewScrollBox.IsValid())
	{
		ToolViewScrollBox->AddSlot()
			.VAlign(VAlign_Top)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateBlendToolViewBlendPanelSection()
				]

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateParametersViewSection()
				]

				+ SVerticalBox::Slot()
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Bottom)
				.Padding(4.f)
				.AutoHeight()
				[
					CreateHeadParametersViewSection()
				]

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateBodyParametersViewSection()
				]
			];
	}
}

TSharedRef<SWidget> SMetaHumanCharacterEditorHeadAndBodyBlendToolView::CreateParametersViewSection()
{
	const UMetaHumanCharacterEditorMeshEditingTool* MeshTool = Cast<UMetaHumanCharacterEditorMeshEditingTool>(Tool);
	if (!IsValid(MeshTool))
	{
		return SNullWidget::NullWidget;
	}

	UMetaHumanCharacterEditorMeshEditingToolProperties* ManipulatorProperties = Cast<UMetaHumanCharacterEditorMeshEditingToolProperties>(MeshTool->GetMeshEditingToolProperties());
	if (!IsValid(ManipulatorProperties))
	{
		return SNullWidget::NullWidget;
	}

	UMetaHumanCharacterEditorHeadAndBodyBlendToolProperties* BlendToolProperties = GetBodyBlendToolProperties();
	if (!IsValid(BlendToolProperties))
	{
		return SNullWidget::NullWidget;
	}

	FProperty* SizeProperty = UMetaHumanCharacterEditorMeshEditingToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshEditingToolProperties, Size));
	FProperty* ShowManipulatorsProperty = UMetaHumanCharacterEditorHeadAndBodyBlendToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorHeadAndBodyBlendToolProperties, bShowManipulators));

	return
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("BodyBlendToolParametersSection", "Parameters"))
		.Visibility(this, &SMetaHumanCharacterEditorHeadAndBodyBlendToolView::GetBodyBlendSubToolVisibility)
		.Content()
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(LOCTEXT("ManipulatorSize", "Manipulator Size"), SizeProperty, ManipulatorProperties)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				CreatePropertyCheckBoxWidget(ShowManipulatorsProperty->GetDisplayNameText(), ShowManipulatorsProperty, BlendToolProperties)
			]
		];
}

TSharedRef<SWidget> SMetaHumanCharacterEditorHeadAndBodyBlendToolView::CreateHeadParametersViewSection()
{
	const UMetaHumanCharacterEditorMeshEditingTool* MeshTool = Cast<UMetaHumanCharacterEditorMeshEditingTool>(Tool);
	const UMetaHumanCharacterEditorFaceTool* FaceTool = Cast<UMetaHumanCharacterEditorFaceTool>(Tool);
	if (!IsValid(MeshTool) || !IsValid(FaceTool))
	{
		return SNullWidget::NullWidget;
	}

	UMetaHumanCharacterEditorMeshEditingToolProperties* ManipulatorProperties = Cast<UMetaHumanCharacterEditorMeshEditingToolProperties>(MeshTool->GetMeshEditingToolProperties());
	UMetaHumanCharacterEditorHeadAndBodyParameterProperties* HeadParameterProperties = Cast<UMetaHumanCharacterEditorHeadAndBodyParameterProperties>(FaceTool->GetHeadAndBodyParameterProperties());
	UMetaHumanCharacterEditorHeadAndBodyBlendToolProperties* BlendToolProperties = GetBodyBlendToolProperties();
	if (!IsValid(ManipulatorProperties) || !HeadParameterProperties || !IsValid(BlendToolProperties))
	{
		return SNullWidget::NullWidget;
	}

	FProperty* SymmetricProperty = UMetaHumanCharacterEditorMeshEditingToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshEditingToolProperties, bSymmetricModeling));
	FProperty* FaceBlendOptionsProperty = UMetaHumanCharacterEditorHeadAndBodyBlendToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorHeadAndBodyBlendToolProperties, FaceBlendOptions));
	FProperty* DeltaProperty = UMetaHumanCharacterEditorHeadAndBodyParameterProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorHeadAndBodyParameterProperties, FaceDelta));
	FProperty* HeadScaleProperty = UMetaHumanCharacterEditorHeadAndBodyParameterProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorHeadAndBodyParameterProperties, HeadScale));

	TSharedRef<SVerticalBox> ContentBox = SNew(SVerticalBox);

	ContentBox->AddSlot()
		.MinHeight(24.f)
		.Padding(2.f, 0.f)
		.AutoHeight()
		[
			CreatePropertyComboBoxWidget<EBlendOptions>(FaceBlendOptionsProperty->GetDisplayNameText(), BlendToolProperties->FaceBlendOptions, FaceBlendOptionsProperty, BlendToolProperties)
		];

	ContentBox->AddSlot()
		.AutoHeight()
		[
			CreatePropertyCheckBoxWidget(SymmetricProperty->GetDisplayNameText(), SymmetricProperty, ManipulatorProperties)
		];

	ContentBox->AddSlot()
		.AutoHeight()
		[
			CreatePropertySpinBoxWidget(LOCTEXT("FaceDelta", "Delta"), DeltaProperty, HeadParameterProperties)
		];

	ContentBox->AddSlot()
		.AutoHeight()
		[
			CreatePropertySpinBoxWidget(HeadScaleProperty->GetDisplayNameText(), HeadScaleProperty, HeadParameterProperties)
		];

	ContentBox->AddSlot()
		.Padding(4.f)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "FlatButton.Default")
			.ForegroundColor(FLinearColor::White)
			.OnClicked(this, &SMetaHumanCharacterEditorHeadAndBodyBlendToolView::OnResetHeadButtonClicked)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ToolTipText(LOCTEXT("BodyViewResetFaceToolTip", "Reverts the face back to default."))
			[
				SNew(STextBlock)
				.Text(LOCTEXT("BodyViewResetFace", "Reset Head Parameters"))
				.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
			]
		];

	ContentBox->AddSlot()
		.Padding(4.f)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "FlatButton.Default")
			.ForegroundColor(FLinearColor::White)
			.OnClicked(this, &SMetaHumanCharacterEditorHeadAndBodyBlendToolView::OnResetNeckButtonClicked)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ToolTipText(LOCTEXT("BodyViewResetFaceNeckToolTip", "Reverts the neck region and aligns it to the body."))
			[
				SNew(STextBlock)
				.Text(LOCTEXT("BodyViewResetFaceNeck", "Align Neck to Body"))
				.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
			]
		];

	return
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("BodyBlendToolHeadParametersSection", "Head Blend Settings"))
		.Content()
		[
			ContentBox
		];
}

TSharedRef<SWidget> SMetaHumanCharacterEditorHeadAndBodyBlendToolView::CreateBlendToolViewBlendPanelSection()
{
	UMetaHumanCharacterEditorMeshBlendTool* BlendTool = Cast<UMetaHumanCharacterEditorMeshBlendTool>(Tool);
	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(BlendTool->GetTarget());

	return 
		SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SMetaHumanCharacterEditorToolPanel)
			.Label(LOCTEXT("BodyBlendSectionLabel", "Blend Preset Selection"))
			.Visibility(this, &SMetaHumanCharacterEditorHeadAndBodyBlendToolView::GetBodyBlendSubToolVisibility)
			.Content()
			[
				SNew(SVerticalBox)

				// Presets tile view section
				+ SVerticalBox::Slot()
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				.Padding(4.f)
				.AutoHeight()
				[
					SAssignNew(BlendToolPanel, SMetaHumanCharacterEditorBlendToolPanel, Character)
					.VirtualFolderSlotName(BodyBlendAssetsSlotName)
					.OnItemDropped(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemDropped)
					.OnItemDeleted(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemDeleted)
					.OnItemActivated(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemActivated)
					.OnOverrideItemThumbnail(this, &SMetaHumanCharacterEditorHeadAndBodyBlendToolView::OnOverrideItemThumbnailBrush)
					.OnFilterAssetData(this, &SMetaHumanCharacterEditorHeadAndBodyBlendToolView::OnFilterAddAssetDataToAssetView)
				]
			]
		]
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SWarningOrErrorBox)
			.AutoWrapText(false)
			.Visibility(this,  &SMetaHumanCharacterEditorHeadAndBodyBlendToolView::GetFixedBodyWarningVisibility)
			.MessageStyle(EMessageStyle::Warning)
			.Message(LOCTEXT("MetaHumanBodyBlendFixedWarning", "This Asset uses a Fixed Body type, Fixed Body types can't\n"
															"be modified or used for blending without fitting them first to\n"
															"the Parametric Model. This is an approximation and can\n"
															"result in some visual differences."))
		]
		+ SVerticalBox::Slot()
		.Padding(4.f)
		.AutoHeight()
		[
			SNew(SMetaHumanCharacterEditorToolPanel)
			.Label(LOCTEXT("BlendToolFixedBodyTypeLabel", "Fixed Body Type"))
			.Visibility(this,  &SMetaHumanCharacterEditorHeadAndBodyBlendToolView::GetFixedBodyWarningVisibility)
			.Content()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.Padding(4.f)
				[
					SNew(SButton)
					.OnClicked(this, &SMetaHumanCharacterEditorHeadAndBodyBlendToolView::OnPerformParametricFitButtonClicked)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("PerformParametricFit", "Perform Parametric Fit"))
					]
				]
			]
		];
}

TSharedRef<SWidget> SMetaHumanCharacterEditorHeadAndBodyBlendToolView::CreateBodyParametersViewSection()
{
	const UMetaHumanCharacterEditorHeadAndBodyBlendTool* HeadAndBodyBlendTool = Cast<UMetaHumanCharacterEditorHeadAndBodyBlendTool>(Tool);
	if (!IsValid(HeadAndBodyBlendTool))
	{
		return SNullWidget::NullWidget;
	}

	UMetaHumanCharacterEditorHeadAndBodyParameterProperties* BodyParameterProperties = Cast<UMetaHumanCharacterEditorHeadAndBodyParameterProperties>(HeadAndBodyBlendTool->GetHeadAndBodyParameterProperties());
	UMetaHumanCharacterEditorHeadAndBodyBlendToolProperties* BodyBlendToolProperties = GetBodyBlendToolProperties();
	if (!IsValid(BodyParameterProperties) || !IsValid(BodyBlendToolProperties))
	{
		return SNullWidget::NullWidget;
	}

	FProperty* BlendOptionsProperty = UMetaHumanCharacterEditorHeadAndBodyBlendToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorHeadAndBodyBlendToolProperties, BodyBlendOptions));
	FProperty* GlobalDeltaProperty = UMetaHumanCharacterEditorHeadAndBodyParameterProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorHeadAndBodyParameterProperties, BodyDelta));

	return
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("BodyBlendToolBodyParametersSection", "Body Blend Settings"))
		.Visibility(this, &SMetaHumanCharacterEditorHeadAndBodyBlendToolView::GetBodyBlendSubToolVisibility)
		.Content()
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyComboBoxWidget<EBodyBlendOptions>(BlendOptionsProperty->GetDisplayNameText(), BodyBlendToolProperties->BodyBlendOptions, BlendOptionsProperty, BodyBlendToolProperties)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(LOCTEXT("BodyDelta", "Delta"), GlobalDeltaProperty, BodyParameterProperties)
			]
			+ SVerticalBox::Slot()
			.Padding(4.f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "FlatButton.Default")
				.ForegroundColor(FLinearColor::White)
				.OnClicked(this, &SMetaHumanCharacterEditorHeadAndBodyBlendToolView::OnResetButtonClicked)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.ToolTipText(LOCTEXT("ResetBodyToolTip", "Reverts the body back to default."))
				[
					SNew(STextBlock)
					.Text(LOCTEXT("ResetBody", "Reset Body Parameters"))
					.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
				]
			]
		];
}

void SMetaHumanCharacterEditorHeadAndBodyBlendToolView::OnOverrideItemThumbnailBrush(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item) const
{
	if (!Item.IsValid())
	{
		return;
	}

	if (UTexture2D* Texture = UE::MetaHuman::Private::LoadThumbnailAsTextureFromAssetData(Item->AssetData, EMetaHumanCharacterThumbnailCameraPosition::Body))
	{
		Item->ThumbnailImageOverride = FDeferredCleanupSlateBrush::CreateBrush(Texture);
	}
}

bool SMetaHumanCharacterEditorHeadAndBodyBlendToolView::OnFilterAddAssetDataToAssetView(const FAssetData& AssetData) const
{
	// Do not add fixed body types to body blend asset view
	FName FixedBodyTypePropertyName = GET_MEMBER_NAME_CHECKED(UMetaHumanCharacter, bFixedBodyType);
	bool bFixedBodyType = false;
	AssetData.GetTagValue(FixedBodyTypePropertyName, bFixedBodyType);
	return bFixedBodyType;
}

UMetaHumanCharacterEditorHeadAndBodyBlendToolProperties* SMetaHumanCharacterEditorHeadAndBodyBlendToolView::GetBodyBlendToolProperties() const
{
	UMetaHumanCharacterEditorMeshBlendTool* BlendTool = Cast<UMetaHumanCharacterEditorMeshBlendTool>(Tool);
	if (!IsValid(BlendTool))
	{
		return nullptr;
	}
	return Cast<UMetaHumanCharacterEditorHeadAndBodyBlendToolProperties>(BlendTool->GetBlendToolProperties());
}

EVisibility SMetaHumanCharacterEditorHeadAndBodyBlendToolView::GetBodyBlendSubToolVisibility() const
{
	UMetaHumanCharacterEditorHeadAndBodyBlendToolProperties* BodyBlendToolProperties = GetBodyBlendToolProperties();
	if (IsValid(BodyBlendToolProperties))
	{
		if (!BodyBlendToolProperties->IsFixedBodyType())
		{
			return EVisibility::Visible;
		}
	}

	return EVisibility::Collapsed;
}

EVisibility SMetaHumanCharacterEditorHeadAndBodyBlendToolView::GetFixedBodyWarningVisibility() const
{
	UMetaHumanCharacterEditorHeadAndBodyBlendToolProperties* BodyBlendToolProperties = GetBodyBlendToolProperties();
	if (IsValid(BodyBlendToolProperties))
	{
		if (BodyBlendToolProperties->IsFixedBodyType())
		{
			return EVisibility::Visible;
		}
	}

	return EVisibility::Collapsed;
}

FReply SMetaHumanCharacterEditorHeadAndBodyBlendToolView::OnPerformParametricFitButtonClicked() const
{
	UMetaHumanCharacterEditorHeadAndBodyBlendToolProperties* BodyBlendToolProperties = GetBodyBlendToolProperties();
	BodyBlendToolProperties->PerformParametricFit();
	return FReply::Handled();
}

FReply SMetaHumanCharacterEditorHeadAndBodyBlendToolView::OnResetButtonClicked() const
{
	const UMetaHumanCharacterEditorHeadAndBodyBlendTool* BodyBlendTool = Cast<UMetaHumanCharacterEditorHeadAndBodyBlendTool>(Tool);
	if (IsValid(BodyBlendTool))
	{
		UMetaHumanCharacterEditorHeadAndBodyParameterProperties* HeadAndBodyParameterProperties = Cast<UMetaHumanCharacterEditorHeadAndBodyParameterProperties>(BodyBlendTool->GetHeadAndBodyParameterProperties());
		HeadAndBodyParameterProperties->ResetBody();
	}

	return FReply::Handled();
}

FReply SMetaHumanCharacterEditorHeadAndBodyBlendToolView::OnResetHeadButtonClicked() const
{
	Cast<UMetaHumanCharacterEditorFaceTool>(Tool)->ResetFace();
	return FReply::Handled();
}

FReply SMetaHumanCharacterEditorHeadAndBodyBlendToolView::OnResetNeckButtonClicked() const
{
	Cast<UMetaHumanCharacterEditorFaceTool>(Tool)->ResetFaceNeck();
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
