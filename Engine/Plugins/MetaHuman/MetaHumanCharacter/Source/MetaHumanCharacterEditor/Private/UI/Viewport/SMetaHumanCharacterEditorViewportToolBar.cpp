// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorViewportToolBar.h"
#include "SEditorViewportToolBarMenu.h"
#include "UI/Widgets/SMetaHumanCharacterEditorTileView.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "PropertyEditorModule.h"
#include "IDetailsView.h"
#include "Modules/ModuleManager.h"

#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacterEditorActor.h"

#include "Styling/AppStyle.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "MetaHumanCharacterEditorViewportClient.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"


static const FMargin MetaHumanCharacterToolbarSlotPadding{ 4.0f, 4.0f };

// Lighting environment functions
void FMetaHumanCharacterEnvironmentDetailsCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	TSharedRef<IPropertyHandle> StudioEnvironmentPropertyHandle = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UMetaHumanEnvironmentProperties, StudioEnvironment));
	check(StudioEnvironmentPropertyHandle->IsValidHandle());

	TSharedRef<IPropertyHandle> LightRotationProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UMetaHumanEnvironmentProperties, LightRotation));
	check(LightRotationProperty->IsValidHandle());

	TSharedRef<IPropertyHandle> TonemapperProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UMetaHumanEnvironmentProperties, bTonemapperEnabled));
	check(TonemapperProperty->IsValidHandle());

	StudioEnvironmentPropertyHandle->MarkHiddenByCustomization();
	LightRotationProperty->MarkHiddenByCustomization();
	TonemapperProperty->MarkHiddenByCustomization();

	const float MinValue = LightRotationProperty->GetProperty()->GetFloatMetaData(TEXT("ClampMin"));
	const float MaxValue = LightRotationProperty->GetProperty()->GetFloatMetaData(TEXT("ClampMax"));

	InDetailBuilder.EditCategory("Studio")
	.AddCustomRow(FText::GetEmpty())
	.WholeRowContent()
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SMetaHumanCharacterEditorTileView<EMetaHumanCharacterEnvironment>)
			.InitiallySelectedItem_Lambda([StudioEnvironmentPropertyHandle]
			{
				uint8 SelectedValue = 0;
				StudioEnvironmentPropertyHandle->GetValue(SelectedValue);
				return static_cast<EMetaHumanCharacterEnvironment>(SelectedValue);
			})
			.OnGetSlateBrush_Lambda([](uint8 InItem) -> const FSlateBrush*
			{
				const FString EnvironmentName = StaticEnum<EMetaHumanCharacterEnvironment>()->GetAuthoredNameStringByValue(InItem);
				const FString EnvironmentBrushName = FString::Format(TEXT("Viewport.LightScenarios.{0}"), { EnvironmentName });
				return FMetaHumanCharacterEditorStyle::Get().GetBrush(*EnvironmentBrushName);
			})
			.OnSelectionChanged_Lambda([StudioEnvironmentPropertyHandle](uint8 InItem)
			{
				StudioEnvironmentPropertyHandle->SetValue(InItem);
			})
		]
		+ SVerticalBox::Slot()
		.Padding(0.0f, 10.0f)
		.AutoHeight()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.Padding(0.0f, 5.0f)
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("LightRigRotationLabel", "Light Rig Rotation"))
			]
			+ SVerticalBox::Slot()
			.Padding(0.0f, 5.0f)
			.AutoHeight()
			[
				SNew(SSlider)
				.MinValue(MinValue)
				.MaxValue(MaxValue)
				.Value_Lambda([LightRotationProperty]
				{
					float Value = 0.0f;
					LightRotationProperty->GetValue(Value);
					return Value;
				})
				.OnValueChanged_Lambda([LightRotationProperty](float NewValue)
				{
					LightRotationProperty->SetValue(NewValue);
				})
			]
		]
		+ SVerticalBox::Slot()
		.Padding(0.0f, 10.0f)
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.Padding(0.0f, 5.0f)
			.AutoWidth()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("TonemapperLabel", "Tonemapper"))
			]
			+SHorizontalBox::Slot()
			.Padding(5.0f, 5.0f)
			.AutoWidth()
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([TonemapperProperty]
				{
					bool Value = false;
					TonemapperProperty->GetValue(Value);
					return Value ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([TonemapperProperty](ECheckBoxState NewState)
				{
					TonemapperProperty->SetValue(NewState == ECheckBoxState::Checked ? true : false);
				})
			]
		]
	];
}

void UMetaHumanEnvironmentProperties::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.Property->GetFName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanEnvironmentProperties, StudioEnvironment))
	{
		OnEnvironmentValueChangedDelegate.ExecuteIfBound(StudioEnvironment);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanEnvironmentProperties, LightRotation))
	{
		OnEnvironmentLightRotationChangedDelegate.ExecuteIfBound(LightRotation);
	}
	else if(PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanEnvironmentProperties, bTonemapperEnabled))
	{
		OnTonemapperOptionChangedDelegate.ExecuteIfBound(bTonemapperEnabled);
	}
}

// ToolbarFunctions
void SMetaHumanCharacterEditorViewportToolBar::Construct(const FArguments& InArgs)
{
	CameraSelection = InArgs._CameraFrame;
	LODSelection = InArgs._CharacterLOD;
	ViewportClient = InArgs._ToolbarsViewportClient;
	SelectedEnvironment = InArgs._CharacterEnvironment;
	LightRotation = InArgs._LightRotation;
	SelectedRenderingQuality = InArgs._RenderingQuality;
	bTonemapperEnabled = InArgs._TonemapperEnabled;

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("EditorViewportToolBar.Background"))
		.Visibility(EVisibility::SelfHitTestInvisible)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(MetaHumanCharacterToolbarSlotPadding)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(MetaHumanCharacterToolbarSlotPadding)
				[
					GenerateEnvironmentMenuButton()
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(MetaHumanCharacterToolbarSlotPadding)
				[
					GenerateCameraMenuButton()
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(MetaHumanCharacterToolbarSlotPadding)
				[
					GenerateLODMenuButton()
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(MetaHumanCharacterToolbarSlotPadding)
				[
					GenerateRenderingQualityMenuButton()
				]
			]
		]
	];
}

FMetaHumanCharacterViewportClient* SMetaHumanCharacterEditorViewportToolBar::GetMetaHumanCharacterViewportClient() const
{
	return ViewportClient.Get();
}

TSharedRef<SWidget> SMetaHumanCharacterEditorViewportToolBar::GenerateEnvironmentMenuButton()
{
	return SNew(SEditorViewportToolbarMenu)
		.Label(this, &SMetaHumanCharacterEditorViewportToolBar::GetEnvironmentSelectedOption)
		.LabelIcon(FMetaHumanCharacterEditorStyle::Get().GetBrush("Viewport.Icons.Environment"))
		.OnGetMenuContent(this, &SMetaHumanCharacterEditorViewportToolBar::GenerateEnivonmentMenuContent)
		.ParentToolBar(SharedThis(this));
}

TSharedRef<SWidget> SMetaHumanCharacterEditorViewportToolBar::GenerateEnivonmentMenuContent()
{
	//TODO: Try to find a better way to do this, this doesn't look nice
	EnvironmentProperties = NewObject<UMetaHumanEnvironmentProperties>();
	EnvironmentProperties->StudioEnvironment = SelectedEnvironment.Get();
	EnvironmentProperties->LightRotation = LightRotation.Get();
	EnvironmentProperties->bTonemapperEnabled = bTonemapperEnabled.Get();

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.bForceHiddenPropertyVisibility = true;
	DetailsViewArgs.bShowObjectLabel = false;
	DetailsViewArgs.bAllowSearch = false;

	TSharedRef<IDetailsView> DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);

	DetailsView->SetObject(EnvironmentProperties);

	EnvironmentProperties->OnEnvironmentValueChangedDelegate.BindLambda([this](EMetaHumanCharacterEnvironment NewEnvironment)
	{
		if (UMetaHumanCharacter* Character = GetMetaHumanCharacterViewportClient()->WeakCharacter.Get())
		{
			GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->UpdateLightingEnvironment(Character, NewEnvironment);

			SelectedEnvironment = NewEnvironment;
		}
	});

	EnvironmentProperties->OnEnvironmentLightRotationChangedDelegate.BindLambda([this](float NewRotation)
	{
		if (UMetaHumanCharacter* Character = GetMetaHumanCharacterViewportClient()->WeakCharacter.Get())
		{
			GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->UpdateLightRotation(Character, NewRotation);
		}
	});

	EnvironmentProperties->OnTonemapperOptionChangedDelegate.BindLambda([this](bool bNewTonemapperValue)
	{
		if (UMetaHumanCharacter* Character = GetMetaHumanCharacterViewportClient()->WeakCharacter.Get())
		{
			GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>()->UpdateTonemapperOption(Character, bNewTonemapperValue);
		}
	});

	return SNew(SBox)
		.WidthOverride(400.0f)
		[
			DetailsView
		];
}

TSharedRef<SWidget> SMetaHumanCharacterEditorViewportToolBar::GenerateCameraMenuButton()
{
	return SNew(SEditorViewportToolbarMenu)
		.Label(this, &SMetaHumanCharacterEditorViewportToolBar::GetCameraSelectedOption)
		.LabelIcon(FMetaHumanCharacterEditorStyle::Get().GetBrush("Viewport.Icons.Camera"))
		.OnGetMenuContent(this, &SMetaHumanCharacterEditorViewportToolBar::GenerateCameraMenuContent)
		.ParentToolBar(SharedThis(this));
}


TSharedRef<SWidget> SMetaHumanCharacterEditorViewportToolBar::GenerateCameraMenuContent()
{
	// TODO: When refactoring consider creating commands for this when 
	FMenuBuilder MenuBuilder(true, nullptr);

	MenuBuilder.BeginSection("Camera", LOCTEXT("CameraSwitchingSection", "Camera Switching"));
	UEnum* CharacterFrameEnum = StaticEnum<EMetaHumanCharacterCameraFrame>();

	for (EMetaHumanCharacterCameraFrame FrameOption : TEnumRange<EMetaHumanCharacterCameraFrame>())
	{
		const bool Rotate = false;
		MenuBuilder.AddMenuEntry(
			CharacterFrameEnum->GetDisplayNameTextByValue((uint8)FrameOption),
			CharacterFrameEnum->GetDisplayNameTextByValue((uint8)FrameOption),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([this, FrameOption]() {
				check(GetMetaHumanCharacterViewportClient()->WeakCharacter.IsValid());
				GetMetaHumanCharacterViewportClient()->FocusOnSelectedFrame(FrameOption, /*bInRotate*/ Rotate);
				}))
		);
	}

	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> SMetaHumanCharacterEditorViewportToolBar::GenerateLODMenuButton()
{
	return SNew(SEditorViewportToolbarMenu)
		.Label(this, &SMetaHumanCharacterEditorViewportToolBar::GetLODSelectedOption)
		.LabelIcon(FMetaHumanCharacterEditorStyle::Get().GetBrush("Viewport.Icons.LOD"))
		.OnGetMenuContent(this, &SMetaHumanCharacterEditorViewportToolBar::GenerateLODMenuContent)
		.ParentToolBar(SharedThis(this));
}

TSharedRef<SWidget> SMetaHumanCharacterEditorViewportToolBar::GenerateLODMenuContent()
{
	// TODO: When refactoring consider creating commands for this when 
	FMenuBuilder MenuBuilder(true, nullptr);

	MenuBuilder.BeginSection("LOD", LOCTEXT("LevelOfDetailSection", "Level of Detail"));
	UEnum* CharacterLODEnum = StaticEnum<EMetaHumanCharacterLOD>();

	for(EMetaHumanCharacterLOD LODOption: TEnumRange<EMetaHumanCharacterLOD>())
	{
		MenuBuilder.AddMenuEntry(
			CharacterLODEnum->GetDisplayNameTextByValue((uint8)LODOption),
			CharacterLODEnum->GetDisplayNameTextByValue((uint8)LODOption),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([this, LODOption ]() {
					UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
					check(MetaHumanCharacterSubsystem);

					UMetaHumanCharacter* MetaHumanCharacter = GetMetaHumanCharacterViewportClient()->WeakCharacter.Get();
					check(MetaHumanCharacter);

					MetaHumanCharacterSubsystem->UpdateCharacterLOD(MetaHumanCharacter, LODOption);
				}),
			FCanExecuteAction::CreateLambda([this, LODOption]() -> bool
				{
					UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
					check(MetaHumanCharacterSubsystem);

					UMetaHumanCharacter* MetaHumanCharacter = GetMetaHumanCharacterViewportClient()->WeakCharacter.Get();
					check(MetaHumanCharacter);

					return LODOption == EMetaHumanCharacterLOD::LOD0 || MetaHumanCharacterSubsystem->GetRiggingState(MetaHumanCharacter) != EMetaHumanCharacterRigState::Unrigged;
				})
			)
		);
	}

	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> SMetaHumanCharacterEditorViewportToolBar::GenerateRenderingQualityMenuButton()
{
	return SNew(SEditorViewportToolbarMenu)
		.Label(this, &SMetaHumanCharacterEditorViewportToolBar::GetRenderingQualitySelectedOption)
		.LabelIcon(FMetaHumanCharacterEditorStyle::Get().GetBrush("Viewport.Icons.Quality"))
		.OnGetMenuContent(this, &SMetaHumanCharacterEditorViewportToolBar::GenerateRenderingQualityMenuContent)
		.ParentToolBar(SharedThis(this));
}

TSharedRef<SWidget> SMetaHumanCharacterEditorViewportToolBar::GenerateRenderingQualityMenuContent()
{
	FMenuBuilder MenuBuilder(true, nullptr);

	MenuBuilder.BeginSection("RenderingQuality", LOCTEXT("RenderingQualitySection", "Render Quality"));
	UEnum* ChracterQualityEnum = StaticEnum<EMetaHumanCharacterRenderingQuality>();

	for (EMetaHumanCharacterRenderingQuality QualityOption : TEnumRange<EMetaHumanCharacterRenderingQuality>())
	{
		MenuBuilder.AddMenuEntry(
			ChracterQualityEnum->GetDisplayNameTextByValue((uint8)QualityOption),
			ChracterQualityEnum->GetDisplayNameTextByValue((uint8)QualityOption),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([this, QualityOption]() {
				UMetaHumanCharacter* MetaHumanCharacter = GetMetaHumanCharacterViewportClient()->WeakCharacter.Get();
				check(MetaHumanCharacter);
				MetaHumanCharacter->ViewportSettings.RenderingQuality = QualityOption;
				GetMetaHumanCharacterViewportClient()->ChangeRenderQuality(QualityOption);
			}))
		);
	}

	return MenuBuilder.MakeWidget();
}

FText SMetaHumanCharacterEditorViewportToolBar::GetEnvironmentSelectedOption() const
{
	return UEnum::GetDisplayValueAsText(SelectedEnvironment.Get());
}

FText SMetaHumanCharacterEditorViewportToolBar::GetCameraSelectedOption() const
{
	return UEnum::GetDisplayValueAsText(CameraSelection.Get());
}

FText SMetaHumanCharacterEditorViewportToolBar::GetLODSelectedOption() const
{
	return UEnum::GetDisplayValueAsText(LODSelection.Get());
}

FText SMetaHumanCharacterEditorViewportToolBar::GetRenderingQualitySelectedOption() const
{
	return UEnum::GetDisplayValueAsText(SelectedRenderingQuality.Get());
}


#undef LOCTEXT_NAMESPACE