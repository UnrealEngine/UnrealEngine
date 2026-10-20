// Copyright Epic Games, Inc. All Rights Reserved.

#include "DialogService.h"
#include "View/Widgets/ConfirmDialogWidget.h"
#include "Widgets/SWindow.h"
#include "Framework/Application/SlateApplication.h"
#include "Logging/SubmitToolLog.h"

EDialogFactoryResult FDialogService::ShowDialog(
	const FText& Title,
	const FText& Message,
	const TArray<FString>& Buttons,
	const TSharedPtr<SWidget> AdditionalContent,
	TFunction<bool(size_t)> InIsBtnEnabled)
{
	TSharedPtr<SWindow> Window = SNew(SWindow)
		.Title(Title)
		.SizingRule(ESizingRule::Autosized)
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		.MinWidth(400)
		.MinHeight(1);

	EDialogFactoryResult ButtonClicked = EDialogFactoryResult::ClosedWithX;
	const FOnResult ResultsCallback = FOnResult::CreateLambda([&Window, &ButtonClicked](size_t InResult)
	{
		ButtonClicked = static_cast<EDialogFactoryResult>(InResult);
		Window->RequestDestroyWindow();
	});

	const TSharedPtr<SConfirmDialogWidget> ConfirmWidget = SNew(SConfirmDialogWidget)
		.DescriptionText(Message)
		.Buttons(Buttons)
		.ResultCallback(ResultsCallback)
		.AdditionalContent(AdditionalContent)
		.IsBtnEnabled(InIsBtnEnabled);

	Window->SetContent(ConfirmWidget.ToSharedRef());

	FSlateApplication::Get().AddModalWindow(Window.ToSharedRef(), nullptr);

	return ButtonClicked;
}

TSharedPtr<SWindow> FDialogService::ShowDialogAsync(
	const FText& Title,
	const FText& Message,
	const TArray<FString>& Buttons,
	TFunction<void(EDialogFactoryResult)> InOnResult)
{
	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(Title)
		.SizingRule(ESizingRule::Autosized)
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		.MinWidth(400)
		.MinHeight(1);

	// Shared by the buttons and the close handler; moving the callback out makes whichever fires first the only one reported.
	TSharedRef<TFunction<void(EDialogFactoryResult)>> OnResult = MakeShared<TFunction<void(EDialogFactoryResult)>>(MoveTemp(InOnResult));
	// Not OnWindowClosed: that also fires when the parent is destroyed, which would report a close the user never made.
	// Destroys once: a callback closing the window is followed by the button handler's own close.
	TSharedRef<bool> bDestroyRequested = MakeShared<bool>(false);
	Window->SetRequestDestroyWindowOverride(FRequestDestroyWindowOverride::CreateLambda([OnResult, bDestroyRequested](const TSharedRef<SWindow>& InWindow)
	{
		if (*bDestroyRequested)
		{
			return;
		}
		*bDestroyRequested = true;
		if (TFunction<void(EDialogFactoryResult)> Callback = MoveTemp(*OnResult))
		{
			Callback(EDialogFactoryResult::ClosedWithX);
		}
		FSlateApplication::Get().RequestDestroyWindow(InWindow);
	}));

	const FOnResult ResultsCallback = FOnResult::CreateLambda([OnResult, WeakWindow = TWeakPtr<SWindow>(Window)](size_t InResult)
	{
		if (TFunction<void(EDialogFactoryResult)> Callback = MoveTemp(*OnResult))
		{
			Callback(static_cast<EDialogFactoryResult>(InResult));
		}
		if (TSharedPtr<SWindow> PinnedWindow = WeakWindow.Pin())
		{
			PinnedWindow->RequestDestroyWindow();
		}
	});

	Window->SetContent(SNew(SConfirmDialogWidget)
		.DescriptionText(Message)
		.Buttons(Buttons)
		.ResultCallback(ResultsCallback));

	// Main window, not the active one: children die with their parent, and an unparented window outlives main.
	const TArray<TSharedRef<SWindow>> TopLevelWindows = FSlateApplication::Get().GetTopLevelWindows();
	const TSharedRef<SWindow>* MainWindow = TopLevelWindows.FindByPredicate([](const TSharedRef<SWindow>& InWindow) { return InWindow->IsRegularWindow(); });
	if (MainWindow != nullptr)
	{
		FSlateApplication::Get().AddWindowAsNativeChild(Window, *MainWindow);
	}
	else
	{
		FSlateApplication::Get().AddWindow(Window);
	}

	return Window;
}

EDialogFactoryResult FNullDialogService::ShowDialog(
	const FText& Title,
	const FText& Message,
	const TArray<FString>& Buttons,
	const TSharedPtr<SWidget> AdditionalContent,
	TFunction<bool(size_t)> InIsBtnEnabled)
{
	UE_LOGF(LogSubmitTool, Display, "[NullDialog] Auto-accepting dialog: [%ls]", *Title.ToString());
	return EDialogFactoryResult::FirstButton;
}

TSharedPtr<SWindow> FNullDialogService::ShowDialogAsync(
	const FText& Title,
	const FText& Message,
	const TArray<FString>& Buttons,
	TFunction<void(EDialogFactoryResult)> InOnResult)
{
	UE_LOGF(LogSubmitTool, Display, "[NullDialog] Auto-accepting dialog: [%ls]", *Title.ToString());
	if (InOnResult)
	{
		InOnResult(EDialogFactoryResult::FirstButton);
	}
	return nullptr;
}
