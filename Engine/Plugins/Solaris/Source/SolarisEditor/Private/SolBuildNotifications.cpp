// Copyright Epic Games, Inc. All Rights Reserved.

#include "SolBuildNotifications.h"
#include "SolBuildDiagnostic.h"
#include "SolEditorSettings.h"
#include "ISolarisEditorModule.h"
#include "Templates/SharedPointer.h"
#include "Internationalization/Internationalization.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "CoreGlobals.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "HAL/PlatformProcess.h"
#include "Modules/ModuleManager.h"
#include "MessageLogModule.h"
#include "IMessageLogListing.h"
#include "Logging/MessageLog.h"
#include "Logging/TokenizedMessage.h"
#include "Styling/AppStyle.h"
#include "SolEditorSettings.h"
#include "SolBuildResults.h"
#include "ISolarisRuntime.h"
#include "SolarisEditorStyle.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Styling/SlateBrush.h"
#include "Framework/Text/RichTextLayoutMarshaller.h"
#include "Framework/Text/SlateHyperlinkRun.h"
#include "Framework/Text/TextDecorators.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Logging/LogMacros.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"

#define LOCTEXT_NAMESPACE "SolarisNotifications"
DEFINE_LOG_CATEGORY_STATIC(VerseBuild, Log, All)



/* SolBuildNotifications_Impl
 *****************************************************************************/

namespace SolBuildNotifications_Impl
{
	static FName MsgLogCategory(TEXT("VerseBuild"));

	static void OnScriptLinkClicked(const FSlateHyperlinkRun::FMetadata& Metadata);
	static void OpenScriptFile(const FString& InFilePath, const int32 InLine, const int32 InCharacter);
	static bool DiagnosticsToRichText(const TArray<FSolDiagnostic>& BuildDiagnostics, FText& OutText);
	static TSharedRef<SButton> MakeButton(const FText& Text, const FOnClicked& OnClick);
}

static void SolBuildNotifications_Impl::OnScriptLinkClicked(const FSlateHyperlinkRun::FMetadata& Metadata)
{
	const FString* Uri = Metadata.Find(TEXT("href"));
	if (Uri)
	{
		uint32 Line = 0, CharIndex = 0;

		FString FilePath, UriArgs;
		if (Uri->Split(TEXT("?"), &FilePath, &UriArgs))
		{
			FParse::Value(*UriArgs, TEXT("line="), Line);
			FParse::Value(*UriArgs, TEXT("char="), CharIndex);
		}
		else
		{
			FilePath = *Uri;
		}

		OpenScriptFile(FilePath, Line, CharIndex);
	}
}

void SolBuildNotifications_Impl::OpenScriptFile(const FString& InFilePath, const int32 InLine, const int32 InCharacter)
{
	ISolarisEditorModule::Get().EditVerseFile(InFilePath, InLine, InCharacter);
}

static bool SolBuildNotifications_Impl::DiagnosticsToRichText(const TArray<FSolDiagnostic>& BuildDiagnostics, FText& OutText)
{
	FTextBuilder DiagnosticText;

	static const int32 MaxListingLimit = 3;
	for (const FSolDiagnostic& Diagnostic : BuildDiagnostics)
	{
		const FSolDiagnosticInfo& DiagnosticDesc = Diagnostic.Info;

		if (DiagnosticDesc.Severity != ELogVerbosity::Error)
		{
			continue;
		}

		const FSolDiagnosticLocus& DiagnosticLoc = Diagnostic.Location;

		FString LocusString = FString::Printf(TEXT("%s(%d,%d, %d,%d)"),
			*FPaths::GetCleanFilename(DiagnosticLoc.FilePath),
			DiagnosticLoc.RowSpan.X,
			DiagnosticLoc.ColSpan.X,
			DiagnosticLoc.RowSpan.Y,
			DiagnosticLoc.ColSpan.Y
		);

		FFormatNamedArguments TextArgs;
		TextArgs.Add(TEXT("FilePath"), FText::FromString(DiagnosticLoc.FilePath));
		TextArgs.Add(TEXT("Line"), DiagnosticLoc.RowSpan.X);
		TextArgs.Add(TEXT("Character"), DiagnosticLoc.ColSpan.X);
		TextArgs.Add(TEXT("Locus"), FText::FromString(LocusString));
		TextArgs.Add(TEXT("Description"), FText::FromString(DiagnosticDesc.ToString()));

		DiagnosticText.AppendLineFormat(LOCTEXT("RichDiagnostic_Format", "<a id=\"script_link\" href=\"{FilePath}?line={Line}&char={Character}\" style=\"Common.GotoBlueprintHyperlink\">{Locus}</>: {Description}"), TextArgs);
	}
	OutText = DiagnosticText.ToText();

	return !DiagnosticText.IsEmpty();
}

TSharedRef<SButton> SolBuildNotifications_Impl::MakeButton(const FText& Text, const FOnClicked& OnClick)
{
	return SNew(SButton)
		.OnClicked(OnClick)
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Center)
		[
			SNew(STextBlock).Text(Text)
		]
	];
}

/* SSolBuildDialog
 *****************************************************************************/

class SSolBuildDialog : public SWindow
{
public:
	SLATE_BEGIN_ARGS(SSolBuildDialog)
		: _IncludeCancelButton(true)
	{
		_AccessibleParams = FAccessibleWidgetData(EAccessibleBehavior::Auto);
	}
		SLATE_ARGUMENT(FText, Title)
		SLATE_ARGUMENT(FName, IconBrush)
		SLATE_ARGUMENT(TArray<TSharedRef<SButton>>, Buttons)
		SLATE_ARGUMENT(TSharedPtr<SWidget>, DialogContent)
		SLATE_ARGUMENT(bool, IncludeCancelButton)
	SLATE_END_ARGS()

public:
	void Construct(const FArguments& InArgs);
	~SSolBuildDialog();

	void SetOnTickDelegate(FWidgetActiveTimerDelegate OnTick);

	void ShowModal();
	void RequestClose();

private:
	FReply OnCancelClicked();
	TSharedPtr<FActiveTimerHandle> OnTickHandle;
};

void SSolBuildDialog::Construct(const FArguments& InArgs)
{
	TSharedPtr<SHorizontalBox> ContentBox;
	TSharedPtr<SHorizontalBox> ButtonBox;

	SWindow::Construct(SWindow::FArguments()
		.Title(InArgs._Title)
		.SizingRule(ESizingRule::Autosized)
		.SupportsMaximize(false)
		.SupportsMinimize(false)
	[
		SNew(SBorder)
			.Padding(4.f)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
				.FillHeight(1.0f)
			[
				SAssignNew(ContentBox, SHorizontalBox)
			]
			+ SVerticalBox::Slot()
				.VAlign(VAlign_Center)
				.AutoHeight()
			[
				SAssignNew(ButtonBox, SHorizontalBox)
			]
		]
	]);

	if (InArgs._IconBrush.IsValid())
	{
		const FSlateBrush* ImageBrush = FAppStyle::GetBrush(InArgs._IconBrush);
		if (ImageBrush != nullptr)
		{
			ContentBox->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Left)
				.Padding(0, 0, 8, 0)
			[
				SNew(SImage)
					.Image(ImageBrush)
			];
		}
	}


	ContentBox->AddSlot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		.HAlign(HAlign_Left)
	[
		InArgs._DialogContent.ToSharedRef()
	];

	ButtonBox->AddSlot()
		.AutoWidth()
	[
		SNew(SSpacer)
			.Size(FVector2D(20.0f, 1.0f))
	];

	TSharedPtr<SUniformGridPanel> ButtonPanel;

	ButtonBox->AddSlot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		.HAlign(HAlign_Right)
	[
		SAssignNew(ButtonPanel, SUniformGridPanel)
			.SlotPadding(FAppStyle::GetMargin("StandardDialog.SlotPadding"))
			.MinDesiredSlotWidth(FAppStyle::GetFloat("StandardDialog.MinDesiredSlotWidth"))
			.MinDesiredSlotHeight(FAppStyle::GetFloat("StandardDialog.MinDesiredSlotHeight"))
	];

	for (const TSharedRef<SButton>& Button : InArgs._Buttons)
	{
		ButtonPanel->AddSlot(ButtonPanel->GetChildren()->Num(), 0)
			[
				Button
			];
	}

	if (InArgs._IncludeCancelButton || InArgs._Buttons.Num() == 0)
	{
		ButtonPanel->AddSlot(ButtonPanel->GetChildren()->Num(), 0)
			[
				SolBuildNotifications_Impl::MakeButton(NSLOCTEXT("Dialogs", "EAppReturnTypeCancel", "Cancel"), FOnClicked::CreateRaw(this, &SSolBuildDialog::OnCancelClicked))
			];
	}
}

SSolBuildDialog::~SSolBuildDialog()
{
	if (OnTickHandle.IsValid())
	{
		UnRegisterActiveTimer(OnTickHandle.ToSharedRef());
	}
}

void SSolBuildDialog::SetOnTickDelegate(FWidgetActiveTimerDelegate OnTick)
{
	if (OnTickHandle.IsValid())
	{
		UnRegisterActiveTimer(OnTickHandle.ToSharedRef());
	}
	OnTickHandle.Reset();
	if (OnTick.IsBound())
	{
		OnTickHandle = RegisterActiveTimer(0.f, OnTick);
	}
}

void SSolBuildDialog::ShowModal()
{
	FSlateApplication::Get().AddModalWindow(StaticCastSharedRef<SWindow>(this->AsShared()), FGlobalTabmanager::Get()->GetRootWindow());
}

void SSolBuildDialog::RequestClose()
{
	FSlateApplication::Get().RequestDestroyWindow(StaticCastSharedRef<SWindow>(this->AsShared()));
}

FReply SSolBuildDialog::OnCancelClicked()
{
	RequestClose();
	return FReply::Handled();
}

/* FScriptLinkMessageToken
 *****************************************************************************/

 /** Extension of message token to allow opening script files when clicking on the linked asset name. */
class FScriptLinkMessageToken : public IMessageToken
{
public:
	/** Factory method, tokens can only be constructed as shared refs */
	static TSharedRef<FScriptLinkMessageToken> Create(const FSolDiagnosticLocus& DiagnosticLocus);

	/** Begin IMessageToken interface */
	virtual EMessageToken::Type GetType() const override 
	{ 
		// Dictates the link's appearance/look (the image associated with it, etc.)
		return EMessageToken::AssetName; 
	}
	/** End IMessageToken interface */

private:
	/** Private constructor */
	FScriptLinkMessageToken(const FSolDiagnosticLocus& DiagnosticLocus);

	/** Attempts to open the specified script file. */
	static void OpenScriptFile(const TSharedRef<IMessageToken>& Token, FString InFilePath, const int32 InLine, const int32 InCharacter);

	// Associate location in the script file.
	FSolDiagnosticLocus Locus;
};

TSharedRef<FScriptLinkMessageToken> FScriptLinkMessageToken::Create(const FSolDiagnosticLocus& DiagnosticLocus)
{
	return MakeShareable<FScriptLinkMessageToken>(new FScriptLinkMessageToken(DiagnosticLocus));
}

FScriptLinkMessageToken::FScriptLinkMessageToken(const FSolDiagnosticLocus& InLocus)
	: Locus(InLocus)
{
	CachedText = FText::FromString(InLocus.ToString());
	MessageTokenActivated = FOnMessageTokenActivated::CreateStatic(&FScriptLinkMessageToken::OpenScriptFile, InLocus.FilePath, InLocus.RowSpan.GetMin(), InLocus.ColSpan.GetMin());
}

void FScriptLinkMessageToken::OpenScriptFile(const TSharedRef<IMessageToken>& Token, FString InFilePath, const int32 InLine, const int32 InCharacter)
{
	SolBuildNotifications_Impl::OpenScriptFile(InFilePath, InLine, InCharacter);
}

class FAssetLinkMessageToken : public IMessageToken
{
public:
	/** Factory method, tokens can only be constructed as shared refs */
	static TSharedRef<FAssetLinkMessageToken> Create(const FSolDiagnosticLocus& DiagnosticLocus);

	/** Begin IMessageToken interface */
	virtual EMessageToken::Type GetType() const override
	{
		// Dictates the link's appearance/look (the image associated with it, etc.)
		return EMessageToken::AssetName;
	}
	/** End IMessageToken interface */

private:
	/** Private constructor */
	FAssetLinkMessageToken(const FSolDiagnosticLocus& DiagnosticLocus);

	/** Attempts to open the specified asset. */
	static void OpenAsset(const TSharedRef<IMessageToken>& Token, FString InFilePath);
};

TSharedRef<FAssetLinkMessageToken> FAssetLinkMessageToken::Create(const FSolDiagnosticLocus& DiagnosticLocus)
{
	return MakeShareable<FAssetLinkMessageToken>(new FAssetLinkMessageToken(DiagnosticLocus));
}

FAssetLinkMessageToken::FAssetLinkMessageToken(const FSolDiagnosticLocus& InLocus)
{
	const FString& AssetLocus = InLocus.OptionalAssetLocus;
	TArray<FString> ParsedLocus;
	AssetLocus.ParseIntoArray(ParsedLocus, TEXT(":"));

	if (ensure(ParsedLocus.Num() > 0))
	{
		const FString& AssetPath = ParsedLocus[0];
		const FString& PackagePath = FPackageName::ObjectPathToPackageName(AssetPath);
		CachedText = FText::FromString(PackagePath);

		MessageTokenActivated = FOnMessageTokenActivated::CreateStatic(&FAssetLinkMessageToken::OpenAsset, AssetPath);
	}
}

void FAssetLinkMessageToken::OpenAsset(const TSharedRef<IMessageToken>& Token, FString InFilePath)
{
	FAssetData AssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(InFilePath));
	if (UObject* Asset = AssetData.GetAsset())
	{
		GEditor->EditObject(Asset);
	}
}

/* SolBuildNotifications
 *****************************************************************************/

void SolBuildNotifications::LogDiagnosticMessage(const FSolDiagnostic& Diagnostic)
{
	using namespace SolBuildNotifications_Impl;

	if (!USolEditorSanitizationSettings::IsPathValid(Diagnostic.Location.FilePath) && USolEditorSanitizationSettings::GetHideInvalidHyperlinks())
	{
		UE_LOGF(VerseBuild, Warning, "File path did not pass sanitization check. No build diagnostics will be emitted for it.");
		return;
	}

	// Ensure the log listing is properly created with the expected display name
	GetDiagnosticMessageLog();

	//
	// Messages with script link tokens will not automatically populate the 
	// output log, so we mirror it ourselves -- see the UE_LOGF() statements below.

	FMessageLog Message(MsgLogCategory);
	TSharedPtr<FTokenizedMessage> Token;
	if (Diagnostic.Info.Severity == ELogVerbosity::Error)
	{
		Token = Message.Error();
		UE_LOGF(VerseBuild, Error, "%ls", *Diagnostic.ToString());
	}
	else if (Diagnostic.Info.Severity == ELogVerbosity::Warning)
	{
		Token = Message.Warning();
		UE_LOGF(VerseBuild, Warning, "%ls", *Diagnostic.ToString());
	}
	else
	{
		Token = Message.Info();
		UE_LOGF(VerseBuild, Display, "%ls", *Diagnostic.ToString());
	}

	if (Diagnostic.Location.OptionalAssetLocus.IsEmpty())
	{
		Token->AddToken(FScriptLinkMessageToken::Create(Diagnostic.Location));
	}
	else
	{
		Token->AddToken(FAssetLinkMessageToken::Create(Diagnostic.Location));
	}

	Token->AddToken(FTextToken::Create(FText::Format(LOCTEXT("DiagnosticConcatFmt", ": {0}"), FText::FromString(Diagnostic.Info.ToString()))));
}

void SolBuildNotifications::LogBuildMessage(const FText& Message, EMessageSeverity::Type Severity)
{
	using namespace SolBuildNotifications_Impl;

	// Ensure the log listing is properly created with the expected display name
	GetDiagnosticMessageLog();

	if (Severity == EMessageSeverity::Error)
	{
		FMessageLog(MsgLogCategory).Error(Message);
	}
	else if (Severity == EMessageSeverity::Warning)
	{
		FMessageLog(MsgLogCategory).Warning(Message);
	}
	else
	{
		FMessageLog(MsgLogCategory).Info(Message);
	}
}

TSharedRef<IMessageLogListing> SolBuildNotifications::GetDiagnosticMessageLog()
{
	using namespace SolBuildNotifications_Impl;

	FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
	if (!MessageLogModule.IsRegisteredLogListing(MsgLogCategory))
	{
		MessageLogModule.RegisterLogListing(MsgLogCategory, LOCTEXT("ScriptErrors_LogCategoryName", "Verse Build"));
	}
	return MessageLogModule.GetLogListing(MsgLogCategory);
}

TSharedPtr<SNotificationItem> SolBuildNotifications::ShowBuildErrorNotification(const FRebuildDelegate& RebuildRequest)
{
	TSharedRef<IMessageLogListing> MsgLogListing = GetDiagnosticMessageLog();
	const int32 ErrorCount = MsgLogListing->NumMessages(EMessageSeverity::Error);

	FNotificationInfo Info(FText::GetEmpty());

	/** Handle struct, which allows the notification button to act on the widget itself. */
	struct FNotificationHandle
	{
		void RequestClose()
		{
			if (Widget.IsValid())
			{
				Widget->SetEnabled(false);
				Widget->SetCompletionState(SNotificationItem::CS_Success);
				Widget->ExpireAndFadeout();
				Widget.Reset();
			}
		}
		TSharedPtr<SNotificationItem> Widget;
	};
	TSharedRef<FNotificationHandle> NotificationHandle = MakeShared<FNotificationHandle>();

	FSlateIcon BuildScriptsErrorIcon(FSlateIcon(FSolarisEditorStyle::Get().GetStyleSetName(), FSolarisEditorStyle::BuildScriptsErrorIconStyleName));
	Info.Image = BuildScriptsErrorIcon.GetIcon();
	Info.bFireAndForget = true;
	Info.ExpireDuration = 2.5f;

	NotificationHandle->Widget = FSlateNotificationManager::Get().AddNotification(Info);
	if (!NotificationHandle->Widget.IsValid())
	{
		ensure(!FSlateApplication::IsInitialized()); // Widget should be present otherwise
		return nullptr;
	}
	
	FFormatNamedArguments TextArgs;
	TextArgs.Add(TEXT("ErrorCount"), ErrorCount);
	if (ErrorCount == 1)
	{
		TextArgs.Add(TEXT("DiagnosticPlurality"), LOCTEXT("SingularError", "error"));
	}
	else
	{
		TextArgs.Add(TEXT("DiagnosticPlurality"), LOCTEXT("PluralErrors", "errors"));
	}
	NotificationHandle->Widget->SetText(FText::Format(LOCTEXT("ErrorWarningFormat", "{ErrorCount} Verse build {DiagnosticPlurality}"), TextArgs));

	// Automatically open Verse Build log upon errors
	FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
	MessageLogModule.OpenMessageLog(SolBuildNotifications_Impl::MsgLogCategory);

	return NotificationHandle->Widget;
}

bool SolBuildNotifications::ShowBuildErrorModalDialog(
	const TArray<FSolDiagnostic>& BuildDiagnostics, 
	bool                          bIsLinkErrors, 
	const FRebuildDelegate&       RebuildRequest,
	const FForceLinkDelegate&     OnForceLink)
{
	// The modal cannot be shown or answered in a non-interactive session
	if (FApp::IsUnattended() || GIsRunningUnattendedScript || !FSlateApplication::IsInitialized())
	{
		UE_LOGF(VerseBuild, Error, "Unresolved Verse %ls errors in a non-interactive session.", bIsLinkErrors ? TEXT("link") : TEXT("build"));

		for (const FSolDiagnostic& Diagnostic : BuildDiagnostics)
		{
			if (Diagnostic.Info.Severity == ELogVerbosity::Error)
			{
				UE_LOGF(VerseBuild, Error, "%ls", *Diagnostic.ToString());
			}
			else if (Diagnostic.Info.Severity == ELogVerbosity::Warning)
			{
				UE_LOGF(VerseBuild, Warning, "%ls", *Diagnostic.ToString());
			}
			else
			{
				UE_LOGF(VerseBuild, Display, "%ls", *Diagnostic.ToString());
			}
		}

		return false;
	}

	TSharedRef<SVerticalBox> DialogContents = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		[
			SNew(STextBlock)
				.Text(LOCTEXT("ScriptErrors_ContinuePrompt", "One or more script files has an unresolved build error. Are you sure you want to continue?"))
		];

	EVisibility ThrobberVisibility = EVisibility::Collapsed;
	DialogContents->AddSlot()
		[
			SNew(SThrobber)
				.Visibility_Lambda([&ThrobberVisibility]()->EVisibility {return ThrobberVisibility;})
		];

	TSharedRef<FRichTextLayoutMarshaller> RichTextMarshaller = FRichTextLayoutMarshaller::Create(TArray<TSharedRef<ITextDecorator>>(), &FAppStyle::Get());
	RichTextMarshaller->AppendInlineDecorator(FHyperlinkDecorator::Create(TEXT("script_link"), FSlateHyperlinkRun::FOnClick::CreateStatic(&SolBuildNotifications_Impl::OnScriptLinkClicked)));

	TSharedPtr<SMultiLineEditableTextBox> DiagnosticsTextBox;
	EVisibility DiagnosticsVisibility = EVisibility::Visible;
	DialogContents->AddSlot()
		.Padding(0, 4, 0, 0)
		.AutoHeight()
		.HAlign(HAlign_Fill)
		.MaxHeight(200)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
				.MaxWidth(550)
				.VAlign(VAlign_Fill)
			[
				SAssignNew(DiagnosticsTextBox, SMultiLineEditableTextBox)
					.Style(FAppStyle::Get(), "Log.TextBox")
					.ForegroundColor(FLinearColor::Gray)
					.Visibility_Lambda([&DiagnosticsVisibility]()->EVisibility {return DiagnosticsVisibility; })
					.IsReadOnly(true)
					.AlwaysShowScrollbars(false)
					.AutoWrapText(true)
					.Marshaller(RichTextMarshaller)
			]
		];


	DialogContents->AddSlot()
		.Padding(0, 4, 0, 0)
		.AutoHeight()
		[
			SNew(SHorizontalBox)
				.Visibility_Lambda([&bIsLinkErrors]()->EVisibility { return bIsLinkErrors ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SHorizontalBox::Slot()
				.AutoWidth()
			[
				SNew(SCheckBox)
					.OnCheckStateChanged_Lambda([](ECheckBoxState NewState)
						{
							USolEditorUserSettings::SetIgnorePendingLinkTasksOnPIE(NewState == ECheckBoxState::Checked);
						})
					.IsChecked_Lambda([]()
						{
							return USolEditorUserSettings::GetIgnorePendingLinkTasksOnPIE()
								? ECheckBoxState::Checked
								: ECheckBoxState::Unchecked;
						})
			]
			+ SHorizontalBox::Slot()
			[
				SNew(STextBlock)
					.Text(LOCTEXT("ScriptErrors_IgnoreLinkErrs", "In the future, ignore incomplete script linking (you expect it to resolve at runtime in PIE)."))
			]
		];

	FText DiagnosticsText;
	SolBuildNotifications_Impl::DiagnosticsToRichText(BuildDiagnostics, DiagnosticsText);

	FText DialogTitle = LOCTEXT("ScriptErrorPrompt_Title", "Script Build Errors");
	FText OkText = NSLOCTEXT("Dialogs", "EAppReturnTypeContinue", "Continue");

	bool bContinueOk = false;
	TSharedPtr<SSolBuildDialog> CustomDialog;

	TArray<TSharedRef<SButton>> DialogButtons;
	DialogButtons.Reserve(3);
	DialogButtons.Emplace(SolBuildNotifications_Impl::MakeButton(OkText, FOnClicked::CreateLambda([&bContinueOk, &CustomDialog]()
		{
			bContinueOk = true;
			CustomDialog->RequestClose();
			return FReply::Handled();
		}))
	);

	bool bReopen = false;
	if (RebuildRequest.IsBound())
	{
		auto OnWaitForRebuild = [&bReopen, &bContinueOk, &bIsLinkErrors, &CustomDialog, &DiagnosticsText, &ThrobberVisibility, &DiagnosticsVisibility](double InCurrentTime, float InDeltaTime, TSharedFuture<TSharedRef<FSolBuildResults>> BuildFuture)
		{
			if (BuildFuture.IsReady())
			{
				const FSolBuildResults& NewBuildResults = *BuildFuture.Get();

				bReopen = SolBuildNotifications_Impl::DiagnosticsToRichText(NewBuildResults.BuildDiagnostics, DiagnosticsText);
				if (bReopen)
				{
					bIsLinkErrors = false;
				}
				else if (NewBuildResults.Runtime && NewBuildResults.Runtime->IsFullyLinked() && !USolEditorUserSettings::GetIgnorePendingLinkTasksOnPIE())
				{
					bIsLinkErrors = true;

					TArray<FSolDiagnostic> LinkDiagnostics;
					NewBuildResults.Runtime->GetLinkStatus(LinkDiagnostics);

					bReopen = SolBuildNotifications_Impl::DiagnosticsToRichText(LinkDiagnostics, DiagnosticsText);
				}

				bContinueOk = !bReopen;
				// Close/Reopen to display some kind of user feedback
				CustomDialog->RequestClose();

				DiagnosticsVisibility = EVisibility::Visible;
				ThrobberVisibility = EVisibility::Collapsed;

				return EActiveTimerReturnType::Stop;
			}
			return EActiveTimerReturnType::Continue;
		};

		FOnClicked OnRetryClicked = FOnClicked::CreateLambda([&ThrobberVisibility, &DiagnosticsVisibility, RebuildRequest, &CustomDialog, &OnWaitForRebuild]()
			{
				ThrobberVisibility = EVisibility::Visible;
				DiagnosticsVisibility = EVisibility::Collapsed;

				TFuture<TSharedRef<FSolBuildResults>> BuildFuture = RebuildRequest.Execute();
				CustomDialog->SetOnTickDelegate(FWidgetActiveTimerDelegate::CreateLambda(OnWaitForRebuild, BuildFuture.Share()));

				return FReply::Handled();
			}
		);

		FText RetryText = LOCTEXT("ScriptErrorPrompt_Retry", "Retry");
		TSharedRef<SButton> RetryButton = SolBuildNotifications_Impl::MakeButton(RetryText, OnRetryClicked);
		DialogButtons.Add(RetryButton);
	}

	int32 ForceLinkIndex = INDEX_NONE;
	do
	{
		bReopen = false;
		DiagnosticsTextBox->SetText(DiagnosticsText);

		if (bIsLinkErrors && OnForceLink.IsBound())
		{
			if (ForceLinkIndex == INDEX_NONE)
			{
				FText ForceLinkText = LOCTEXT("ScriptErrorPrompt_ForceLink", "Force Link");
				ForceLinkIndex = DialogButtons.Emplace(SolBuildNotifications_Impl::MakeButton(ForceLinkText, FOnClicked::CreateLambda([&ThrobberVisibility, &DiagnosticsVisibility, &CustomDialog, OnForceLink, &bContinueOk]()
					{
						ThrobberVisibility = EVisibility::Visible;
						DiagnosticsVisibility = EVisibility::Collapsed;

						OnForceLink.Execute();

						bContinueOk = true;
						CustomDialog->RequestClose();
						
						return FReply::Handled();
					}))
				);
			}
		}
		else if (ForceLinkIndex != INDEX_NONE)
		{
			DialogButtons.RemoveAt(ForceLinkIndex);
			ForceLinkIndex = INDEX_NONE;
		}

		CustomDialog = SNew(SSolBuildDialog)
			.Title(DialogTitle)
			.IconBrush("NotificationList.DefaultMessage")
			.DialogContent(DialogContents)
			.Buttons(DialogButtons)
			.IncludeCancelButton(true);
		CustomDialog->ShowModal();

		// We reopen on retry instead of just refreshing the dialog to: 1) provide feedback to the user, & 2) allow for logging errors.
	} while (bReopen); //-V654

	return bContinueOk;
}

#undef LOCTEXT_NAMESPACE