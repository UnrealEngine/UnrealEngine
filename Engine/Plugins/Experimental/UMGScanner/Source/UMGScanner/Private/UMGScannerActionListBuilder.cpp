// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGScannerActionListBuilder.h"

#include "Blueprint/IUserListEntry.h"
#include "Blueprint/UserWidget.h"
#include "Components/SlateWrapperTypes.h"
#include "Components/Widget.h"
#include "Containers/Set.h"
#include "Misc/PackageName.h"
#include "UMGScannerConnectionReader.h"
#include "UMGScannerExtensions.h"
#include "UMGScannerRegistry.h"
#include "UMGScannerStepReader.h"
#include "UObject/UnrealType.h"
#include "WHRefCache.h"
#include "Widgets/SWidget.h"

namespace UE::UMGScanner
{
namespace
{
	/** True if Ancestor is Widget or contains it. */
	bool IsWithin(const UWidget& Widget, const UWidget& Ancestor)
	{
		for (const UWidget* Current = &Widget; Current; Current = GetParentWidget(*Current))
		{
			if (Current == &Ancestor)
			{
				return true;
			}
		}
		return false;
	}

	/** Adds Trigger unless the list already has the same key and hold time. */
	void AddTriggerUnique(TArray<FUMGScannerActionTrigger>& Triggers, const FUMGScannerActionTrigger& Trigger)
	{
		const bool bExists = Triggers.ContainsByPredicate([&Trigger](const FUMGScannerActionTrigger& Existing)
		{
			return Existing.Key == Trigger.Key && Existing.HoldTime == Trigger.HoldTime;
		});
		if (!bExists)
		{
			Triggers.Add(Trigger);
		}
	}

	/**
	 * Adds the texts under Widget in tree order, outside children excluded from their parent's label.
	 * Hidden texts are kept: many show only in some states, such as a tile's title on hover.
	 */
	void CollectTexts(const UWidget& Widget, const bool bIsStart, TArray<FText>& OutTexts, TSet<const UWidget*>& Visited)
	{
		// Named slot content is reached twice: through the slot in the tree and through GetContentForSlot.
		bool bAlreadyVisited = false;
		Visited.Add(&Widget, &bAlreadyVisited);
		if (bAlreadyVisited)
		{
			return;
		}
		const FWidgetContributor* Contributor = Private::FindWidgetContributor(*Widget.GetClass());
		if (!bIsStart && Contributor && Contributor->bExcludedFromParentLabel)
		{
			return;
		}
		if (Contributor && Contributor->ReadText)
		{
			const FText Text = Contributor->ReadText(Widget);
			if (!Text.IsEmpty())
			{
				OutTexts.Add(Text);
			}
			return;
		}

		TArray<const UWidget*> Children;
		GetChildWidgets(Widget, Children, false);
		for (const UWidget* Child : Children)
		{
			CollectTexts(*Child, false, OutTexts, Visited);
		}
	}

	/** The custom accessible text authored on Widget, empty when there is none or it is bound: GetAccessibleText would run the binding. */
	FText ReadAuthoredAccessibleText(const UWidget& Widget)
	{
		// UWidget keeps its accessibility overrides in a private property.
		static const FObjectProperty* const DataProperty = FindFProperty<FObjectProperty>(UWidget::StaticClass(), TEXT("AccessibleWidgetData"));
		const USlateAccessibleWidgetData* Data =
			DataProperty ? Cast<USlateAccessibleWidgetData>(DataProperty->GetObjectPropertyValue_InContainer(&Widget)) : nullptr;
		return Data && Data->AccessibleBehavior == ESlateAccessibleBehavior::Custom && !Data->AccessibleTextDelegate.IsBound()
			? Data->AccessibleText
			: FText::GetEmpty();
	}

	/**
	 * The text the player sees for Widget, empty if there is none. Only widgets whose contributor shows a text or is labelled by its texts,
	 * and list entries, have one; containers don't. Without any text, the authored accessible text is used.
	 */
	FText ReadLabel(const UWidget& Widget)
	{
		const FWidgetContributor* Contributor = Private::FindWidgetContributor(*Widget.GetClass());
		const bool bHasLabel = (Contributor && (Contributor->ReadText || Contributor->bLabelledByTexts)) || Widget.Implements<UUserListEntry>();
		if (!bHasLabel)
		{
			return FText::GetEmpty();
		}
		TArray<FText> Texts;
		TSet<const UWidget*> Visited;
		CollectTexts(Widget, true, Texts, Visited);
		// An icon-only button has no text, but may have an authored accessible text.
		return Texts.IsEmpty() ? ReadAuthoredAccessibleText(Widget) : FText::Join(INVTEXT(", "), Texts);
	}

	class FBuilder
	{
	public:
		FBuilder(const UWidget& InRoot, const int32 InMaxDepth, const bool bInIncludeNestedUserWidgets)
			: Root(InRoot)
			, MaxDepth(InMaxDepth)
			, bIncludeNestedUserWidgets(bInIncludeNestedUserWidgets)
			, Context(InRoot)
		{
		}

		FUMGScannerActionList Build()
		{
			ScanAndMerge();
			return Finalize();
		}

		/** The root's own action named ActionName, after the same steps as Build. */
		TOptional<FWidgetAction> FindRootAction(const FName ActionName)
		{
			ScanAndMerge();
			const FCandidate* Found = Candidates.FindByPredicate([ActionName](const FCandidate& Candidate)
			{
				return !Candidate.bRemoved && Candidate.Node == 0 && Candidate.Action.Name.Name == ActionName;
			});
			return Found ? TOptional<FWidgetAction>(Found->Described) : TOptional<FWidgetAction>();
		}

	private:
		void ScanAndMerge()
		{
			Visit(Root, INDEX_NONE, 0);
			ResolveTriggers();
			FoldSameAs();
			ReadOutcomesAndMergeHandlers();
		}

		/** A widget in the walk. Pre-order, with the parent always earlier. */
		struct FNode
		{
			const UWidget* Widget = nullptr;
			int32 Parent = INDEX_NONE;
			TOptional<FName> Name;
			TOptional<FText> Label;
			TOptional<int32> ItemCount;
			TOptional<bool> bSupportsKeyboardFocus;

			/** Whether the node is worth listing to place its descendants: it has a label, an authored name or an item count. */
			bool IsIdentifiable() const
			{
				return Label.IsSet() || Name.IsSet() || ItemCount.IsSet();
			}
		};

		/** An action before merging. */
		struct FCandidate
		{
			/** What the contributor said. Its name, argument, label and key triggers have moved into Action. */
			FWidgetAction Described;
			FUMGScannerAction Action;
			int32 Node = INDEX_NONE;
			const UWidget* Widget = nullptr;

			/** Widgets whose press also runs the action. */
			TArray<int32> DisplayNodes;

			/**
			 * The display nodes whose press was an action of their own before it merged into this one (a button whose click runs its binding),
			 * with that action's availability. Such a press doesn't go through this action's route, as clicking the button works without it.
			 */
			TMap<int32, bool> OwnPressAvailability;
			bool bRemoved = false;

			bool IsKeyed() const
			{
				return Described.Key != nullptr;
			}
		};

		/** A widget whose press runs a keyed action. */
		struct FTriggerFor
		{
			int32 Node = INDEX_NONE;
			FActionKey Key = nullptr;
			bool bIgnoreInsideOwner = false;
		};

		int32 AddNode(const UWidget& Widget, const int32 Parent)
		{
			FNode& Node = Nodes.AddDefaulted_GetRef();
			Node.Widget = &Widget;
			Node.Parent = Parent;
			if (IsAuthoredName(Widget))
			{
				Node.Name = Widget.GetFName();
			}
			const FText Label = ReadLabel(Widget);
			if (!Label.IsEmpty())
			{
				Node.Label = Label;
			}
			NodeOfWidget.Add(&Widget, Nodes.Num() - 1);
			return Nodes.Num() - 1;
		}

		void Visit(const UWidget& Widget, const int32 ParentNode, const int32 Depth)
		{
			if (NodeOfWidget.Contains(&Widget))
			{
				return;
			}

			const int32 Node = AddNode(Widget, ParentNode);
			ScanWidget(Node, Widget);
			if (MaxDepth >= 0 && Depth >= MaxDepth)
			{
				return;
			}

			TArray<const UWidget*> Children;
			GetChildWidgets(Widget, Children, true);
			for (const UWidget* Child : Children)
			{
				Visit(*Child, Node, Depth + 1);
			}
		}

		/** Asks the widget's contributor, then every extension, what the widget offers. */
		void ScanWidget(const int32 Node, const UWidget& Widget)
		{
			FWidgetScan Scan(Widget, Context);
			if (const FWidgetContributor* Contributor = Private::FindWidgetContributor(*Widget.GetClass()); Contributor && Contributor->Scan)
			{
				Contributor->Scan(Scan);
			}
			Private::ForEachScanExtension([&Scan](const FScanExtension& Extension)
			{
				if (Extension.Scan)
				{
					Extension.Scan(Scan);
				}
			});

			Nodes[Node].ItemCount = Scan.ItemCount;
			Nodes[Node].bSupportsKeyboardFocus = Scan.bSupportsKeyboardFocus;
			for (FWidgetAction& Described : Scan.Actions)
			{
				FCandidate& Candidate = Candidates.AddDefaulted_GetRef();
				Candidate.Node = Node;
				Candidate.Widget = &Widget;
				Candidate.Action.Name.Name = Described.Name;
				Candidate.Action.Name.Argument = MoveTemp(Described.Argument);
				Candidate.Action.Label = MoveTemp(Described.Label);
				Candidate.Action.Triggers = MoveTemp(Described.Triggers);
				Candidate.Action.Availability = Scan.GetAvailability();
				if (Described.bAvailable)
				{
					Candidate.Action.Availability.bAvailable = *Described.bAvailable;
				}
				Candidate.Described = MoveTemp(Described);
			}
			for (const FWidgetScan::FTriggerFor& Trigger : Scan.TriggersFor)
			{
				TriggersFor.Add({ Node, Trigger.Key, Trigger.bIgnoreInsideOwner });
			}
		}

		/** Folds each widget that triggers a keyed action into that action, as one more trigger. */
		void ResolveTriggers()
		{
			TMultiMap<FActionKey, int32> ByKey;
			for (int32 Index = 0; Index < Candidates.Num(); ++Index)
			{
				const FCandidate& Candidate = Candidates[Index];
				if (Candidate.IsKeyed())
				{
					ByKey.Add(Candidate.Described.Key, Index);
					if (Candidate.Described.Alias)
					{
						ByKey.Add(Candidate.Described.Alias, Index);
					}
				}
			}

			for (const FTriggerFor& Trigger : TriggersFor)
			{
				const UWidget& TriggerWidget = *Nodes[Trigger.Node].Widget;
				TArray<int32, TInlineAllocator<4>> Matches;
				ByKey.MultiFind(Trigger.Key, Matches);
				for (const int32 Match : Matches)
				{
					FCandidate& Candidate = Candidates[Match];
					if (!Trigger.bIgnoreInsideOwner || !IsWithin(TriggerWidget, *Candidate.Widget))
					{
						Candidate.DisplayNodes.AddUnique(Trigger.Node);
					}
				}
			}
		}

		/** An action that is a keyed action already in the list becomes one more press of that action. */
		void FoldSameAs()
		{
			for (FCandidate& Other : Candidates)
			{
				if (Other.bRemoved || !Other.Described.SameAs)
				{
					continue;
				}
				for (FCandidate& Keeper : Candidates)
				{
					if (&Keeper != &Other && !Keeper.bRemoved && Keeper.Described.Key == Other.Described.SameAs)
					{
						Merge(Keeper, Other);
						break;
					}
				}
			}
		}

		/** Merges Other into Keeper. Other's widget, or its keys when it is keyed, become triggers of Keeper. */
		void Merge(FCandidate& Keeper, FCandidate& Other)
		{
			for (const int32 DisplayNode : Other.DisplayNodes)
			{
				Keeper.DisplayNodes.AddUnique(DisplayNode);
			}
			Keeper.OwnPressAvailability.Append(Other.OwnPressAvailability);
			if (Other.IsKeyed())
			{
				for (const FUMGScannerActionTrigger& Trigger : Other.Action.Triggers)
				{
					AddTriggerUnique(Keeper.Action.Triggers, Trigger);
				}
			}
			else
			{
				Keeper.DisplayNodes.AddUnique(Other.Node);
				Keeper.OwnPressAvailability.Add(Other.Node, Other.Action.Availability.bAvailable);
			}
			if (!Keeper.Action.Label && Other.Action.Label)
			{
				Keeper.Action.Label = Other.Action.Label;
			}
			// A binding that only presses its widget (a button's triggering input) says less than the delegate the press fires,
			// whose listener is the real handler.
			if (Keeper.Described.FiredDelegate.IsNone() && !Other.Described.FiredDelegate.IsNone() && Other.Widget == Keeper.Widget)
			{
				Keeper.Described.FiredDelegate = Other.Described.FiredDelegate;
				Keeper.Described.bHasNativeListeners |= Other.Described.bHasNativeListeners;
				// Without a listener, the press's own fallback (a Blueprint override it calls) is the handler, not the binding's.
				if (Other.Described.HandlerObject)
				{
					Keeper.Described.HandlerObject = Other.Described.HandlerObject;
					Keeper.Described.HandlerFunction = Other.Described.HandlerFunction;
				}
			}
			Other.bRemoved = true;
		}

		/**
		 * The handler is the first listener of the delegate the action fires, else the one its contributor named.
		 * A keyed action and another action on the same widget that run the same named function are one action.
		 */
		void ReadOutcomesAndMergeHandlers()
		{
			for (FCandidate& Candidate : Candidates)
			{
				if (Candidate.bRemoved)
				{
					continue;
				}
				// The widget's other delegates (a friend row's OnRemoveFriend) are not what this action runs.
				TArray<FUMGScannerHandlerInfo> Listeners = ReadDelegateListeners(*Candidate.Widget, Candidate.Described.FiredDelegate);
				FUMGScannerExpectedOutcome& Outcome = Candidate.Action.ExpectedOutcome;
				if (!Listeners.IsEmpty())
				{
					Outcome.Handler = MoveTemp(Listeners[0]);
				}
				else if (const UObject* HandlerObject = Candidate.Described.HandlerObject)
				{
					Outcome.Handler = MakeHandlerInfo(*HandlerObject, Candidate.Described.HandlerFunction);
				}
				Outcome.bHasNativeListeners = Candidate.Described.bHasNativeListeners;
			}

			auto GetHandler = [](const FCandidate& Candidate) -> const FUMGScannerHandlerInfo*
			{
				const TOptional<FUMGScannerHandlerInfo>& Handler = Candidate.Action.ExpectedOutcome.Handler;
				return Handler && Handler->FunctionName ? &Handler.GetValue() : nullptr;
			};
			TMap<const UWidget*, TArray<int32>> ByWidget;
			for (int32 Index = 0; Index < Candidates.Num(); ++Index)
			{
				if (!Candidates[Index].bRemoved)
				{
					ByWidget.FindOrAdd(Candidates[Index].Widget).Add(Index);
				}
			}
			for (const TPair<const UWidget*, TArray<int32>>& Group : ByWidget)
			{
				for (int32 First = 0; First < Group.Value.Num(); ++First)
				{
					for (int32 Second = First + 1; Second < Group.Value.Num(); ++Second)
					{
						FCandidate& A = Candidates[Group.Value[First]];
						FCandidate& B = Candidates[Group.Value[Second]];
						// Two widget functions firing one delegate (a rotator's left and right) are still two actions.
						if (A.bRemoved || B.bRemoved || (!A.IsKeyed() && !B.IsKeyed()))
						{
							continue;
						}
						const FUMGScannerHandlerInfo* HandlerA = GetHandler(A);
						const FUMGScannerHandlerInfo* HandlerB = GetHandler(B);
						if (HandlerA && HandlerB
							&& HandlerA->ObjectClass == HandlerB->ObjectClass
							&& HandlerA->ObjectName == HandlerB->ObjectName
							&& *HandlerA->FunctionName == *HandlerB->FunctionName)
						{
							// A keyed action's name wins over a widget function's.
							if (B.IsKeyed() && !A.IsKeyed())
							{
								Merge(B, A);
							}
							else
							{
								Merge(A, B);
							}
							// The outcomes were read above, before Merge could take the other's fired delegate.
							FCandidate& Keeper = A.bRemoved ? B : A;
							Keeper.Action.ExpectedOutcome.bHasNativeListeners = Keeper.Described.bHasNativeListeners;
						}
					}
				}
			}
		}

		/**
		 * The user widget directly under Root whose tree holds Node: the boundary Node's actions are counted on, not listed.
		 * INDEX_NONE if there is none.
		 * A widget belongs to the user widget whose widget tree contains it, wherever it is placed.
		 * Without an ownership chain up to Root, the nearest user widget to Root on the visual parent chain is the boundary.
		 */
		int32 FindBoundaryNode(const int32 Node) const
		{
			if (bIncludeNestedUserWidgets)
			{
				return INDEX_NONE;
			}
			const UWidget* Widget = Nodes[Node].Widget;
			if (Widget != &Root)
			{
				const UWidget* Up = Widget;
				const UUserWidget* Owner = Up->GetTypedOuter<UUserWidget>();
				while (Owner && Owner != &Root)
				{
					Up = Owner;
					Owner = Up->GetTypedOuter<UUserWidget>();
				}
				if (Owner == &Root)
				{
					if (Up == Widget)
					{
						return INDEX_NONE;
					}
					if (const int32* BoundaryNode = NodeOfWidget.Find(Up))
					{
						return *BoundaryNode;
					}
				}
			}

			int32 Boundary = INDEX_NONE;
			for (int32 Current = Nodes[Node].Parent; Current > 0; Current = Nodes[Current].Parent)
			{
				if (Nodes[Current].Widget->IsA<UUserWidget>())
				{
					Boundary = Current;
				}
			}
			return Boundary;
		}

		FUMGScannerActionList Finalize()
		{
			// Actions inside a nested user widget are counted on it, and GetActions on it lists them.
			TArray<int32> NestedActionCounts;
			NestedActionCounts.SetNumZeroed(Nodes.Num());
			Candidates.RemoveAll([this, &NestedActionCounts](const FCandidate& Candidate)
			{
				const int32 Boundary = Candidate.bRemoved ? INDEX_NONE : FindBoundaryNode(Candidate.Node);
				if (Boundary != INDEX_NONE)
				{
					++NestedActionCounts[Boundary];
				}
				return Candidate.bRemoved || Boundary != INDEX_NONE;
			});

			// An owner is listed with every ancestor that has a label, an authored name or an item count, which place it in the tree.
			TArray<bool> IsOwner;
			IsOwner.SetNumZeroed(Nodes.Num());
			auto MarkOwnerNode = [this, &IsOwner](const int32 Owner)
			{
				IsOwner[Owner] = true;
				for (int32 Ancestor = Nodes[Owner].Parent; Ancestor != INDEX_NONE; Ancestor = Nodes[Ancestor].Parent)
				{
					IsOwner[Ancestor] |= Nodes[Ancestor].IsIdentifiable();
				}
			};
			MarkOwnerNode(0);
			for (const FCandidate& Candidate : Candidates)
			{
				MarkOwnerNode(Candidate.Node);
				for (const int32 DisplayNode : Candidate.DisplayNodes)
				{
					MarkOwnerNode(DisplayNode);
				}
			}
			for (int32 Node = 0; Node < Nodes.Num(); ++Node)
			{
				if (NestedActionCounts[Node] > 0)
				{
					MarkOwnerNode(Node);
				}
				else if (Nodes[Node].ItemCount && FindBoundaryNode(Node) == INDEX_NONE)
				{
					MarkOwnerNode(Node);
				}
			}

			FUMGScannerActionList List;
			TArray<int32> OwnerIndexOfNode;
			OwnerIndexOfNode.Init(INDEX_NONE, Nodes.Num());
			for (int32 Node = 0; Node < Nodes.Num(); ++Node)
			{
				if (!IsOwner[Node])
				{
					continue;
				}
				int32 ParentNode = Nodes[Node].Parent;
				while (ParentNode != INDEX_NONE && !IsOwner[ParentNode])
				{
					ParentNode = Nodes[ParentNode].Parent;
				}

				const FNode& Source = Nodes[Node];
				FUMGScannerWidgetInfo& Owner = List.Widgets.AddDefaulted_GetRef();
				Owner.ParentIndex = ParentNode == INDEX_NONE ? INDEX_NONE : OwnerIndexOfNode[ParentNode];
				Owner.Depth = Owner.ParentIndex == INDEX_NONE ? 0 : List.Widgets[Owner.ParentIndex].Depth + 1;
				Owner.Class = FPackageName::GetShortName(Source.Widget->GetClass()->GetPathName());
				Owner.Name = Source.Name;
				Owner.Label = Source.Label;
				Owner.ItemCount = Source.ItemCount;
				Owner.NestedActionCount = NestedActionCounts[Node];
				Owner.Connections = ReadWidgetConnections(*Source.Widget, Context);
				const TSharedPtr<SWidget> SlateWidget = Source.Widget->GetCachedWidget();
				if (SlateWidget.IsValid())
				{
					Owner.bSupportsKeyboardFocus = Source.bSupportsKeyboardFocus.Get(SlateWidget->SupportsKeyboardFocus());
					// The ref goes to the outermost Slate widget, a UI component's wrapper when there is one: UMG gives that one the
					// reflection metadata that GetActions resolves a ref through.
					const TSharedRef<SWidget> RefWidget = Source.Widget->GetCachedWrappedWidget().ToSharedRef();
					Owner.Ref = UE::WidgetHelper::FWidgetRefCache::Get().GetOrAssignRef(RefWidget, "u").ToString();
				}
				OwnerIndexOfNode[Node] = List.Widgets.Num() - 1;
			}

			for (FCandidate& Candidate : Candidates)
			{
				FUMGScannerAction& Action = Candidate.Action;
				Action.OwnerIndex = OwnerIndexOfNode[Candidate.Node];
				bool bAnyOwnPressAvailable = false;
				for (const int32 DisplayNode : Candidate.DisplayNodes)
				{
					FUMGScannerActionTrigger& Trigger = Action.Triggers.AddDefaulted_GetRef();
					Trigger.DisplayWidgetOwnerIndex = OwnerIndexOfNode[DisplayNode];
					if (const bool* bOwnAvailable = Candidate.OwnPressAvailability.Find(DisplayNode))
					{
						Trigger.bAvailable = *bOwnAvailable;
						bAnyOwnPressAvailable |= *bOwnAvailable;
					}
					else
					{
						Trigger.bAvailable = Action.Availability.bAvailable && Context.ReadAvailability(*Nodes[DisplayNode].Widget).bAvailable;
					}
				}
				Action.Availability.bAvailable |= bAnyOwnPressAvailable;
				List.Actions.Add(MoveTemp(Action));
			}
			return List;
		}

		const UWidget& Root;
		const int32 MaxDepth;
		const bool bIncludeNestedUserWidgets;
		FScanContext Context;
		TMap<const UWidget*, int32> NodeOfWidget;
		TArray<FNode> Nodes;
		TArray<FCandidate> Candidates;
		TArray<FTriggerFor> TriggersFor;
	};
}

FUMGScannerActionList BuildActionList(const UWidget& Widget, const int32 MaxDepth, const bool bIncludeNestedUserWidgets)
{
	return FBuilder(Widget, MaxDepth, bIncludeNestedUserWidgets).Build();
}

TOptional<FWidgetAction> FindListedAction(const UWidget& Widget, const FName ActionName)
{
	return FBuilder(Widget, 0, true).FindRootAction(ActionName);
}
}
