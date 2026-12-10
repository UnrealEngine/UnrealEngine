// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "IDesktopPlatform.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "Misc/DateTime.h"
#include "Styling/SlateColor.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SGridPanel;
class STextBlock;
class SVerticalBox;
namespace UE::Zen::Build { class FBuildServiceInstance; }

#define UE_API STORAGESERVERWIDGETS_API

/**
 * Signs in to the build service host and presents the decoded JWT header and payload claims, or explains why sign-in failed.
 * Sign-in runs on a worker task (it may open a browser for an interactive login), so the widget stays responsive and can be
 * refreshed once the previous attempt has completed. At most one sign-in is in flight per process: a widget created while
 * one is still running shows that attempt's outcome when it arrives instead of starting another.
 */
class SLoginDiagnostics : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SLoginDiagnostics) {}
		SLATE_ARGUMENT(TSharedPtr<UE::Zen::Build::FBuildServiceInstance>, BuildServiceInstance)
		/** Config-driven support message shown under a failure, same rich text (may contain a browser hyperlink) as the main window uses. */
		SLATE_ARGUMENT(FText, FailureSupportMessage)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs);

	/**
	 * Blocks until a sign-in started from this widget has finished. Call on the game thread before shutting down Slate and
	 * unloading modules: the sign-in may still be waiting on the user's browser and is using DesktopPlatform and GWarn.
	 * Bounded, because this widget signs in with EDesktopLoginInteractionLevel::TimeLimited.
	 */
	static UE_API void WaitForPendingSignIn();

private:
	struct FSignInAttempt;

	struct FClaim
	{
		FString Name;
		FString Value;
		/** Human readable interpretation of the value, e.g. a UTC timestamp for exp/iat/nbf. Empty when not applicable. */
		FString Annotation;
	};

	struct FLoginDiagnostics
	{
		FString Host;
		FDateTime CollectedAt;
		double DurationSeconds = 0.0;
		bool bSucceeded = false;
		/** The host does not require sign-in, so success comes with no token. */
		bool bAuthDisabled = false;
		bool bWasInteractiveLogin = false;
		FDateTime ExpiresAt;
		int32 TokenLength = 0;
		bool bIsJwt = false;
		EOidcLoginOutcome Outcome = EOidcLoginOutcome::UnknownFailure;
		/** Whatever the sign-in implementation printed during the attempt, shown so failures can be diagnosed without hunting through logs. */
		FString SignInLog;
		TArray<FClaim> HeaderClaims;
		TArray<FClaim> PayloadClaims;
		/** Technical reason for a failure, for the Details section and support requests. */
		FString ErrorMessage;
		/** What went wrong in the user's terms, with a next step. Set on every failure. */
		FText UserFacingFailureMessage;
	};

	void StartCollection();
	void ShowSigningIn(const FString& Host);
	void OnCollectionComplete(FLoginDiagnostics&& InLoginDiagnostics);
	void RebuildResultsPanel();
	void AddFailureRows();
	void AddSummaryAndClaimRows();
	void AddLogSection();
	FSlateColor GetStatusColor() const;
	EVisibility GetSupportMessageVisibility() const;
	FString BuildReportText() const;
	FString ResolveHost() const;

	FReply OnCopyClicked();
	FReply OnRefreshClicked();
	FReply OnCloseClicked();
	bool CanCopy() const;
	bool CanRefresh() const;

	static FLoginDiagnostics CollectLoginDiagnostics(IDesktopPlatform* DesktopPlatform, const FString& Host);
	static bool DecodeJwt(const FString& Token, TArray<FClaim>& OutHeaderClaims, TArray<FClaim>& OutPayloadClaims);
	static bool DecodeJwtSegment(const FString& Segment, TArray<FClaim>& OutClaims);
	static void AddClaimRows(const TSharedRef<SGridPanel>& Grid, int32& InOutRow, const TArray<FClaim>& Claims);
	static void AppendClaims(FString& OutReport, const TArray<FClaim>& Claims);

	TSharedPtr<UE::Zen::Build::FBuildServiceInstance> BuildServiceInstance;
	FText FailureSupportMessage;
	TSharedPtr<STextBlock> StatusText;
	TSharedPtr<SVerticalBox> ResultsPanel;
	FLoginDiagnostics LoginDiagnostics;
	bool bHasLoginDiagnostics = false;
	bool bCollectionInProgress = false;

	/** The sign-in currently running, if any. Game thread only. */
	static TSharedPtr<FSignInAttempt> PendingAttempt;
};

#undef UE_API
