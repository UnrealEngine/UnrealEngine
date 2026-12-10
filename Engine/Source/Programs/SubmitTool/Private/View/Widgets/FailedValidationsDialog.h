// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Logic/Validators/FailureResolution.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FValidatorBase;
class SWidgetSwitcher;

/// The Next/Submit decision of the failed-validations window, separate from Slate so it can be tested.
struct FFailedValidationsNavigation
{
	/// The first unresolved tab after InFocused, wrapping around and skipping InFocused; INDEX_NONE when there is none.
	static int32 FindNextUnresolved(const TArray<bool>& InResolved, int32 InFocused);

	/// Whether the primary button is Submit rather than Next: no tab other than the focused one is unresolved.
	static bool IsSubmitStep(const TArray<bool>& InResolved, int32 InFocused)
	{
		return FindNextUnresolved(InResolved, InFocused) == INDEX_NONE;
	}

	/// Whether Submit can be pressed: it is the submit step and the focused tab is resolved too.
	static bool CanSubmit(const TArray<bool>& InResolved, int32 InFocused)
	{
		return IsSubmitStep(InResolved, InFocused) && InResolved.IsValidIndex(InFocused) && InResolved[InFocused];
	}
};

struct FFailedValidationsDialogResult
{
	bool bConfirmed = false;

	/// Validator id -> chosen option id, filled when confirmed.
	TMap<FName, FName> ChosenOptions;

	/// Set when a tab closed the window to run an action instead of submitting.
	TFunction<void()> ActionAfterCancel;
};

/// Modal window with one tab per validator that needs a decision before submitting.
class SFailedValidationsDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFailedValidationsDialog) {}
		SLATE_ARGUMENT(TArray<TSharedPtr<const FValidatorBase>>, Validators)
		SLATE_EVENT(FSimpleDelegate, OnSubmit)
		SLATE_EVENT(FSimpleDelegate, OnCancel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/// Blocks until the window closes; the rest of the application cannot be used meanwhile.
	static FFailedValidationsDialogResult ShowModal(const TArray<TSharedPtr<const FValidatorBase>>& InValidators);

	TMap<FName, FName> GetChosenOptions() const;
	TFunction<void()> TakeActionAfterCancel();

private:
	TSharedRef<SWidget> MakeTab(int32 InIndex);
	void FocusTab(int32 InIndex);
	TArray<bool> GetResolvedStates() const;

	FText GetPrimaryLabel() const;
	bool IsPrimaryEnabled() const;
	FReply OnPrimaryClicked();

	TArray<TSharedPtr<const FValidatorBase>> Validators;
	TArray<TSharedRef<FFailureResolutionState>> States;
	TSharedPtr<SWidgetSwitcher> Body;
	int32 FocusedIndex = 0;

	FSimpleDelegate OnSubmit;
	FSimpleDelegate OnCancel;
};
