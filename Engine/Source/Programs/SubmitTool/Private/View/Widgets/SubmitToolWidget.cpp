// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubmitToolWidget.h"

#include "ConfirmDialogWidget.h"
#include "ISettingsModule.h"
#include "OutputLogModule.h"
#include "OutputLogSettings.h"
#include "OutputLogCreationParams.h"

#include "View/SubmitToolStyle.h"
#include "View/SubmitToolCommandHandler.h"
#include "View/SubmitToolMenu.h"
#include "View/Widgets/SIntegrationWidget.h"

#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Docking/SDockTab.h"

#include "Logging/SubmitToolOutputLogHistory.h"
#include "Logging/SubmitToolOutputLog.h"
#include "Models/ModelInterface.h"
#include "Models/SubmitToolUserPrefs.h"
#include "TagSectionWidget.h"
#include "ValidatorsWidget.h"

#include "Version/AppVersion.h"

#include "Async/Async.h"
#include "HAL/FileManager.h"
#include "Modules/ModuleManager.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/Application/SlateApplication.h"

#include "CommandLine/CmdLineParameters.h"
#include "SubmitToolCoreUtils.h"
#include "Configuration/Configuration.h"

#define LOCTEXT_NAMESPACE "SubmitToolWidget"

void SubmitToolWidget::OnCLDescriptionUpdated()
{
	AsyncTask(ENamedThreads::GameThread, [this] { DescriptionBox->Refresh(); });	
}

void SubmitToolWidget::HandleApplicationActivationStateChanged(bool bActive)
{
	if(ModelInterface == nullptr)
	{
		return;
	}
	if(ModelInterface->IsP4OperationRunning() || ModelInterface->IsBlockingOperationRunning())
	{
		return;
	}
	
	if(bActive)
	{
		ModelInterface->CheckForFileEdits();
		ModelInterface->UpdateCLFromP4Async();
	}
	else
	{
		FSlateApplication::Get().ClearKeyboardFocus();
		ModelInterface->SendDescriptionToP4();
	}
}

void SubmitToolWidget::Construct(const FArguments& InArgs, TSharedPtr<FSubmitToolOutputLogHistory> InLogHistory)
{
	ParentTab = InArgs._ParentTab.Get();
	ModelInterface = InArgs._ModelInterface;

	IntegrationWidget = SNew(SIntegrationWidget)
						.ModelInterface(ModelInterface)
						.MainWindow(InArgs._ParentWindow);

	FSlateApplication::Get().OnApplicationActivationStateChanged().AddRaw(this, &SubmitToolWidget::HandleApplicationActivationStateChanged);
	OnValidatorFinishedHandle = ModelInterface->AddSingleValidatorFinishedCallback(FOnSingleTaskFinished::FDelegate::CreateRaw(this, &SubmitToolWidget::OnSingleValidatorFinished));
	OnValidationQueueFinishedHandle = ModelInterface->AddValidationFinishedCallback(FOnTaskFinished::FDelegate::CreateRaw(this, &SubmitToolWidget::OnValidationQueueFinished));
	OnValidationUpdateHandle = ModelInterface->AddValidationUpdatedCallback(FOnTaskRunStateChanged::FDelegate::CreateRaw(this, &SubmitToolWidget::OnValidationUpdated));
	OnCLDescriptionUpdatedHandle = ModelInterface->GetCLDescriptionUpdatedDelegate().Add(FOnCLDescriptionUpdated::FDelegate::CreateRaw(this, &SubmitToolWidget::OnCLDescriptionUpdated));
	ModelInterface->RestoreLoreDraftDescription();

	TSharedPtr<SVerticalBox> Contents;
	ChildSlot
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			[
				SAssignNew(Contents, SVerticalBox)
			]
		];

	/**** Tags ****/
	TSharedRef<STagSectionWidget> TagSection = SNew(STagSectionWidget)
		.ParentWindow(InArgs._ParentWindow)
		.ModelInterface(InArgs._ModelInterface);

	TSharedRef<SBox> TagSectionBox =
		SNew(SBox)
		.MaxDesiredHeight_Lambda([TagSection]{ return FMath::Min(TagSection->GetDesiredSize().Y, FSubmitToolUserPrefs::Get()->TagSectionSize);})
		[
			TagSection
		];

	Contents->AddSlot()
		.AutoHeight()
		[
			TagSectionBox
		];

	TSharedPtr<SBorder> ResizeBorder;

	Contents->AddSlot()
		.AutoHeight()
		[
			SAssignNew(ResizeBorder, SBorder)
			.OnMouseButtonUp_Lambda([](const FGeometry& Geometry, const FPointerEvent& PointerEvent) { return FReply::Handled().ReleaseMouseCapture(); })
			.OnMouseMove_Lambda([TagSection, this](const FGeometry& Geometry, const FPointerEvent& PointerEvent){
				if (PointerEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
				{
					FSubmitToolUserPrefs::Get()->TagSectionSize = FMath::Clamp(FSubmitToolUserPrefs::Get()->TagSectionSize + PointerEvent.GetCursorDelta().Y, ModelInterface->GetTagsArray().Num() == 0 ? 0 : 35, TagSection->GetDesiredSize().Y);
					return FReply::Handled();
				}

				return FReply::Unhandled();
			
			})
			[
				SNew(SSeparator).Thickness(5)
				.Cursor(EMouseCursor::ResizeUpDown)
			]			
		];

	ResizeBorder->SetOnMouseButtonDown(FPointerEventHandler::CreateLambda([ResizeBorder](const FGeometry& Geometry, const FPointerEvent& PointerEvent) { return FReply::Handled().CaptureMouse(ResizeBorder.ToSharedRef()); }));
	TSharedPtr<SSplitter> Splitter;

	Contents->AddSlot()
		.FillHeight(1.f)
		[
			SAssignNew(Splitter, SSplitter)
			.Orientation(EOrientation::Orient_Vertical)
		];


	TSharedPtr<SHorizontalBox> BottomLine = 
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.HAlign(HAlign_Left)
		.AutoWidth()
		[
			SNew(SEditableText)
			.IsReadOnly(true)
			.Text(FText::FromString(FAppVersion::GetVersion()))
		]
		// The provider, so a launch on the wrong source control is visible.
		+SHorizontalBox::Slot()
		.HAlign(HAlign_Left)
		.AutoWidth()
		.Padding(8.f, 0.f)
		[
			SNew(SEditableText)
			.IsReadOnly(true)
			.Text(FText::FromString(FString::Printf(TEXT("Source control: %s"), *FSubmitToolProviderSelector::Describe(FCmdLineParameters::Get().GetProviderSelection()))))
		];

	for(size_t i = 0; i < ModelInterface->GetParameters().GeneralParameters.HelpLinks.Num(); ++i)
	{
		const FDocumentationLink& DocLink = ModelInterface->GetParameters().GeneralParameters.HelpLinks[i];
		SHorizontalBox::FScopedWidgetSlotArguments Slot = BottomLine->AddSlot();
		Slot.AttachWidget(
				SNew(SHyperlink)
					.Style(FSubmitToolStyle::Get(), TEXT("NavigationHyperlink"))
					.Text(FText::FromString(DocLink.Text))
					.ToolTipText(FText::FromString(DocLink.Tooltip))
					.OnNavigate_Lambda([&DocLink]() { FPlatformProcess::LaunchURL(*DocLink.Link, nullptr, nullptr); })
			);

		if(i != ModelInterface->GetParameters().GeneralParameters.HelpLinks.Num() - 1)
		{
			Slot.HAlign(HAlign_Center);
		}
		else
		{
			Slot.HAlign(HAlign_Right);
		}
	}

	/**** Version + feedback ****/
	Contents->AddSlot()
		.AutoHeight()
		[
			BottomLine.ToSharedRef()
		];

	/**** Description + Buttons ****/
	DescriptionBox = SNew(SMultiLineEditableTextBox)
		.Text_Lambda([&ModelInterface = ModelInterface]() { return FText::FromString(ModelInterface->GetCLDescription()); })
		.OnTextChanged_Lambda([&ModelInterface = ModelInterface](const FText& newText) { ModelInterface->SetCLDescription(newText); })
		.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type CommitType) { if(CommitType != ETextCommit::OnEnter) { ModelInterface->ValidateCLDescription(); }})
		.AutoWrapText(true)
		.Font_Lambda([]() { return FCoreStyle::GetDefaultFontStyle(FSubmitToolUserPrefs::Get()->bUseMonospaceDescriptionFont ? TEXT("Mono") : TEXT("Regular"), 9); })
		.OnIsTypedCharValid(FOnIsTypedCharValid::CreateLambda([](const TCHAR) { return true; }))
		.IsReadOnly_Lambda([this]{ return !FModelInterface::GetInputEnabled() || ModelInterface->IsDescriptionGenerationRunning();});
	
	ModelInterface->SetDescriptionBox(DescriptionBox);
	
	FString PerforceClientName;
	FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::P4Client, PerforceClientName);

	// The banner carries the lockdown messages plus, when a lockdown forbids them, a line about
	// integration requests. Shared by the visibility and text attributes so the condition lives once.
	auto GetBannerText = [this]() -> FString
	{
		FString Text = ModelInterface->GetTitleMessage();
		if (!ModelInterface->LockdownStatus.bAllowIntegrationRequests && ModelInterface->IsIntegrationRequired())
		{
			if (!Text.IsEmpty())
			{
				Text += TEXT("\n");
			}
			Text += TEXT("Integration requests are disabled for this stream.");
		}
		return Text;
	};

	P4SectionSlot = Splitter->AddSlot()
		.Resizable(true)
		.MinSize(150)
		[
			SNew(SBox)			
			.WidthOverride(520)
			[
				SNew(SVerticalBox)
				+SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBorder)
					.BorderBackgroundColor(FAppStyle::GetColor("ValidatorStateFail"))
					.Visibility_Lambda([GetBannerText]() { return !GetBannerText().IsEmpty() ? EVisibility::All : EVisibility::Collapsed;})
					[
						SNew(STextBlock)
							.AutoWrapText(true)
							.Justification(ETextJustify::Center)
							.TextStyle(FAppStyle::Get(), "BoldTextNormalSize")
							.Text_Lambda([GetBannerText]() { return FText::FromString(GetBannerText()); })
					]
				]
				+SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(5))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.HAlign(HAlign_Left)
					.VAlign(VAlign_Center)
					.AutoWidth()
					[
						SNew(STextBlock)
						.Font(FAppStyle::Get().GetFontStyle("SmallFontBold"))
						.Text_Lambda([&ModelInterface = ModelInterface]()
						{
							if (ModelInterface->IsLoreMode())
							{
								return NSLOCTEXT("SourceControl.SubmitPanel", "LoreDescriptionHeader", "Commit Message");
							}

							return FText::Format(
								NSLOCTEXT("SourceControl.SubmitPanel", "DescriptionHeader", "{0} Description"),
								ModelInterface->GetUserFacingIdLabel());
						})
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.Visibility_Lambda([this] { return ModelInterface->GetParameters().GeneralParameters.DescriptionGenDocumentationUrl.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
						.ButtonStyle(FAppStyle::Get(), "InvisibleButton")
						.IsFocusable(false)
						.ToolTipText(FText::FromString(ModelInterface->GetParameters().GeneralParameters.DescriptionGenTooltip))
						.Cursor(EMouseCursor::Hand)
						.OnClicked_Lambda([this]()
							{
								if (!ModelInterface->GetParameters().GeneralParameters.DescriptionGenDocumentationUrl.IsEmpty())
								{
									FPlatformProcess::LaunchURL(*ModelInterface->GetParameters().GeneralParameters.DescriptionGenDocumentationUrl, nullptr, nullptr);
								}

								return FReply::Handled();
							})
						[
							SNew(SImage)
								.Image(FSubmitToolStyle::Get().GetBrush("AppIcon.DocumentationHelp"))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(5, 0, 0, 0)
					[
						SNew(SButton)
						.ContentPadding(-3)
						.Visibility_Lambda([this] { return ModelInterface->GetParameters().GeneralParameters.DescriptionGenProcess.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
						.IsEnabled_Lambda([this] { return !ModelInterface->IsDescriptionGenerationRunning(); })
						.IsFocusable(true)
						.ToolTipText(FText::FromString(TEXT("Generate Description")))
						.OnClicked_Lambda([this]()
						{
							ModelInterface->GenerateCLDescription();
							return FReply::Handled();
						})
						[
							SNew(SHorizontalBox)
							+SHorizontalBox::Slot()
							.Padding(0,0,2,0)
							.VAlign(VAlign_Center)
							.HAlign(HAlign_Center)
							.AutoWidth()
							[
								SNew(SImage)
								.Image(FSubmitToolStyle::Get().GetBrush("AppIcon.Generate"))
							]
							+SHorizontalBox::Slot()
							.VAlign(VAlign_Center)
							.HAlign(HAlign_Center)
							.AutoWidth()
							[
								SNew(STextBlock)
								.Font(FAppStyle::Get().GetFontStyle("SmallFontBold"))
								.Text(FText::FromString(TEXT("Generate")))
							]
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(5, 0)
					.VAlign(VAlign_Center)
					[
						SNew(SThrobber)
							.NumPieces(3)
							.Visibility_Lambda([this]()
							{
								return ModelInterface->IsDescriptionGenerationRunning()
									? EVisibility::Visible
									: EVisibility::Collapsed;
							})
					]

					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					[
						SNew(SSpacer)
					]

					// STREAM 
					+ SHorizontalBox::Slot()
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Center)
					.AutoWidth()
					[
						SNew(STextBlock)
						.Font(FAppStyle::Get().GetFontStyle("SmallFontBold"))
						.Text(NSLOCTEXT("SourceControl.SubmitPanel", "Stream", "Stream"))
					]
					+ SHorizontalBox::Slot()
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Center)
					.Padding(5, 0, 0, 0)
					.AutoWidth()
					[
						SNew(STextBlock)
						.Font(FAppStyle::Get().GetFontStyle("SmallFont"))
						.Text_Lambda([this]() { return FText::FromString(ModelInterface->GetCurrentStream()); })
					]

					// WORKSPACE
					+ SHorizontalBox::Slot()
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Center)
					.Padding(15, 0, 0, 0)
					.AutoWidth()
					[
						SNew(STextBlock)
						.Font(FAppStyle::Get().GetFontStyle("SmallFontBold"))
						.Text(NSLOCTEXT("SourceControl.SubmitPanel", "Workspace", "Workspace"))
					]
					+ SHorizontalBox::Slot()
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Center)
					.Padding(5, 0, 0, 0)
					.AutoWidth()
					[
						SNew(STextBlock)
						.Font(FAppStyle::Get().GetFontStyle("SmallFont"))
						.Text(FText::FromString(PerforceClientName))
					]
				]
				+SVerticalBox::Slot()
				.FillHeight(.2f)
				.Padding(FMargin(5, 0, 5, 5))
				[
					DescriptionBox.ToSharedRef()
				] 
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(5, 0, 5, 5))
				[
					BuildButtonRow()
				]
				
			]
		].GetSlot();
	
	P4SectionSlot->SetSizeValue(FSubmitToolUserPrefs::Get()->P4SectionSize);

	TSharedPtr<SWidget> LogSection = BuildOutputLogWidget(InLogHistory);
	TSharedPtr<SWidget> FilesInCLSection = BuildFilesInCLWidget();
	InLogHistory.Reset();

	// Files & Validators
	ValidatorSectionSlot = Splitter->AddSlot()		
		.MinSize(45)
		.SizeRule(SSplitter::ESizeRule::FractionOfParent)
		.Resizable(true)
		[
			SNew(SBox)
			.Padding(0.f,4.f)
			[
				SNew(SScrollBox)
				.Orientation(EOrientation::Orient_Vertical)
				+SScrollBox::Slot()
				.Padding(FMargin(0.f, 2.f))
				.AutoSize()
				[
					FilesInCLSection.ToSharedRef()
				]
				+SScrollBox::Slot()
				.Padding(FMargin(0.f, 2.f))
				.AutoSize()
				[
					SNew(SValidatorsWidget)
					.OnViewLog_Lambda([this](TSharedPtr<const FValidatorBase> validator) { LogTabManager->DrawAttention(ValidatorLogTab.ToSharedRef()); })
					.ModelInterface(ModelInterface)
				]
			]
		].GetSlot();

	ValidatorSectionSlot->SetSizeValue(FSubmitToolUserPrefs::Get()->ValidatorSectionSize);

	// Log
	LogSectionSlot = Splitter->AddSlot()
		.MinSize(200)
		.SizeRule(SSplitter::ESizeRule::FractionOfParent)
		.Resizable(true)
		[
			SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.Padding(FMargin(0.f, 4.f))
			.FillHeight(1.f)
			[
				LogSection.ToSharedRef()
			]
		].GetSlot();

	LogSectionSlot->SetSizeValue(FSubmitToolUserPrefs::Get()->LogSectionSize);

}

SubmitToolWidget::~SubmitToolWidget()
{
	if(ModelInterface != nullptr)
	{
		FSubmitToolUserPrefs* UserPrefs = FSubmitToolUserPrefs::Get();

		UserPrefs->P4SectionSize = P4SectionSlot->GetSizeValue();
		UserPrefs->ValidatorSectionSize = ValidatorSectionSlot->GetSizeValue();
		UserPrefs->LogSectionSize = LogSectionSlot->GetSizeValue();

		ModelInterface->RemoveValidationFinishedCallback(OnValidationQueueFinishedHandle);
		ModelInterface->RemoveSingleValidatorFinishedCallback(OnValidatorFinishedHandle);
		ModelInterface->RemoveValidationUpdatedCallback(OnValidationUpdateHandle);
		ModelInterface->GetCLDescriptionUpdatedDelegate().Remove(OnCLDescriptionUpdatedHandle);
		ModelInterface = nullptr;
	}
}

TSharedRef<SHorizontalBox> SubmitToolWidget::BuildButtonRow()
{

	ValidateBtn = SNew(SButton)
		.ToolTipText_Raw(this, &SubmitToolWidget::GetValidateButtonTooltip)
		.IsEnabled_Lambda([&ModelInterface = ModelInterface] { return (FModelInterface::GetInputEnabled() && (!ModelInterface->GetFilesInCL().IsEmpty() || ModelInterface->IsLoreReviewWithoutValidation())) || ModelInterface->CanCancelP4Operations(); })
		.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
		.OnClicked(this, &SubmitToolWidget::ValidateClicked)
		[
			SNew(STextBlock)
			.MinDesiredWidth(130)
			.Justification(ETextJustify::Center)
			.Text_Raw(this, &SubmitToolWidget::GetValidateButtonText)
		];

	TSharedRef<SHorizontalBox> ButtonRow = SNew(SHorizontalBox)
#if PLATFORM_WINDOWS
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "Button")
				.OnClicked(this, &SubmitToolWidget::CopyAllLogsClicked)
				[
					SNew(STextBlock)
						.MinDesiredWidth(130)
						.Justification(ETextJustify::Center)
						.Text(FText::FromString("Copy All Logs"))
				]
		]
#endif
		+SHorizontalBox::Slot()
		.FillWidth(1.f)
		[
			SNew(SSpacer)
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.HAlign(HAlign_Center)
		.MaxWidth(700)
		.Padding(8, 0)
		.AutoWidth()
		[
			SNew(SThrobber)
			.NumPieces(8)
			.Visibility_Lambda([this]() { return ModelInterface->IsP4OperationRunning() || ModelInterface->IsBlockingOperationRunning() ? EVisibility::Visible : EVisibility::Collapsed; })
		]
		+SHorizontalBox::Slot()
		.FillWidth(1.f)
		.HAlign(HAlign_Right)
		.MaxWidth(700)
		.Padding(4, 0)
		.AutoWidth()
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.IsEnabled_Lambda([this]() { return ModelInterface->CanAutoSubmit(); })
				.ToolTipText(this, &SubmitToolWidget::GetAutoSubmitToolTip)
				.IsChecked_Lambda([this]() { return ModelInterface->bSubmitOnSuccessfulValidation ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState InNewState) { ModelInterface->bSubmitOnSuccessfulValidation = !ModelInterface->bSubmitOnSuccessfulValidation; })
				.IsFocusable(false)
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "InvisibleButton")
				.IsFocusable(false)
				.IsEnabled_Lambda([this]() { return ModelInterface->CanAutoSubmit(); })
				.ToolTipText(this, &SubmitToolWidget::GetAutoSubmitToolTip)
				.OnClicked_Lambda([this]() { ModelInterface->bSubmitOnSuccessfulValidation = !ModelInterface->bSubmitOnSuccessfulValidation; return FReply::Handled(); })
				[
					SNew(STextBlock)
					.Justification(ETextJustify::Left)
					.Font(FAppStyle::Get().GetFontStyle("SmallFont"))
					.MinDesiredWidth(60)
					.Text(ModelInterface->IsLoreMode() ? LOCTEXT("AutoCommitAndPush", "Auto-Commit and Push") : FText::FromString(TEXT("Auto-Submit")))
				]
			]
		]
		+SHorizontalBox::Slot()
		.FillWidth(1.f)
		.HAlign(HAlign_Right)
		.MaxWidth(700)
		.AutoWidth()
		[
			SNew(SButton)
			.Text(FText::FromString(TEXT("Open Integration Window")))
			.Visibility_Lambda([this] { return ModelInterface->IsIntegrationRequired() && ModelInterface->LockdownStatus.bIsAllowlisted ? EVisibility::Visible : EVisibility::Collapsed; })
			.OnClicked_Lambda([this] { IntegrationWidget->Open(); return FReply::Handled(); })
			.IsEnabled_Lambda([&ModelInterface = ModelInterface]
				{
					if (ModelInterface->IsPreflightRequestInProgress())
					{
						return false;
					}

					return ModelInterface->IsCLValidForIntegration();
				})
			[
				SNew(STextBlock)
				.MinDesiredWidth(130)
					.Justification(ETextJustify::Center)
					.Text(FText::FromString(TEXT("Open Integration Window")))
			]
		]
		+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(FAppStyle::GetMargin("StandardDialog.SlotPadding"))
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "Button")
				.NormalPaddingOverride(FMargin(3.0f, 1.5f))
				.PressedPaddingOverride(FMargin(3.0f, 2.5f, 3.0f, 0.5f))
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.ToolTipText(LOCTEXT("SettingsButtonTooltip", "Settings"))
				.OnClicked_Lambda([]() { FSubmitToolCommandHandler::OpenSettingsWindow(); return FReply::Handled(); })
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Settings"))
					.DesiredSizeOverride(FVector2D(14.0f, 14.0f))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			];

	const TSharedRef<SWidget> SubmitButton = SNew(SButton)
		.IsEnabled_Lambda([&ModelInterface = ModelInterface]
		{
			if (ModelInterface->IsPreflightRequestInProgress() || ModelInterface->IsSubmissionBlocked() || ModelInterface->IsLoreRefreshInFlight())
			{
				return false;
			}

			if (ModelInterface->GetState() == ESubmitToolAppState::Finished)
			{
				return true;
			}

			// Allowlisted submitters on a locked-down stream still submit directly, so they must wait for optional validators (IsCLValid is strict).
			if (ModelInterface->GetState() == ESubmitToolAppState::WaitingUserInput || (ModelInterface->IsIntegrationRequired() && ModelInterface->LockdownStatus.bIsAllowlisted))
			{
				// With no pending files there is nothing to validate before the Lore Push.
				return ModelInterface->IsCLValid() || (ModelInterface->GetState() == ESubmitToolAppState::WaitingUserInput && ModelInterface->IsLorePushWithoutChanges());
			}

			// Non-allowlisted on a locked-down stream: this button opens an integration request, which may proceed without waiting on in-flight optional validators.
			if(ModelInterface->IsIntegrationRequired())
			{
				return ModelInterface->IsCLValidForIntegration() || (ModelInterface->GetFilesInCL().IsEmpty() && ModelInterface->HasShelvedFiles() && ModelInterface->HasSubmitToolTag());
			}

			return false;
		})
		.OnClicked(this, &SubmitToolWidget::SubmitClicked)
		.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
		[
			SNew(STextBlock)
			.MinDesiredWidth(130)
			.Justification(ETextJustify::Center)
			.Text_Raw(this, &SubmitToolWidget::GetMainButtonText)
		];

	const FMargin ButtonPadding = FAppStyle::GetMargin("StandardDialog.SlotPadding");
	TSharedPtr<SWidget> ButtonGroup;
	if (ModelInterface->IsLoreMode())
	{
		// Auto-sized cells: the commit button carries its arrow, so equal-width cells would widen Validate or leave a gap.
		ButtonGroup = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(ButtonPadding)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SubmitButton
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					BuildLoreSubmitModeButton(SubmitButton)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(ButtonPadding)
			[
				ValidateBtn.ToSharedRef()
			];
	}
	else
	{
		ButtonGroup = SNew(SUniformGridPanel)
			.SlotPadding(ButtonPadding)
			.MinDesiredSlotWidth(FAppStyle::GetFloat("StandardDialog.MinDesiredSlotWidth"))
			+ SUniformGridPanel::Slot(0, 0)
			[
				SubmitButton
			]
			+ SUniformGridPanel::Slot(1, 0)
			[
				ValidateBtn.ToSharedRef()
			];
	}

	ButtonRow->AddSlot()
			.FillWidth(1.f)
			.HAlign(HAlign_Right)
			.MaxWidth(700)
			.AutoWidth()
			[
				ButtonGroup.ToSharedRef()
			];

	return ButtonRow;
}

TSharedRef<SWidget> SubmitToolWidget::BuildLoreSubmitModeButton(const TSharedRef<SWidget>& InMainButton)
{
	if (!ModelInterface->IsLoreMode())
	{
		return SNullWidget::NullWidget;
	}

	struct FModeEntry
	{
		ELoreSubmitMode Mode;
		FText Label;
		FText Tooltip;
	};

	const TArray<FModeEntry> Entries =
	{
		{ ELoreSubmitMode::Commit, LOCTEXT("LoreCommitEntry", "Commit"),
			LOCTEXT("LoreCommitEntryTooltip", "Commit the pending changes to this branch without pushing. Push later from SubmitTool: with no pending files the button pushes the branch.") },
		{ ELoreSubmitMode::CommitAndPush, LOCTEXT("LoreCommitAndPushEntry", "Commit and Push"),
			LOCTEXT("LoreCommitAndPushEntryTooltip", "Commit the pending changes and push the branch.") },
		{ ELoreSubmitMode::CommitPushAndReview, LOCTEXT("LoreCommitPushAndReviewEntry", "Commit, Push and Create CR"),
			LOCTEXT("LoreCommitPushAndReviewEntryTooltip", "Commit the pending changes, push the branch, then create the change request for it or update the one that is already open.") },
	};

	// A plain button over a menu anchor: SComboButton keeps a wider minimum than a lone chevron needs, and
	// the primary style's own padding adds to the content padding, so the arrow takes a copy without it.
	static const FButtonStyle ArrowButtonStyle = FButtonStyle(FAppStyle::Get().GetWidgetStyle<FButtonStyle>("PrimaryButton"))
		.SetNormalPadding(FMargin(0.f))
		.SetPressedPadding(FMargin(0.f));
	const TSharedRef<SMenuAnchor> Anchor = SNew(SMenuAnchor)
		.Placement(MenuPlacement_BelowAnchor)
		.OnGetMenuContent_Lambda([this, Entries]()
		{
			FMenuBuilder MenuBuilder(true, nullptr, nullptr, false, &FCoreStyle::Get(), false);
			for (const FModeEntry& Entry : Entries)
			{
				MenuBuilder.AddMenuEntry(Entry.Label, Entry.Tooltip, FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateLambda([this, Mode = Entry.Mode]() { ModelInterface->SetLoreSubmitMode(Mode); }),
						FCanExecuteAction::CreateLambda([this, Mode = Entry.Mode]() { return IsLoreSubmitModeAvailable(Mode); }),
						FIsActionChecked::CreateLambda([this, Mode = Entry.Mode]()
						{
							return ModelInterface->IsLoreReviewOnly() ? Mode == ELoreSubmitMode::CommitPushAndReview : ModelInterface->GetLoreSubmitMode() == Mode;
						})),
					NAME_None, EUserInterfaceActionType::RadioButton);
			}
			return MenuBuilder.MakeWidget();
		});

	// Content is set after construction: inside SNew's brackets the click lambda would capture the anchor before it is assigned.
	const TWeakPtr<SWidget> WeakMainButton = InMainButton;
	const auto MainButtonHeight = [WeakMainButton]()
	{
		const TSharedPtr<SWidget> MainButton = WeakMainButton.Pin();
		return MainButton.IsValid() ? FOptionalSize(MainButton->GetDesiredSize().Y) : FOptionalSize();
	};
	Anchor->SetContent(
		SNew(SBox)
		.WidthOverride_Lambda(MainButtonHeight)
		.HeightOverride_Lambda(MainButtonHeight)
		[
			SNew(SButton)
			.ButtonStyle(&ArrowButtonStyle)
			.ContentPadding(FMargin(0.f))
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ToolTipText_Raw(this, &SubmitToolWidget::GetLoreSubmitModeToolTip)
			.IsEnabled_Lambda([this]() { return !ModelInterface->IsLoreSubmitInFlight() && ModelInterface->GetState() != ESubmitToolAppState::Finished && !ModelInterface->IsLoreNothingToCommitOrPush(); })
			.OnClicked_Lambda([WeakAnchor = TWeakPtr<SMenuAnchor>(Anchor)]()
			{
				if (const TSharedPtr<SMenuAnchor> Pinned = WeakAnchor.Pin())
				{
					Pinned->SetIsOpen(!Pinned->IsOpen());
				}
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.ChevronDown"))
				.DesiredSizeOverride(FVector2D(12.f, 12.f))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		]);

	return Anchor;
}

TSharedRef<SWidget> SubmitToolWidget::BuildOutputLogWidget(const TSharedPtr<FSubmitToolOutputLogHistory>& InLogHistory)
{
	/*** Output Log Widget ***/
	FOutputLogModule& OutputLogModule = FModuleManager::Get().LoadModuleChecked<FOutputLogModule>("OutputLog");

	// hide the debug console
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("OutputLogModule.HideConsole"));
	if(ensure(CVar))
	{
		CVar->Set(true);
	}

	// setup OutputLog settings
	UOutputLogSettings* Settings = GetMutableDefault<UOutputLogSettings>();
	if(Settings)
	{
		Settings->CategoryColorizationMode = ELogCategoryColorizationMode::ColorizeWholeLine;
	}

	ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
	if(SettingsModule)
	{
		SettingsModule->RegisterSettings("Editor", "General", "Output Log",
			NSLOCTEXT("OutputLog", "OutputLogSettingsName", "Output Log"),
			NSLOCTEXT("OutputLog", "OutputLogSettingsDescription", "Set up preferences for the Output Log appearance and workflow."),
			Settings
		);
	}

	LogTabManager = FGlobalTabmanager::Get()->NewTabManager(ParentTab.Pin().ToSharedRef());
	LogTabManager->SetCanDoDragOperation(false);

	// Menu
	// TODO BC: this is a poor solution to have the menu maintained between the two tabs please revisit
	TSharedRef<FUICommandList> CommandList = MakeShared<FUICommandList>();
	FSubmitToolCommandHandler CommandHandler;
	CommandHandler.AddToCommandList(ModelInterface, CommandList);

	FMenuBarBuilder MenuBarBuilder = FMenuBarBuilder(CommandList);
	MenuBarBuilder.AddPullDownMenu(LOCTEXT("MainMenu", "Main Menu"), LOCTEXT("OpensMainMenu", "Opens Main Menu"), FNewMenuDelegate::CreateStatic(&FSubmitToolMenu::FillMainMenuEntries));
#if !UE_BUILD_SHIPPING
	if(!FPaths::IsStaged())
	{
		MenuBarBuilder.AddPullDownMenu(LOCTEXT("Debug Tools", "Debug"), LOCTEXT("OpensDebugMenu", "Opens Debug Menu"), FNewMenuDelegate::CreateStatic(&FSubmitToolMenu::FillDebugMenuEntries));
	}
#endif

	const TSharedRef<SWidget> MenuWidget = MenuBarBuilder.MakeWidget();
	LogTabManager->SetAllowWindowMenuBar(true);
	LogTabManager->SetMenuMultiBox(MenuBarBuilder.GetMultiBox(), MenuWidget);

	// Release the Outputlog redirect to avoid races
	InLogHistory->Release();

	// ----------------------------------------------------------------------
	// Summary Log Tab
	// ----------------------------------------------------------------------
	FDefaultCategorySelectionMap DefaultCategorySelection;
	DefaultCategorySelection.Emplace(LogSubmitTool.GetCategoryName(), true);
	DefaultCategorySelection.Emplace(LogValidators.GetCategoryName(), false);
	DefaultCategorySelection.Emplace(LogValidatorsResult.GetCategoryName(), true);
	DefaultCategorySelection.Emplace(LogPresubmitResult.GetCategoryName(), true);
	DefaultCategorySelection.Emplace(LogOutputDevice.GetCategoryName(), true);
	DefaultCategorySelection.Emplace(LogSubmitToolP4.GetCategoryName(), true);
	DefaultCategorySelection.Emplace(LogPresubmit.GetCategoryName(), false);

	SummaryLogDockTab = SNew(SDockTab)
		.CanEverClose(false)
		.TabRole(ETabRole::PanelTab)
		.Label(FText::FromString(TEXT("Summary")))
		.OnCanCloseTab(SDockTab::FCanCloseTab::CreateLambda([] { return false; }))
		[
			SAssignNew(SummaryLogWidget, SSubmitToolOutputLog, false)
				.Messages(&InLogHistory->GetMessages())
				.DefaultCategorySelection(DefaultCategorySelection)
				.AllowInitialLogCategory(FAllowLogCategoryCallback::CreateLambda([](const FName LogCategory) { return LogCategory == LogSubmitTool.GetCategoryName(); }))
		];
	
	LogTabManager->RegisterTabSpawner(SummaryTabId, FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs& SpawnArgs) {	return SummaryLogDockTab.ToSharedRef(); }));

	// ----------------------------------------------------------------------
	// Validators Log Tab
	// ----------------------------------------------------------------------
	DefaultCategorySelection.Reset();
	DefaultCategorySelection.Emplace(LogSubmitTool.GetCategoryName(), false);
	DefaultCategorySelection.Emplace(LogValidators.GetCategoryName(), true);
	DefaultCategorySelection.Emplace(LogValidatorsResult.GetCategoryName(), false);
	DefaultCategorySelection.Emplace(LogPresubmitResult.GetCategoryName(), false);
	DefaultCategorySelection.Emplace(LogOutputDevice.GetCategoryName(), false);
	DefaultCategorySelection.Emplace(LogSubmitToolP4.GetCategoryName(), false);
	DefaultCategorySelection.Emplace(LogPresubmit.GetCategoryName(), false);


	ValidatorLogTab = SNew(SDockTab)
		.CanEverClose(false)
		.Label(FText::FromString(TEXT("Validators Log")))
		.TabRole(ETabRole::PanelTab)
		.OnCanCloseTab(SDockTab::FCanCloseTab::CreateLambda([] { return false; }))
		[
			SAssignNew(ValidatorLogWidget, SSubmitToolOutputLog, false)
				.Messages(&InLogHistory->GetMessages())
				.DefaultCategorySelection(DefaultCategorySelection)
				.AllowInitialLogCategory(FAllowLogCategoryCallback::CreateLambda([](const FName LogCategory) {	return LogCategory == LogValidators.GetCategoryName(); }))
		];

	LogTabManager->RegisterTabSpawner(ValidatorLogTabId, FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs& SpawnArgs) { return ValidatorLogTab.ToSharedRef(); }));

	// ----------------------------------------------------------------------
	// Pre Submit Log Tab
	// ----------------------------------------------------------------------
	DefaultCategorySelection.Reset();
	DefaultCategorySelection.Emplace(LogPresubmit.GetCategoryName(), true);
	DefaultCategorySelection.Emplace(LogSubmitTool.GetCategoryName(), false);
	DefaultCategorySelection.Emplace(LogValidators.GetCategoryName(), false);
	DefaultCategorySelection.Emplace(LogValidatorsResult.GetCategoryName(), false);
	DefaultCategorySelection.Emplace(LogPresubmitResult.GetCategoryName(), false);
	DefaultCategorySelection.Emplace(LogOutputDevice.GetCategoryName(), false);
	DefaultCategorySelection.Emplace(LogSubmitToolP4.GetCategoryName(), false);

	PresubmitLogTab = SNew(SDockTab)
		.CanEverClose(false)
		.Label(FText::FromString(TEXT("Presubmit Log")))
		.TabRole(ETabRole::PanelTab)
		.OnCanCloseTab(SDockTab::FCanCloseTab::CreateLambda([] { return false; }))
		[
			SAssignNew(PresubmitLogWidget, SSubmitToolOutputLog, false)
				.Messages(&InLogHistory->GetMessages())
				.DefaultCategorySelection(DefaultCategorySelection)
				.AllowInitialLogCategory(FAllowLogCategoryCallback::CreateLambda([](const FName LogCategory) {	return LogCategory == LogPresubmit.GetCategoryName(); }))
		];

	LogTabManager->RegisterTabSpawner(PresubmitLogTabId, FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs& SpawnArgs) { return PresubmitLogTab.ToSharedRef(); }));

	// ----------------------------------------------------------------------
	// Logs Layout
	// ----------------------------------------------------------------------
	TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("SubmitToolLogLayout")
		->AddArea
		(
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Horizontal)
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(1.0f)
				->SetHideTabWell(true)
				->AddTab(SummaryTabId, ETabState::OpenedTab)
				->AddTab(ValidatorLogTabId, ETabState::OpenedTab)
				->AddTab(PresubmitLogTabId, ETabState::OpenedTab)
				->SetForegroundTab(SummaryTabId)
			)
		);

	return LogTabManager->RestoreFrom(Layout, ParentTab.Pin()->GetParentWindow()).ToSharedRef();
}

static FSlateIcon GetIcon(ESCFileState State)
{
	switch (State)
	{
	case ESCFileState::Unknown:
	case ESCFileState::Edit:
		return FSlateIcon(FSubmitToolStyle::Get().GetStyleSetName(), "RevisionControl.CheckedOut");
	case ESCFileState::Add:
		return FSlateIcon(FSubmitToolStyle::Get().GetStyleSetName(), "RevisionControl.OpenForAdd");
	case ESCFileState::Delete:
		return FSlateIcon(FSubmitToolStyle::Get().GetStyleSetName(), "RevisionControl.MarkedForDelete");
	case ESCFileState::Integrate:
		return FSlateIcon(FSubmitToolStyle::Get().GetStyleSetName(), "RevisionControl.Branched");
	default:
		ensureMsgf(false, TEXT("GetLocalFileState: Unknown perforce file state: '%s'"), *StaticEnum<ESCFileState>()->GetNameStringByValue(static_cast<int64>(State)));
		return {};
	}
}

TSharedRef<SExpandableArea> SubmitToolWidget::BuildFilesInCLWidget()
{
	TSharedPtr<SListView<FSCFileRef>> FileList = SNew(SListView<FSCFileRef>)
		.SelectionMode(ESelectionMode::Single)
		.ListItemsSource(&ModelInterface->GetFilesInCL())
		.OnGenerateRow_Lambda([this](FSCFileRef InItem, const TSharedRef<STableViewBase>& OwnerTable)
			{
				return SNew(STableRow<FSCFileRef>, OwnerTable)
					.Padding(2.0f)
					[
						SNew(SHorizontalBox)
				
						+ SHorizontalBox::Slot()
						.MaxWidth(24)
						.HAlign(HAlign_Left)
						[
							SNew(SImage)
							.Image(GetIcon(InItem->GetState()).GetIcon())
						]

						+ SHorizontalBox::Slot()
						.AutoWidth()
						.HAlign(HAlign_Left)
						[
							SNew(STextBlock)
							.Text(FText::FromString(InItem->GetFilename()))
						]
					];

			});

	ModelInterface->FileRefreshedCallback.AddLambda([FileList]() {FileList->RequestListRefresh(); });
	ModelInterface->SubmitFinishedCallback.AddLambda([this](const FSubmitResult&) { SummaryLogDockTab->ActivateInParent(ETabActivationCause::SetDirectly); SummaryLogWidget->ScrollToEnd(); });
	ModelInterface->PrepareSubmitCallBack.AddLambda([this]() { SummaryLogDockTab->ActivateInParent(ETabActivationCause::SetDirectly); SummaryLogWidget->ScrollToEnd(); });

	return SNew(SExpandableArea)
		.InitiallyCollapsed(!FSubmitToolUserPrefs::Get()->bExpandFilesInCL)
		.OnAreaExpansionChanged_Lambda([](bool bExpanded) { FSubmitToolUserPrefs::Get()->bExpandFilesInCL = bExpanded; })
		.BorderImage(FAppStyle::Get().GetBrush("Brushes.Header"))
		.BodyBorderImage(FAppStyle::Get().GetBrush("Brushes.Recessed"))
		.HeaderPadding(FMargin(4.0f, 2.0f))
		.Padding(1.0f)
		.MaxHeight(200.0f)
		.AllowAnimatedTransition(true)
		.HeaderContent()
		[
			SNew(STextBlock)
			.Text(ModelInterface->IsLoreMode() ? NSLOCTEXT("SourceControl.SubmitPanel", "LorePendingChanges", "Pending Changes") : NSLOCTEXT("SourceControl.SubmitPanel", "ChangeListFiles", "Files in Changelist"))
		]
		.BodyContent()
		[
			SNew(SBox)
			.Padding(2.5)
			[
				FileList.ToSharedRef()
			]
		];
}

bool SubmitToolWidget::IsLoreSubmitModeAvailable(ELoreSubmitMode InMode) const
{
	if (ModelInterface->IsLoreNothingToCommitOrPush())
	{
		return InMode == ELoreSubmitMode::CommitPushAndReview && ModelInterface->IsLoreReviewOnly();
	}
	// The main button pushes then, whatever the mode; there is nothing to commit.
	return InMode != ELoreSubmitMode::Commit || !ModelInterface->IsLorePushOnly();
}

FText SubmitToolWidget::GetLoreSubmitModeToolTip() const
{
	if (ModelInterface->IsLoreNothingToCommitOrPush())
	{
		return ModelInterface->IsLoreReviewOnly()
			? LOCTEXT("LoreSubmitModeReviewOnlyTooltip", "There is nothing to commit or push on this branch, so the main button creates its change request or updates the open one.")
			: LOCTEXT("LoreSubmitModeNothingTooltip", "There is nothing to commit or push on this branch.");
	}
	return LOCTEXT("LoreSubmitModeTooltip", "Choose what the main button does. The choice applies to the next submit and is remembered.");
}

FReply SubmitToolWidget::SubmitClicked()
{
	if(ModelInterface->GetState() == ESubmitToolAppState::Finished)
	{
		ParentTab.Pin()->RequestCloseTab();
	}
	else
	{
		if (ModelInterface->IsIntegrationRequired() && !ModelInterface->LockdownStatus.bIsAllowlisted)
		{
			IntegrationWidget->Open();
			return FReply::Handled();
		}

		if (ModelInterface->IsLorePushWithoutChanges())
		{
			ModelInterface->StartLorePush();
		}
		else if(ModelInterface->IsCLValid())
		{
			ModelInterface->StartSubmitProcess();
		}
	}

	return FReply::Handled();
}

FReply SubmitToolWidget::ValidateClicked()
{
	TRACE_BOOKMARK(TEXT("ValidateClicked"));

	if(ModelInterface->IsValidationRunning())
	{
		ModelInterface->CancelValidations();
	}
	else
	{
		if(ModelInterface->CanCancelP4Operations())
		{
			ModelInterface->CancelP4Operations();
		}
		else
		{
			ModelInterface->ValidateChangelist();
		}
	}

	return FReply::Handled();
}

FText SubmitToolWidget::GetMainButtonText() const
{
	FText FinalText;

	if(ModelInterface->GetState() == ESubmitToolAppState::Finished)
	{
		FinalText = NSLOCTEXT("SourceControl.SubmitPanel", "CloseButton", "Close");
	}
	else
	{
		FText SubmitText = NSLOCTEXT("SourceControl.SubmitPanel", "SubmitButton", "Submit");
		if (ModelInterface->IsLoreReviewOnly())
		{
			SubmitText = LOCTEXT("LoreReviewOnlyButton", "Create or Update CR");
		}
		else if (ModelInterface->IsLorePushOnly())
		{
			SubmitText = ModelInterface->GetLoreReviewChoice().bCreateReview ? LOCTEXT("LorePushAndReviewButton", "Push and CR") : LOCTEXT("LorePushButton", "Push");
		}
		else if (ModelInterface->IsLoreMode())
		{
			switch (ModelInterface->GetLoreSubmitMode())
			{
			case ELoreSubmitMode::Commit:
				SubmitText = LOCTEXT("LoreCommitButton", "Commit");
				break;
			case ELoreSubmitMode::CommitAndPush:
				SubmitText = LOCTEXT("LoreCommitAndPushButton", "Commit and Push");
				break;
			case ELoreSubmitMode::CommitPushAndReview:
				SubmitText = LOCTEXT("LoreCommitPushAndReviewButton", "Commit, Push and CR");
				break;
			}
		}
		FinalText = ModelInterface->IsIntegrationRequired() && !ModelInterface->LockdownStatus.bIsAllowlisted ? NSLOCTEXT("SourceControl.SubmitPanel", "IntegrationButton", "Open Integration Window") : SubmitText;
	}

	return FinalText;
}

FText SubmitToolWidget::GetValidateButtonTooltip() const
{

	FText FinalText;

	if(ModelInterface->IsValidationRunning())
	{
		FinalText = NSLOCTEXT("SourceControl.SubmitPanel", "CancelValidateButtonTooltip", "Stops the currently running validations.");
	}
	else
	{
		if(ModelInterface->CanCancelP4Operations())
		{
			FinalText = NSLOCTEXT("SourceControl.SubmitPanel", "CancelP4OpButtonTooltip", "Cancels the currently running P4 Operations.");
		}
		else
		{
			FinalText = ModelInterface->IsLoreMode() ? NSLOCTEXT("SourceControl.SubmitPanel", "LoreValidateButtonTooltip", "Run all the validators for the pending changes.") : NSLOCTEXT("SourceControl.SubmitPanel", "ValidateButtonTooltip", "Run all the validators for this changelist.");
		}
	}
	return FinalText;
}

FText SubmitToolWidget::GetAutoSubmitToolTip() const
{
	return ModelInterface->CanAutoSubmit()
		? LOCTEXT("AutoSubmitTooltip", "Runs the main button when every validator passes.")
		: LOCTEXT("AutoSubmitNothingToValidateTooltip", "There is no revision to validate, so nothing would start it; use the main button.");
}

FText SubmitToolWidget::GetValidateButtonText() const
{
	FText FinalText;

	if(ModelInterface->IsValidationRunning())
	{
		FinalText = NSLOCTEXT("SourceControl.SubmitPanel", "CancelValidateButton", "Stop Validations");
	}
	else
	{
		if(ModelInterface->CanCancelP4Operations())
		{
			FinalText = NSLOCTEXT("SourceControl.SubmitPanel", "CancelP4OpButtonText", "Cancel P4 Operations");
		}
		else
		{
			FinalText = NSLOCTEXT("SourceControl.SubmitPanel", "ValidateButtonText", "Validate");
		}
	}
	return FinalText;
}

void SubmitToolWidget::OnSingleValidatorFinished(const FValidatorBase& InValidator)
{
	if(!InValidator.GetHasPassed())
	{
		ValidatorLogTab->FlashTab();
		ValidatorLogWidget->ScrollToEnd();
	}
}

void SubmitToolWidget::OnValidationQueueFinished(const bool bInSuccess)
{
	if (!bInSuccess)
	{
		SummaryLogWidget->ScrollToEnd();
	}
}

void SubmitToolWidget::OnValidationUpdated(bool bValid)
{
	if(bValid)
	{
		ValidateBtn->SetButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("Button"));
	}
	else
	{
		ValidateBtn->SetButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("PrimaryButton"));
		ValidatorLogWidget->ScrollToEnd();
	}
}

#if PLATFORM_WINDOWS
FReply SubmitToolWidget::CopyAllLogsClicked()
{
	TRACE_BOOKMARK(TEXT("CopyAllLogsClicked"));
	TRACE_CPUPROFILER_EVENT_FLUSH();

	TArray<FString> Files;
	for (const FString& Path : ModelInterface->GetParameters().CopyLogParameters.LogsToCollect)
	{
		FString FullPath = FPaths::ConvertRelativePathToFull(FConfiguration::Substitute(Path));
		if (IFileManager::Get().FileExists(*FullPath))
		{
			Files.Emplace(MoveTemp(FullPath));
		}
	}

	FSubmitToolCoreUtils::CopyDiagnosticFilesToClipboard(Files);

	UE_LOGF(LogSubmitTool,Display, "Log files have been copied to the clipboard");
	return FReply::Handled();
}
#endif


#undef LOCTEXT_NAMESPACE
