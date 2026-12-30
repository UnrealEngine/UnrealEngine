// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorAccessibilityGuideSubsystem.h"

#include "AsyncFunctionResult/AsyncFunctionResultString.h"
#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "IDetailsView.h"
#include "ILevelEditor.h"
#include "ISceneOutliner.h"
#include "ISceneOutlinerTreeItem.h"
#include "ISettingsCategory.h"
#include "ISettingsContainer.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "Layout/Children.h"
#include "LevelEditor.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyPath.h"
#include "UObject/StrongObjectPtr.h"
#include "WFSubsystem.h"
#include "WHRefCache.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/SWindow.h"
#include "Widgets/Views/STreeView.h"

namespace
{
	void ActivateLevelTab()
	{
		if (FLevelEditorModule* Module = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor")))
		{
			if (const TSharedPtr<SDockTab> Tab = Module->GetLevelEditorTab())
			{
				Tab->ActivateInParent(ETabActivationCause::SetDirectly);
			}
		}
	}

	FString EscapeGuideLiteral(const FString& Label)
	{
		FString Escaped;
		for (TCHAR Char : Label)
		{
			if (FCString::Strchr(TEXT("\\*()[],/"), Char))
			{
				Escaped.AppendChar(TEXT('\\'));
			}
			Escaped.AppendChar(Char);
		}
		return Escaped;
	}

	bool IsUnderWidget(TSharedPtr<SWidget> Widget, const TSharedPtr<SWidget>& Root)
	{
		for (; Widget; Widget = Widget->GetParentWidget())
		{
			if (Widget == Root)
			{
				return true;
			}
		}
		return false;
	}

	// A label, icon and tooltip can all identify the same button or details row.
	TSharedPtr<SWidget> GuideControl(const TSharedPtr<SWidget>& Widget)
	{
		TSharedPtr<SWidget> Target = Widget;
		for (TSharedPtr<SWidget> It = Widget; It; It = It->GetParentWidget())
		{
			const FName Type = It->GetType();
			if (Type == TEXT("SToolBarComboButtonBlock") || Type == TEXT("SToolBarButtonBlock") || Type == TEXT("SMenuEntryBlock")
				|| Type == TEXT("SDetailSingleItemRow") || Type == TEXT("SSceneOutlinerTreeRow"))
			{
				return It;
			}
			if (Type == TEXT("SButton") || Type == TEXT("SCheckBox") || Type == TEXT("SComboButton"))
			{
				Target = It;
			}
		}
		return Target;
	}

	bool MatchesProperty(const FProperty& Property, const FString& Query)
	{
		return Property.HasAnyPropertyFlags(CPF_Edit) && !Property.HasAnyPropertyFlags(CPF_Deprecated)
			&& (Property.GetName().Equals(Query, ESearchCase::IgnoreCase)
				|| Property.GetDisplayNameText().ToString().Equals(Query, ESearchCase::IgnoreCase));
	}
}

// One request owns the navigation until the next layout, cancellation or deadline.
// Keep Slate references weak: menus and virtualized rows may disappear between frames.
struct FGuideSearch
{
	TStrongObjectPtr<UAsyncFunctionResultString> Result{NewObject<UAsyncFunctionResultString>()};
	FString Scope;
	TArray<FString> Path;
	int32 Step = 0;
	float Duration = 0.0f;
	double Deadline = FPlatformTime::Seconds() + 3.0;
	TWeakPtr<SMenuAnchor> OpenMenu;
	TWeakPtr<ISceneOutliner> Outliner;
	TOptional<FSceneOutlinerTreeItemID> OutlinerId;
	TWeakPtr<ISceneOutlinerTreeItem> FramedItem;
	FName ContainerId;
	FName CategoryId;
	FName SectionId;
	TWeakFieldPtr<FProperty> Property;
	bool bScrollRequested = false;
	bool bTabActivated = false;
	int32 PrimingCount = INDEX_NONE;

	void Highlight(UEditorAccessibilityGuideSubsystem& Guide, const TSharedPtr<SWidget>& Widget)
	{
		if (!Widget || Widget->GetPaintSpaceGeometry().GetLocalSize().GetMin() <= 0)
		{
			return;
		}
		const FString Ref = UE::WidgetHelper::FWidgetRefCache::Get().GetOrAssignRef(Widget.ToSharedRef(), TEXT("guide")).ToString();
		Guide.PendingSearch.Reset();
		const FEditorWidgetHighlightResult Highlighted = Guide.HighlightEditorWidget(Ref, Duration);
		if (!Highlighted.bSuccess)
		{
			Result->SetError(Highlighted.ErrorMessage);
			return;
		}
		if (Property.IsValid())
		{
			Guide.LastContainer = ContainerId;
			Guide.LastCategory = CategoryId;
			Guide.LastSection = SectionId;
			Guide.LastProperty = Property;
		}
		Result->SetValue(Ref);
	}

	TSharedPtr<ISceneOutliner> GetOutliner()
	{
		if (TSharedPtr<ISceneOutliner> View = Outliner.Pin())
		{
			return View;
		}
		FLevelEditorModule* Module = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
		const TSharedPtr<ILevelEditor> Level = Module ? Module->GetFirstLevelEditor() : nullptr;
		const TSharedPtr<ISceneOutliner> View = Level ? Level->GetMostRecentlyUsedSceneOutliner() : nullptr;
		Outliner = View;
		return View;
	}

	void FindOutlinerItem(const ISceneOutliner& View)
	{
		// Walk the model, including collapsed folders, without changing the editor selection.
		TArray<FSceneOutlinerTreeItemPtr> Stack;
		Stack.Append(View.GetTree().GetRootItems());
		while (!Stack.IsEmpty())
		{
			const FSceneOutlinerTreeItemPtr Item = Stack.Pop(EAllowShrinking::No);
			if (!Item || !Item->IsValid())
			{
				continue;
			}
			if (Item->GetDisplayString().Equals(Path[0], ESearchCase::IgnoreCase))
			{
				if (OutlinerId.IsSet())
				{
					Result->SetError(TEXT("Multiple Outliner items have that label. Specify a unique item."));
					return;
				}
				OutlinerId = Item->GetID();
			}
			for (const TWeakPtr<ISceneOutlinerTreeItem>& Child : Item->GetChildren())
			{
				Stack.Add(Child.Pin());
			}
		}
	}

	void FindSetting(UEditorAccessibilityGuideSubsystem& Guide, FName ContainerName)
	{
		ISettingsModule& Settings = FModuleManager::LoadModuleChecked<ISettingsModule>(TEXT("Settings"));
		const TSharedPtr<ISettingsContainer> Container = Settings.GetContainer(ContainerName);
		if (!Container)
		{
			return;
		}
		if (Guide.LastContainer == ContainerName && Guide.LastProperty.IsValid() && MatchesProperty(*Guide.LastProperty.Get(), Path[0]))
		{
			const TSharedPtr<ISettingsCategory> Category = Container->GetCategory(Guide.LastCategory);
			const TSharedPtr<ISettingsSection> Section = Category ? Category->GetSection(Guide.LastSection) : nullptr;
			const UObject* Object = Section ? Section->GetSettingsObject().Get() : nullptr;
			if (Object && Object->IsA(Guide.LastProperty->GetOwnerClass()) && !Property.IsValid())
			{
				ContainerId = ContainerName;
				CategoryId = Guide.LastCategory;
				SectionId = Guide.LastSection;
				Property = Guide.LastProperty;
				return;
			}
		}
		TArray<TSharedPtr<ISettingsCategory>> Categories;
		Container->GetCategories(Categories);
		for (const TSharedPtr<ISettingsCategory>& Category : Categories)
		{
			TArray<TSharedPtr<ISettingsSection>> Sections;
			Category->GetSections(Sections);
			for (const TSharedPtr<ISettingsSection>& Section : Sections)
			{
				const UObject* Object = Section->GetSettingsObject().Get();
				if (!Object)
				{
					continue;
				}
				for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
				{
					if (!MatchesProperty(**It, Path[0]))
					{
						continue;
					}
					if (Property.IsValid())
					{
						Result->SetError(FString::Printf(TEXT("Multiple matching settings in %s/%s and %s/%s. Specify the section with OpenSettingsSection."),
							*ContainerId.ToString(), *SectionId.ToString(), *ContainerName.ToString(), *Section->GetName().ToString()));
						return;
					}
					ContainerId = ContainerName;
					CategoryId = Category->GetName();
					SectionId = Section->GetName();
					Property = *It;
				}
			}
		}
	}

	TSharedPtr<SWidget> FindVisible(const FString& Label, const TSharedPtr<SWidget>& Root = nullptr)
	{
		UWidgetFinderSubsystem* Finder = UWidgetFinderSubsystem::Get();
		if (!Finder)
		{
			Result->SetError(TEXT("Widget Finder is unavailable."));
			return nullptr;
		}
		if (!Finder->IsServiceRunning())
		{
			PrimingCount = Finder->StartService().WidgetCount;
		}
		const FString Literal = EscapeGuideLiteral(Label);
		FWidgetFinderQueryRequest Request;
		Request.Query = FString::Printf(TEXT("and(visible(true),detached(false),or(displaytext(%s),tooltiptext(%s),tag(%s))%s)"),
			*Literal, *Literal, *Literal, Scope == TEXT("Viewport") && Step == 0 ? TEXT(",under(type(SLevelViewport))") : TEXT(""));
		Request.Limit = 64;
		FWidgetFinderQueryResponse Response = Finder->Query(Request);
		// Toolbar openers often have explanatory tooltips (e.g. "Show flags ...").
		if (Response.bSuccess && Response.TotalMatchCount == 0 && (Step + 1 < Path.Num() || Scope == TEXT("Viewport")))
		{
			Request.Query = FString::Printf(TEXT("and(visible(true),detached(false),tooltiptext(%s *)%s)"),
				*Literal, Scope == TEXT("Viewport") && Step == 0 ? TEXT(",under(type(SLevelViewport))") : TEXT(""));
			Response = Finder->Query(Request);
		}
		if (!Response.bSuccess || Response.bResultTruncated)
		{
			Result->SetError(Response.bSuccess ? TEXT("Too many matches. Use a more specific label.") : Response.ErrorMessage.ToString());
			return nullptr;
		}
		if (PrimingCount != INDEX_NONE && Response.TotalMatchCount == 0)
		{
			const int32 Count = Finder->GetServiceStatus().WidgetCount;
			// A cold index is populated across Slate ticks. Retry misses while it grows.
			PrimingCount = Count > 0 && Count == PrimingCount ? INDEX_NONE : Count;
		}
		else
		{
			PrimingCount = INDEX_NONE;
		}
		TSharedPtr<SWidget> Match;
		FString FirstRef;
		for (const FWidgetFinderQueryMatch& Row : Response.Results)
		{
			const FString Ref = Row.Ref.ToString();
			const TSharedPtr<SWidget> Widget = UE::WidgetHelper::FWidgetRefCache::Get().ResolveRef(FStringView(Ref));
			if (!Widget || (Root && !IsUnderWidget(Widget, Root)))
			{
				continue;
			}
			const TSharedPtr<SWidget> Control = GuideControl(Widget);
			if (Match && Match != Control)
			{
				Result->SetError(FString::Printf(TEXT("Multiple controls match '%s' (refs %s and %s). Narrow the scope or use Widget Finder."),
					*Label, *FirstRef, *Ref));
				return nullptr;
			}
			Match = Control;
			FirstRef = Ref;
		}
		return Match;
	}

	void Discover(UEditorAccessibilityGuideSubsystem& Guide)
	{
		if (Scope == TEXT("Auto"))
		{
			if (const TSharedPtr<ISceneOutliner> View = GetOutliner())
			{
				FindOutlinerItem(*View);
			}
		}
		if (!Result->bIsComplete && Scope != TEXT("ProjectSettings"))
		{
			FindSetting(Guide, TEXT("Editor"));
		}
		if (!Result->bIsComplete && Scope != TEXT("EditorPreferences"))
		{
			FindSetting(Guide, TEXT("Project"));
		}
		if (Result->bIsComplete)
		{
			return;
		}
		if (OutlinerId.IsSet() && Property.IsValid())
		{
			Result->SetError(TEXT("Matches both an Outliner item and a setting. Specify a scope."));
		}
		else if (OutlinerId.IsSet())
		{
			Scope = TEXT("Outliner");
		}
		else if (Property.IsValid())
		{
			const FEditorMenuOpenResult Opened = Guide.OpenSettingsSection(ContainerId.ToString(), CategoryId.ToString(), SectionId.ToString());
			if (!Opened.bSuccess)
			{
				Result->SetError(Opened.ErrorMessage);
			}
		}
		else
		{
			Result->SetError(TEXT("No exact match. Try the visible label, an actor label, a property name, or a menu path like Show > Collision."));
		}
	}

	void AdvanceOutliner(UEditorAccessibilityGuideSubsystem& Guide)
	{
		const TSharedPtr<ISceneOutliner> View = GetOutliner();
		if (!View)
		{
			Result->SetError(TEXT("No active Scene Outliner was found."));
			return;
		}
		if (!bTabActivated)
		{
			ActivateLevelTab();
			const TSharedPtr<FTabManager> Manager = FModuleManager::GetModuleChecked<FLevelEditorModule>(TEXT("LevelEditor")).GetLevelEditorTabManager();
			const TSharedPtr<SDockTab> Tab = Manager ? Manager->FindExistingLiveTab(FTabId(View->GetOutlinerIdentifier())) : nullptr;
			if (Tab && !Tab->IsForeground())
			{
				Tab->ActivateInParent(ETabActivationCause::SetDirectly);
			}
			bTabActivated = true;
			// The first Slate tick after activation can replace the entire tree.
			return;
		}
		const STreeView<FSceneOutlinerTreeItemPtr>& Tree = View->GetTree();
		if (Tree.IsPendingRefresh() || Tree.GetRootItems().IsEmpty())
		{
			return;
		}
		if (!OutlinerId.IsSet())
		{
			FindOutlinerItem(*View);
			if (Result->bIsComplete)
			{
				return;
			}
			if (!OutlinerId.IsSet())
			{
				Result->SetError(TEXT("No matching item in the active Scene Outliner."));
				return;
			}
		}
		// Resolve by ID on each layout. A rebuild may invalidate the old row even
		// when the actor is still present. Never switch to another item by label.
		const FSceneOutlinerTreeItemPtr Item = View->GetTreeItem(*OutlinerId);
		if (!Item || !Item->IsValid())
		{
			return;
		}
		if (!Item->GetDisplayString().Equals(Path[0], ESearchCase::IgnoreCase))
		{
			Result->SetError(TEXT("The Outliner item was renamed during the search."));
			return;
		}
		if (FramedItem.Pin() != Item)
		{
			View->FrameItem(*OutlinerId);
			FramedItem = Item;
			return;
		}
		if (const TSharedPtr<ITableRow> Row = Tree.WidgetFromItem(Item))
		{
			Highlight(Guide, Row->AsWidget());
		}
	}

	void Advance(UEditorAccessibilityGuideSubsystem& Guide)
	{
		if (Result->IsCanceled() || !FSlateApplication::IsInitialized())
		{
			Result->SetError(TEXT("Search cancelled."));
			return;
		}
		if (FPlatformTime::Seconds() >= Deadline)
		{
			Result->SetError(FString::Printf(TEXT("Timed out waiting for '%s' to appear."), *Path[Step]));
			return;
		}
		if (Scope == TEXT("Outliner"))
		{
			AdvanceOutliner(Guide);
			return;
		}
		if (ContainerId.IsNone() && (Scope == TEXT("EditorPreferences") || Scope == TEXT("ProjectSettings")))
		{
			Discover(Guide);
			return;
		}
		if (!ContainerId.IsNone())
		{
			FProperty* Field = Property.Get();
			if (!Field)
			{
				Result->SetError(TEXT("The setting is no longer available."));
				return;
			}
			FPropertyEditorModule& Editor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
			const TSharedPtr<IDetailsView> Details = Editor.FindDetailView(ContainerId);
			if (!Details)
			{
				return;
			}
			if (!bScrollRequested)
			{
				Details->ScrollPropertyIntoView(*FPropertyPath::Create(TWeakFieldPtr<FProperty>(Field)));
				bScrollRequested = true;
				return;
			}
			Highlight(Guide, FindVisible(Field->GetDisplayNameText().ToString(), Details));
			return;
		}

		TSharedPtr<SWidget> Root;
		if (Step > 0)
		{
			const TSharedPtr<SMenuAnchor> Anchor = OpenMenu.Pin();
			if (!Anchor || !Anchor->IsOpen())
			{
				Result->SetError(TEXT("The menu closed before the requested control appeared."));
				return;
			}
			// Slate hosts a popup in a new window or in the anchor's second slot.
			Root = Anchor->GetMenuWindow();
			if (!Root || Root == FSlateApplication::Get().FindWidgetWindow(Anchor.ToSharedRef()))
			{
				FChildren* Slots = StaticCastSharedPtr<SWidget>(Anchor)->GetChildren();
				if (!Slots || Slots->Num() < 2)
				{
					return;
				}
				Root = Slots->GetChildAt(1);
			}
		}
		const TSharedPtr<SWidget> Match = FindVisible(Path[Step], Root);
		if (Result->bIsComplete)
		{
			return;
		}
		if (!Match)
		{
			if (PrimingCount != INDEX_NONE)
			{
				return;
			}
			if (Scope == TEXT("Auto") && Path.Num() == 1)
			{
				Discover(Guide);
			}
			else if (Step == 0 && Scope != TEXT("Viewport"))
			{
				Result->SetError(FString::Printf(TEXT("No visible match for '%s'. Specify a menu path or a settings or Outliner scope."), *Path[Step]));
			}
			return;
		}
		if (Step + 1 == Path.Num())
		{
			Highlight(Guide, Match);
			return;
		}
		const TSharedPtr<SMenuAnchor> Anchor = Guide.ResolveMenuAnchor(Match.ToSharedRef());
		if (!Anchor || Anchor == OpenMenu.Pin())
		{
			Result->SetError(FString::Printf(TEXT("'%s' is not a menu opener."), *Path[Step]));
			return;
		}
		Anchor->SetIsOpen(true, false);
		OpenMenu = Anchor;
		++Step;
	}
};

void UEditorAccessibilityGuideSubsystem::CancelSearch()
{
	if (TSharedPtr<FGuideSearch> Previous = MoveTemp(PendingSearch))
	{
		Previous->Result->SetError(TEXT("Search cancelled by a newer request."));
	}
}

UAsyncFunctionResultString* UEditorAccessibilityGuideSubsystem::FindAndHighlight(const FString& Query, const FString& Scope, float DurationSeconds)
{
	const TSharedRef<FGuideSearch> Search = MakeShared<FGuideSearch>();
	UAsyncFunctionResultString* Result = Search->Result.Get();
	Search->Scope = Scope.TrimStartAndEnd();
	Search->Duration = DurationSeconds;
	Query.ParseIntoArray(Search->Path, TEXT(" > "), false);
	for (FString& Segment : Search->Path)
	{
		Segment.TrimStartAndEndInline();
	}
	const bool bAuto = Search->Scope == TEXT("Auto");
	const bool bEditor = Search->Scope == TEXT("EditorPreferences");
	const bool bProject = Search->Scope == TEXT("ProjectSettings");
	const bool bOutliner = Search->Scope == TEXT("Outliner");
	if (Search->Path.IsEmpty() || Search->Path.ContainsByPredicate([](const FString& Segment) { return Segment.IsEmpty(); })
		|| !FMath::IsFinite(DurationSeconds) || DurationSeconds < 0 || !FSlateApplication::IsInitialized()
		|| (!bAuto && !bEditor && !bProject && !bOutliner && Search->Scope != TEXT("Visible") && Search->Scope != TEXT("Viewport"))
		|| (Search->Path.Num() > 1 && (bEditor || bProject || bOutliner)))
	{
		Result->SetError(TEXT("Expected a label or menu path, a supported scope and a non-negative duration in a running editor."));
		return Result;
	}
	CancelSearch();
	PendingSearch = Search;
	if (Search->Scope == TEXT("Viewport"))
	{
		ActivateLevelTab();
	}
	Search->Advance(*this);
	if (Result->bIsComplete)
	{
		if (PendingSearch == Search)
		{
			PendingSearch.Reset();
		}
	}
	else
	{
		// Continue on subsequent frames without blocking Slate or another MCP round trip.
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, WeakSearch = TWeakPtr<FGuideSearch>(Search)](float)
		{
			const TSharedPtr<FGuideSearch> Current = WeakSearch.Pin();
			if (!Current || Current != PendingSearch)
			{
				return false;
			}
			Current->Advance(*this);
			if (Current->Result->bIsComplete && PendingSearch == Current)
			{
				PendingSearch.Reset();
			}
			return !Current->Result->bIsComplete;
		}));
	}
	return Result;
}
