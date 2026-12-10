// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Models/SubmitToolUserPrefs.h"

class FCmdLineParameters;

// Where the create-the-change-request choice of a Lore submit came from.
enum class ELoreReviewChoiceSource : uint8
{
	CommandLine,
	UserPrefs,
	Config,
};

// What the Lore GUI submit button does; each mode includes the ones before it.
enum class ELoreSubmitMode : uint8
{
	Commit,
	CommitAndPush,
	CommitPushAndReview,
};

struct FLoreReviewChoice
{
	bool bCreateReview = false;
	ELoreReviewChoiceSource Source = ELoreReviewChoiceSource::Config;
};

// Decides whether a Lore submit creates or updates the change request after its push. Commit and push
// do not depend on it.
class FLoreReviewChoiceResolver
{
public:
	// True for -create-review, false for -no-create-review, unset when neither is given. Giving both is
	// refused by FCmdLineParameters::ValidateParameters.
	static TOptional<bool> ReadCommandLine(const FCmdLineParameters& InCmdLine);

	// The command line wins, then the user's last GUI choice, then [SubmitTool.Lore] bCreateReviewOnSubmit.
	static FLoreReviewChoice Resolve(const TOptional<bool>& InCommandLine, ESubmitToolPrefChoice InUserPref, bool bInConfigDefault);

	static ESubmitToolPrefChoice ToUserPref(bool bInCreateReview) { return bInCreateReview ? ESubmitToolPrefChoice::On : ESubmitToolPrefChoice::Off; }
	// "command_line", "user_prefs" or "config", as written to the headless events.
	static const TCHAR* GetSourceName(ELoreReviewChoiceSource InSource);
};
