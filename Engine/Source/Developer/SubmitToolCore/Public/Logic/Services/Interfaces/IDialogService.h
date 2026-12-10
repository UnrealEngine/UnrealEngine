// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logic/Services/Interfaces/ISubmitToolService.h"

class SWidget;
class SWindow;

enum class EInputRequestKind : uint8
{
	/// Two buttons: go ahead or not.
	Confirm,
	/// Any other number of buttons.
	Choice,
	/// Something the operator does outside SubmitTool before a re-run, such as starting a preflight.
	Action
};

/// A question headless -request-input could not ask. Id is the dialog title, or the waiting validator's id for an action.
struct FInputRequest
{
	FString Id;
	EInputRequestKind Kind = EInputRequestKind::Confirm;
	FString Prompt;
	TArray<FString> Options;
	/// For an action, the page where the operator does it (such as Horde's start page for a preflight); empty when there is none.
	FString Url;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FOnInputRequested, const FInputRequest& /*Request*/)

enum class EDialogFactoryResult : size_t
{
	FirstButton  = 0,
	SecondButton,
	ThirdButton,
	FourthButton,
	ClosedWithX  = std::numeric_limits<size_t>::max(),
	Confirm = FirstButton,
	Cancel  = SecondButton,
	Yes     = FirstButton,
	No      = SecondButton
};

class IDialogService : public ISubmitToolService
{
public:
	virtual EDialogFactoryResult ShowDialog(
		const FText& Title,
		const FText& Message,
		const TArray<FString>& Buttons,
		const TSharedPtr<SWidget> AdditionalContent = nullptr,
		TFunction<bool(size_t)> InIsBtnEnabled = nullptr) = 0;

	/// Non-blocking ShowDialog. InOnResult (optional) gets the clicked button or ClosedWithX at most once, possibly before this returns.
	/// RequestDestroyWindow on the returned window (null without UI) reports ClosedWithX.
	virtual TSharedPtr<SWindow> ShowDialogAsync(
		const FText& Title,
		const FText& Message,
		const TArray<FString>& Buttons,
		TFunction<void(EDialogFactoryResult)> InOnResult) = 0;

	EDialogFactoryResult ShowConfirmDialog(const FText& Title, const FText& Description, const TSharedPtr<SWidget> AdditionalContent = nullptr)
	{
		return ShowDialog(Title, Description, TArray<FString>{ TEXT("Confirm"), TEXT("Cancel") }, AdditionalContent);
	}

	EDialogFactoryResult ShowInformationDialog(const FText& Title, const FText& Description, const TSharedPtr<SWidget> AdditionalContent = nullptr)
	{
		return ShowDialog(Title, Description, TArray<FString>{ TEXT("Ok") }, AdditionalContent);
	}

	EDialogFactoryResult ShowYesNoDialog(const FText& Title, const FText& Description, const TSharedPtr<SWidget> AdditionalContent = nullptr)
	{
		return ShowDialog(Title, Description, TArray<FString>{ TEXT("Yes"), TEXT("No") }, AdditionalContent);
	}

	/// A queued validator cannot start until the operator does InPrompt. Reported only by a service that cannot show it.
	virtual void RequestOperatorAction(const FName& InTaskId, const FString& InPrompt, const FString& InUrl) {}

	/// Broadcast for every question this service declined to answer.
	FOnInputRequested OnInputRequested;
};

Expose_TNameOf(IDialogService);
