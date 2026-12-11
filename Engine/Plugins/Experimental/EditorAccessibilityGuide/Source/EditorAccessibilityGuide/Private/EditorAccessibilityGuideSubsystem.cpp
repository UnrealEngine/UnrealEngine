// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorAccessibilityGuideSubsystem.h"

#include "Editor.h"
#include "EngineUtils.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/UICommandInfo.h"
#include "HAL/PlatformTime.h"
#include "ILevelEditor.h"
#include "ISceneOutliner.h"
#include "ISceneOutlinerTreeItem.h"
#include "ISettingsModule.h"
#include "Layout/Children.h"
#include "Layout/Clipping.h"
#include "Layout/WidgetPath.h"
#include "LevelEditor.h"
#include "Modules/ModuleManager.h"
#include "Rendering/DrawElements.h"
#include "SlateCoreDelegates.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "UObject/UObjectIterator.h"
#include "WHRefCache.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableViewBase.h"

namespace
{
	TSharedPtr<SWindow> FindVisibleWindow(const TSharedRef<SWidget>& Widget)
	{
		FWidgetPath Path;
		if (FSlateApplication::Get().GeneratePathToWidgetUnchecked(Widget, Path) && Path.IsValid())
		{
			const TSharedRef<SWindow> Window = Path.GetWindow();
			if (Window->IsVisible() && !Window->IsWindowMinimized())
			{
				return Window;
			}
		}
		return nullptr;
	}

	bool HasVisiblePaintBounds(const SWidget& Widget, const FGeometry& WindowGeometry)
	{
		FSlateRect Bounds = Widget.GetPaintSpaceGeometry().GetRenderBoundingRect()
			.IntersectionWith(WindowGeometry.GetRenderBoundingRect());
		const TOptional<FSlateClippingState>& Clip = Widget.GetCurrentClippingState();
		if (Clip && Clip->ScissorRect)
		{
			Bounds = Bounds.IntersectionWith(Clip->ScissorRect->GetBoundingBox());
		}
		return Bounds.Right > Bounds.Left && Bounds.Bottom > Bounds.Top;
	}

	void RequestRepaint(const TWeakPtr<SWindow>& WeakWindow, const TWeakPtr<SWidget>& WeakWidget = nullptr)
	{
		// Invalidate both the target widget and its owning window so highlights appear/clear immediately even on idle panels.
		if (const TSharedPtr<SWidget> Widget = WeakWidget.Pin())
		{
			Widget->Invalidate(EInvalidateWidgetReason::Paint);
		}
		if (const TSharedPtr<SWindow> Window = WeakWindow.Pin())
		{
			Window->Invalidate(EInvalidateWidgetReason::Paint);
		}
	}

	bool IsMenuAnchorLike(const SWidget& Widget)
	{
		const FName Type = Widget.GetType();
		static const FName MenuAnchorType(TEXT("SMenuAnchor"));
		static const FName ComboButtonType(TEXT("SComboButton"));
		return Type == MenuAnchorType || Type == ComboButtonType;
	}

	TSharedPtr<SMenuAnchor> FindDescendantMenuAnchor(const TSharedRef<SWidget>& Root)
	{
		if (IsMenuAnchorLike(*Root))
		{
			return StaticCastSharedRef<SMenuAnchor>(Root);
		}
		FChildren* Children = const_cast<SWidget&>(*Root).GetChildren();
		if (!Children)
		{
			return nullptr;
		}
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			const TSharedRef<SWidget> Child = Children->GetChildAt(Index);
			if (TSharedPtr<SMenuAnchor> Found = FindDescendantMenuAnchor(Child))
			{
				return Found;
			}
		}
		return nullptr;
	}

	TSharedPtr<SMenuAnchor> ResolveMenuAnchor(const TSharedRef<SWidget>& Widget)
	{
		// Search descendants first (e.g. SMenuEntryBlock -> SMenuAnchor), then walk up ancestors (e.g. SButton -> SComboButton).
		if (TSharedPtr<SMenuAnchor> Descendant = FindDescendantMenuAnchor(Widget))
		{
			return Descendant;
		}
		FWidgetPath Path;
		if (FSlateApplication::Get().GeneratePathToWidgetUnchecked(Widget, Path) && Path.IsValid())
		{
			for (int32 Index = Path.Widgets.Num() - 1; Index >= 0; --Index)
			{
				const TSharedRef<SWidget>& Ancestor = Path.Widgets[Index].Widget;
				if (IsMenuAnchorLike(*Ancestor))
				{
					return StaticCastSharedRef<SMenuAnchor>(Ancestor);
				}
			}
		}
		return nullptr;
	}

	bool ScrollAncestorsIntoView(const TSharedRef<SWidget>& Widget)
	{
		bool bScrolledAny = false;
		FWidgetPath Path;
		if (!FSlateApplication::Get().GeneratePathToWidgetUnchecked(Widget, Path) || !Path.IsValid())
		{
			return false;
		}
		static const FName ScrollBoxType(TEXT("SScrollBox"));
		for (int32 Index = Path.Widgets.Num() - 2; Index >= 0; --Index)
		{
			const TSharedRef<SWidget>& Ancestor = Path.Widgets[Index].Widget;
			if (Ancestor->GetType() == ScrollBoxType)
			{
				const TSharedRef<SScrollBox> ScrollBox = StaticCastSharedRef<SScrollBox>(Ancestor);
				ScrollBox->ScrollDescendantIntoView(Widget, false, EDescendantScrollDestination::Center, 8.0f);
				ScrollBox->Invalidate(EInvalidateWidgetReason::Layout | EInvalidateWidgetReason::Paint);
				bScrolledAny = true;
			}
		}
		return bScrolledAny;
	}

	bool IsTableViewLike(const SWidget& Widget)
	{
		// Only cast verified STableViewBase subclasses; container widgets like SBorder around SListPanel must never be cast.
		const FString TypeStr = Widget.GetTypeAsString();
		return TypeStr == TEXT("STableViewBase")
			|| TypeStr == TEXT("SListView")
			|| TypeStr == TEXT("STreeView")
			|| TypeStr == TEXT("STileView")
			|| TypeStr == TEXT("SDetailTree")
			|| TypeStr == TEXT("SSceneOutlinerTreeView")
			|| TypeStr == TEXT("SPropertyTree")
			|| TypeStr.EndsWith(TEXT("TreeView"))
			|| TypeStr.EndsWith(TEXT("ListView"))
			|| TypeStr.EndsWith(TEXT("TileView"));
	}

	struct FScrollableCandidate
	{
		TSharedPtr<SWidget> Widget;
		bool bIsTableView = false;
	};

	void CollectScrollableCandidates(
		const TSharedRef<SWidget>& Root,
		const TArray<TSharedRef<SWidget>>& Ancestors,
		TArray<FScrollableCandidate>& OutCandidates)
	{
		static const FName ScrollBoxType(TEXT("SScrollBox"));

		if (IsTableViewLike(*Root))
		{
			const bool bAlreadyAdded = OutCandidates.ContainsByPredicate([&Root](const FScrollableCandidate& C)
			{
				return C.Widget == Root;
			});
			if (!bAlreadyAdded)
			{
				OutCandidates.Add({Root, true});
			}
		}
		else if (Root->GetType() == ScrollBoxType)
		{
			OutCandidates.Add({Root, false});
		}

		FChildren* Children = const_cast<SWidget&>(*Root).GetChildren();
		if (!Children)
		{
			return;
		}
		TArray<TSharedRef<SWidget>> NextAncestors = Ancestors;
		NextAncestors.Add(Root);
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			CollectScrollableCandidates(Children->GetChildAt(Index), NextAncestors, OutCandidates);
		}
	}

	void ResolveScrollableCandidates(const TSharedRef<SWidget>& Widget, TArray<FScrollableCandidate>& OutCandidates)
	{
		TArray<TSharedRef<SWidget>> Ancestors;
		FWidgetPath Path;
		if (FSlateApplication::Get().GeneratePathToWidgetUnchecked(Widget, Path) && Path.IsValid())
		{
			for (int32 Index = 0; Index < Path.Widgets.Num() - 1; ++Index)
			{
				Ancestors.Add(Path.Widgets[Index].Widget);
			}
		}
		CollectScrollableCandidates(Widget, Ancestors, OutCandidates);
		if (OutCandidates.Num() > 0)
		{
			return;
		}
		static const FName ScrollBoxType(TEXT("SScrollBox"));
		for (int32 Index = Ancestors.Num() - 1; Index >= 0; --Index)
		{
			if (Ancestors[Index]->GetType() == ScrollBoxType)
			{
				OutCandidates.Add({Ancestors[Index], false});
				break;
			}
		}
	}

	bool WidgetMatchesText(const SWidget& Widget, const FString& Needle, FString& OutMatchedText)
	{
		static const FName TextBlockType(TEXT("STextBlock"));
		static const FName RichTextBlockType(TEXT("SRichTextBlock"));
		const FName Type = Widget.GetType();
		if (Type == TextBlockType)
		{
			const FString Text = static_cast<const STextBlock&>(Widget).GetText().ToString();
			if (Text.Contains(Needle, ESearchCase::IgnoreCase))
			{
				OutMatchedText = Text;
				return true;
			}
		}
		else if (Type == RichTextBlockType)
		{
			const FString Text = static_cast<const SRichTextBlock&>(Widget).GetText().ToString();
			if (Text.Contains(Needle, ESearchCase::IgnoreCase))
			{
				OutMatchedText = Text;
				return true;
			}
		}
		const FString Tag = Widget.GetTag().ToString();
		if (!Tag.IsEmpty() && Tag != TEXT("None") && Tag.Contains(Needle, ESearchCase::IgnoreCase))
		{
			OutMatchedText = Tag;
			return true;
		}
		return false;
	}

	bool IsRowOrHighlightableContainer(const SWidget& Widget)
	{
		const FString TypeStr = Widget.GetTypeAsString();
		return TypeStr.Contains(TEXT("Row"))
			|| TypeStr == TEXT("SMenuEntryBlock")
			|| TypeStr == TEXT("SButton")
			|| TypeStr == TEXT("SCheckBox");
	}

	TSharedPtr<SWidget> FindMatchingDescendant(
		const TSharedRef<SWidget>& Root,
		const FString& Needle,
		const TSharedPtr<SWidget>& CurrentRow,
		FString& OutMatchedText)
	{
		const TSharedPtr<SWidget> RowForSubtree = IsRowOrHighlightableContainer(*Root) ? TSharedPtr<SWidget>(Root) : CurrentRow;
		if (WidgetMatchesText(*Root, Needle, OutMatchedText))
		{
			return RowForSubtree ? RowForSubtree : TSharedPtr<SWidget>(Root);
		}
		FChildren* Children = const_cast<SWidget&>(*Root).GetChildren();
		if (!Children)
		{
			return nullptr;
		}
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			if (TSharedPtr<SWidget> Found = FindMatchingDescendant(Children->GetChildAt(Index), Needle, RowForSubtree, OutMatchedText))
			{
				return Found;
			}
		}
		return nullptr;
	}

	int32 ScoreMenuMatch(const FEditorMenuItemMatch& Item, const TArray<FString>& Tokens, const FString& FullQuery)
	{
		if (Tokens.Num() == 0)
		{
			return 1;
		}
		const FString Haystack = FString::Printf(TEXT("%s %s %s %s %s"),
			*Item.Label, *Item.ToolTip, *Item.EntryName, *Item.MenuName, *Item.SectionName);
		for (const FString& Token : Tokens)
		{
			if (!Haystack.Contains(Token, ESearchCase::IgnoreCase))
			{
				return 0;
			}
		}
		int32 Score = 10;
		if (Item.Label.Equals(FullQuery, ESearchCase::IgnoreCase))
		{
			Score += 100;
		}
		else if (Item.Label.Contains(FullQuery, ESearchCase::IgnoreCase))
		{
			Score += 50;
		}
		if (Item.Source == TEXT("ToolMenu"))
		{
			Score += 5;
		}
		return Score;
	}
}

UObject* UEditorAccessibilityGuideSubsystem::ResolveToolDispatchTarget() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UEditorAccessibilityGuideSubsystem>() : nullptr;
}

FEditorMenuSearchResult UEditorAccessibilityGuideSubsystem::SearchEditorMenuItems(const FString& Query, int32 MaxResults)
{
	FEditorMenuSearchResult Result;
	if (MaxResults <= 0)
	{
		Result.ErrorMessage = TEXT("MaxResults must be a positive integer.");
		return Result;
	}

	const FString TrimmedQuery = Query.TrimStartAndEnd();
	TArray<FString> Tokens;
	TrimmedQuery.ParseIntoArrayWS(Tokens);

	struct FScoredMatch
	{
		int32 Score = 0;
		FEditorMenuItemMatch Item;
	};
	TArray<FScoredMatch> Scored;

	for (TObjectIterator<UToolMenu> It; It; ++It)
	{
		const UToolMenu* Menu = *It;
		if (!IsValid(Menu) || Menu->HasAnyFlags(RF_ClassDefaultObject))
		{
			continue;
		}
		const FString MenuName = Menu->GetMenuName().ToString();
		for (const FToolMenuSection& Section : Menu->Sections)
		{
			const FString SectionName = Section.Name.ToString();
			for (const FToolMenuEntry& Entry : Section.Blocks)
			{
				if (Entry.Type == EMultiBlockType::Separator)
				{
					continue;
				}
				// Bound TAttribute delegates can dereference menu-context objects that do not exist during a static registry scan.
				auto SafeGetText = [](const TAttribute<FText>& Attr) -> FString
				{
					return (!Attr.IsBound() && Attr.IsSet()) ? Attr.Get().ToString() : FString();
				};

				FEditorMenuItemMatch Item;
				Item.Source = TEXT("ToolMenu");
				Item.MenuName = MenuName;
				Item.SectionName = SectionName;
				Item.EntryName = Entry.Name.ToString();
				Item.Label = SafeGetText(Entry.Label);
				Item.ToolTip = SafeGetText(Entry.ToolTip);
				Item.Shortcut = SafeGetText(Entry.InputBindingLabel);
				Item.bIsSubMenu = Entry.IsSubMenu();

				if (const int32 Score = ScoreMenuMatch(Item, Tokens, TrimmedQuery); Score > 0)
				{
					Scored.Add({Score, MoveTemp(Item)});
				}
			}
		}
	}

	TArray<TSharedPtr<FBindingContext>> Contexts;
	FInputBindingManager::Get().GetKnownInputContexts(Contexts);
	for (const TSharedPtr<FBindingContext>& Context : Contexts)
	{
		if (!Context)
		{
			continue;
		}
		TArray<TSharedPtr<FUICommandInfo>> Commands;
		FInputBindingManager::Get().GetCommandInfosFromContext(Context->GetContextName(), Commands);
		for (const TSharedPtr<FUICommandInfo>& Cmd : Commands)
		{
			if (!Cmd)
			{
				continue;
			}
			FEditorMenuItemMatch Item;
			Item.Source = TEXT("Command");
			Item.MenuName = Context->GetContextName().ToString();
			Item.EntryName = Cmd->GetCommandName().ToString();
			Item.Label = Cmd->GetLabel().ToString();
			Item.ToolTip = Cmd->GetDescription().ToString();
			if (const TSharedRef<const FInputChord> Chord = Cmd->GetFirstValidChord(); Chord->IsValidChord())
			{
				Item.Shortcut = Chord->GetInputText().ToString();
			}

			if (const int32 Score = ScoreMenuMatch(Item, Tokens, TrimmedQuery); Score > 0)
			{
				Scored.Add({Score, MoveTemp(Item)});
			}
		}
	}

	Scored.Sort([](const FScoredMatch& A, const FScoredMatch& B)
	{
		if (A.Score != B.Score)
		{
			return A.Score > B.Score;
		}
		return A.Item.Label < B.Item.Label;
	});

	Result.bSuccess = true;
	Result.TotalMatches = Scored.Num();
	const int32 Count = FMath::Min(MaxResults, Scored.Num());
	Result.Matches.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Result.Matches.Add(MoveTemp(Scored[Index].Item));
	}
	return Result;
}

FEditorMenuOpenResult UEditorAccessibilityGuideSubsystem::OpenEditorMenu(const FString& WidgetRef, bool bOpen)
{
	if (!FSlateApplication::IsInitialized())
	{
		return {false, TEXT("The editor Slate UI is unavailable.")};
	}

	const TSharedPtr<SWidget> Widget = UE::WidgetHelper::FWidgetRefCache::Get().ResolveRef(FStringView(WidgetRef));
	if (!Widget)
	{
		return {false, TEXT("Unknown or stale widget ref. Query Widget Finder for a current ref.")};
	}

	const TSharedPtr<SWindow> Window = FindVisibleWindow(Widget.ToSharedRef());
	if (!Window)
	{
		return {false, TEXT("The widget is hidden or detached. Ensure its window or parent menu is open.")};
	}

	const TSharedPtr<SMenuAnchor> MenuAnchor = ResolveMenuAnchor(Widget.ToSharedRef());
	if (!MenuAnchor)
	{
		return {false, TEXT("The widget is not an SMenuAnchor/SComboButton and has no enclosing or child menu anchor.")};
	}

	// Programmatically open without moving the OS cursor or stealing focus (bFocusMenu = false).
	MenuAnchor->SetIsOpen(bOpen, false);
	RequestRepaint(Window, MenuAnchor);
	return {true, {}};
}

FEditorMenuOpenResult UEditorAccessibilityGuideSubsystem::OpenSettingsSection(
	const FString& ContainerName, const FString& CategoryName, const FString& SectionName)
{
	if (ContainerName.IsEmpty() || CategoryName.IsEmpty() || SectionName.IsEmpty())
	{
		return {false, TEXT("ContainerName, CategoryName, and SectionName must all be non-empty.")};
	}
	ISettingsModule& SettingsModule = FModuleManager::LoadModuleChecked<ISettingsModule>(TEXT("Settings"));
	SettingsModule.ShowViewer(FName(*ContainerName), FName(*CategoryName), FName(*SectionName));
	return {true, {}};
}

FEditorRevealResult UEditorAccessibilityGuideSubsystem::RevealActorInOutliner(const FString& ItemLabel)
{
	const FString Trimmed = ItemLabel.TrimStartAndEnd();
	if (Trimmed.IsEmpty())
	{
		return {false, TEXT("ItemLabel must be non-empty."), {}};
	}

	FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
	const TSharedPtr<ILevelEditor> LevelEditor = LevelEditorModule ? LevelEditorModule->GetFirstLevelEditor() : nullptr;
	const TSharedPtr<ISceneOutliner> Outliner = LevelEditor ? LevelEditor->GetMostRecentlyUsedSceneOutliner() : nullptr;
	if (!Outliner)
	{
		return {false, TEXT("No active Scene Outliner was found."), {}};
	}

	// Select and frame via GEditor first so collapsed parent folders in the Scene Outliner expand automatically.
	FString Matched;
	if (UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr)
	{
		AActor* ExactMatch = nullptr;
		AActor* PartialMatch = nullptr;
		for (TActorIterator<AActor> It(EditorWorld); It; ++It)
		{
			AActor* Actor = *It;
			if (!IsValid(Actor))
			{
				continue;
			}
			const FString Label = Actor->GetActorLabel();
			if (Label.Equals(Trimmed, ESearchCase::IgnoreCase))
			{
				ExactMatch = Actor;
				break;
			}
			if (!PartialMatch && Label.Contains(Trimmed, ESearchCase::IgnoreCase))
			{
				PartialMatch = Actor;
			}
		}
		if (AActor* TargetActor = ExactMatch ? ExactMatch : PartialMatch)
		{
			GEditor->SelectNone(false, true, false);
			GEditor->SelectActor(TargetActor, true, true, true);
			Outliner->FrameSelectedItems();
			return {true, {}, TargetActor->GetActorLabel()};
		}
	}

	Outliner->SetSelection([&Trimmed, &Matched](ISceneOutlinerTreeItem& Item)
	{
		const FString Display = Item.GetDisplayString();
		if (Display.Equals(Trimmed, ESearchCase::IgnoreCase))
		{
			Matched = Display;
			return true;
		}
		return false;
	});

	if (Matched.IsEmpty())
	{
		Outliner->SetSelection([&Trimmed, &Matched](ISceneOutlinerTreeItem& Item)
		{
			const FString Display = Item.GetDisplayString();
			if (Matched.IsEmpty() && Display.Contains(Trimmed, ESearchCase::IgnoreCase))
			{
				Matched = Display;
				return true;
			}
			return false;
		});
	}

	if (Matched.IsEmpty())
	{
		return {false, FString::Printf(TEXT("No Scene Outliner item matched '%s'."), *Trimmed), {}};
	}

	Outliner->FrameSelectedItems();
	return {true, {}, Matched};
}

FEditorScrollToItemResult UEditorAccessibilityGuideSubsystem::ScrollPaneToItem(
	const FString& PaneWidgetRef, const FString& ItemText)
{
	if (!FSlateApplication::IsInitialized())
	{
		return {false, TEXT("The editor Slate UI is unavailable."), {}, {}};
	}
	const FString Needle = ItemText.TrimStartAndEnd();
	if (Needle.IsEmpty())
	{
		return {false, TEXT("ItemText must be non-empty."), {}, {}};
	}

	const TSharedPtr<SWidget> Widget = UE::WidgetHelper::FWidgetRefCache::Get().ResolveRef(FStringView(PaneWidgetRef));
	if (!Widget)
	{
		return {false, TEXT("Unknown or stale PaneWidgetRef. Query Widget Finder for a current ref."), {}, {}};
	}

	const TSharedPtr<SWindow> Window = FindVisibleWindow(Widget.ToSharedRef());
	if (!Window)
	{
		return {false, TEXT("The pane is hidden or detached."), {}, {}};
	}

	TArray<FScrollableCandidate> Candidates;
	ResolveScrollableCandidates(Widget.ToSharedRef(), Candidates);
	if (Candidates.Num() == 0)
	{
		return {false, TEXT("No SScrollBox or STableViewBase was found at or under PaneWidgetRef."), {}, {}};
	}

	for (const FScrollableCandidate& Candidate : Candidates)
	{
		FString MatchedText;
		if (!Candidate.bIsTableView)
		{
			const TSharedRef<SScrollBox> ScrollBox = StaticCastSharedRef<SScrollBox>(Candidate.Widget.ToSharedRef());
			const TSharedPtr<SWidget> Found = FindMatchingDescendant(ScrollBox, Needle, nullptr, MatchedText);
			if (!Found)
			{
				continue;
			}
			ScrollBox->ScrollDescendantIntoView(Found, false, EDescendantScrollDestination::Center, 8.0f);
			ScrollBox->Invalidate(EInvalidateWidgetReason::Layout | EInvalidateWidgetReason::Paint);
			const FString OutRef = UE::WidgetHelper::FWidgetRefCache::Get().GetOrAssignRef(Found.ToSharedRef(), TEXT("guide")).ToString();
			return {true, {}, OutRef, MatchedText};
		}

		// STableViewBase virtualizes off-screen rows; step through the list and Tick() each page until the target materializes.
		const TSharedRef<STableViewBase> TableView = StaticCastSharedRef<STableViewBase>(Candidate.Widget.ToSharedRef());
		const float OriginalOffset = TableView->GetScrollOffset();
		const double Now = FSlateApplication::Get().GetCurrentTime();
		auto TickTable = [&TableView, Now]()
		{
			TableView->Tick(TableView->GetPaintSpaceGeometry(), Now, 0.016f);
		};

		TSharedPtr<SWidget> Found = FindMatchingDescendant(TableView, Needle, nullptr, MatchedText);
		if (!Found)
		{
			TableView->ScrollToTop();
			TickTable();
			Found = FindMatchingDescendant(TableView, Needle, nullptr, MatchedText);

			constexpr int32 MaxSteps = 200;
			const float StepItems = FMath::Max(2.0f, TableView->GetPaintSpaceGeometry().GetLocalSize().Y / 80.0f);
			for (int32 Step = 0; !Found && Step < MaxSteps; ++Step)
			{
				const float PrevOffset = TableView->GetScrollOffset();
				TableView->AddScrollOffset(StepItems, true);
				TickTable();
				Found = FindMatchingDescendant(TableView, Needle, nullptr, MatchedText);
				if (!Found && FMath::IsNearlyEqual(TableView->GetScrollOffset(), PrevOffset, 0.01f))
				{
					break;
				}
			}
		}

		if (!Found)
		{
			TableView->SetScrollOffset(OriginalOffset);
			TickTable();
			continue;
		}

		const float StepItems = FMath::Max(2.0f, TableView->GetPaintSpaceGeometry().GetLocalSize().Y / 80.0f);
		const float FoundOffset = TableView->GetScrollOffset();
		TableView->SetScrollOffset(FMath::Max(0.0f, FoundOffset - StepItems * 0.25f));
		TickTable();
		if (TSharedPtr<SWidget> ReFound = FindMatchingDescendant(TableView, Needle, nullptr, MatchedText))
		{
			Found = ReFound;
		}
		TableView->Invalidate(EInvalidateWidgetReason::Layout | EInvalidateWidgetReason::Paint);
		RequestRepaint(Window, TableView);

		const FString OutRef = UE::WidgetHelper::FWidgetRefCache::Get().GetOrAssignRef(Found.ToSharedRef(), TEXT("guide")).ToString();
		return {true, {}, OutRef, MatchedText};
	}

	return {false, FString::Printf(TEXT("No item matching '%s' was found in %d scrollable pane(s)."), *Needle, Candidates.Num()), {}, {}};
}

/**
 * Passive Slate input listener that dismisses the active highlight when the user interacts with the editor UI.
 * Deliberately ignores mouse moves, hover tooltips, wheel/trackpad gestures, and Cmd/modifier shortcuts (e.g. Cmd+Tab).
 */
class FAccessibilityGuideInputProcessor final : public IInputProcessor
{
public:
	explicit FAccessibilityGuideInputProcessor(UEditorAccessibilityGuideSubsystem* InOwner) : Owner(InOwner) {}
	void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
	bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& InKeyEvent) override
	{
		if (!InKeyEvent.GetKey().IsModifierKey() && !InKeyEvent.IsCommandDown())
		{
			MarkInteracted();
		}
		return false;
	}
	bool HandleMouseButtonDownEvent(FSlateApplication&, const FPointerEvent&) override { MarkInteracted(); return false; }
	bool HandleMouseButtonDoubleClickEvent(FSlateApplication&, const FPointerEvent&) override { MarkInteracted(); return false; }
	const TCHAR* GetDebugName() const override { return TEXT("EditorAccessibilityGuideInput"); }

private:
	void MarkInteracted()
	{
		// Defer clearing to OnPostTick rather than unregistering the processor mid-dispatch.
		if (UEditorAccessibilityGuideSubsystem* Sub = Owner.Get())
		{
			Sub->bPendingClearFromInput = true;
		}
	}
	TWeakObjectPtr<UEditorAccessibilityGuideSubsystem> Owner;
};

FEditorWidgetHighlightResult UEditorAccessibilityGuideSubsystem::HighlightEditorWidget(
	const FString& WidgetRef, float DurationSeconds)
{
	if (!FSlateApplication::IsInitialized())
	{
		return {false, TEXT("The editor Slate UI is unavailable.")};
	}
	if (!FMath::IsFinite(DurationSeconds) || DurationSeconds < 0.0f)
	{
		return {false, TEXT("DurationSeconds must be a finite, non-negative number (0 = until user interacts).")};
	}

	const TSharedPtr<SWidget> Widget = UE::WidgetHelper::FWidgetRefCache::Get().ResolveRef(FStringView(WidgetRef));
	if (!Widget)
	{
		return {false, TEXT("Unknown or stale widget ref. Query Widget Finder for a current ref.")};
	}
	const TSharedPtr<SWindow> Window = FindVisibleWindow(Widget.ToSharedRef());
	if (!Window)
	{
		return {false, TEXT("The widget is hidden or detached. Open its menu, tab, or window and query again.")};
	}
	const FVector2D Size = Widget->GetPaintSpaceGeometry().GetLocalSize();
	if (Size.X <= 0 || Size.Y <= 0)
	{
		return {false, TEXT("The widget has no arranged bounds. Wait for Slate to lay it out and try again.")};
	}
	if (!HasVisiblePaintBounds(*Widget, Window->GetWindowGeometryInWindow()))
	{
		if (!ScrollAncestorsIntoView(Widget.ToSharedRef()))
		{
			return {false, TEXT("The widget is outside the visible area. Scroll it into view and query again.")};
		}
	}

	const TWeakPtr<SWindow> PreviousWindow = TargetWindow;
	const TWeakPtr<SWidget> PreviousTarget = Target;

	Target = Widget;
	TargetWindow = Window;
	StartedAt = FPlatformTime::Seconds();
	ExpiresAt = DurationSeconds > 0.0f ? (StartedAt + DurationSeconds) : 0.0;
	bPendingClearFromInput = false;
	if (!TickHandle.IsValid())
	{
		TickHandle = FSlateApplication::Get().OnPostTick().AddUObject(this, &ThisClass::OnPostTick);
		// Widget Finder uses this engine-internal hook to paint over native Slate popups.
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		PaintHandle = FSlateCoreDelegates::OnEndWindowPaint().AddUObject(this, &ThisClass::OnEndWindowPaint);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
	if (!InputProcessor)
	{
		InputProcessor = MakeShared<FAccessibilityGuideInputProcessor>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(InputProcessor);
	}
	if (PreviousWindow.IsValid() && PreviousWindow != TargetWindow)
	{
		RequestRepaint(PreviousWindow, PreviousTarget);
	}
	RequestRepaint(TargetWindow, Target);
	return {true, {}};
}

void UEditorAccessibilityGuideSubsystem::ClearEditorWidgetHighlight()
{
	const TWeakPtr<SWindow> PreviousWindow = TargetWindow;
	const TWeakPtr<SWidget> PreviousTarget = Target;

	if (TickHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnPostTick().Remove(TickHandle);
	}
	if (PaintHandle.IsValid())
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		FSlateCoreDelegates::OnEndWindowPaint().Remove(PaintHandle);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
	if (InputProcessor && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(InputProcessor);
	}
	InputProcessor.Reset();
	bPendingClearFromInput = false;
	TickHandle.Reset();
	PaintHandle.Reset();
	Target.Reset();
	TargetWindow.Reset();
	RequestRepaint(PreviousWindow, PreviousTarget);
}

void UEditorAccessibilityGuideSubsystem::Deinitialize()
{
	ClearEditorWidgetHighlight();
	Super::Deinitialize();
}

void UEditorAccessibilityGuideSubsystem::OnPostTick(float DeltaTime)
{
	const TSharedPtr<SWidget> Widget = Target.Pin();
	if (!Widget || bPendingClearFromInput || (ExpiresAt > 0.0 && FPlatformTime::Seconds() >= ExpiresAt))
	{
		ClearEditorWidgetHighlight();
		return;
	}
	const TSharedPtr<SWindow> Window = FindVisibleWindow(Widget.ToSharedRef());
	if (!Window || Window != TargetWindow.Pin())
	{
		ClearEditorWidgetHighlight();
		return;
	}
	// Keep repainting each tick so the pink outline pulses smoothly even when the cursor is stationary.
	RequestRepaint(Window, Widget);
}

void UEditorAccessibilityGuideSubsystem::OnEndWindowPaint(const FSlateEndWindowPaintArgs& Args)
{
	if (!IsInGameThread() || bPendingClearFromInput || (ExpiresAt > 0.0 && FPlatformTime::Seconds() >= ExpiresAt) || TargetWindow.Pin().Get() != &Args.Window)
	{
		return;
	}
	const TSharedPtr<SWidget> Widget = Target.Pin();
	if (!Widget || !HasVisiblePaintBounds(*Widget, Args.WindowGeometry))
	{
		return;
	}
	const FGeometry& Geometry = Widget->GetPaintSpaceGeometry();
	const FVector2f Size(Geometry.GetLocalSize());
	if (Size.X <= 0 || Size.Y <= 0)
	{
		return;
	}

	// Smoothly pulse between deep and bright pink over a ~2.1s sine cycle with a dark outer border for contrast.
	const double Now = FPlatformTime::Seconds();
	const float Pulse = 0.5f + 0.5f * FMath::Sin(static_cast<float>((Now - StartedAt) * 3.0));
	const FLinearColor DeepPink(1.0f, 0.12f, 0.58f, 1.0f);
	const FLinearColor BrightPink(1.0f, 0.65f, 0.85f, 1.0f);
	const FLinearColor PulseColor = FMath::Lerp(DeepPink, BrightPink, Pulse);
	const FLinearColor OuterColor(0.05f, 0.0f, 0.04f, 1.0f);

	const TArray<FVector2f> Points = {{0, 0}, {Size.X, 0}, Size, {0, Size.Y}, {0, 0}};
	const FPaintGeometry PaintGeometry = Geometry.ToPaintGeometry();
	const float Scale = Geometry.GetAccumulatedLayoutTransform().GetScale();
	const TOptional<FSlateClippingState>& Clip = Widget->GetCurrentClippingState();
	if (Clip)
	{
		Args.OutDrawElements.GetClippingManager().PushClippingState(*Clip);
	}
	FSlateDrawElement::MakeLines(Args.OutDrawElements, ++Args.InOutLayerId, PaintGeometry,
		Points, ESlateDrawEffect::None, OuterColor, true, 8.0f * Scale);
	FSlateDrawElement::MakeLines(Args.OutDrawElements, ++Args.InOutLayerId, PaintGeometry,
		Points, ESlateDrawEffect::None, PulseColor, true, (4.0f + 1.5f * Pulse) * Scale);
	if (Clip)
	{
		Args.OutDrawElements.PopClip();
	}
}
