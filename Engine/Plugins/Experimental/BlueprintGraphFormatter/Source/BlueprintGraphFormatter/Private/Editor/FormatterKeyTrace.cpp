// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FormatterKeyTrace.h"

#include "ActiveGraphResolver.h"
#include "BlueprintGraphFormatterLog.h"
#include "EdGraph/EdGraph.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Framework/Commands/UICommandList.h"
#include "GraphEditor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Toolkits/IToolkit.h"
#include "Toolkits/ToolkitManager.h"
#include "Widgets/SWidget.h"

void FFormatterKeyTrace::Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor)
{
	// The press was dispatched on the frame it arrived, so by now the command has either called back or never ran.
	bArmed = false;
	bTypingPress = false;
	// A rejected press is only a dead press when no format ran for it. The command can still format through the
	// editor's own command list, so the skip line waits until the press has been dispatched.
	if (bPendingSkip)
	{
		bPendingSkip = false;
		if (!bCommandFired)
		{
			LogSkippedPress(LastChord, PendingSkipReason, PendingSkipChain);
		}
	}
	if (!bPendingCheck)
	{
		return;
	}
	bPendingCheck = false;
	if (bCommandFired)
	{
		return;
	}
	UE_LOGF(LogBlueprintGraphFormatter, Warning,
		"%ls was pressed inside a Blueprint graph but the Format Graph command never ran: a command bound to the same key on the graph widget handled the press first and also ran. The format still runs on key release. Focus chain: %ls",
		*LastChord.GetInputText().ToString(), *LastFocusChain);
	if (!bLoggedCompetitorList)
	{
		bLoggedCompetitorList = true;
		LogCommandsUsingChord(LastChord);
	}
}

bool FFormatterKeyTrace::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	if (!OwnCommand.IsValid())
	{
		return false;
	}
	// Repeats of a swallowed press stay swallowed and never start a second format. A passed-through repeat reaches
	// no format either: the command is mapped with RepeatDisabled, so FUICommandList drops repeats of its chord.
	if (InKeyEvent.IsRepeat())
	{
		return bSwallowingKey && InKeyEvent.GetKey() == LastChord.Key;
	}
	// A fresh press of any key ends the earlier hold, even if its release was never delivered: its swallow
	// and any format still waiting on that release are both dropped.
	bSwallowingKey = false;
	bPendingFormat = false;
	bTypingPress = false;

	// Re-read the binding each time so a rebind in Keyboard Shortcuts takes effect immediately.
	const FInputChord Pressed(InKeyEvent.GetKey(), EModifierKey::FromBools(InKeyEvent.IsControlDown(), InKeyEvent.IsAltDown(), InKeyEvent.IsShiftDown(), InKeyEvent.IsCommandDown()));
	// The command list dispatches every active chord slot, so the Primary and Secondary bindings are both watched.
	TSharedPtr<const FInputChord> Active;
	for (uint8 ChordIndex = 0; ChordIndex < static_cast<uint8>(EMultipleKeyBindingIndex::NumChords); ++ChordIndex)
	{
		const TSharedRef<const FInputChord> Candidate = OwnCommand->GetActiveChord(static_cast<EMultipleKeyBindingIndex>(ChordIndex));
		if (Candidate->IsValidChord() && Pressed == *Candidate)
		{
			Active = Candidate;
			break;
		}
	}
	if (!Active.IsValid())
	{
		return false;
	}
	FString FocusChain;
	FString SkipReason;
	if (!IsFocusInFormattableGraph(SlateApp, FocusChain, SkipReason))
	{
		// Not logged yet: the command may still run and format, and then there is nothing to explain. A press outside
		// the panel is left to the command list on purpose: it formats the one visible graph at once, since the
		// hold-and-click spawn that the release path protects only exists inside the panel.
		LastChord = Pressed;
		PendingSkipReason = MoveTemp(SkipReason);
		PendingSkipChain = MoveTemp(FocusChain);
		bPendingSkip = true;
		bCommandFired = false;
		bTypingPress = PendingSkipReason.Contains(TEXT("text field"));
		return false;
	}
	// A press in the graph during a drag, or while a mouse button is held (a drag about to start), is swallowed
	// whole: the command list never sees it, nothing is armed, and the release after the gesture formats nothing.
	// The focus check above keeps this away from text fields.
	if (SlateApp.IsDragDropping() || !SlateApp.GetPressedMouseButtons().IsEmpty())
	{
		LastChord = Pressed;
		bSwallowingKey = true;
		return true;
	}

	LastChord = Pressed;
	LastFocusChain = MoveTemp(FocusChain);
	bCommandFired = false;
	bPendingCheck = true;

	// Another command on this editor sharing the chord would run too, so the whole press is taken and formats on
	// release. The panel never sees that press: hold-and-click spawning needs the competitor rebound (logged once).
	const FString Competitor = FindCompetingCommand(*Active);
	if (Competitor.IsEmpty())
	{
		// Let the key through so the graph panel records it for click-spawning. The format runs on release
		// whether or not the command list reports back; a competitor hidden on the graph widget cannot stop it.
		bArmed = true;
		bPendingFormat = true;
		return false;
	}
	if (!ReportedCompetitors.Contains(Competitor))
	{
		ReportedCompetitors.Add(Competitor);
		UE_LOGF(LogBlueprintGraphFormatter, Log,
			"%ls is also mapped to '%ls' in this editor. Format Graph takes the key while a graph has focus; rebind the other command in Editor Preferences > Keyboard Shortcuts if you need it there.",
			*LastChord.GetInputText().ToString(), *Competitor);
	}
	bPendingCheck = false;
	bCommandFired = true;
	bSwallowingKey = true;
	bPendingFormat = true;
	return true;
}

bool FFormatterKeyTrace::DeferToKeyRelease()
{
	bCommandFired = true;
	if (bTypingPress)
	{
		bTypingPress = false;
		return true;
	}
	if (!bArmed)
	{
		return false;
	}
	bArmed = false;
	return true;
}

bool FFormatterKeyTrace::HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() != LastChord.Key)
	{
		return false;
	}
	bSwallowingKey = false;
	if (bPendingFormat)
	{
		bPendingFormat = false;
		// Focus may have moved during the hold; only a graph that can still be formatted gets the release.
		FString UnusedChain;
		FString SkipReason;
		if (SlateApp.IsDragDropping())
		{
			// The command list drops chords during a drag; the release path honors the same rule.
			LogSkippedPress(LastChord, TEXT("a drag and drop was in progress when the key came up"), UnusedChain);
		}
		else if (IsFocusInFormattableGraph(SlateApp, UnusedChain, SkipReason))
		{
			OnFormat.ExecuteIfBound();
		}
		else
		{
			LogSkippedPress(LastChord, FString::Printf(TEXT("focus left the graph before the key came up (%s)"), *SkipReason), UnusedChain);
		}
	}
	return false;
}

bool FFormatterKeyTrace::HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent)
{
	// A click while the key is held is the node-spawn gesture, not a request to format.
	bPendingFormat = false;
	return false;
}

void FFormatterKeyTrace::LogSkippedPress(const FInputChord& Chord, const FString& Reason, const FString& FocusChain)
{
	// A text field takes the letter on purpose; that is typing, not a dead press.
	if (Reason.IsEmpty() || Reason.Contains(TEXT("text field")))
	{
		return;
	}
	constexpr double RepeatSeconds = 15.0;
	const double Now = FPlatformTime::Seconds();
	const FString Key = Reason + FocusChain;
	if (Key == LastSkipKey && Now - LastSkipLogTime < RepeatSeconds)
	{
		return;
	}
	LastSkipKey = Key;
	LastSkipLogTime = Now;
	UE_LOGF(LogBlueprintGraphFormatter, Log, "Format Graph: %ls was pressed but skipped. %ls. Focus chain: %ls. Run BlueprintGraphFormatter.Diagnose for details.",
		*Chord.GetInputText().ToString(), *Reason, FocusChain.IsEmpty() ? TEXT("none") : *FocusChain);
}

bool FFormatterKeyTrace::IsFocusInFormattableGraph(FSlateApplication& SlateApp, FString& OutFocusChain, FString& OutReason) const
{
	OutFocusChain.Reset();
	OutReason.Reset();
	TSharedPtr<SWidget> Focused = SlateApp.GetKeyboardFocusedWidget();
	if (!Focused.IsValid())
	{
		OutReason = TEXT("no widget has keyboard focus; click inside the graph first");
		return false;
	}
	// A text field inside a node (pin default, rename, comment text) must receive the letter unchanged.
	if (Focused->GetTypeAsString().Contains(TEXT("EditableText")))
	{
		OutReason = TEXT("a text field has keyboard focus, so the key types a letter");
		return false;
	}

	bool bInGraphPanel = false;
	TSharedPtr<SWidget> Widget = Focused;
	int32 Depth = 0;
	while (Widget.IsValid() && Depth < 16)
	{
		const FString Type = Widget->GetTypeAsString();
		if (Type.Contains(TEXT("GraphPanel")) || Type.Contains(TEXT("NodePanel")))
		{
			bInGraphPanel = true;
		}
		OutFocusChain += (Depth == 0 ? TEXT("") : TEXT(" < ")) + Type;
		Widget = Widget->GetParentWidget();
		++Depth;
	}
	if (!bInGraphPanel)
	{
		// The console command would still format a lone visible graph; the key only acts on a focused graph panel.
		const FActiveGraphContext Visible = FActiveGraphResolver::Resolve();
		// A resolver failure reason can already end with the click hint; strip it so the hint appears once, at the end.
		FString Why = Visible.IsValid() ? FString(TEXT("a graph is visible in this window")) : Visible.FailureReason;
		Why.RemoveFromEnd(TEXT("; click inside the graph first"));
		OutReason = FString::Printf(TEXT("the focused widget is not a Blueprint graph panel (%s); click inside the graph first"), *Why);
		return false;
	}

	// The panel has to belong to the Blueprint graph the formatter would act on, not a material or other graph.
	const FActiveGraphContext Context = FActiveGraphResolver::Resolve();
	if (!Context.IsValid())
	{
		OutReason = Context.FailureReason;
		return false;
	}
	if (!Context.GraphEditor->HasAnyUserFocusOrFocusedDescendants())
	{
		OutReason = TEXT("the graph panel does not have user focus");
		return false;
	}
	if (CanFormat.IsBound() && !CanFormat.Execute())
	{
		OutReason = FString::Printf(TEXT("graph '%s' is read-only"), *Context.Graph->GetName());
		return false;
	}
	return true;
}

FString FFormatterKeyTrace::FindCompetingCommand(const FInputChord& Chord) const
{
	const FActiveGraphContext Context = FActiveGraphResolver::Resolve();
	if (!Context.IsValid())
	{
		return FString();
	}
	UBlueprint* Blueprint = FBlueprintEditorUtils::FindBlueprintForGraph(Context.Graph);
	if (!Blueprint)
	{
		return FString();
	}
	// The scan covers the editor's toolkit list, which is where Blueprint editors map their graph commands. A chord
	// bound only on a graph widget's own list is not seen here; the caller lets that press through and still formats on release.
	// Only asset editor toolkits answer IsAssetEditor, so the cast below is checked at runtime.
	const TSharedPtr<IToolkit> Toolkit = FToolkitManager::Get().FindEditorForAsset(Blueprint);
	if (!Toolkit.IsValid() || !Toolkit->IsAssetEditor())
	{
		return FString();
	}
	const TSharedRef<FUICommandList> Commands = StaticCastSharedPtr<FAssetEditorToolkit>(Toolkit)->GetToolkitCommands();

	TArray<TSharedPtr<FBindingContext>> Contexts;
	FInputBindingManager::Get().GetKnownInputContexts(Contexts);
	for (const TSharedPtr<FBindingContext>& BindingContext : Contexts)
	{
		if (!BindingContext.IsValid())
		{
			continue;
		}
		TArray<TSharedPtr<FUICommandInfo>> Infos;
		FInputBindingManager::Get().GetCommandInfosFromContext(BindingContext->GetContextName(), Infos);
		for (const TSharedPtr<FUICommandInfo>& Info : Infos)
		{
			if (!Info.IsValid() || Info == OwnCommand || !Info->HasActiveChord(Chord))
			{
				continue;
			}
			// A mapped command that cannot run right now would not take the key either.
			if (Commands->GetActionForCommand(Info) != nullptr && Commands->CanExecuteAction(Info.ToSharedRef()))
			{
				return FString::Printf(TEXT("%s (%s)"), *Info->GetLabel().ToString(), *BindingContext->GetContextName().ToString());
			}
		}
	}
	return FString();
}

void FFormatterKeyTrace::LogCommandsUsingChord(const FInputChord& Chord)
{
	const FString ChordName = Chord.GetInputText().ToString();
	TArray<TSharedPtr<FBindingContext>> Contexts;
	FInputBindingManager::Get().GetKnownInputContexts(Contexts);
	int32 Found = 0;
	for (const TSharedPtr<FBindingContext>& Context : Contexts)
	{
		if (!Context.IsValid())
		{
			continue;
		}
		TArray<TSharedPtr<FUICommandInfo>> Infos;
		FInputBindingManager::Get().GetCommandInfosFromContext(Context->GetContextName(), Infos);
		for (const TSharedPtr<FUICommandInfo>& Info : Infos)
		{
			if (Info.IsValid() && Info->HasActiveChord(Chord))
			{
				++Found;
				UE_LOGF(LogBlueprintGraphFormatter, Log, "  '%ls' is also bound to %ls: context '%ls', command '%ls'",
					*ChordName, *Info->GetLabel().ToString(), *Context->GetContextName().ToString(), *Info->GetCommandName().ToString());
			}
		}
	}
	if (Found == 0)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Log, "  no registered command has %ls as its active chord.", *ChordName);
	}
}
