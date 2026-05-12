// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "Framework/Commands/UICommandList.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SWindow.h"

class UEditorUtilityDialogWidget;

/** Delegate fired when an SEditorUtilityDialog is closed (used by the non-modal Show path). */
DECLARE_DELEGATE_OneParam(FOnEditorUtilityDialogSlateClosedNative, EAppReturnType::Type /*Result*/);

/**
 * A modal (or non-modal) dialog window that hosts an Editor Utility Widget.
 *
 * Modeled after SCustomDialog but specialized for EUW content. Auto-generates
 * a standard button bar from EAppMsgType and returns EAppReturnType results.
 */
class SEditorUtilityDialog : public SWindow
{
public:
	SLATE_BEGIN_ARGS(SEditorUtilityDialog)
		: _ButtonLayout(EAppMsgType::OkCancel)
		, _ClientSize(FVector2D::ZeroVector)
	{}
		SLATE_ARGUMENT(FText, Title)
		SLATE_ARGUMENT(EAppMsgType::Type, ButtonLayout)
		SLATE_ARGUMENT(FVector2D, ClientSize)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void SetContent(UEditorUtilityDialogWidget* InWidget);
	EAppReturnType::Type ShowModal();
	void Show(FOnEditorUtilityDialogSlateClosedNative OnClosed);
	void CloseWithResult(EAppReturnType::Type Result);
	EAppReturnType::Type GetResult() const { return LastPressedButton; }
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	TSharedRef<SWidget> CreateButtonBar(EAppMsgType::Type MsgType);
	FReply OnButtonClicked(EAppReturnType::Type Result);
	void HandleButtonResult(EAppReturnType::Type Result);
	void HandleWindowClosed(const TSharedRef<SWindow>& ClosedWindow);
	bool CanExecuteHotkey() const;
	static bool IsPositiveResult(EAppReturnType::Type Result);

	EAppReturnType::Type LastPressedButton = EAppReturnType::Cancel;
	EAppReturnType::Type CancelResult = EAppReturnType::Cancel;
	bool bIsClosing = false;
	TStrongObjectPtr<UEditorUtilityDialogWidget> HostedWidget;
	TSharedPtr<SVerticalBox> ContentBox;
	TSharedPtr<FUICommandList> CommandList;
	FOnEditorUtilityDialogSlateClosedNative OnClosedDelegate;
};
