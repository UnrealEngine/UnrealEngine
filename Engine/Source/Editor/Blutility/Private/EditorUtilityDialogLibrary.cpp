// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorUtilityDialogLibrary.h"
#include "SEditorUtilityDialog.h"
#include "EditorUtilityDialogWidget.h"

#include "EditorUtilityCommon.h"
#include "Editor.h"
#include "Blueprint/UserWidget.h"

FEditorUtilityDialogResult UEditorUtilityDialogLibrary::ShowModalEditorUtilityDialog(
	TSubclassOf<UEditorUtilityDialogWidget> WidgetClass,
	FText Title,
	EAppMsgType::Type ButtonLayout,
	FVector2D Size)
{
	FEditorUtilityDialogResult Result;

	TPair<UEditorUtilityDialogWidget*, TSharedPtr<SEditorUtilityDialog>> Created = CreateDialogInternal(WidgetClass, Title, ButtonLayout, Size);
	UEditorUtilityDialogWidget* Widget = Created.Key;
	TSharedPtr<SEditorUtilityDialog> Dialog = Created.Value;
	if (!Widget || !Dialog.IsValid())
	{
		return Result;
	}

	Result.WidgetInstance = Widget;

	Widget->OnDialogOpened();

	// Show modal - blocks until closed. SEditorUtilityDialog::ShowModal handles
	// unattended mode internally (fires widget close events and returns Cancel).
	Result.ReturnType = Dialog->ShowModal();

	return Result;
}

UEditorUtilityDialogWidget* UEditorUtilityDialogLibrary::ShowEditorUtilityDialog(
	TSubclassOf<UEditorUtilityDialogWidget> WidgetClass,
	const FOnEditorUtilityDialogClosed& OnClosed,
	FText Title,
	EAppMsgType::Type ButtonLayout,
	FVector2D Size)
{
	TPair<UEditorUtilityDialogWidget*, TSharedPtr<SEditorUtilityDialog>> Created = CreateDialogInternal(WidgetClass, Title, ButtonLayout, Size);
	UEditorUtilityDialogWidget* Widget = Created.Key;
	TSharedPtr<SEditorUtilityDialog> Dialog = Created.Value;
	if (!Widget || !Dialog.IsValid())
	{
		return nullptr;
	}

	Widget->OnDialogOpened();

	// Show non-modal - returns immediately.
	// The close delegate fires from SEditorUtilityDialog::HandleWindowClosed for all close paths.
	Dialog->Show(FOnEditorUtilityDialogSlateClosedNative::CreateLambda(
		[OnClosed, Widget](EAppReturnType::Type Result)
		{
			OnClosed.ExecuteIfBound(Result, Widget);
		}));

	return Widget;
}

UEditorUtilityDialogWidget* UEditorUtilityDialogLibrary::CreateEditorUtilityDialogWidget(
	TSubclassOf<UEditorUtilityDialogWidget> WidgetClass)
{
	if (!WidgetClass)
	{
		UE_LOG(LogEditorUtilityBlueprint, Error, TEXT("CreateEditorUtilityDialogWidget: WidgetClass is null."));
		return nullptr;
	}

	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World)
	{
		UE_LOG(LogEditorUtilityBlueprint, Error, TEXT("CreateEditorUtilityDialogWidget: No editor world available."));
		return nullptr;
	}

	// CreateWidget calls Initialize() which builds the widget tree,
	// so child widget references (text blocks, etc.) are valid after this.
	UEditorUtilityDialogWidget* Widget = CreateWidget<UEditorUtilityDialogWidget>(World, WidgetClass);
	if (!Widget)
	{
		UE_LOG(LogEditorUtilityBlueprint, Error, TEXT("CreateEditorUtilityDialogWidget: Failed to create widget of class %s."), *WidgetClass->GetName());
		return nullptr;
	}

	Widget->SetFlags(RF_Transient);
	return Widget;
}

FEditorUtilityDialogResult UEditorUtilityDialogLibrary::ShowModalEditorUtilityDialogInstance(
	UEditorUtilityDialogWidget* WidgetInstance,
	FText Title,
	EAppMsgType::Type ButtonLayout,
	FVector2D Size)
{
	FEditorUtilityDialogResult Result;

	if (!WidgetInstance)
	{
		UE_LOG(LogEditorUtilityBlueprint, Error, TEXT("ShowModalEditorUtilityDialogInstance: WidgetInstance is null."));
		return Result;
	}

	TSharedPtr<SEditorUtilityDialog> Dialog = WrapWidgetInDialog(WidgetInstance, Title, ButtonLayout, Size);
	if (!Dialog.IsValid())
	{
		return Result;
	}

	Result.WidgetInstance = WidgetInstance;

	WidgetInstance->OnDialogOpened();

	Result.ReturnType = Dialog->ShowModal();

	return Result;
}

void UEditorUtilityDialogLibrary::ShowEditorUtilityDialogInstance(
	UEditorUtilityDialogWidget* WidgetInstance,
	const FOnEditorUtilityDialogClosed& OnClosed,
	FText Title,
	EAppMsgType::Type ButtonLayout,
	FVector2D Size)
{
	if (!WidgetInstance)
	{
		UE_LOG(LogEditorUtilityBlueprint, Error, TEXT("ShowEditorUtilityDialogInstance: WidgetInstance is null."));
		return;
	}

	TSharedPtr<SEditorUtilityDialog> Dialog = WrapWidgetInDialog(WidgetInstance, Title, ButtonLayout, Size);
	if (!Dialog.IsValid())
	{
		return;
	}

	WidgetInstance->OnDialogOpened();

	Dialog->Show(FOnEditorUtilityDialogSlateClosedNative::CreateLambda(
		[OnClosed, WidgetInstance](EAppReturnType::Type Result)
		{
			OnClosed.ExecuteIfBound(Result, WidgetInstance);
		}));
}

TPair<UEditorUtilityDialogWidget*, TSharedPtr<SEditorUtilityDialog>> UEditorUtilityDialogLibrary::CreateDialogInternal(
	TSubclassOf<UEditorUtilityDialogWidget> WidgetClass,
	const FText& Title,
	EAppMsgType::Type ButtonLayout,
	const FVector2D& Size)
{
	if (!WidgetClass)
	{
		UE_LOG(LogEditorUtilityBlueprint, Error, TEXT("ShowEditorUtilityDialog: WidgetClass is null."));
		return TPair<UEditorUtilityDialogWidget*, TSharedPtr<SEditorUtilityDialog>>(nullptr, nullptr);
	}

	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World)
	{
		UE_LOG(LogEditorUtilityBlueprint, Error, TEXT("ShowEditorUtilityDialog: No editor world available."));
		return TPair<UEditorUtilityDialogWidget*, TSharedPtr<SEditorUtilityDialog>>(nullptr, nullptr);
	}

	UEditorUtilityDialogWidget* Widget = CreateWidget<UEditorUtilityDialogWidget>(World, WidgetClass);
	if (!Widget)
	{
		UE_LOG(LogEditorUtilityBlueprint, Error, TEXT("ShowEditorUtilityDialog: Failed to create widget of class %s."), *WidgetClass->GetName());
		return TPair<UEditorUtilityDialogWidget*, TSharedPtr<SEditorUtilityDialog>>(nullptr, nullptr);
	}

	Widget->SetFlags(RF_Transient);

	TSharedPtr<SEditorUtilityDialog> Dialog = WrapWidgetInDialog(Widget, Title, ButtonLayout, Size);
	return TPair<UEditorUtilityDialogWidget*, TSharedPtr<SEditorUtilityDialog>>(Widget, Dialog);
}

TSharedPtr<SEditorUtilityDialog> UEditorUtilityDialogLibrary::WrapWidgetInDialog(
	UEditorUtilityDialogWidget* Widget,
	const FText& Title,
	EAppMsgType::Type ButtonLayout,
	const FVector2D& Size)
{
	check(Widget);

	// "Construct Object of Class" in Blueprint creates the UObject but does NOT call
	// UUserWidget::Initialize(), which builds the widget tree. Without it, TakeWidget()
	// returns an empty Slate widget. CreateWidget<> calls Initialize() automatically,
	// but the instance-based path needs this explicit call.
	// Initialize() is idempotent (checks bInitialized internally), so safe to call always.
	Widget->Initialize();

	const FText EffectiveTitle = Title.IsEmpty() ? Widget->DialogTitle : Title;
	const FVector2D EffectiveSize = Size.IsNearlyZero() ? Widget->DesiredDialogSize : Size;

	TSharedRef<SEditorUtilityDialog> Dialog = SNew(SEditorUtilityDialog)
		.Title(EffectiveTitle)
		.ButtonLayout(ButtonLayout)
		.ClientSize(EffectiveSize);

	Dialog->SetContent(Widget);
	Widget->SetOwningDialog(Dialog);

	return Dialog;
}
