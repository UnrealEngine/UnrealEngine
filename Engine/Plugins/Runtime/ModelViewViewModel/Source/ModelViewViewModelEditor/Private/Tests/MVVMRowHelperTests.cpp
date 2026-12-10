// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Editor.h"
#include "Framework/MVVMRowHelper.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/Base64.h"
#include "Misc/ScopeExit.h"
#include "MVVMBlueprintView.h"
#include "MVVMBlueprintViewBinding.h"
#include "MVVMBlueprintViewCondition.h"
#include "MVVMBlueprintViewEvent.h"
#include "MVVMEditorSubsystem.h"
#include "Tests/MVVMEditorTestHelpers.h"
#include "Types/MVVMBindingEntry.h"

#if WITH_AUTOMATION_WORKER

/**
 * Pasting a clipboard entry made only of the binding struct name logs a warning and pastes nothing.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMRowHelperPasteEmptyClipboardBindingTest, "System.Plugins.MVVM.RowHelper.PasteEmptyClipboardBinding", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMVVMRowHelperPasteEmptyClipboardBindingTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Private::EditorTestHelpers;
	UMVVMEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("MVVM editor subsystem"), Subsystem))
	{
		return false;
	}

	// The system clipboard is not available in a -nullrhi session; use the in-process clipboard for the duration of the test.
	FScopedInProcessClipboard Clipboard;
	if (!TestNotNull(TEXT("Platform.UseInProcessClipboard"), Clipboard.CVar))
	{
		return false;
	}

	const FString Payload = FBase64::Encode(FMVVMBlueprintViewBinding::StaticStruct()->GetFName().ToString());
	FPlatformApplicationMisc::ClipboardCopy(*Payload);
	FString ReadBack;
	FPlatformApplicationMisc::ClipboardPaste(ReadBack);
	if (ReadBack != Payload)
	{
		AddError(TEXT("The clipboard is not available in this session; the paste path could not be exercised."));
		return false;
	}

	UWidgetBlueprint* WidgetBlueprint = CreateWidgetBlueprintWithImage(TEXT("WBP_RowHelperPasteEmpty"));
	if (!TestNotNull(TEXT("Widget blueprint"), WidgetBlueprint))
	{
		return false;
	}
	ON_SCOPE_EXIT{ ReleaseWidgetBlueprint(WidgetBlueprint); };
	UMVVMBlueprintView* View = Subsystem->RequestView(WidgetBlueprint);

	AddExpectedMessage(TEXT("Failed to import binding from clipboard"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
	UE::MVVM::BindingEntry::FRowHelper::PasteEntries(WidgetBlueprint, View, TArray<TSharedPtr<UE::MVVM::FBindingEntry>>());

	TestEqual(TEXT("Nothing is pasted"), View->GetNumBindings(), 0);
	return true;
}

/**
 * Copying Event and Condition rows whose (weakly referenced) event or condition no longer exists skips those rows.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMRowHelperCopyEntryWithDeletedEventTest, "System.Plugins.MVVM.RowHelper.CopyEntryWithDeletedEvent", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMVVMRowHelperCopyEntryWithDeletedEventTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Private::EditorTestHelpers;
	UMVVMEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
	FScopedInProcessClipboard Clipboard;
	if (!TestNotNull(TEXT("MVVM editor subsystem"), Subsystem) || !TestNotNull(TEXT("Platform.UseInProcessClipboard"), Clipboard.CVar))
	{
		return false;
	}
	UWidgetBlueprint* WidgetBlueprint = CreateWidgetBlueprintWithImage(TEXT("WBP_RowHelperCopyDeleted"));
	if (!TestNotNull(TEXT("Widget blueprint"), WidgetBlueprint))
	{
		return false;
	}
	ON_SCOPE_EXIT{ ReleaseWidgetBlueprint(WidgetBlueprint); };
	UMVVMBlueprintView* View = Subsystem->RequestView(WidgetBlueprint);

	// Rows whose event or condition was deleted (the entry holds a weak pointer).
	TSharedPtr<UE::MVVM::FBindingEntry> EventEntry = MakeShared<UE::MVVM::FBindingEntry>();
	EventEntry->SetEvent(nullptr);
	TSharedPtr<UE::MVVM::FBindingEntry> ConditionEntry = MakeShared<UE::MVVM::FBindingEntry>();
	ConditionEntry->SetCondition(nullptr);

	UE::MVVM::BindingEntry::FRowHelper::CopyEntries(WidgetBlueprint, View, TArray<TSharedPtr<UE::MVVM::FBindingEntry>>{ EventEntry, ConditionEntry });
	TestEqual(TEXT("The view is unchanged"), View->GetEvents().Num() + View->GetConditions().Num(), 0);
	return true;
}

/**
 * Pasting an event into an Event row whose event no longer exists is refused with an error and leaves the view unchanged.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMRowHelperPasteIntoDeletedEventTest, "System.Plugins.MVVM.RowHelper.PasteIntoDeletedEvent", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMVVMRowHelperPasteIntoDeletedEventTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Private::EditorTestHelpers;
	FScopedAllowEventsAndConditions AllowEventsAndConditions;
	UMVVMEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
	FScopedInProcessClipboard Clipboard;
	if (!TestNotNull(TEXT("MVVM editor subsystem"), Subsystem) || !TestNotNull(TEXT("Platform.UseInProcessClipboard"), Clipboard.CVar))
	{
		return false;
	}
	UWidgetBlueprint* WidgetBlueprint = CreateWidgetBlueprintWithImage(TEXT("WBP_RowHelperPasteDeleted"));
	if (!TestNotNull(TEXT("Widget blueprint"), WidgetBlueprint))
	{
		return false;
	}
	ON_SCOPE_EXIT{ ReleaseWidgetBlueprint(WidgetBlueprint); };
	UMVVMBlueprintView* View = Subsystem->RequestView(WidgetBlueprint);

	// Copy a valid event: OnVisibilityChanged => SetRenderOpacity.
	UMVVMBlueprintViewEvent* Event = Subsystem->AddEvent(WidgetBlueprint);
	if (!TestNotNull(TEXT("Event"), Event))
	{
		return false;
	}
	FString PathError;
	Subsystem->SetEventPath(Event, Subsystem->ResolvePropertyPath(WidgetBlueprint, nullptr, TEXT("OnVisibilityChanged"), PathError), false);
	Subsystem->SetEventDestinationPath(Event, Subsystem->ResolvePropertyPath(WidgetBlueprint, nullptr, TEXT("SetRenderOpacity"), PathError));
	TSharedPtr<UE::MVVM::FBindingEntry> CopiedEntry = MakeShared<UE::MVVM::FBindingEntry>();
	CopiedEntry->SetEvent(Event);
	FPlatformApplicationMisc::ClipboardCopy(TEXT(""));
	UE::MVVM::BindingEntry::FRowHelper::CopyEntries(WidgetBlueprint, View, TArray<TSharedPtr<UE::MVVM::FBindingEntry>>{ CopiedEntry });
	FString ClipboardText;
	FPlatformApplicationMisc::ClipboardPaste(ClipboardText);
	if (!TestFalse(TEXT("The event is copied"), ClipboardText.IsEmpty()))
	{
		return false;
	}

	// Paste into a row whose event was deleted.
	TSharedPtr<UE::MVVM::FBindingEntry> DeletedEntry = MakeShared<UE::MVVM::FBindingEntry>();
	DeletedEntry->SetEvent(nullptr);
	AddExpectedError(TEXT("Failed to paste into Event, event not found."), EAutomationExpectedErrorFlags::Contains, 1);
	UE::MVVM::BindingEntry::FRowHelper::PasteEntries(WidgetBlueprint, View, TArray<TSharedPtr<UE::MVVM::FBindingEntry>>{ DeletedEntry });

	TestEqual(TEXT("The view still has one event"), View->GetEvents().Num(), 1);
	return true;
}

#endif // WITH_AUTOMATION_WORKER
