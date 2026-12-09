// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ActiveGraphResolver.h"

#include "BlueprintEditorModule.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraphSchema_K2.h"
#include "Framework/Application/SlateApplication.h"
#include "GraphEditor.h"
#include "Layout/Children.h"
#include "Modules/ModuleManager.h"
#include "SGraphPanel.h"
#include "Widgets/SWindow.h"

namespace
{
	/** The formatter speaks the K2 schema only. Other Blueprint-derived graphs, such as Control Rig, keep their own keys. */
	bool IsK2Graph(const UEdGraph* Graph)
	{
		return Graph && Graph->GetSchema() && Graph->GetSchema()->IsA<UEdGraphSchema_K2>();
	}

	/** Diff and preview hosts show live graphs in read-only widgets; those views are never formatted. */
	bool IsEditableView(const TSharedPtr<SGraphEditor>& Widget)
	{
		return Widget.IsValid() && Widget->GetGraphPanel() && Widget->GetGraphPanel()->IsGraphEditable();
	}

	/** The graph editor widget the keyboard focus sits in, if any. Tells two tabs of one graph apart. */
	TSharedPtr<SGraphEditor> FindFocusedGraphEditor()
	{
		TSharedPtr<SWidget> Widget = FSlateApplication::Get().GetKeyboardFocusedWidget();
		// FBlueprintEditor::CreateGraphEditorWidget builds the graph view with SNew(SGraphEditor): the public wrapper widget,
		// whose type string SNew sets to "SGraphEditor". The SGraphEditorImpl the module makes is that wrapper's child, so
		// the walk up from the focused widget reaches the wrapper and matches it.
		while (Widget.IsValid() && Widget->GetTypeAsString() != TEXT("SGraphEditor"))
		{
			Widget = Widget->GetParentWidget();
		}
		return StaticCastSharedPtr<SGraphEditor>(Widget);
	}

	/** Every graph editor drawn in the window right now. Background tab content is detached, so it is not in the tree. */
	void CollectVisibleGraphEditors(const TSharedRef<SWidget>& Widget, TArray<TSharedPtr<SGraphEditor>>& Out)
	{
		if (!Widget->GetVisibility().IsVisible())
		{
			return;
		}
		if (Widget->GetTypeAsString() == TEXT("SGraphEditor"))
		{
			Out.Add(StaticCastSharedRef<SGraphEditor>(Widget));
			return;
		}
		FChildren* Children = Widget->GetChildren();
		for (int32 i = 0; Children && i < Children->Num(); ++i)
		{
			CollectVisibleGraphEditors(Children->GetChildAt(i), Out);
		}
	}

	/** Editors created through the Kismet module know their focused graph; Widget Blueprint editors are not listed there. */
	TSharedPtr<IBlueprintEditor> FindKismetEditorFor(const UEdGraph* Graph)
	{
		if (FBlueprintEditorModule* Kismet = FModuleManager::GetModulePtr<FBlueprintEditorModule>("Kismet"))
		{
			for (const TSharedRef<IBlueprintEditor>& Editor : Kismet->GetBlueprintEditors())
			{
				if (Editor->GetFocusedGraph() == Graph)
				{
					return Editor;
				}
			}
		}
		return nullptr;
	}

	void FillContext(FActiveGraphContext& Result, const TSharedPtr<SGraphEditor>& Widget)
	{
		Result.Graph = Widget->GetCurrentGraph();
		Result.Editor = FindKismetEditorFor(Result.Graph);
		Result.GraphEditor = Widget;
		Result.Panel = Widget->GetGraphPanel();
		for (UObject* Selected : Widget->GetSelectedNodes())
		{
			if (UEdGraphNode* Node = Cast<UEdGraphNode>(Selected))
			{
				if (Node->GetGraph() == Result.Graph)
				{
					Result.Selection.Add(Node);
				}
			}
		}
	}
}

FActiveGraphContext FActiveGraphResolver::Resolve()
{
	FActiveGraphContext Result;
	if (!FSlateApplication::IsInitialized())
	{
		Result.FailureReason = TEXT("the editor UI is not running");
		return Result;
	}
	FSlateApplication& Slate = FSlateApplication::Get();

	// The widget under the keyboard is the surest answer, and the only one that picks the right tab when the
	// same graph is open in several.
	const TSharedPtr<SGraphEditor> FocusedWidget = FindFocusedGraphEditor();
	if (FocusedWidget.IsValid() && !IsK2Graph(FocusedWidget->GetCurrentGraph()))
	{
		Result.FailureReason = TEXT("the focused graph is not a Blueprint graph; its editor keeps its own keys");
		return Result;
	}
	if (FocusedWidget.IsValid() && !IsEditableView(FocusedWidget))
	{
		Result.FailureReason = TEXT("the focused graph view is read-only");
		return Result;
	}
	if (FocusedWidget.IsValid())
	{
		FillContext(Result, FocusedWidget);
		return Result;
	}

	// Without focus in a graph, the only safe guess is the one editable Blueprint graph drawn in the focused
	// window: a press in one editor must never format a graph in another, and two visible graphs are the user's call.
	const TSharedPtr<SWidget> Focused = Slate.GetKeyboardFocusedWidget();
	const TSharedPtr<SWindow> FocusWindow = Focused.IsValid() ? Slate.FindWidgetWindow(Focused.ToSharedRef()) : Slate.GetActiveTopLevelWindow();
	if (!FocusWindow.IsValid())
	{
		Result.FailureReason = TEXT("no editor window has focus; click inside the graph first");
		return Result;
	}
	TArray<TSharedPtr<SGraphEditor>> Visible;
	CollectVisibleGraphEditors(FocusWindow.ToSharedRef(), Visible);
	TArray<TSharedPtr<SGraphEditor>> Usable;
	for (const TSharedPtr<SGraphEditor>& Widget : Visible)
	{
		if (IsK2Graph(Widget->GetCurrentGraph()) && IsEditableView(Widget))
		{
			Usable.Add(Widget);
		}
	}
	if (Usable.Num() == 1)
	{
		FillContext(Result, Usable[0]);
		return Result;
	}
	Result.FailureReason = Usable.IsEmpty()
		? FString(TEXT("no editable Blueprint graph is visible in the focused window; click inside the graph first"))
		: FString::Printf(TEXT("%d Blueprint graphs are visible in this window and none has keyboard focus; click inside the one to format"), Usable.Num());
	return Result;
}
