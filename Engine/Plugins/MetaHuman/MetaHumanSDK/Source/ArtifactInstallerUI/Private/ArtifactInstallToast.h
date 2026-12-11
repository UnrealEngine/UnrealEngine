// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class FArtifactInstallRequest;
class FText;
class SNotificationItem;
struct FArtifactInstallOptions;
struct FArtifactInstallStatus;

namespace UE::ArtifactInstaller::UI::Private
{
class FArtifactInstallToastWidget;

/**
 * Single editor toast that tracks an FArtifactInstallRequest through Checking, Awaiting confirmation
 * (with an optional Review button when an interactive consent window is open), Acquiring/Registering,
 * and terminal Ready/Failed/Canceled states.
 */
class FArtifactInstallToast
{
public:
	FArtifactInstallToast() = default;
	~FArtifactInstallToast();

	FArtifactInstallToast(const FArtifactInstallToast&) = delete;
	FArtifactInstallToast& operator=(const FArtifactInstallToast&) = delete;

	/** Attaches an optional Review action for the given interactive request (shown while awaiting confirmation). */
	void SetReviewAction(const TSharedRef<FArtifactInstallRequest>& InRequest, TFunction<void()> InOnReview);
	void ClearReviewAction(const TSharedRef<FArtifactInstallRequest>& InRequest);

	/** Lifecycle entry points matching FArtifactInstaller's delegates. */
	void OnRequestStarted(const TSharedRef<FArtifactInstallRequest>& InRequest);
	void OnRequestStatusChanged(const TSharedRef<FArtifactInstallRequest>& InRequest, const FArtifactInstallStatus& InStatus);
	void OnRequestCanceled(const FArtifactInstallRequest& InRequest);

	/** Displays a standalone failure toast when an interactive flow fails outside request failure states. */
	void ShowFailure(const FArtifactInstallOptions& InOptions, const FText& InError);

	/** Dismisses any active toast immediately (used on module shutdown). */
	void Shutdown();

	bool HasActiveToast() const { return ActivePhase != EPhase::None; }

private:
	enum class EPhase : uint8
	{
		None,
		Checking,
		AwaitingConfirmation,
		Installing
	};

	bool CanShowNotification() const;
	void OpenToast(const TSharedRef<FArtifactInstallRequest>& InRequest, EPhase InPhase,
		const FText& InTitle, const FText& InSubText, TOptional<float> InProgress, bool bInShowProgressBar, bool bInShowReview);
	void DismissActiveToast(bool bInImmediate = false);
	void SettleActiveToast(bool bInSuccess, const FText& InTitle, const FText& InSubText);
	void ShowStandaloneFailureToast(const FArtifactInstallOptions& InOptions, const FText& InError);

	const FArtifactInstallRequest* TrackedRequestPtr = nullptr;
	TWeakPtr<FArtifactInstallRequest> TrackedRequest;
	const FArtifactInstallRequest* ReviewRequestPtr = nullptr;
	TWeakPtr<FArtifactInstallRequest> ReviewRequest;
	TFunction<void()> OnReview;
	EPhase ActivePhase = EPhase::None;
	TSharedPtr<FArtifactInstallToastWidget> ActiveContent;
	TSharedPtr<SNotificationItem> ActiveNotification;
	double LastUpdateSeconds = 0.0;
};

/** Returns the process-wide toast controller owned by the ArtifactInstallerUI module, or nullptr when unloaded. */
FArtifactInstallToast* GetGlobalArtifactInstallToast();
}
