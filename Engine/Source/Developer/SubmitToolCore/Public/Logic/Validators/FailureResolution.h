// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

/// One way past a validator that needs a decision at submit. Nothing is applied until the failed-validations window is confirmed.
struct FFailureResolutionOption
{
	FName Id;
	FText Label;
	FText Description;

	/// Added to the changelist description when the window is confirmed with this option chosen.
	TArray<FString> TagsToAdd;

	/// Lists the validator in #FailedValidations when the window is confirmed with this option chosen, even if it passed.
	bool bRecordAsFailedValidation = false;
};

/// The decision on one validator's tab, shared between the validator's view and the window.
struct FFailureResolutionState
{
	FName SelectedOption;

	bool IsResolved() const
	{
		return !SelectedOption.IsNone();
	}

	/// For views: closes the window without submitting, then runs InAction (for example re-running the validator).
	void RequestCancelAndRun(TFunction<void()> InAction)
	{
		ActionAfterCancel = MoveTemp(InAction);
		OnCancelRequested.ExecuteIfBound();
	}

	/// Bound by the window.
	FSimpleDelegate OnCancelRequested;
	TFunction<void()> ActionAfterCancel;
};
