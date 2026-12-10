// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SLoginDiagnostics.h"

#include "Async/Async.h"
#include "Containers/StringConv.h"
#include "CoreGlobals.h"
#include "DesktopPlatformModule.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Experimental/BuildServerInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Text/SlateHyperlinkRun.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Base64.h"
#include "Misc/CString.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "String/ParseTokens.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Tasks/Task.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SLoginDiagnostics"

namespace UE::LoginDiagnostics::Private
{
	/** Click handler for the <a id="browser" href="..."> run in the config-driven support message. */
	static void OnSupportLinkClicked(const FSlateHyperlinkRun::FMetadata& Metadata)
	{
		if (const FString* Url = Metadata.Find(TEXT("href")))
		{
			FPlatformProcess::LaunchURL(**Url, nullptr, nullptr);
		}
	}

	static bool IsTimestampClaim(const FString& ClaimName)
	{
		static const TCHAR* const TimestampClaimNames[] = { TEXT("exp"), TEXT("iat"), TEXT("nbf"), TEXT("auth_time"), TEXT("updated_at") };
		for (const TCHAR* TimestampClaimName : TimestampClaimNames)
		{
			if (FCString::Strcmp(*ClaimName, TimestampClaimName) == 0)
			{
				return true;
			}
		}
		return false;
	}

	/** Reads a claim as Unix seconds. Rejects anything non-integral or outside FDateTime's range so a malformed claim cannot produce an invalid date. */
	static bool TryGetUnixTimestamp(const TSharedPtr<FJsonValue>& Value, FDateTime& OutTimestamp)
	{
		if (!Value.IsValid() || Value->Type != EJson::Number)
		{
			return false;
		}
		constexpr double MaxUnixSeconds = 253402300799.0; // 9999-12-31 23:59:59, the last second FDateTime can represent
		const double Seconds = Value->AsNumber();
		if (!FMath::IsFinite(Seconds) || Seconds < 0.0 || Seconds > MaxUnixSeconds || Seconds != FMath::FloorToDouble(Seconds))
		{
			return false;
		}
		OutTimestamp = FDateTime::FromUnixTimestamp(static_cast<int64>(Seconds));
		return true;
	}

	/** What went wrong and what to do about it, in the user's terms. The technical reason lives in the Details section. */
	static FText GetUserFacingFailureMessage(EOidcLoginOutcome Outcome)
	{
		switch (Outcome)
		{
		case EOidcLoginOutcome::ServiceUnreachable:
			return LOCTEXT("Failure_Network", "The sign-in service could not be reached. Check your network connection, VPN and proxy settings, then click Refresh.");
		case EOidcLoginOutcome::ConfigurationInvalid:
			return LOCTEXT("Failure_Config", "The sign-in settings provided by the build service could not be read. Contact the build service owners.");
		case EOidcLoginOutcome::InteractionRequired:
			return LOCTEXT("Failure_InteractionRequired", "Sign-in needs to be completed in a browser and was not finished in time. Use the connect link in the main window to sign in, then click Refresh.");
		case EOidcLoginOutcome::InteractionFailed:
			return LOCTEXT("Failure_InteractionFailed", "Browser sign-in did not complete. Click Refresh and finish signing in with the browser window that opens. If this keeps happening, make sure your account has access to the build service.");
		case EOidcLoginOutcome::LoginFlowUnavailable:
			return LOCTEXT("Failure_FlowUnavailable", "Sign-in could not be started on this machine. Close any other sign-in windows and click Refresh. If this keeps happening, your installation may be incomplete.");
		default:
			return LOCTEXT("Failure_Generic", "Sign-in failed with an unexpected error. Click Refresh to try again. If this keeps happening, copy the details below and contact the build service owners.");
		}
	}

	static FString FormatUtcTimestamp(const FDateTime& Timestamp)
	{
		return Timestamp.ToString(TEXT("%Y-%m-%d %H:%M:%S")) + TEXT(" UTC");
	}

	static FString FormatRelativeSeconds(double Seconds)
	{
		if (Seconds >= 0.0)
		{
			return FString::Printf(TEXT("in %.0f s"), Seconds);
		}
		return FString::Printf(TEXT("%.0f s ago"), -Seconds);
	}

	static bool IsArrayOfStrings(const TArray<TSharedPtr<FJsonValue>>& Array)
	{
		if (Array.IsEmpty())
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Element : Array)
		{
			if (!Element.IsValid() || Element->Type != EJson::String)
			{
				return false;
			}
		}
		return true;
	}

	/** Renders a claim value for display. Multi-line results use '\n' separators; AppendClaims re-indents them for the clipboard report. */
	static FString JsonValueToString(const TSharedPtr<FJsonValue>& Value)
	{
		if (!Value.IsValid())
		{
			return FString();
		}

		switch (Value->Type)
		{
		case EJson::String:
			return Value->AsString();
		case EJson::Boolean:
			return Value->AsBool() ? TEXT("true") : TEXT("false");
		case EJson::Null:
			return TEXT("null");
		case EJson::Number:
		{
			const double Number = Value->AsNumber();
			// JWT numeric claims (timestamps, ids) are integers; avoid rendering them as 1.7e+09.
			if (FMath::IsFinite(Number) && FMath::Abs(Number) < 9007199254740992.0 && Number == FMath::FloorToDouble(Number))
			{
				return FString::Printf(TEXT("%lld"), static_cast<int64>(Number));
			}
			return FString::SanitizeFloat(Number);
		}
		case EJson::Array:
		{
			// Lists of strings (roles, groups, audiences) are far easier to read one per line than as a JSON array.
			const TArray<TSharedPtr<FJsonValue>>& Array = Value->AsArray();
			if (IsArrayOfStrings(Array))
			{
				TArray<FString> Lines;
				Lines.Reserve(Array.Num());
				for (const TSharedPtr<FJsonValue>& Element : Array)
				{
					Lines.Add(Element->AsString());
				}
				return FString::Join(Lines, TEXT("\n"));
			}
		}
		[[fallthrough]];
		default:
		{
			FString Serialized;
			TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Serialized);
			FJsonSerializer::Serialize(Value.ToSharedRef(), FString(), Writer);
			return Serialized;
		}
		}
	}
}

/** One sign-in in flight. Outlives the widget that started it so a reopened window can attach to it and shutdown can wait for it. */
struct SLoginDiagnostics::FSignInAttempt
{
	FString Host;
	UE::Tasks::FTask Task;
	/** The widget that shows the outcome when it arrives; a reopened window replaces it. Game thread only. */
	TWeakPtr<SLoginDiagnostics> Listener;
};

TSharedPtr<SLoginDiagnostics::FSignInAttempt> SLoginDiagnostics::PendingAttempt;

void SLoginDiagnostics::WaitForPendingSignIn()
{
	if (PendingAttempt.IsValid())
	{
		UE_LOGF(LogSlate, Display, "Waiting for the login diagnostics sign-in to %ls to finish before shutting down.", *PendingAttempt->Host);
		PendingAttempt->Task.Wait();
		PendingAttempt.Reset();
	}
}

void SLoginDiagnostics::Construct(const FArguments& InArgs)
{
	BuildServiceInstance = InArgs._BuildServiceInstance;
	FailureSupportMessage = InArgs._FailureSupportMessage;

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(FMargin(12.0f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 8.0f)
			[
				SAssignNew(StatusText, STextBlock)
				.AutoWrapText(true)
				.ColorAndOpacity(this, &SLoginDiagnostics::GetStatusColor)
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("ToolPanel.DarkGroupBorder"))
				.Padding(FMargin(8.0f))
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()
					[
						SAssignNew(ResultsPanel, SVerticalBox)
					]
				]
			]

			// Config-driven support message, placed and styled exactly as beneath the main window's build list so users
			// find the same pointer in the same place; visible only while a failure is current and a message is configured.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Bottom)
			.Padding(10.0f, 0.0f, 10.0f, 3.0f)
			[
				SNew(SRichTextBlock)
				.Text(FailureSupportMessage)
				.AutoWrapText(true)
				.Visibility(this, &SLoginDiagnostics::GetSupportMessageVisibility)
				+ SRichTextBlock::HyperlinkDecorator(TEXT("browser"), FSlateHyperlinkRun::FOnClick::CreateStatic(&UE::LoginDiagnostics::Private::OnSupportLinkClicked))
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Right)
			.Padding(0.0f, 12.0f, 0.0f, 0.0f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(SButton)
					.Text(LOCTEXT("CopyButton", "Copy"))
					.ToolTipText(LOCTEXT("CopyButton_ToolTip", "Copy everything shown here to the clipboard, ready to paste into a support request. The access token itself is never included."))
					.IsEnabled(this, &SLoginDiagnostics::CanCopy)
					.OnClicked(this, &SLoginDiagnostics::OnCopyClicked)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(SButton)
					.Text(LOCTEXT("RefreshButton", "Refresh"))
					.ToolTipText(LOCTEXT("RefreshButton_ToolTip", "Sign in again and refresh the information shown here"))
					.IsEnabled(this, &SLoginDiagnostics::CanRefresh)
					.OnClicked(this, &SLoginDiagnostics::OnRefreshClicked)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.Text(LOCTEXT("CloseButton", "Close"))
					.OnClicked(this, &SLoginDiagnostics::OnCloseClicked)
				]
			]
		]
	];

	StartCollection();
}

FString SLoginDiagnostics::ResolveHost() const
{
	if (!BuildServiceInstance.IsValid())
	{
		return FString();
	}

	// The resolved host is written by the connect task; only read it once that task has finished, and fall back to
	// the first configured candidate before then so login diagnostics can still be collected.
	using EConnectionState = UE::Zen::Build::FBuildServiceInstance::EConnectionState;
	const EConnectionState ConnectionState = BuildServiceInstance->GetConnectionState();
	FString Host;
	if (ConnectionState == EConnectionState::ConnectionSucceeded || ConnectionState == EConnectionState::ConnectionFailed)
	{
		Host = FString(BuildServiceInstance->GetEffectiveDomain());
	}
	if (!Host.IsEmpty())
	{
		return Host;
	}

	UE::String::ParseTokens(BuildServiceInstance->GetSettings().GetHost(), TEXT(';'), [&Host](FStringView Candidate)
	{
		if (Host.IsEmpty())
		{
			Host = FString(Candidate);
		}
	}, UE::String::EParseTokensOptions::SkipEmpty | UE::String::EParseTokensOptions::Trim);

	return Host;
}

void SLoginDiagnostics::ShowSigningIn(const FString& Host)
{
	bCollectionInProgress = true;
	bHasLoginDiagnostics = false;
	ResultsPanel->ClearChildren();
	StatusText->SetText(FText::Format(LOCTEXT("StatusAcquiring", "Signing in to {0}... If a browser window opens, finish signing in within about 30 seconds."), FText::FromString(Host)));
}

void SLoginDiagnostics::StartCollection()
{
	if (bCollectionInProgress)
	{
		return;
	}

	if (PendingAttempt.IsValid())
	{
		// A sign-in started from an earlier window is still running, possibly waiting on the browser. Show its outcome
		// here when it arrives rather than starting a second interactive sign-in alongside it.
		PendingAttempt->Listener = SharedThis(this);
		ShowSigningIn(PendingAttempt->Host);
		return;
	}

	const FString Host = ResolveHost();
	if (Host.IsEmpty())
	{
		FLoginDiagnostics FailedData;
		FailedData.CollectedAt = FDateTime::UtcNow();
		FailedData.ErrorMessage = TEXT("No build service host is configured, so there is no OIDC provider to sign in to.");
		FailedData.UserFacingFailureMessage = LOCTEXT("Failure_NoHost", "No build service host is configured for this tool, so there is nothing to sign in to. Contact the build service owners.");
		OnCollectionComplete(MoveTemp(FailedData));
		return;
	}

	// Load the module on the game thread; the worker only uses the already-loaded interface.
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();

	TSharedRef<FSignInAttempt> Attempt = MakeShared<FSignInAttempt>();
	Attempt->Host = Host;
	Attempt->Listener = SharedThis(this);
	PendingAttempt = Attempt;
	ShowSigningIn(Host);

	TWeakPtr<FSignInAttempt> WeakAttempt = Attempt;
	Attempt->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [WeakAttempt, DesktopPlatform, Host]()
	{
		FLoginDiagnostics CollectedData = CollectLoginDiagnostics(DesktopPlatform, Host);
		AsyncTask(ENamedThreads::GameThread, [WeakAttempt, CollectedData = MoveTemp(CollectedData)]() mutable
		{
			TSharedPtr<FSignInAttempt> FinishedAttempt = WeakAttempt.Pin();
			if (FinishedAttempt.IsValid() && PendingAttempt == FinishedAttempt)
			{
				PendingAttempt.Reset();
			}
			TSharedPtr<SLoginDiagnostics> Widget = FinishedAttempt.IsValid() ? FinishedAttempt->Listener.Pin() : nullptr;
			if (Widget.IsValid())
			{
				Widget->OnCollectionComplete(MoveTemp(CollectedData));
			}
		});
	});
}

SLoginDiagnostics::FLoginDiagnostics SLoginDiagnostics::CollectLoginDiagnostics(IDesktopPlatform* DesktopPlatform, const FString& Host)
{
	using namespace UE::LoginDiagnostics::Private;

	FLoginDiagnostics Result;
	Result.Host = Host;
	Result.CollectedAt = FDateTime::UtcNow();

	if (DesktopPlatform == nullptr)
	{
		Result.Outcome = EOidcLoginOutcome::LoginFlowUnavailable;
		Result.ErrorMessage = TEXT("The DesktopPlatform module is unavailable, so OIDC sign-in cannot be performed.");
		Result.UserFacingFailureMessage = LOCTEXT("Failure_NoDesktopPlatform", "This installation cannot perform sign-in because a required component is missing. Reinstall or re-sync the tool.");
		return Result;
	}

	FOidcLoginResult LoginResult;
	const double StartTime = FPlatformTime::Seconds();
	// Time-limited rather than fully interactive: this window is for diagnosis, the main window's connect link is the place
	// for an open-ended browser sign-in, and a bounded wait keeps application shutdown bounded too.
	const bool bSignedIn = DesktopPlatform->GetOidcAccessTokenWithRemoteConfig(FPaths::RootDir(), Host, EDesktopLoginInteractionLevel::TimeLimited, GWarn, LoginResult);
	Result.DurationSeconds = FPlatformTime::Seconds() - StartTime;
	Result.Outcome = LoginResult.Outcome;
	Result.SignInLog = MoveTemp(LoginResult.Diagnostics);
	Result.bWasInteractiveLogin = LoginResult.bUsedInteractiveLogin;
	Result.ExpiresAt = LoginResult.ExpiresAt;

	if (!bSignedIn)
	{
		Result.ErrorMessage = LoginResult.FailureReason.IsEmpty()
			? FString(TEXT("Sign-in did not produce an access token."))
			: MoveTemp(LoginResult.FailureReason);
		Result.UserFacingFailureMessage = GetUserFacingFailureMessage(Result.Outcome);
		return Result;
	}

	Result.bSucceeded = true;
	if (LoginResult.Outcome == EOidcLoginOutcome::AuthNotRequired || LoginResult.Token.IsEmpty())
	{
		Result.bAuthDisabled = true;
		return Result;
	}

	Result.TokenLength = LoginResult.Token.Len();
	Result.bIsJwt = DecodeJwt(LoginResult.Token, Result.HeaderClaims, Result.PayloadClaims);
	return Result;
}

bool SLoginDiagnostics::DecodeJwt(const FString& Token, TArray<FClaim>& OutHeaderClaims, TArray<FClaim>& OutPayloadClaims)
{
	TArray<FString> Segments;
	Token.ParseIntoArray(Segments, TEXT("."), /*InCullEmpty*/ false);
	if (Segments.Num() != 3)
	{
		return false;
	}

	return DecodeJwtSegment(Segments[0], OutHeaderClaims) && DecodeJwtSegment(Segments[1], OutPayloadClaims);
}

bool SLoginDiagnostics::DecodeJwtSegment(const FString& Segment, TArray<FClaim>& OutClaims)
{
	using namespace UE::LoginDiagnostics::Private;

	TArray<uint8> DecodedBytes;
	if (!FBase64::Decode(Segment, DecodedBytes, EBase64Mode::UrlSafe) || DecodedBytes.IsEmpty())
	{
		return false;
	}

	const FUTF8ToTCHAR Converter(reinterpret_cast<const ANSICHAR*>(DecodedBytes.GetData()), DecodedBytes.Num());
	const FString Json = FString::ConstructFromPtrSize(Converter.Get(), Converter.Length());
	TSharedPtr<FJsonObject> JsonObject;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, JsonObject) || !JsonObject.IsValid())
	{
		return false;
	}

	const FDateTime Now = FDateTime::UtcNow();
	for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Pair : JsonObject->Values)
	{
		FClaim& Claim = OutClaims.AddDefaulted_GetRef();
		Claim.Name = FString(Pair.Key);
		Claim.Value = JsonValueToString(Pair.Value);

		FDateTime Timestamp;
		if (IsTimestampClaim(Claim.Name) && TryGetUnixTimestamp(Pair.Value, Timestamp))
		{
			Claim.Annotation = FString::Printf(TEXT("%s (%s)"), *FormatUtcTimestamp(Timestamp), *FormatRelativeSeconds((Timestamp - Now).GetTotalSeconds()));
		}
	}

	return true;
}

void SLoginDiagnostics::OnCollectionComplete(FLoginDiagnostics&& InLoginDiagnostics)
{
	LoginDiagnostics = MoveTemp(InLoginDiagnostics);
	bHasLoginDiagnostics = true;
	bCollectionInProgress = false;

	if (LoginDiagnostics.bSucceeded && LoginDiagnostics.bAuthDisabled)
	{
		StatusText->SetText(FText::Format(LOCTEXT("StatusAuthDisabled", "{0} does not require sign-in, so no token is issued."), FText::FromString(LoginDiagnostics.Host)));
	}
	else if (LoginDiagnostics.bSucceeded)
	{
		StatusText->SetText(FText::Format(LOCTEXT("StatusSucceeded", "Signed in to {0} in {1} seconds."), FText::FromString(LoginDiagnostics.Host), FText::AsNumber(FMath::RoundToInt(LoginDiagnostics.DurationSeconds))));
	}
	else if (LoginDiagnostics.Host.IsEmpty())
	{
		StatusText->SetText(LOCTEXT("StatusFailedNoHost", "Could not sign in."));
	}
	else
	{
		StatusText->SetText(FText::Format(LOCTEXT("StatusFailed", "Could not sign in to {0}."), FText::FromString(LoginDiagnostics.Host)));
	}

	RebuildResultsPanel();
}

void SLoginDiagnostics::RebuildResultsPanel()
{
	ResultsPanel->ClearChildren();

	if (LoginDiagnostics.bSucceeded)
	{
		AddSummaryAndClaimRows();
	}
	else
	{
		AddFailureRows();
	}

	AddLogSection();
}

void SLoginDiagnostics::AddFailureRows()
{
	using namespace UE::LoginDiagnostics::Private;

	ResultsPanel->AddSlot()
	.AutoHeight()
	.Padding(0.0f, 0.0f, 0.0f, 8.0f)
	[
		SNew(STextBlock)
		.Text(LoginDiagnostics.UserFacingFailureMessage)
		.Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
		.AutoWrapText(true)
	];

	ResultsPanel->AddSlot()
	.AutoHeight()
	.Padding(0.0f, 12.0f, 0.0f, 8.0f)
	[
		SNew(STextBlock)
		.Text(LOCTEXT("DetailsSection", "Details"))
		.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
	];

	TSharedRef<SGridPanel> Grid = SNew(SGridPanel).FillColumn(1, 1.0f);
	int32 Row = 0;
	TArray<FClaim> DetailRows;
	DetailRows.Add({ TEXT("Host"), LoginDiagnostics.Host, FString() });
	DetailRows.Add({ TEXT("Collected at"), FormatUtcTimestamp(LoginDiagnostics.CollectedAt), FString() });
	DetailRows.Add({ TEXT("Outcome"), LexToString(LoginDiagnostics.Outcome), FString() });
	DetailRows.Add({ TEXT("Reason"), LoginDiagnostics.ErrorMessage, FString() });
	AddClaimRows(Grid, Row, DetailRows);

	ResultsPanel->AddSlot()
	.AutoHeight()
	[
		Grid
	];
}

void SLoginDiagnostics::AddSummaryAndClaimRows()
{
	using namespace UE::LoginDiagnostics::Private;

	TSharedRef<SGridPanel> Grid = SNew(SGridPanel).FillColumn(1, 1.0f);
	int32 Row = 0;

	auto AddSectionHeader = [&Grid, &Row](const FText& Title)
	{
		Grid->AddSlot(0, Row)
		.ColumnSpan(3)
		.Padding(0.0f, Row == 0 ? 0.0f : 12.0f, 0.0f, 4.0f)
		[
			SNew(STextBlock)
			.Text(Title)
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
		];
		++Row;
	};

	AddSectionHeader(LOCTEXT("SummarySection", "Summary"));

	TArray<FClaim> SummaryRows;
	SummaryRows.Add({ TEXT("Host"), LoginDiagnostics.Host, FString() });
	SummaryRows.Add({ TEXT("Collected at"), FormatUtcTimestamp(LoginDiagnostics.CollectedAt), FString() });
	SummaryRows.Add({ TEXT("Browser sign-in used"), LoginDiagnostics.bWasInteractiveLogin ? TEXT("Yes") : TEXT("No (signed in silently)"), FString() });
	if (LoginDiagnostics.bAuthDisabled)
	{
		SummaryRows.Add({ TEXT("Token"), TEXT("None: this host does not require sign-in"), FString() });
	}
	else
	{
		SummaryRows.Add({ TEXT("Token expires at"), FormatUtcTimestamp(LoginDiagnostics.ExpiresAt), FormatRelativeSeconds((LoginDiagnostics.ExpiresAt - FDateTime::UtcNow()).GetTotalSeconds()) });
		SummaryRows.Add({ TEXT("Token length"), FString::Printf(TEXT("%d characters"), LoginDiagnostics.TokenLength), FString() });
		SummaryRows.Add({ TEXT("Token format"), LoginDiagnostics.bIsJwt ? TEXT("JWT") : TEXT("Not a decodable JWT (opaque token)"), FString() });
	}
	AddClaimRows(Grid, Row, SummaryRows);

	if (LoginDiagnostics.bIsJwt)
	{
		AddSectionHeader(LOCTEXT("HeaderSection", "JWT Header"));
		AddClaimRows(Grid, Row, LoginDiagnostics.HeaderClaims);

		AddSectionHeader(LOCTEXT("ClaimsSection", "JWT Claims"));
		AddClaimRows(Grid, Row, LoginDiagnostics.PayloadClaims);
	}

	ResultsPanel->AddSlot()
	.AutoHeight()
	[
		Grid
	];
}

void SLoginDiagnostics::AddLogSection()
{
	// A successful sign-in with nothing printed needs no section; a failure always gets one so its absence is explained.
	if (LoginDiagnostics.SignInLog.IsEmpty() && LoginDiagnostics.bSucceeded)
	{
		return;
	}

	ResultsPanel->AddSlot()
	.AutoHeight()
	.Padding(0.0f, 12.0f, 0.0f, 4.0f)
	[
		SNew(STextBlock)
		.Text(LOCTEXT("LogSection", "Sign-in log"))
		.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
	];

	if (LoginDiagnostics.SignInLog.IsEmpty())
	{
		ResultsPanel->AddSlot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("LogEmpty", "Nothing was printed for this attempt."))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
		return;
	}

	ResultsPanel->AddSlot()
	.AutoHeight()
	.Padding(0.0f, 4.0f, 0.0f, 0.0f)
	[
		SNew(SMultiLineEditableTextBox)
		.IsReadOnly(true)
		.AutoWrapText(true)
		.Font(FCoreStyle::GetDefaultFontStyle("Mono", 9))
		.Text(FText::FromString(LoginDiagnostics.SignInLog))
	];
}

EVisibility SLoginDiagnostics::GetSupportMessageVisibility() const
{
	return (bHasLoginDiagnostics && !LoginDiagnostics.bSucceeded && !FailureSupportMessage.IsEmpty()) ? EVisibility::Visible : EVisibility::Collapsed;
}

FSlateColor SLoginDiagnostics::GetStatusColor() const
{
	return (bHasLoginDiagnostics && !LoginDiagnostics.bSucceeded) ? FSlateColor(FStyleColors::Error) : FSlateColor::UseForeground();
}

void SLoginDiagnostics::AddClaimRows(const TSharedRef<SGridPanel>& Grid, int32& InOutRow, const TArray<FClaim>& Claims)
{
	for (const FClaim& Claim : Claims)
	{
		Grid->AddSlot(0, InOutRow)
		.Padding(0.0f, 2.0f, 16.0f, 2.0f)
		.VAlign(VAlign_Top)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Claim.Name))
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
		];

		Grid->AddSlot(1, InOutRow)
		.Padding(0.0f, 2.0f, 16.0f, 2.0f)
		.VAlign(VAlign_Top)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Claim.Value))
			.AutoWrapText(true)
		];

		if (!Claim.Annotation.IsEmpty())
		{
			Grid->AddSlot(2, InOutRow)
			.Padding(0.0f, 2.0f, 0.0f, 2.0f)
			.VAlign(VAlign_Top)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Claim.Annotation))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			];
		}

		++InOutRow;
	}
}

FString SLoginDiagnostics::BuildReportText() const
{
	using namespace UE::LoginDiagnostics::Private;

	FString Report;
	Report += TEXT("Build Storage Tool login diagnostics") LINE_TERMINATOR;
	Report += FString::Printf(TEXT("Host: %s") LINE_TERMINATOR, *LoginDiagnostics.Host);
	Report += FString::Printf(TEXT("Collected at: %s") LINE_TERMINATOR, *FormatUtcTimestamp(LoginDiagnostics.CollectedAt));

	if (!LoginDiagnostics.bSucceeded)
	{
		Report += TEXT("Result: Could not sign in") LINE_TERMINATOR;
		Report += FString::Printf(TEXT("Problem: %s") LINE_TERMINATOR, *LoginDiagnostics.UserFacingFailureMessage.ToString());
		Report += LINE_TERMINATOR TEXT("[Details]") LINE_TERMINATOR;
		Report += FString::Printf(TEXT("Outcome: %s") LINE_TERMINATOR, LexToString(LoginDiagnostics.Outcome));
		Report += FString::Printf(TEXT("Reason: %s") LINE_TERMINATOR, *LoginDiagnostics.ErrorMessage);
		Report += FString::Printf(TEXT("Time taken: %.1f s") LINE_TERMINATOR, LoginDiagnostics.DurationSeconds);
	}
	else if (LoginDiagnostics.bAuthDisabled)
	{
		Report += TEXT("Result: Signed in (this host does not require sign-in, so no token is issued)") LINE_TERMINATOR;
	}
	else
	{
		Report += TEXT("Result: Signed in") LINE_TERMINATOR;
		Report += FString::Printf(TEXT("Time taken: %.1f s") LINE_TERMINATOR, LoginDiagnostics.DurationSeconds);
		Report += FString::Printf(TEXT("Browser sign-in used: %s") LINE_TERMINATOR, LoginDiagnostics.bWasInteractiveLogin ? TEXT("Yes") : TEXT("No"));
		Report += FString::Printf(TEXT("Token expires at: %s (%s)") LINE_TERMINATOR, *FormatUtcTimestamp(LoginDiagnostics.ExpiresAt), *FormatRelativeSeconds((LoginDiagnostics.ExpiresAt - FDateTime::UtcNow()).GetTotalSeconds()));
		Report += FString::Printf(TEXT("Token length: %d") LINE_TERMINATOR, LoginDiagnostics.TokenLength);
		Report += FString::Printf(TEXT("Token format: %s") LINE_TERMINATOR, LoginDiagnostics.bIsJwt ? TEXT("JWT") : TEXT("Opaque"));

		if (LoginDiagnostics.bIsJwt)
		{
			Report += LINE_TERMINATOR TEXT("[JWT Header]") LINE_TERMINATOR;
			AppendClaims(Report, LoginDiagnostics.HeaderClaims);
			Report += LINE_TERMINATOR TEXT("[JWT Claims]") LINE_TERMINATOR;
			AppendClaims(Report, LoginDiagnostics.PayloadClaims);
		}
	}

	if (!LoginDiagnostics.SignInLog.IsEmpty() || !LoginDiagnostics.bSucceeded)
	{
		Report += LINE_TERMINATOR TEXT("[Sign-in log]") LINE_TERMINATOR;
		if (LoginDiagnostics.SignInLog.IsEmpty())
		{
			Report += TEXT("(nothing was printed for this attempt)") LINE_TERMINATOR;
		}
		else
		{
			Report += LoginDiagnostics.SignInLog;
			if (!LoginDiagnostics.SignInLog.EndsWith(LINE_TERMINATOR))
			{
				Report += LINE_TERMINATOR;
			}
		}
	}

	return Report;
}

void SLoginDiagnostics::AppendClaims(FString& OutReport, const TArray<FClaim>& Claims)
{
	for (const FClaim& Claim : Claims)
	{
		FString Value = Claim.Value;
		Value.ReplaceInline(TEXT("\n"), LINE_TERMINATOR TEXT("    "));

		if (Claim.Annotation.IsEmpty())
		{
			OutReport += FString::Printf(TEXT("%s: %s") LINE_TERMINATOR, *Claim.Name, *Value);
		}
		else
		{
			OutReport += FString::Printf(TEXT("%s: %s  [%s]") LINE_TERMINATOR, *Claim.Name, *Value, *Claim.Annotation);
		}
	}
}

FReply SLoginDiagnostics::OnCopyClicked()
{
	FPlatformApplicationMisc::ClipboardCopy(*BuildReportText());
	StatusText->SetText(LOCTEXT("StatusCopied", "Login diagnostics copied to the clipboard."));
	return FReply::Handled();
}

FReply SLoginDiagnostics::OnRefreshClicked()
{
	StartCollection();
	return FReply::Handled();
}

FReply SLoginDiagnostics::OnCloseClicked()
{
	if (TSharedPtr<SWindow> ParentWindow = FSlateApplication::Get().FindWidgetWindow(AsShared()))
	{
		ParentWindow->RequestDestroyWindow();
	}
	return FReply::Handled();
}

bool SLoginDiagnostics::CanCopy() const
{
	return bHasLoginDiagnostics && !bCollectionInProgress;
}

bool SLoginDiagnostics::CanRefresh() const
{
	return !bCollectionInProgress;
}

#undef LOCTEXT_NAMESPACE
