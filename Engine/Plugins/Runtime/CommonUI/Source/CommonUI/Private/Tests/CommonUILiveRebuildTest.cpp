// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Blueprint/WidgetTree.h"
#include "CommonActivatableWidget.h"
#include "CommonButtonTypes.h"
#include "CommonInputSettings.h"
#include "CommonRotator.h"
#include "CommonTabListWidgetBase.h"
#include "CommonUITypes.h"
#include "CommonUserWidget.h"
#include "Components/Overlay.h"
#include "Components/TextBlock.h"
#include "Containers/Ticker.h"
#include "Engine/DataTable.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EnhancedInputSubsystems.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Groups/CommonButtonGroupBase.h"
#include "ICommonInputModule.h"
#include "Input/CommonBoundActionButton.h"
#include "Input/CommonUIActionRouterBase.h"
#include "Input/CommonUIInputTypes.h"
#include "Input/UIActionBinding.h"
#include "Misc/DefinePrivateMemberPtr.h"
#include "Misc/ScopedCVar.h"
#include "Serialization/ArchiveReplaceObjectRef.h"
#include "Slate/SObjectWidget.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "Widgets/CommonActivatableWidgetContainer.h"

UE_DEFINE_PRIVATE_MEMBER_PTR(bool, GLiveRebuildTestIsRebuildingList, UCommonTabListWidgetBase, bIsRebuildingList);

namespace UE::CommonUI::Test::LiveRebuild
{
	/** Counts the activation events that reach the watched widget's listeners, and the stack's displayed widget changes. */
	struct FEventCounter
	{
		void Watch(UCommonActivatableWidget& Widget)
		{
			Widget.OnActivated().AddLambda([this]() { ++Activations; });
			Widget.OnDeactivated().AddLambda([this]() { ++Deactivations; });
		}

		int32 Activations = 0;
		int32 Deactivations = 0;
		int32 DisplayedWidgetChanges = 0;
	};

	/** Rebuilds Widget in place from a tree with one text block, as a structural edit does. */
	void RebuildStructurally(UUserWidget& Widget)
	{
		UWidgetTree* NewTree = NewObject<UWidgetTree>(GetTransientPackage());
		NewTree->RootWidget = NewTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("Added"));
		Widget.ReinitializeFromWidgetTree(NewTree, TMap<FName, UWidget*>());
	}

	/**
	 * Replaces Widget with a new object of its class the way a blueprint compile reinstances it, then rebuilds the new object in its host.
	 * EditReplacement changes the new object before its rebuild, as a compile that changed the class's defaults does.
	 */
	template<typename WidgetType>
	WidgetType* Reinstance(WidgetType& Widget, UObject& Referencer, UObject* OtherReferencer = nullptr,
		TFunction<void(WidgetType&)> EditReplacement = nullptr)
	{
		WidgetType* NewWidget = NewObject<WidgetType>(Widget.GetOuter(), Widget.GetClass());
		UEngine::CopyPropertiesForUnrelatedObjects(&Widget, NewWidget);
		Widget.MarkAsGarbage();
		// Like the reinstancer's reference replacement, this also replaces weak references
		const TMap<UObject*, UObject*> Replacements{ { &Widget, NewWidget } };
		FArchiveReplaceObjectRef<UObject>(&Referencer, Replacements);
		if (OtherReferencer)
		{
			FArchiveReplaceObjectRef<UObject>(OtherReferencer, Replacements);
		}
		if (EditReplacement)
		{
			EditReplacement(*NewWidget);
		}
		NewWidget->ReinitializeFromReplacedWidget(Widget);
		return NewWidget;
	}

	/** Replaces Widget as a compile does while its tree holds widgets: its inners are garbage and its tree is the new object's copy. */
	template<typename WidgetType>
	WidgetType* ReinstanceWithTree(WidgetType& Widget, UObject& Referencer, TArray<TWeakObjectPtr<UWidgetTree>>& OutDetachedTrees)
	{
		WidgetType* NewWidget = NewObject<WidgetType>(Widget.GetOuter(), Widget.GetClass());
		UEngine::CopyPropertiesForUnrelatedObjects(&Widget, NewWidget);
		ForEachObjectWithOuter(&Widget, [](UObject* Inner) { Inner->MarkAsGarbage(); });
		Widget.MarkAsGarbage();
		OutDetachedTrees.Add(Widget.WidgetTree);
		Widget.WidgetTree = NewObject<UWidgetTree>(NewWidget);
		const TMap<UObject*, UObject*> Replacements{ { &Widget, NewWidget } };
		FArchiveReplaceObjectRef<UObject>(&Referencer, Replacements);
		NewWidget->ReinitializeFromReplacedWidget(Widget);
		return NewWidget;
	}

	/** Replaces Widget as a blueprint compile does: its inners are garbage, its tree is a copy, and the new object gets BuildTree's class tree. */
	template<typename WidgetType>
	WidgetType* ReinstanceAsCompile(WidgetType& Widget, UObject& Referencer, TArray<TWeakObjectPtr<UWidgetTree>>& OutDetachedTrees,
		TFunctionRef<void(UWidgetTree&)> BuildTree)
	{
		WidgetType* NewWidget = NewObject<WidgetType>(Widget.GetOuter(), Widget.GetClass());
		UEngine::CopyPropertiesForUnrelatedObjects(&Widget, NewWidget);
		UWidgetTree* TreeCopy = DuplicateObject(Widget.WidgetTree.Get(), NewWidget);
		ForEachObjectWithOuter(&Widget, [](UObject* Inner) { Inner->MarkAsGarbage(); });
		Widget.MarkAsGarbage();
		OutDetachedTrees.Add(Widget.WidgetTree);
		Widget.WidgetTree = TreeCopy;
		NewWidget->WidgetTree = NewObject<UWidgetTree>(NewWidget, NAME_None, RF_Transient);
		BuildTree(*NewWidget->WidgetTree);
		NewWidget->Initialize();
		const TMap<UObject*, UObject*> Replacements{ { &Widget, NewWidget } };
		FArchiveReplaceObjectRef<UObject>(&Referencer, Replacements);
		NewWidget->ReinitializeFromReplacedWidget(Widget);
		return NewWidget;
	}

	/** Makes the root of Tree one activatable widget named Nested, whose Slate only the user widget's host holds. */
	void BuildNestedRootTree(UWidgetTree& Tree)
	{
		Tree.RootWidget = Tree.ConstructWidget<UCommonActivatableWidget>(UCommonActivatableWidget::StaticClass(), TEXT("Nested"));
	}

	/** Makes the root of Tree a plain user widget named Inner, whose own tree has one activatable widget named Nested as its root. */
	void BuildNestedInUserWidgetTree(UWidgetTree& Tree)
	{
		UCommonUserWidget* Inner = Tree.ConstructWidget<UCommonUserWidget>(UCommonUserWidget::StaticClass(), TEXT("Inner"));
		BuildNestedRootTree(*Inner->WidgetTree);
		Tree.RootWidget = Inner;
	}

	/** The activatable widget that BuildNestedInUserWidgetTree put in the plain user widget of Widget's tree. */
	UCommonActivatableWidget* FindNestedInUserWidget(const UUserWidget& Widget)
	{
		const UUserWidget* Inner = Widget.WidgetTree ? Widget.WidgetTree->FindWidget<UUserWidget>(TEXT("Inner")) : nullptr;
		return Inner && Inner->WidgetTree ? Inner->WidgetTree->FindWidget<UCommonActivatableWidget>(TEXT("Nested")) : nullptr;
	}

	/** An input preprocessor that handles nothing, which the specs link to a widget's node. */
	class FTestInputProcessor : public IInputProcessor
	{
	public:
		virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
	};

	/** Replaces both widgets the way one blueprint compile reinstances them, then rebuilds them in their hosts in the given order. */
	template<typename WidgetType>
	TPair<WidgetType*, WidgetType*> ReinstanceTogether(WidgetType& First, WidgetType& Second, UObject& Referencer, bool bRebuildFirstBeforeSecond)
	{
		WidgetType* NewFirst = NewObject<WidgetType>(First.GetOuter(), First.GetClass());
		WidgetType* NewSecond = NewObject<WidgetType>(Second.GetOuter(), Second.GetClass());
		UEngine::CopyPropertiesForUnrelatedObjects(&First, NewFirst);
		UEngine::CopyPropertiesForUnrelatedObjects(&Second, NewSecond);
		First.MarkAsGarbage();
		Second.MarkAsGarbage();
		// Like the reinstancer, this replaces references everywhere except in the replaced objects
		const TMap<UObject*, UObject*> Replacements{ { &First, NewFirst }, { &Second, NewSecond } };
		for (UObject* Object : TArray<UObject*>{ &Referencer, NewFirst, NewSecond })
		{
			FArchiveReplaceObjectRef<UObject>(Object, Replacements);
		}
		if (bRebuildFirstBeforeSecond)
		{
			NewFirst->ReinitializeFromReplacedWidget(First);
			NewSecond->ReinitializeFromReplacedWidget(Second);
		}
		else
		{
			NewSecond->ReinitializeFromReplacedWidget(Second);
			NewFirst->ReinitializeFromReplacedWidget(First);
		}
		return TPair<WidgetType*, WidgetType*>(NewFirst, NewSecond);
	}

	/** Clicks the button's internal root button through Slate; false when the button has none. */
	bool ClickRootButton(const UCommonButtonBase& Button)
	{
		const UCommonButtonInternalBase* RootButton = Cast<UCommonButtonInternalBase>(Button.WidgetTree->RootWidget);
		const TSharedPtr<SCommonButton> SlateButton = RootButton ? RootButton->GetCommonButton() : nullptr;
		if (SlateButton)
		{
			SlateButton->SimulateClick();
		}
		return SlateButton.IsValid();
	}

	/** Visibilities the pushed widget takes from the bound widget's activation. */
	constexpr ESlateVisibility BoundActiveVisibility = ESlateVisibility::HitTestInvisible;
	constexpr ESlateVisibility BoundInactiveVisibility = ESlateVisibility::Collapsed;

	/** The listener that activation binds on the input subsystem's ControlMappingsRebuiltDelegate. */
	const FName MappingsListenerName(TEXT("HandleEnhancedInputMappingsRebuilt"));

	/** The router's check of the project's game viewport client class, which the specs turn off while they add a local player. */
	const TCHAR* const ViewportClientCheckName = TEXT("CommonUI.Debug.CheckGameViewportClientValid");

	TSharedPtr<SObjectWidget> GetHost(const UUserWidget& Widget)
	{
		const TSharedPtr<SWidget> CachedWidget = Widget.GetCachedWidget();
		return CachedWidget && CachedWidget->GetType() == SObjectWidget::StaticWidgetClass().GetWidgetType()
			? StaticCastSharedPtr<SObjectWidget>(CachedWidget)
			: TSharedPtr<SObjectWidget>();
	}
}

BEGIN_DEFINE_SPEC(FCommonActivatableWidgetLiveRebuildSpec, "CommonUI.ActivatableWidget.LiveRebuild",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UWorld* World = nullptr;
	UCommonActivatableWidgetStack* Stack = nullptr;
	TSharedPtr<SWidget> HostSlate;
	UCommonActivatableWidget* Pushed = nullptr;
	UE::CommonUI::Test::LiveRebuild::FEventCounter Events;

	/** Trees the compile helpers took from replaced widgets; their panels keep the replaced widgets' Slate until AfterEach releases it. */
	TArray<TWeakObjectPtr<UWidgetTree>> DetachedTrees;

	bool bWasGarbageEliminationEnabled = false;

	UCommonActivatableWidget* Push()
	{
		return Stack->AddWidget<UCommonActivatableWidget>(UCommonActivatableWidget::StaticClass());
	}

	/** Pushes a second widget and pops it, then returns the stack's active widget. */
	UCommonActivatableWidget* PushAndPopAnother()
	{
		UCommonActivatableWidget* Other = Push();
		TestTrue(TEXT("the second widget is active while it is on top"), Other && Other->IsActivated() && Stack->GetActiveWidget() == Other);
		if (Other)
		{
			Other->DeactivateWidget();
		}
		return Stack->GetActiveWidget();
	}

	UCommonActivatableWidget* Bound = nullptr;
	TSharedPtr<SWidget> BoundSlate;
	UCommonRotator* Button = nullptr;
	TSharedPtr<SWidget> ButtonSlate;

	UCommonBoundActionButton* ActionButton = nullptr;
	TSharedPtr<SWidget> ActionButtonSlate;
	FUIActionBindingHandle ActionHandle;
	ULocalPlayer* ActionLocalPlayer = nullptr;

	/** Held strongly: the specs collect garbage while the router, a subsystem of this player, is in use. */
	TStrongObjectPtr<ULocalPlayer> RouterLocalPlayer;
	UCommonUIActionRouterBase* Router = nullptr;
	UCommonActivatableWidget* NestedChild = nullptr;

	/** The project's input data class and its back action, which the back handler specs replace. */
	TSubclassOf<UCommonUIInputData> SavedInputDataClass;
	FDataTableRowHandle SavedBackAction;
	TStrongObjectPtr<UDataTable> BackActions;
	UGameViewportClient* GameViewport = nullptr;

	/** The input data class property of the common input settings, which is private. */
	FClassProperty* InputDataClassProperty() const
	{
		return FindFProperty<FClassProperty>(UCommonInputSettings::StaticClass(), TEXT("InputDataClass"));
	}

	/** Checks the router's tree: the rebuilt widget's node, with the rebuilt nested widget's node as its only child, which is the leaf. */
	void TestNestedLeaf(const UCommonActivatableWidget& Rebuilt, const UCommonActivatableWidget* RebuiltNested)
	{
		const TArray<TPair<FString, int32>> Nodes = TreeNodes();
		TestTrue(TEXT("the tree holds the rebuilt widget's node and the rebuilt nested widget's node as its child"),
			RebuiltNested && Nodes.Num() == 2 && Nodes[0].Key == Rebuilt.GetName()
			&& Nodes[1].Key == RebuiltNested->GetName() && Nodes[1].Value == 0);
		TestTrue(TEXT("the rebuilt nested widget is the router's leaf"), RebuiltNested && Router->GetLeafmostActivatableWidget() == RebuiltNested);
	}

	/** The router's nodes for Pushed's player, pre-order; empty strings name nodes whose widget is gone. */
	TArray<TPair<FString, int32>> TreeNodes() const
	{
		TArray<TPair<FString, int32>> Nodes;
		for (const UCommonUIActionRouterBase::FDebugTreeNodeInfo& Node : Router->GetActivatableTreeDebugInfo().Nodes)
		{
			Nodes.Emplace(Node.bIsInvalid ? FString() : Node.WidgetName, Node.Parent);
		}
		return Nodes;
	}

	UCommonButtonGroupBase* Group = nullptr;
	TArray<UCommonRotator*> GroupButtons;
	TArray<TSharedPtr<SWidget>> GroupButtonSlates;

	UCommonTabListWidgetBase* TabList = nullptr;
	TSharedPtr<SWidget> TabListSlate;

	/** Native classes that only blueprint subclasses make concrete, with the flags to restore after the spec. */
	TArray<TPair<UClass*, EClassFlags>> ConcreteClasses;

	void MakeConcrete(UClass& Class)
	{
		ConcreteClasses.Emplace(&Class, Class.ClassFlags);
		Class.ClassFlags &= ~CLASS_Abstract;
	}

	/** Checks that the group holds Selected at index 1, selected, and that the group follows its selection changes. */
	void TestGroupSelection(UCommonButtonBase& Selected)
	{
		TestTrue(TEXT("the group holds the button at its index"), Group->GetButtonBaseAtIndex(1) == &Selected);
		TestEqual(TEXT("the group's selected index"), Group->GetSelectedButtonIndex(), 1);
		TestTrue(TEXT("the button is selected"), Selected.GetSelected());

		Group->SelectButtonAtIndex(0);
		TestFalse(TEXT("the group deselects the button when it selects the other one"), Selected.GetSelected());

		TArray<UCommonButtonBase*> GroupSelections;
		const FDelegateHandle Handle = Group->NativeOnSelectedButtonBaseChanged.AddLambda([&GroupSelections](UCommonButtonBase* SelectedButton, int32)
		{
			GroupSelections.Add(SelectedButton);
		});
		Selected.SetIsSelected(true, false);
		Group->NativeOnSelectedButtonBaseChanged.Remove(Handle);
		TestEqual(TEXT("the group's selected index after the button is selected"), Group->GetSelectedButtonIndex(), 1);
		TestTrue(TEXT("the group reports the button's selection once"), GroupSelections.Num() == 1 && GroupSelections[0] == &Selected);
	}

	/** Checks that a selection of the tab with TabId reaches the tab list and its button. */
	void TestTabSelection(UCommonTabListWidgetBase& Tabs, FName TabId)
	{
		const UCommonButtonBase* TabButton = Tabs.GetTabButtonBaseByID(TabId);
		TestTrue(TEXT("the tab list selects the tab"), Tabs.SelectTabByID(TabId));
		TestEqual(TEXT("the tab list's active tab"), Tabs.GetActiveTab(), TabId);
		TestTrue(TEXT("the tab's button is selected"), TabButton && TabButton->GetSelected());
	}

	/** Checks that the host of Button holds exactly one button metadata, and that it names Button. */
	void TestButtonMetaData(const UCommonButtonBase& RebuiltButton)
	{
		const TSharedPtr<SObjectWidget> ButtonHost = UE::CommonUI::Test::LiveRebuild::GetHost(RebuiltButton);
		if (TestTrue(TEXT("the button has a host"), ButtonHost.IsValid()))
		{
			const TArray<TSharedRef<FCommonButtonMetaData>> MetaData = ButtonHost->GetAllMetaData<FCommonButtonMetaData>();
			TestEqual(TEXT("button metadata entries on the host"), MetaData.Num(), 1);
			TestTrue(TEXT("the first button metadata names the rebuilt button"), MetaData.Num() > 0 && MetaData[0]->OwningCommonButton.Get() == &RebuiltButton);
		}
	}

	/** Deactivates and activates the bound widget, and checks that the binder's visibility follows each change. */
	void TestVisibilityFollows(const UCommonActivatableWidget& Binder, UCommonActivatableWidget& BoundWidget, ESlateVisibility InactiveVisibility)
	{
		BoundWidget.DeactivateWidget();
		TestEqual(TEXT("the binder's visibility after the bound widget deactivates"),
			UEnum::GetValueAsString(Binder.GetVisibility()), UEnum::GetValueAsString(InactiveVisibility));
		BoundWidget.ActivateWidget();
		TestEqual(TEXT("the binder's visibility after the bound widget activates"),
			UEnum::GetValueAsString(Binder.GetVisibility()), UEnum::GetValueAsString(UE::CommonUI::Test::LiveRebuild::BoundActiveVisibility));
	}
END_DEFINE_SPEC(FCommonActivatableWidgetLiveRebuildSpec)

void FCommonActivatableWidgetLiveRebuildSpec::Define()
{
	using namespace UE::CommonUI::Test::LiveRebuild;

	BeforeEach([this]()
	{
		// Garbage elimination clears Slate references to garbage widgets, which keep the world in projects that turn it off
		bWasGarbageEliminationEnabled = UObjectBaseUtility::IsGarbageEliminationEnabled();
		UObjectBaseUtility::ForceSetGarbageEliminationEnabledForTest(false);

		const FName WorldName = MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("CommonUILiveRebuildWorld"));
		World = UWorld::CreateWorld(EWorldType::PIE, false, WorldName);
		World->SetShouldTick(false);
		GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(World);

		// Created before the world has a game instance, so the widgets are outered to the world and find its game instance
		UCommonUserWidget* Host = CreateWidget<UCommonUserWidget>(World, UCommonUserWidget::StaticClass());
		World->SetGameInstance(NewObject<UGameInstance>(GEngine));
		Stack = Host->WidgetTree->ConstructWidget<UCommonActivatableWidgetStack>();
		Stack->SetTransitionDuration(0.0f);
		Host->WidgetTree->RootWidget = Stack;
		HostSlate = Host->TakeWidget();

		Pushed = Push();
		Events = FEventCounter();
		Events.Watch(*Pushed);
		Stack->OnDisplayedWidgetChanged().AddLambda([this](UCommonActivatableWidget*) { ++Events.DisplayedWidgetChanges; });
	});

	AfterEach([this]()
	{
		for (const TPair<UClass*, EClassFlags>& ConcreteClass : ConcreteClasses)
		{
			ConcreteClass.Key->ClassFlags = ConcreteClass.Value;
		}
		ConcreteClasses.Reset();
		HostSlate.Reset();
		for (const TWeakObjectPtr<UWidgetTree>& DetachedTree : DetachedTrees)
		{
			const UWidgetTree* Tree = DetachedTree.Get(true);
			if (Tree && Tree->RootWidget)
			{
				Tree->RootWidget->ReleaseSlateResources(true);
			}
		}
		DetachedTrees.Reset();
		FTSTicker::GetCoreTicker().Tick(0.0f);
		Stack = nullptr;
		Pushed = nullptr;
		const TWeakObjectPtr<UWorld> WeakWorld(World);
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
		World = nullptr;
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		TestNull(TEXT("the test world after garbage collection"), WeakWorld.Get(true));
		UObjectBaseUtility::ForceSetGarbageEliminationEnabledForTest(bWasGarbageEliminationEnabled);
	});

	It("keeps a pushed widget active on the stack through a structural rebuild without an activation event", [this]()
	{
		RebuildStructurally(*Pushed);

		TestTrue(TEXT("the widget is still active"), Pushed->IsActivated());
		TestTrue(TEXT("the stack's active widget is the rebuilt widget"), Stack->GetActiveWidget() == Pushed);
		TestTrue(TEXT("the stack holds only the rebuilt widget"), Stack->GetWidgetList().Num() == 1 && Stack->GetWidgetList()[0] == Pushed);
		TestTrue(TEXT("the rebuilt content is drawn"), Pushed->GetRootWidget() && Pushed->GetRootWidget()->GetFName() == TEXT("Added"));
		TestEqual(TEXT("activation events"), Events.Activations, 0);
		TestEqual(TEXT("deactivation events"), Events.Deactivations, 0);
		TestEqual(TEXT("displayed widget changes"), Events.DisplayedWidgetChanges, 0);
	});

	It("keeps a pushed widget active on the stack as the reinstanced object after a compile, bound only to that object", [this]()
	{
		UCommonActivatableWidget* OldWidget = Pushed;
		UCommonActivatableWidget* NewWidget = Reinstance(*Pushed, *Stack);

		TestTrue(TEXT("the reinstanced widget is active"), NewWidget->IsActivated());
		TestTrue(TEXT("the stack's active widget is the reinstanced widget"), Stack->GetActiveWidget() == NewWidget);
		TestTrue(TEXT("the stack holds only the reinstanced widget"), Stack->GetWidgetList().Num() == 1 && Stack->GetWidgetList()[0] == NewWidget);
		TestTrue(TEXT("the stack listens to the reinstanced widget's deactivation"), NewWidget->OnDeactivated().IsBoundToObject(Stack));
		TestFalse(TEXT("nothing listens to the old widget's deactivation"), OldWidget->OnDeactivated().IsBound());
		TestFalse(TEXT("nothing listens to the old widget's activation"), OldWidget->OnActivated().IsBound());
		TestEqual(TEXT("one activation event, from the reinstanced widget's activation work"), Events.Activations, 1);
		TestEqual(TEXT("deactivation events"), Events.Deactivations, 0);
		TestEqual(TEXT("displayed widget changes"), Events.DisplayedWidgetChanges, 0);
	});

	It("makes the structurally rebuilt widget active again when a second widget is pushed and popped", [this]()
	{
		RebuildStructurally(*Pushed);

		TestTrue(TEXT("the rebuilt widget is the active widget again"), PushAndPopAnother() == Pushed);
		TestTrue(TEXT("the rebuilt widget is active"), Pushed->IsActivated());
		TestEqual(TEXT("the rebuilt widget deactivated once, for the push"), Events.Deactivations, 1);
		TestEqual(TEXT("the rebuilt widget activated once, for the pop"), Events.Activations, 1);
	});

	It("makes the reinstanced widget active again when a second widget is pushed and popped", [this]()
	{
		UCommonActivatableWidget* NewWidget = Reinstance(*Pushed, *Stack);

		TestTrue(TEXT("the reinstanced widget is the active widget again"), PushAndPopAnother() == NewWidget);
		TestTrue(TEXT("the reinstanced widget is active"), NewWidget->IsActivated());
		TestEqual(TEXT("the reinstanced widget deactivated once, for the push"), Events.Deactivations, 1);
		TestEqual(TEXT("the reinstanced widget activated after the compile and for the pop"), Events.Activations, 2);
	});

	It("pops the structurally rebuilt widget and releases it to the pool", [this]()
	{
		RebuildStructurally(*Pushed);
		TestTrue(TEXT("the rebuilt widget is the active widget before the pop"), Stack->GetActiveWidget() == Pushed && Pushed->IsActivated());
		Pushed->DeactivateWidget();
		FTSTicker::GetCoreTicker().Tick(0.0f);

		TestNull(TEXT("the stack has no active widget"), Stack->GetActiveWidget());
		TestEqual(TEXT("the stack holds no widget"), Stack->GetNumWidgets(), 0);
		TestFalse(TEXT("the pool released the widget's Slate"), Pushed->GetCachedWidget().IsValid());
	});

	It("pops the reinstanced widget and releases it to the pool", [this]()
	{
		UCommonActivatableWidget* NewWidget = Reinstance(*Pushed, *Stack);
		TestTrue(TEXT("the reinstanced widget is the active widget before the pop"), Stack->GetActiveWidget() == NewWidget && NewWidget->IsActivated());
		NewWidget->DeactivateWidget();
		FTSTicker::GetCoreTicker().Tick(0.0f);

		TestNull(TEXT("the stack has no active widget"), Stack->GetActiveWidget());
		TestEqual(TEXT("the stack holds no widget"), Stack->GetNumWidgets(), 0);
		TestFalse(TEXT("the pool released the widget's Slate"), NewWidget->GetCachedWidget().IsValid());
	});

	It("deactivates and pops a pushed widget on Destruct when no live rebuild runs", [this]()
	{
		const TSharedPtr<SObjectWidget> Host = GetHost(*Pushed);
		if (TestTrue(TEXT("the pushed widget has a host"), Host.IsValid()))
		{
			Host->ResetWidget();
		}

		TestFalse(TEXT("the widget is deactivated"), Pushed->IsActivated());
		TestNull(TEXT("the stack has no active widget"), Stack->GetActiveWidget());
		TestEqual(TEXT("the stack holds no widget"), Stack->GetNumWidgets(), 0);
		TestEqual(TEXT("deactivation events"), Events.Deactivations, 1);
	});

	It("leaves the input mappings listener on the reinstanced widget after a compile", [this]()
	{
		// Subsystems only: the fake world has no player controller, and the widget's context needs just the local player
		const FScopedCVar<bool> SkipViewportClientCheck(ViewportClientCheckName, false);
		ULocalPlayer* LocalPlayer = NewObject<ULocalPlayer>(GEngine);
		LocalPlayer->PlayerAdded(nullptr, FPlatformUserId::CreateFromInternalId(0));
		UEnhancedInputLocalPlayerSubsystem* InputSystem = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
		if (TestNotNull(TEXT("the local player has an enhanced input subsystem"), InputSystem))
		{
			// Bound as activation binds it when enhanced input support and a mapping context are set up
			Pushed->SetPlayerContext(FLocalPlayerContext(LocalPlayer, World));
			UEnhancedInputLocalPlayerSubsystem::FOnControlMappingsRebuilt::FDelegate Listener;
			Listener.BindUFunction(Pushed, MappingsListenerName);
			InputSystem->ControlMappingsRebuiltDelegate.Add(Listener);

			UCommonActivatableWidget* OldWidget = Pushed;
			UCommonActivatableWidget* NewWidget = Reinstance(*Pushed, *Stack, InputSystem);

			TestTrue(TEXT("the reinstanced widget listens"), InputSystem->ControlMappingsRebuiltDelegate.Contains(NewWidget, MappingsListenerName));
			TestFalse(TEXT("the old widget does not listen"), InputSystem->ControlMappingsRebuiltDelegate.Contains(OldWidget, MappingsListenerName));
		}
		LocalPlayer->PlayerRemoved();
	});

	Describe("with a common button", [this]()
	{
		BeforeEach([this]()
		{
			Button = CreateWidget<UCommonRotator>(World, UCommonRotator::StaticClass());
			ButtonSlate = Button->TakeWidget();
		});

		AfterEach([this]()
		{
			ButtonSlate.Reset();
			Button = nullptr;
		});

		It("keeps one button metadata on the host through a structural rebuild", [this]()
		{
			RebuildStructurally(*Button);

			TestButtonMetaData(*Button);
		});

		It("keeps one button metadata on the host, naming the reinstanced button, after a compile", [this]()
		{
			UCommonRotator* NewButton = Reinstance(*Button, *Stack);

			TestButtonMetaData(*NewButton);
		});

		It("keeps a button disabled and not interactable after a compile", [this]()
		{
			Button->SetIsEnabled(false);
			Button->SetIsInteractionEnabled(false);

			UCommonRotator* NewButton = Reinstance(*Button, *Stack);

			// A button with an empty tree keeps its internal root button beside the tree's root
			const UCommonButtonInternalBase* RootButton =
				FindObject<UCommonButtonInternalBase>(NewButton->WidgetTree, TEXT("InternalRootButtonBase"));
			const FBoolProperty* ButtonEnabled = FindFProperty<FBoolProperty>(UCommonButtonInternalBase::StaticClass(), TEXT("bButtonEnabled"));
			TestTrue(TEXT("the internal root button of the reinstanced button is disabled"),
				RootButton && ButtonEnabled && !ButtonEnabled->GetPropertyValue_InContainer(RootButton));
			TestFalse(TEXT("the reinstanced button is not interactable"), NewButton->IsInteractionEnabled());
		});

		It("draws the new tree inside an internal root button that takes one click per Slate click after each structural rebuild", [this]()
		{
			const TSharedRef<int32> Clicks = MakeShared<int32>(0);
			Button->OnClicked().AddLambda([Clicks]() { ++*Clicks; });

			for (int32 Rebuild = 1; Rebuild <= 2; ++Rebuild)
			{
				RebuildStructurally(*Button);

				const UCommonButtonInternalBase* RootButton = Cast<UCommonButtonInternalBase>(Button->WidgetTree->RootWidget);
				const TSharedPtr<SObjectWidget> Host = GetHost(*Button);
				TestTrue(TEXT("the root widget is an internal root button"), RootButton != nullptr);
				TestTrue(TEXT("the internal root button holds the new tree's root"),
					RootButton && RootButton->GetChildrenCount() == 1 && RootButton->GetChildAt(0)->GetFName() == TEXT("Added"));
				TestTrue(TEXT("the host draws the internal root button"),
					RootButton && Host && Host->GetChildren()->Num() == 1 && Host->GetChildren()->GetChildAt(0) == RootButton->GetCachedWidget());
				TestTrue(TEXT("the internal root button takes a Slate click"), ClickRootButton(*Button));
				TestEqual(TEXT("clicks that reach the button's OnClicked"), *Clicks, Rebuild);
			}
			TestButtonMetaData(*Button);
		});
	});

	Describe("with a bound action button", [this]()
	{
		BeforeEach([this]()
		{
			// The router that creates action bindings is a subsystem of the pushed widget's local player
			const FScopedCVar<bool> SkipViewportClientCheck(ViewportClientCheckName, false);
			ActionLocalPlayer = NewObject<ULocalPlayer>(GEngine);
			ActionLocalPlayer->PlayerAdded(nullptr, FPlatformUserId::CreateFromInternalId(0));
			Pushed->SetPlayerContext(FLocalPlayerContext(ActionLocalPlayer, World));

			MakeConcrete(*UCommonBoundActionButton::StaticClass());
			UDataTable* Actions = NewObject<UDataTable>(GetTransientPackage());
			Actions->RowStruct = FCommonInputActionDataBase::StaticStruct();
			FCommonInputActionDataBase Action;
			Action.DisplayName = INVTEXT("Live Rebuild Action");
			Actions->AddRow(TEXT("LiveRebuildAction"), Action);
			FDataTableRowHandle ActionRow;
			ActionRow.DataTable = Actions;
			ActionRow.RowName = TEXT("LiveRebuildAction");
			ActionHandle = FUIActionBinding::TryCreate(*Pushed, FBindUIActionArgs(ActionRow, FSimpleDelegate::CreateLambda([]() {})), 0);

			ActionButton = CreateWidget<UCommonBoundActionButton>(World, UCommonBoundActionButton::StaticClass());
			ActionButtonSlate = ActionButton->TakeWidget();
			ActionButton->SetRepresentedAction(ActionHandle);
		});

		AfterEach([this]()
		{
			ActionHandle.Unregister();
			ActionButtonSlate.Reset();
			ActionButton = nullptr;
			ActionLocalPlayer->PlayerRemoved();
			ActionLocalPlayer = nullptr;
		});

		It("keeps representing its action through a structural rebuild", [this]()
		{
			TestTrue(TEXT("setup: the action binding exists"), ActionHandle.IsValid());
			TestTrue(TEXT("setup: the button represents the action"), ActionButton->GetRepresentedAction() == ActionHandle);
			RebuildStructurally(*ActionButton);

			TestTrue(TEXT("the rebuilt button represents the action"), ActionButton->GetRepresentedAction() == ActionHandle);
		});

		It("represents the replaced button's action as the reinstanced button after a compile", [this]()
		{
			TestTrue(TEXT("setup: the action binding exists"), ActionHandle.IsValid());
			UCommonBoundActionButton* OldButton = ActionButton;
			UCommonBoundActionButton* NewButton = Reinstance(*ActionButton, *Stack);

			const TSharedPtr<FUIActionBinding> Binding = FUIActionBinding::FindBinding(ActionHandle);
			TestTrue(TEXT("the reinstanced button represents the action"), NewButton->GetRepresentedAction() == ActionHandle);
			TestTrue(TEXT("the action's hold progress reaches the reinstanced button"),
				Binding && Binding->OnHoldActionProgressed.IsBoundToObject(NewButton));
			TestFalse(TEXT("the action's hold progress no longer names the replaced button"),
				Binding && Binding->OnHoldActionProgressed.IsBoundToObject(OldButton));
		});
	});

	Describe("under the action router with a nested activatable widget", [this]()
	{
		BeforeEach([this]()
		{
			// The fake world has no player controller, so the input mode the active root applies has no player input to take its tags
			AddExpectedError(TEXT("Null player input, unable to"), EAutomationExpectedErrorFlags::Contains, -1);
			const FScopedCVar<bool> SkipViewportClientCheck(ViewportClientCheckName, false);
			RouterLocalPlayer.Reset(NewObject<ULocalPlayer>(GEngine));
			RouterLocalPlayer->PlayerAdded(nullptr, FPlatformUserId::CreateFromInternalId(0));
			Router = RouterLocalPlayer->GetSubsystem<UCommonUIActionRouterBase>();
			// A game's host widget has its player, which a widget created in the host's tree, as a compile's replacement is, takes over
			Stack->GetTypedOuter<UUserWidget>()->SetPlayerContext(FLocalPlayerContext(RouterLocalPlayer.Get(), World));
			Pushed->SetPlayerContext(FLocalPlayerContext(RouterLocalPlayer.Get(), World));

			// A structural rebuild gives the pushed widget a panel holding an activatable widget, which the router makes its child node
			UWidgetTree* NewTree = NewObject<UWidgetTree>(GetTransientPackage());
			UOverlay* Panel = NewTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("Panel"));
			Panel->AddChild(NewTree->ConstructWidget<UCommonActivatableWidget>(UCommonActivatableWidget::StaticClass(), TEXT("Nested")));
			NewTree->RootWidget = Panel;
			Pushed->ReinitializeFromWidgetTree(NewTree, TMap<FName, UWidget*>());
			FTSTicker::GetCoreTicker().Tick(0.0f);
			NestedChild = Pushed->WidgetTree->FindWidget<UCommonActivatableWidget>(TEXT("Nested"));
		});

		AfterEach([this]()
		{
			NestedChild = nullptr;
			Router = nullptr;
			RouterLocalPlayer->PlayerRemoved();
			RouterLocalPlayer.Reset();
		});

		It("drops the replaced widget's nested child node after a compile, and garbage collection then releases it without an ensure", [this]()
		{
			if (!TestNotNull(TEXT("setup: the router"), Router) || !TestNotNull(TEXT("setup: the nested widget"), NestedChild))
			{
				return;
			}
			const TArray<TPair<FString, int32>> Before = TreeNodes();
			TestTrue(TEXT("setup: the pushed widget's node has the nested widget's node as its child"), Before.Num() == 2
				&& Before[0].Key == Pushed->GetName() && Before[1].Key == NestedChild->GetName() && Before[1].Value == 0);

			UCommonActivatableWidget* NewWidget = ReinstanceWithTree(*Pushed, *Stack, DetachedTrees);
			TestTrue(TEXT("the reinstanced widget's node has no child left of the replaced widget"),
				TreeNodes().Num() == 1 && TreeNodes()[0].Key == NewWidget->GetName());

			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			FTSTicker::GetCoreTicker().Tick(0.0f);

			const TArray<TPair<FString, int32>> After = TreeNodes();
			TestTrue(TEXT("after garbage collection the tree holds only the reinstanced widget's node"),
				After.Num() == 1 && After[0].Key == NewWidget->GetName() && After[0].Value == INDEX_NONE);
			TestTrue(TEXT("the stack draws the reinstanced widget"), Stack->GetActiveWidget() == NewWidget && GetHost(*NewWidget).IsValid());
			TestTrue(TEXT("the reinstanced widget is activated"), NewWidget->IsActivated());

			// Input, the back action included, goes to the active root node's bindings
			const UCommonUIActionRouterBase::FDebugActivatableTreeInfo Tree = Router->GetActivatableTreeDebugInfo();
			const bool bActiveRoot = Tree.Roots.Num() == 1 && Tree.Roots[0].bIsActiveRoot && Tree.Nodes.IsValidIndex(Tree.Roots[0].NodeIndex);
			TestTrue(TEXT("the reinstanced widget's node is the active root and receives input"), bActiveRoot
				&& Tree.Nodes[Tree.Roots[0].NodeIndex].WidgetName == NewWidget->GetName() && Tree.Nodes[Tree.Roots[0].NodeIndex].bIsReceivingInput);
		});

		It("gives the nested widget a root node when a compile makes it modal", [this]()
		{
			if (!TestNotNull(TEXT("setup: the router"), Router) || !TestNotNull(TEXT("setup: the nested widget"), NestedChild))
			{
				return;
			}
			const TArray<TPair<FString, int32>> Before = TreeNodes();
			TestTrue(TEXT("setup: the nested widget's node is a child"),
				Before.Num() == 2 && Before[1].Key == NestedChild->GetName() && Before[1].Value == 0);

			const FBoolProperty* IsModal = FindFProperty<FBoolProperty>(UCommonActivatableWidget::StaticClass(), TEXT("bIsModal"));
			UCommonActivatableWidget* NewNested = Reinstance<UCommonActivatableWidget>(*NestedChild, *Pushed, nullptr,
				[IsModal](UCommonActivatableWidget& Replacement)
				{
					IsModal->SetPropertyValue_InContainer(&Replacement, true);
				});
			FTSTicker::GetCoreTicker().Tick(0.0f);

			// The pushed widget and the reinstanced widget may have the same name, so the nodes are told apart by their parents
			const TArray<TPair<FString, int32>> After = TreeNodes();
			TestEqual(TEXT("nodes after the compile"), After.Num(), 2);
			TestFalse(TEXT("no child node is left, so the reinstanced modal widget's node is a root"),
				After.ContainsByPredicate([](const TPair<FString, int32>& Node)
				{
					return Node.Value != INDEX_NONE;
				}));
			TestTrue(TEXT("a node represents the reinstanced widget"), After.ContainsByPredicate([NewNested](const TPair<FString, int32>& Node)
			{
				return Node.Key == NewNested->GetName();
			}));
		});

		It("activates the nested root widget of the reinstanced widget again after a compile and makes its node the leaf, without an ensure", [this]()
		{
			UWidgetTree* NestedRootTree = NewObject<UWidgetTree>(GetTransientPackage());
			BuildNestedRootTree(*NestedRootTree);
			Pushed->ReinitializeFromWidgetTree(NestedRootTree, TMap<FName, UWidget*>());
			FTSTicker::GetCoreTicker().Tick(0.0f);
			NestedChild = Pushed->WidgetTree->FindWidget<UCommonActivatableWidget>(TEXT("Nested"));
			if (!TestNotNull(TEXT("setup: the router"), Router) || !TestNotNull(TEXT("setup: the nested root widget"), NestedChild))
			{
				return;
			}
			NestedChild->ActivateWidget();
			FTSTicker::GetCoreTicker().Tick(0.0f);
			TestNestedLeaf(*Pushed, NestedChild);

			UCommonActivatableWidget* NewWidget = ReinstanceAsCompile(*Pushed, *Stack, DetachedTrees, BuildNestedRootTree);
			FTSTicker::GetCoreTicker().Tick(0.0f);
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			FTSTicker::GetCoreTicker().Tick(0.0f);

			UCommonActivatableWidget* NewNested = NewWidget->WidgetTree->FindWidget<UCommonActivatableWidget>(TEXT("Nested"));
			TestTrue(TEXT("the stack draws the reinstanced widget"), Stack->GetActiveWidget() == NewWidget && GetHost(*NewWidget).IsValid());
			TestTrue(TEXT("the reinstanced widget is activated"), NewWidget->IsActivated());
			TestTrue(TEXT("the reinstanced widget's nested widget is drawn and activated"),
				NewNested && GetHost(*NewNested).IsValid() && NewNested->IsActivated());
			TestNestedLeaf(*NewWidget, NewNested);
		});

		It("drops a nested child node that receives input when a compile replaces its parent, and bound action listeners find a valid tree", [this]()
		{
			if (!TestNotNull(TEXT("setup: the router"), Router) || !TestNotNull(TEXT("setup: the nested widget"), NestedChild))
			{
				return;
			}
			NestedChild->ActivateWidget();
			FTSTicker::GetCoreTicker().Tick(0.0f);
			TestNestedLeaf(*Pushed, NestedChild);

			// A game listener of bound action changes asks for the active root, as the Fortnite lobby does
			int32 Updates = 0;
			int32 UpdatesInActiveRoot = 0;
			const FDelegateHandle Listener = Router->OnBoundActionsUpdated().AddLambda([this, &Updates, &UpdatesInActiveRoot]()
			{
				++Updates;
				UpdatesInActiveRoot += Router->IsWidgetInActiveRoot(Stack->GetActiveWidget()) ? 1 : 0;
			});
			UCommonActivatableWidget* NewWidget = ReinstanceAsCompile(*Pushed, *Stack, DetachedTrees, [](UWidgetTree&) {});
			Router->OnBoundActionsUpdated().Remove(Listener);
			TestTrue(TEXT("bound action listeners during the compile find the reinstanced widget in the active root"),
				Updates > 0 && UpdatesInActiveRoot == Updates);

			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			FTSTicker::GetCoreTicker().Tick(0.0f);
			const TArray<TPair<FString, int32>> After = TreeNodes();
			TestTrue(TEXT("the tree holds only the reinstanced widget's node, with no child node left"),
				After.Num() == 1 && After[0].Key == NewWidget->GetName() && After[0].Value == INDEX_NONE);
			TestTrue(TEXT("the stack draws the activated reinstanced widget"),
				Stack->GetActiveWidget() == NewWidget && GetHost(*NewWidget).IsValid() && NewWidget->IsActivated());
			TestTrue(TEXT("the reinstanced widget is the router's leaf"), Router->GetLeafmostActivatableWidget() == NewWidget);
		});

		Describe("after a compile that changes the nested widget's focus settings or replaces a widget with a preprocessor", [this]()
		{
			It("makes the pushed widget the leaf when a compile turns off the active nested widget's activation focus", [this]()
			{
				if (!TestNotNull(TEXT("setup: the router"), Router) || !TestNotNull(TEXT("setup: the nested widget"), NestedChild))
				{
					return;
				}
				NestedChild->ActivateWidget();
				FTSTicker::GetCoreTicker().Tick(0.0f);
				TestNestedLeaf(*Pushed, NestedChild);

				const FBoolProperty* SupportsFocus =
					FindFProperty<FBoolProperty>(UCommonActivatableWidget::StaticClass(), TEXT("bSupportsActivationFocus"));
				Reinstance<UCommonActivatableWidget>(*NestedChild, *Pushed, nullptr, [SupportsFocus](UCommonActivatableWidget& Replacement)
				{
					SupportsFocus->SetPropertyValue_InContainer(&Replacement, false);
				});

				TestTrue(TEXT("the pushed widget is the router's leaf"), Router->GetLeafmostActivatableWidget() == Pushed);
			});

			It("makes the pushed widget the leaf when a compile makes the active nested widget modal, without an ensure", [this]()
			{
				if (!TestNotNull(TEXT("setup: the router"), Router) || !TestNotNull(TEXT("setup: the nested widget"), NestedChild))
				{
					return;
				}
				NestedChild->ActivateWidget();
				FTSTicker::GetCoreTicker().Tick(0.0f);
				TestNestedLeaf(*Pushed, NestedChild);

				const FBoolProperty* IsModal = FindFProperty<FBoolProperty>(UCommonActivatableWidget::StaticClass(), TEXT("bIsModal"));
				Reinstance<UCommonActivatableWidget>(*NestedChild, *Pushed, nullptr, [IsModal](UCommonActivatableWidget& Replacement)
				{
					IsModal->SetPropertyValue_InContainer(&Replacement, true);
				});

				TestTrue(TEXT("the pushed widget is its root's leaf once the nested widget's node left the root"),
					Router->GetLeafmostActivatableWidget() == Pushed);
			});

			It("stops Slate running an input preprocessor linked to the replaced widget after a compile", [this]()
			{
				if (!TestNotNull(TEXT("setup: the router"), Router))
				{
					return;
				}
				const TSharedRef<FTestInputProcessor> Processor = MakeShared<FTestInputProcessor>();
				TestTrue(TEXT("setup: the router links the preprocessor to the pushed widget's node"),
					Router->RegisterLinkedPreprocessor(*Pushed, Processor));
				// A linked preprocessor registers with the default key, whose type is Game.
				TestTrue(TEXT("setup: Slate runs the preprocessor"),
					FSlateApplication::Get().FindInputPreProcessor(Processor, EInputPreProcessorType::Game) != INDEX_NONE);

				Reinstance(*Pushed, *Stack);

				TestTrue(TEXT("Slate no longer runs the preprocessor"),
					FSlateApplication::Get().FindInputPreProcessor(Processor, EInputPreProcessorType::Game) == INDEX_NONE);
				FSlateApplication::Get().UnregisterInputPreProcessor(Processor);
			});
		});
	});

	Describe("under the action router as a back handler", [this]()
	{
		BeforeEach([this]()
		{
			// The router binds actions for a player its game instance lists, which takes the world's game viewport client
			AddExpectedError(TEXT("Null player input, unable to"), EAutomationExpectedErrorFlags::Contains, -1);
			FWorldContext& Context = *GEngine->GetWorldContextFromWorld(World);
			GameViewport = NewObject<UGameViewportClient>(GEngine);
			GameViewport->Init(Context, World->GetGameInstance(), false);
			const FScopedCVar<bool> SkipViewportClientCheck(ViewportClientCheckName, false);
			RouterLocalPlayer.Reset(NewObject<ULocalPlayer>(GEngine));
			World->GetGameInstance()->AddLocalPlayer(RouterLocalPlayer.Get(), FPlatformUserId::CreateFromInternalId(0));
			RouterLocalPlayer->ViewportClient = GameViewport;
			Router = RouterLocalPlayer->GetSubsystem<UCommonUIActionRouterBase>();
			Stack->GetTypedOuter<UUserWidget>()->SetPlayerContext(FLocalPlayerContext(RouterLocalPlayer.Get(), World));
			Pushed->SetPlayerContext(FLocalPlayerContext(RouterLocalPlayer.Get(), World));

			// The project's input data gets a back action, which the pushed widget binds when its structural rebuild constructs it
			UCommonInputSettings& Settings = ICommonInputModule::GetSettings();
			Settings.LoadData();
			SavedInputDataClass = Cast<UClass>(InputDataClassProperty()->GetObjectPropertyValue_InContainer(&Settings));
			InputDataClassProperty()->SetObjectPropertyValue_InContainer(&Settings, UCommonUIInputData::StaticClass());
			UCommonUIInputData* InputData = GetMutableDefault<UCommonUIInputData>();
			SavedBackAction = InputData->DefaultBackAction;
			BackActions.Reset(NewObject<UDataTable>(GetTransientPackage()));
			BackActions->RowStruct = FCommonInputActionDataBase::StaticStruct();
			FCommonInputActionDataBase Action;
			Action.DisplayName = INVTEXT("Live Rebuild Back");
			// The key of each input type is protected, so the spec sets it through reflection
			for (const TPair<const TCHAR*, FKey>& InputTypeKey : { TPair<const TCHAR*, FKey>(TEXT("KeyboardInputTypeInfo"), EKeys::BackSpace),
				TPair<const TCHAR*, FKey>(TEXT("DefaultGamepadInputTypeInfo"), EKeys::Gamepad_FaceButton_Right) })
			{
				FindFProperty<FStructProperty>(FCommonInputActionDataBase::StaticStruct(), InputTypeKey.Key)
					->ContainerPtrToValuePtr<FCommonInputTypeInfo>(&Action)->SetKey(InputTypeKey.Value);
			}
			BackActions->AddRow(TEXT("LiveRebuildBack"), Action);
			InputData->DefaultBackAction.DataTable = BackActions.Get();
			InputData->DefaultBackAction.RowName = TEXT("LiveRebuildBack");

			FindFProperty<FBoolProperty>(UCommonActivatableWidget::StaticClass(), TEXT("bIsBackHandler"))
				->SetPropertyValue_InContainer(Pushed, true);
			RebuildStructurally(*Pushed);
			FTSTicker::GetCoreTicker().Tick(0.0f);
		});

		AfterEach([this]()
		{
			GetMutableDefault<UCommonUIInputData>()->DefaultBackAction = SavedBackAction;
			InputDataClassProperty()->SetObjectPropertyValue_InContainer(&ICommonInputModule::GetSettings(), SavedInputDataClass.Get());
			BackActions.Reset();
			World->GetGameInstance()->RemoveLocalPlayer(RouterLocalPlayer.Get());
			RouterLocalPlayer.Reset();
			Router = nullptr;
			GameViewport = nullptr;
		});

		It("routes the back action to the reinstanced back handler after a compile, without an ensure", [this]()
		{
			// The owners of the action bindings on the only node of the tree
			const auto BackBindingOwners = [this]()
			{
				TArray<FString> Owners;
				const UCommonUIActionRouterBase::FDebugActivatableTreeInfo Tree = Router->GetActivatableTreeDebugInfo();
				for (int32 BindingIndex = 0; Tree.Nodes.Num() == 1 && BindingIndex < Tree.Nodes[0].ActionBindings.Num(); ++BindingIndex)
				{
					Owners.Add(Tree.Nodes[0].ActionBindings[BindingIndex].OwnerWidgetName);
				}
				return Owners;
			};
			if (!TestNotNull(TEXT("setup: the router"), Router)
				|| !TestTrue(TEXT("setup: the back handler's node holds its back action"),
					BackBindingOwners() == TArray<FString>{ Pushed->GetName() }))
			{
				return;
			}

			UCommonActivatableWidget* NewWidget = Reinstance(*Pushed, *Stack);
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			FTSTicker::GetCoreTicker().Tick(0.0f);

			TestTrue(TEXT("the stack draws the activated reinstanced widget"),
				Stack->GetActiveWidget() == NewWidget && GetHost(*NewWidget).IsValid() && NewWidget->IsActivated());
			TestTrue(TEXT("the reinstanced widget's node holds only the reinstanced widget's back action"),
				BackBindingOwners() == TArray<FString>{ NewWidget->GetName() });

			const bool bHandled = Router->ProcessInput(EKeys::BackSpace, IE_Pressed) == ERouteUIInputResult::Handled
				|| Router->ProcessInput(EKeys::Gamepad_FaceButton_Right, IE_Pressed) == ERouteUIInputResult::Handled;
			TestTrue(TEXT("the router handles the back key"), bHandled);
			TestFalse(TEXT("the back action deactivates the reinstanced widget"), NewWidget->IsActivated());
		});
	});

	Describe("in a button group", [this]()
	{
		BeforeEach([this]()
		{
			Group = NewObject<UCommonButtonGroupBase>(World);
			for (int32 Index = 0; Index < 2; ++Index)
			{
				UCommonRotator* GroupButton = CreateWidget<UCommonRotator>(World, UCommonRotator::StaticClass());
				GroupButtonSlates.Add(GroupButton->TakeWidget());
				GroupButton->SetIsSelectable(true);
				Group->AddWidget(GroupButton);
				GroupButtons.Add(GroupButton);
			}
			Group->SelectButtonAtIndex(1);
		});

		AfterEach([this]()
		{
			GroupButtonSlates.Reset();
			GroupButtons.Reset();
			Group = nullptr;
		});

		It("keeps the structurally rebuilt button selected in its place", [this]()
		{
			RebuildStructurally(*GroupButtons[1]);

			TestEqual(TEXT("buttons in the group"), Group->GetButtonCount(), 2);
			TestGroupSelection(*GroupButtons[1]);
		});

		It("puts the reinstanced button, selected, in the replaced button's place after a compile", [this]()
		{
			UCommonRotator* NewButton = Reinstance(*GroupButtons[1], *Group);

			TestEqual(TEXT("buttons in the group"), Group->GetButtonCount(), 2);
			TestGroupSelection(*NewButton);
		});

		It("keeps the selected, non-toggleable button selected through a structural rebuild without reporting a selection", [this]()
		{
			int32 GroupSelections = 0;
			const FDelegateHandle Handle = Group->NativeOnSelectedButtonBaseChanged.AddLambda([&GroupSelections](UCommonButtonBase*, int32)
			{
				++GroupSelections;
			});
			RebuildStructurally(*GroupButtons[1]);
			Group->NativeOnSelectedButtonBaseChanged.Remove(Handle);

			TestTrue(TEXT("the rebuilt button is selected"), GroupButtons[1]->GetSelected());
			TestEqual(TEXT("selection changes the rebuild reports to the group"), GroupSelections, 0);
			TestEqual(TEXT("the group's selected index"), Group->GetSelectedButtonIndex(), 1);
		});
	});

	Describe("with a tab list", [this]()
	{
		BeforeEach([this]()
		{
			MakeConcrete(*UCommonTabListWidgetBase::StaticClass());
			TabList = CreateWidget<UCommonTabListWidgetBase>(World, UCommonTabListWidgetBase::StaticClass());
			TabListSlate = TabList->TakeWidget();
			TabList->RegisterTab(TEXT("TabA"), UCommonRotator::StaticClass(), nullptr);
			TabList->RegisterTab(TEXT("TabB"), UCommonRotator::StaticClass(), nullptr);
			TabList->SelectTabByID(TEXT("TabA"));
		});

		AfterEach([this]()
		{
			TabListSlate.Reset();
			TabList = nullptr;
		});

		It("selects a tab whose button a compile reinstanced, and the other tab again", [this]()
		{
			UCommonButtonBase* NewTabButton = Reinstance(*TabList->GetTabButtonBaseByID(TEXT("TabB")), *TabList);

			TestTrue(TEXT("the tab list registers the reinstanced button"), TabList->GetTabButtonBaseByID(TEXT("TabB")) == NewTabButton);
			TestTabSelection(*TabList, TEXT("TabB"));
			TestTabSelection(*TabList, TEXT("TabA"));
			TestFalse(TEXT("the reinstanced tab button is deselected"), NewTabButton->GetSelected());
		});

		It("keeps the tabs registered before its structural rebuild, and the selected tab", [this]()
		{
			TestTabSelection(*TabList, TEXT("TabB"));
			RebuildStructurally(*TabList);

			TestEqual(TEXT("tabs after the structural rebuild"), TabList->GetTabCount(), 2);
			TestEqual(TEXT("the active tab after the structural rebuild"), TabList->GetActiveTab(), FName(TEXT("TabB")));
			const UCommonButtonBase* TabB = TabList->GetTabButtonBaseByID(TEXT("TabB"));
			TestTrue(TEXT("the active tab's button is selected"), TabB && TabB->GetSelected());
			TestTabSelection(*TabList, TEXT("TabA"));
			TestFalse(TEXT("the other tab's button is deselected"), TabB && TabB->GetSelected());
		});

		It("keeps the order of tabs registered at the front through a structural rebuild", [this]()
		{
			// The tab list's own rebuild after an insert would register the tabs again in map order before the live rebuild
			const FBoolProperty* DeferRebuild =
				FindFProperty<FBoolProperty>(UCommonTabListWidgetBase::StaticClass(), TEXT("bDeferRebuildingTabList"));
			DeferRebuild->SetPropertyValue_InContainer(TabList, true);
			TabList->RegisterTab(TEXT("TabC"), UCommonRotator::StaticClass(), nullptr, 0);
			TabList->RegisterTab(TEXT("TabD"), UCommonRotator::StaticClass(), nullptr, 0);
			const auto DescribeOrder = [this]()
			{
				TArray<FString> Order;
				for (int32 Index = 0; Index < TabList->GetTabCount(); ++Index)
				{
					Order.Add(TabList->GetTabIdAtIndex(Index).ToString());
				}
				return FString::Join(Order, TEXT(", "));
			};
			TestEqual(TEXT("fixture: the order before the rebuild"), DescribeOrder(), FString(TEXT("TabD, TabC, TabA, TabB")));

			RebuildStructurally(*TabList);

			TestEqual(TEXT("the order after the rebuild"), DescribeOrder(), FString(TEXT("TabD, TabC, TabA, TabB")));
		});

		It("keeps the tabs registered before its compile, and the selected tab", [this]()
		{
			TestTabSelection(*TabList, TEXT("TabB"));
			UCommonTabListWidgetBase* NewTabList = Reinstance(*TabList, *Stack);

			TestEqual(TEXT("tabs after the compile"), NewTabList->GetTabCount(), 2);
			TestEqual(TEXT("the active tab after the compile"), NewTabList->GetActiveTab(), FName(TEXT("TabB")));
			const UCommonButtonBase* TabB = NewTabList->GetTabButtonBaseByID(TEXT("TabB"));
			TestTrue(TEXT("the active tab's button is selected"), TabB && TabB->GetSelected());
			TestTabSelection(*NewTabList, TEXT("TabA"));
			TestTabSelection(*NewTabList, TEXT("TabB"));
		});
	});

	Describe("with its visibility bound to another widget's activation", [this]()
	{
		BeforeEach([this]()
		{
			Bound = CreateWidget<UCommonActivatableWidget>(World, UCommonActivatableWidget::StaticClass());
			BoundSlate = Bound->TakeWidget();
			Bound->ActivateWidget();
			Pushed->SetBindVisibilities(BoundActiveVisibility, BoundInactiveVisibility, false);
			Pushed->BindVisibilityToActivation(Bound);
		});

		AfterEach([this]()
		{
			BoundSlate.Reset();
			Bound = nullptr;
		});

		It("keeps the bound visibility through a structural rebuild and follows the bound widget's activation", [this]()
		{
			// An active widget that sets its own activation visibility keeps that one while the bound widget is inactive
			UClass* WidgetClass = UCommonActivatableWidget::StaticClass();
			FindFProperty<FBoolProperty>(WidgetClass, TEXT("bSetVisibilityOnActivated"))->SetPropertyValue_InContainer(Pushed, true);
			*FindFProperty<FEnumProperty>(WidgetClass, TEXT("ActivatedVisibility"))->ContainerPtrToValuePtr<ESlateVisibility>(Pushed) = ESlateVisibility::Visible;

			RebuildStructurally(*Pushed);

			TestEqual(TEXT("the rebuilt widget keeps the visibility of the bound widget's activation"),
				UEnum::GetValueAsString(Pushed->GetVisibility()), UEnum::GetValueAsString(BoundActiveVisibility));
			TestVisibilityFollows(*Pushed, *Bound, ESlateVisibility::Visible);
		});

		It("follows the bound widget's activation as the reinstanced widget after a compile", [this]()
		{
			UCommonActivatableWidget* NewWidget = Reinstance(*Pushed, *Stack);

			TestTrue(TEXT("the bound widget's activation reaches the reinstanced widget"), Bound->OnActivated().IsBoundToObject(NewWidget));
			TestVisibilityFollows(*NewWidget, *Bound, BoundInactiveVisibility);
		});

		It("follows the activation of the bound widget after its structural rebuild", [this]()
		{
			RebuildStructurally(*Bound);

			TestVisibilityFollows(*Pushed, *Bound, BoundInactiveVisibility);
		});

		It("follows the activation of the reinstanced bound widget after its compile", [this]()
		{
			UCommonActivatableWidget* NewBound = Reinstance(*Bound, *Pushed);

			TestVisibilityFollows(*Pushed, *NewBound, BoundInactiveVisibility);
		});

		It("follows the reinstanced bound widget's activation when one compile reinstances both and rebuilds the binder first", [this]()
		{
			const TPair<UCommonActivatableWidget*, UCommonActivatableWidget*> NewWidgets = ReinstanceTogether(*Pushed, *Bound, *Stack, true);

			TestTrue(TEXT("the bound widget's activation reaches the reinstanced binder"),
				NewWidgets.Value->OnActivated().IsBoundToObject(NewWidgets.Key));
			TestVisibilityFollows(*NewWidgets.Key, *NewWidgets.Value, BoundInactiveVisibility);
		});

		It("follows the reinstanced bound widget's activation when one compile reinstances both and rebuilds the bound widget first", [this]()
		{
			const TPair<UCommonActivatableWidget*, UCommonActivatableWidget*> NewWidgets = ReinstanceTogether(*Pushed, *Bound, *Stack, false);

			TestTrue(TEXT("the bound widget's activation reaches the reinstanced binder"),
				NewWidgets.Value->OnActivated().IsBoundToObject(NewWidgets.Key));
			TestVisibilityFollows(*NewWidgets.Key, *NewWidgets.Value, BoundInactiveVisibility);
		});
	});

	Describe("with button and tab list state that a live rebuild hands over", [this]()
	{
		AfterEach([this]()
		{
			ButtonSlate.Reset();
			Button = nullptr;
			TabListSlate.Reset();
			TabList = nullptr;
		});

		It("wraps the new tree of a button that had no host during its structural rebuild in an internal root button once it is drawn", [this]()
		{
			const TCHAR* const LiveEditVariableName = TEXT("UMG.Editor.LiveEditInPIE");
			if (!IConsoleManager::Get().FindConsoleVariable(LiveEditVariableName))
			{
				AddWarning(TEXT("UMG.Editor.LiveEditInPIE is not registered because the UMGLiveEdit plugin is off, so this case cannot run"));
				return;
			}
			const FScopedCVar<bool> LiveEdit(LiveEditVariableName, true);
			Button = CreateWidget<UCommonRotator>(World, UCommonRotator::StaticClass());
			const TSharedRef<int32> Clicks = MakeShared<int32>(0);
			Button->OnClicked().AddLambda([Clicks]() { ++*Clicks; });

			RebuildStructurally(*Button);
			TestTrue(TEXT("fixture: the rebuild without a host gave the button the new tree"),
				Button->WidgetTree->RootWidget && Button->WidgetTree->RootWidget->GetFName() == TEXT("Added"));
			ButtonSlate = Button->TakeWidget();

			const UCommonButtonInternalBase* RootButton = Cast<UCommonButtonInternalBase>(Button->WidgetTree->RootWidget);
			TestTrue(TEXT("the root widget is an internal root button"), RootButton != nullptr);
			TestTrue(TEXT("the internal root button holds the new tree's root"),
				RootButton && RootButton->GetChildrenCount() == 1 && RootButton->GetChildAt(0)->GetFName() == TEXT("Added"));
			TestTrue(TEXT("the internal root button takes a Slate click"), ClickRootButton(*Button));
			TestEqual(TEXT("clicks that reach the button's OnClicked"), *Clicks, 1);
		});

		It("moves the native listeners that a parent bound on a compiled button to the reinstanced button", [this]()
		{
			Button = CreateWidget<UCommonRotator>(World, UCommonRotator::StaticClass());
			ButtonSlate = Button->TakeWidget();
			Button->SetIsSelectable(true);
			const TSharedRef<int32> Disables = MakeShared<int32>(0);
			const TSharedRef<int32> SelectionChanges = MakeShared<int32>(0);
			Button->OnDisabled().AddWeakLambda(Stack, [Disables]() { ++*Disables; });
			Button->OnIsSelectedChanged().AddWeakLambda(Stack, [SelectionChanges](bool) { ++*SelectionChanges; });

			UCommonRotator* OldButton = Button;
			Button = Reinstance(*Button, *Stack);
			Button->SetIsEnabled(false);
			Button->SetIsSelected(true, false);

			TestEqual(TEXT("disable events of the reinstanced button that reach the parent's listener"), *Disables, 1);
			TestEqual(TEXT("selection changes of the reinstanced button that reach the parent's listener"), *SelectionChanges, 1);
			TestFalse(TEXT("the replaced button keeps no disable listener"), OldButton->OnDisabled().IsBound());
		});

		It("tears its tabs down as a tab list rebuild does during a structural rebuild, then selects the kept tab", [this]()
		{
			MakeConcrete(*UCommonTabListWidgetBase::StaticClass());
			TabList = CreateWidget<UCommonTabListWidgetBase>(World, UCommonTabListWidgetBase::StaticClass());
			TabListSlate = TabList->TakeWidget();
			TabList->RegisterTab(TEXT("TabA"), UCommonRotator::StaticClass(), nullptr);
			TabList->RegisterTab(TEXT("TabB"), UCommonRotator::StaticClass(), nullptr);
			TestTabSelection(*TabList, TEXT("TabB"));

			// Subclasses keep per-tab data, such as tab labels, through removals that happen while the list rebuilds
			const TSharedRef<TArray<bool>> RebuildingAtRemoval = MakeShared<TArray<bool>>();
			const FDelegateHandle Handle = TabList->OnContainedWidgetRemoved().AddLambda([this, RebuildingAtRemoval](UWidget&)
			{
				RebuildingAtRemoval->Add(TabList->*GLiveRebuildTestIsRebuildingList);
			});
			RebuildStructurally(*TabList);
			TabList->OnContainedWidgetRemoved().Remove(Handle);

			TestEqual(TEXT("tab buttons the rebuild removed"), RebuildingAtRemoval->Num(), 2);
			TestFalse(TEXT("every removal happens while the list rebuilds"), RebuildingAtRemoval->Contains(false));
			TestFalse(TEXT("the list no longer rebuilds once the live rebuild is done"), TabList->*GLiveRebuildTestIsRebuildingList);
			TestEqual(TEXT("tabs after the structural rebuild"), TabList->GetTabCount(), 2);
			TestEqual(TEXT("the active tab after the structural rebuild"), TabList->GetActiveTab(), FName(TEXT("TabB")));
			const UCommonButtonBase* TabB = TabList->GetTabButtonBaseByID(TEXT("TabB"));
			TestTrue(TEXT("the kept tab's button is selected"), TabB && TabB->GetSelected());
		});
	});

	Describe("after a compile that replaces an active widget, its active nested widgets or its activation settings", [this]()
	{
		It("undoes the replaced widget's activation input without a deactivation event", [this]()
		{
			UCommonActivatableWidget* OldWidget = Pushed;
			UCommonActivatableWidget* NewWidget = Reinstance(*Pushed, *Stack);

			TestFalse(TEXT("the replaced widget's activation is undone"), OldWidget->IsActivated());
			TestTrue(TEXT("the reinstanced widget is active"), NewWidget->IsActivated());
			TestEqual(TEXT("activation events, from the reinstanced widget's activation work"), Events.Activations, 1);
			TestEqual(TEXT("deactivation events"), Events.Deactivations, 0);
		});

		It("undoes the activation input of an active nested widget that the compile made garbage, and activates its replacement", [this]()
		{
			UWidgetTree* NestedRootTree = NewObject<UWidgetTree>(GetTransientPackage());
			BuildNestedRootTree(*NestedRootTree);
			Pushed->ReinitializeFromWidgetTree(NestedRootTree, TMap<FName, UWidget*>());
			UCommonActivatableWidget* OldNested = Pushed->WidgetTree->FindWidget<UCommonActivatableWidget>(TEXT("Nested"));
			if (!TestNotNull(TEXT("setup: the nested widget"), OldNested))
			{
				return;
			}
			OldNested->ActivateWidget();

			UCommonActivatableWidget* NewWidget = ReinstanceAsCompile(*Pushed, *Stack, DetachedTrees, BuildNestedRootTree);
			const UCommonActivatableWidget* NewNested = NewWidget->WidgetTree->FindWidget<UCommonActivatableWidget>(TEXT("Nested"));

			TestFalse(TEXT("the replaced nested widget's activation is undone"), OldNested->IsActivated());
			TestTrue(TEXT("the rebuilt nested widget is active"), NewNested && NewNested->IsActivated());
		});

		It("activates again an active widget nested in a plain user widget of the reinstanced widget", [this]()
		{
			UCommonActivatableWidget* Compiled = ReinstanceAsCompile(*Pushed, *Stack, DetachedTrees, BuildNestedInUserWidgetTree);
			UCommonActivatableWidget* OldNested = FindNestedInUserWidget(*Compiled);
			if (!TestNotNull(TEXT("setup: the widget nested in the plain user widget"), OldNested))
			{
				return;
			}
			OldNested->ActivateWidget();

			UCommonActivatableWidget* NewWidget = ReinstanceAsCompile(*Compiled, *Stack, DetachedTrees, BuildNestedInUserWidgetTree);
			const UCommonActivatableWidget* NewNested = FindNestedInUserWidget(*NewWidget);

			TestTrue(TEXT("the rebuilt nested widget is drawn and active"), NewNested && GetHost(*NewNested).IsValid() && NewNested->IsActivated());
		});

		It("runs the activation once when a compile makes an inactive widget auto-activating", [this]()
		{
			UCommonActivatableWidget* Inactive = CreateWidget<UCommonActivatableWidget>(World, UCommonActivatableWidget::StaticClass());
			TSharedPtr<SWidget> InactiveSlate = Inactive->TakeWidget();
			const TSharedRef<int32> Activations = MakeShared<int32>(0);
			Inactive->OnActivated().AddLambda([Activations]() { ++*Activations; });

			const FBoolProperty* AutoActivate = FindFProperty<FBoolProperty>(UCommonActivatableWidget::StaticClass(), TEXT("bAutoActivate"));
			UCommonActivatableWidget* NewWidget = Reinstance<UCommonActivatableWidget>(*Inactive, *Stack, nullptr,
				[AutoActivate](UCommonActivatableWidget& Replacement)
				{
					AutoActivate->SetPropertyValue_InContainer(&Replacement, true);
				});

			TestTrue(TEXT("the reinstanced widget is active"), NewWidget->IsActivated());
			TestEqual(TEXT("activation events"), *Activations, 1);
			InactiveSlate.Reset();
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
