// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logic/Services/Interfaces/IDialogService.h"

class FDialogService : public IDialogService
{
public:
	virtual EDialogFactoryResult ShowDialog(
		const FText& Title,
		const FText& Message,
		const TArray<FString>& Buttons,
		const TSharedPtr<SWidget> AdditionalContent = nullptr,
		TFunction<bool(size_t)> InIsBtnEnabled = nullptr) override;

	virtual TSharedPtr<SWindow> ShowDialogAsync(
		const FText& Title,
		const FText& Message,
		const TArray<FString>& Buttons,
		TFunction<void(EDialogFactoryResult)> InOnResult) override;
};

class FNullDialogService : public IDialogService
{
public:
	virtual EDialogFactoryResult ShowDialog(
		const FText& Title,
		const FText& Message,
		const TArray<FString>& Buttons,
		const TSharedPtr<SWidget> AdditionalContent = nullptr,
		TFunction<bool(size_t)> InIsBtnEnabled = nullptr) override;

	virtual TSharedPtr<SWindow> ShowDialogAsync(
		const FText& Title,
		const FText& Message,
		const TArray<FString>& Buttons,
		TFunction<void(EDialogFactoryResult)> InOnResult) override;
};
