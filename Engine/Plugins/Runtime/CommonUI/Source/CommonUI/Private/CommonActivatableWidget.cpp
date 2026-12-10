// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CommonActivatableWidget.h"
#include "Blueprint/WidgetTree.h"
#include "CommonInputSettings.h"
#include "CommonUIPrivate.h"
#include "CommonUITypes.h"
#include "Engine/GameInstance.h"
#include "EnhancedInputDeveloperSettings.h"
#include "EnhancedInputSubsystems.h"
#include "InputMappingContext.h"
#include "Input/CommonUIInputTypes.h"
#include "Input/UIActionBinding.h"
#include "Input/UIActionRouterTypes.h"
#include "ICommonInputModule.h"
#include "Slate/SObjectWidget.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/CommonActivatableWidgetContainer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CommonActivatableWidget)

//////////////////////////////////////////////////////////////////////////

static bool bWarnDesiredFocusNotImplemented = false;
static FAutoConsoleVariableRef CVarWarnDesiredFocusNotImplemented(
	TEXT("CommonUI.Debug.WarnDesiredFocusNotImplemented"),
	bWarnDesiredFocusNotImplemented,
	TEXT("Warn when a widget is activated without GetDesiredFocus implemented."));

static bool bKeepSharedInputModeTags = false;
static FAutoConsoleVariableRef CVarKeepSharedInputModeTags(
	TEXT("CommonUI.KeepSharedInputModeTags"),
	bKeepSharedInputModeTags,
	TEXT("If enabled, activatable widgets count the input mode tags they add or remove per local player, and a deactivating widget restores or clears a tag only when no other active widget still removes or adds it."));

namespace UE::CommonUI::Private
{
	/** Input mode tags one active widget counted on activation, and the local player it counted them for. */
	struct FInputModeTagRegistration
	{
		TObjectKey<ULocalPlayer> LocalPlayer;
		FGameplayTagContainer Added;
		FGameplayTagContainer Removed;
	};

	/** How many active widgets of one local player add or remove each input mode tag. */
	struct FInputModeTagCounts
	{
		TMap<FGameplayTag, int32> Added;
		TMap<FGameplayTag, int32> Removed;
	};

	static TMap<TObjectKey<UCommonActivatableWidget>, FInputModeTagRegistration> InputModeTagRegistrations;
	static TMap<TObjectKey<ULocalPlayer>, FInputModeTagCounts> InputModeTagCounts;

	static void RegisterInputModeTags(const UCommonActivatableWidget* Widget, const ULocalPlayer* LocalPlayer, const FGameplayTagContainer& TagsToAdd, const FGameplayTagContainer& TagsToRemove)
	{
		// A widget that reactivates during its own deactivation is still registered
		if (InputModeTagRegistrations.Contains(Widget))
		{
			return;
		}

		FInputModeTagRegistration& Registration = InputModeTagRegistrations.Add(Widget, FInputModeTagRegistration{ LocalPlayer, TagsToAdd, TagsToRemove });

		// Activation applies removals after additions, so a tag in both lists counts only as removed
		Registration.Added.RemoveTags(TagsToRemove);

		FInputModeTagCounts& Counts = InputModeTagCounts.FindOrAdd(LocalPlayer);
		for (const FGameplayTag& Tag : Registration.Added)
		{
			++Counts.Added.FindOrAdd(Tag);
		}

		for (const FGameplayTag& Tag : Registration.Removed)
		{
			++Counts.Removed.FindOrAdd(Tag);
		}
	}

	static void ReleaseInputModeTag(TMap<FGameplayTag, int32>& Counts, const FGameplayTag& Tag)
	{
		if (int32* Count = Counts.Find(Tag))
		{
			if (--(*Count) <= 0)
			{
				Counts.Remove(Tag);
			}
		}
	}

	static void UnregisterInputModeTags(const UCommonActivatableWidget* Widget)
	{
		FInputModeTagRegistration Registration;
		if (InputModeTagRegistrations.RemoveAndCopyValue(Widget, Registration))
		{
			if (FInputModeTagCounts* Counts = InputModeTagCounts.Find(Registration.LocalPlayer))
			{
				for (const FGameplayTag& Tag : Registration.Added)
				{
					ReleaseInputModeTag(Counts->Added, Tag);
				}

				for (const FGameplayTag& Tag : Registration.Removed)
				{
					ReleaseInputModeTag(Counts->Removed, Tag);
				}

				if (Counts->Added.IsEmpty() && Counts->Removed.IsEmpty())
				{
					InputModeTagCounts.Remove(Registration.LocalPlayer);
				}
			}
		}
	}

#if WITH_EDITOR
	/** Slate release listeners of an activatable widget a live rebuild destructed, kept from its release for the widget rebuilt in its host. */
	struct FLiveRebuildHandOver
	{
		TWeakPtr<SObjectWidget> Host;
		FSimpleMulticastDelegate OnSlateReleased;

		/** Name paths of the active activatable widgets in the destructed widget's tree and its nested trees, activated again after the rebuild. */
		TSet<FString> ActivatedNestedWidgets;

		/** Whether the destructed widget was active, so a replacement that Construct activated does not run its activation again. */
		bool bWasActivated = false;
	};

	/** Hand-overs by the destructed widget; the rebuilt widget finds its own by host, since a compile rebuilds a reinstanced object. */
	static TMap<TObjectKey<UCommonActivatableWidget>, FLiveRebuildHandOver> LiveRebuildHandOvers;

	/** Widgets that a compile reinstanced during a live rebuild, by the widget each one replaced, while the replaced widget exists. */
	static TMap<TObjectKey<UCommonActivatableWidget>, TWeakObjectPtr<UCommonActivatableWidget>> LiveRebuildReplacements;

	static TObjectKey<UCommonActivatableWidget> FindLiveRebuildHandOver(const TSharedPtr<SObjectWidget>& Host)
	{
		for (const TPair<TObjectKey<UCommonActivatableWidget>, FLiveRebuildHandOver>& HandOver : LiveRebuildHandOvers)
		{
			if (Host && HandOver.Value.Host.HasSameObject(Host.Get()))
			{
				return HandOver.Key;
			}
		}
		return TObjectKey<UCommonActivatableWidget>();
	}

	const UCommonActivatableWidget* FindOuterReplacedByLiveRebuild(const UCommonActivatableWidget& Widget)
	{
		const UCommonActivatableWidget* Outer = Widget.GetTypedOuter<UCommonActivatableWidget>();
		for (; Outer; Outer = Outer->GetTypedOuter<UCommonActivatableWidget>())
		{
			if (!IsValid(Outer) && LiveRebuildHandOvers.Contains(Outer))
			{
				return Outer;
			}
		}
		return nullptr;
	}

	/** Calls Visit with each widget in Tree and in the trees of the user widgets in it, and the names on the way from Tree to the widget. */
	static void ForEachNestedWidget(const UWidgetTree& Tree, const FString& PathPrefix, TFunctionRef<void(UWidget&, const FString&)> Visit)
	{
		Tree.ForEachWidget([&PathPrefix, &Visit](UWidget* Widget)
		{
			const FString Path = PathPrefix + Widget->GetName();
			Visit(*Widget, Path);
			const UUserWidget* UserWidget = Cast<UUserWidget>(Widget);
			if (UserWidget && UserWidget->WidgetTree)
			{
				ForEachNestedWidget(*UserWidget->WidgetTree, Path + TEXT("."), Visit);
			}
		});
	}

	/** The path ForEachNestedWidget passes for Widget from the tree of Owner, through the user widgets whose trees own Widget. */
	static FString GetNestedWidgetPath(const UWidget& Widget, const UUserWidget& Owner)
	{
		FString Path = Widget.GetName();
		const UUserWidget* PathOwner = Widget.GetTypedOuter<UUserWidget>();
		for (; PathOwner && PathOwner != &Owner; PathOwner = PathOwner->GetTypedOuter<UUserWidget>())
		{
			Path = PathOwner->GetName() + TEXT(".") + Path;
		}
		return Path;
	}
#endif
}

//////////////////////////////////////////////////////////////////////////

UCommonActivatableWidget::FActivatableWidgetRebuildEvent UCommonActivatableWidget::OnRebuilding;
#if WITH_EDITOR
UCommonActivatableWidget::FOnActivationChangedGlobal UCommonActivatableWidget::OnAnyActivationChanged;
#endif

void UCommonActivatableWidget::NativeConstruct()
{
	Super::NativeConstruct();

	if (bIsBackHandler)
	{
		if (CommonUI::IsEnhancedInputSupportEnabled() && ICommonInputModule::GetSettings().GetEnhancedInputBackAction())
		{
			FBindUIActionArgs BindArgs(ICommonInputModule::GetSettings().GetEnhancedInputBackAction(), FSimpleDelegate::CreateUObject(this, &UCommonActivatableWidget::HandleBackAction));
			BindArgs.bDisplayInActionBar = bIsBackActionDisplayedInActionBar;
			BindArgs.OverrideDisplayName = OverrideBackActionDisplayName;

			DefaultBackActionHandle = RegisterUIActionBinding(BindArgs);
		}
		else
		{
			FBindUIActionArgs BindArgs(ICommonInputModule::GetSettings().GetDefaultBackAction(), FSimpleDelegate::CreateUObject(this, &UCommonActivatableWidget::HandleBackAction));
			BindArgs.bDisplayInActionBar = bIsBackActionDisplayedInActionBar;
			BindArgs.OverrideDisplayName = OverrideBackActionDisplayName;

			DefaultBackActionHandle = RegisterUIActionBinding(BindArgs);
		}
	}

	if (bAutoActivate)
	{
		UE_LOGF(LogCommonUI, Verbose, "[%ls] auto-activated", *GetName());
		ActivateWidget();
	}

#if WITH_EDITOR
	if (UUserWidget::IsLiveRebuildInProgress(this))
	{
		FinishLiveRebuild();
	}
#endif
}

void UCommonActivatableWidget::NativeDestruct()
{
#if WITH_EDITOR
	// A live rebuild keeps the widget active and its place in containers and the action router
	if (UUserWidget::IsLiveRebuildInProgress(this))
	{
		HandOverToLiveRebuild();
	}
	// A nested widget that a compile made garbage with the widget it replaced undoes only its input setup, and ReplaceWidget drops its node
	else if (const UCommonActivatableWidget* ReplacedOuter = UE::CommonUI::Private::FindOuterReplacedByLiveRebuild(*this))
	{
		// The rebuilt outer activates the nested widget again, which the tree the replaced outer holds may no longer reach
		if (bIsActive)
		{
			UE::CommonUI::Private::LiveRebuildHandOvers.FindChecked(ReplacedOuter).ActivatedNestedWidgets.Add(
				UE::CommonUI::Private::GetNestedWidgetPath(*this, *ReplacedOuter));
		}
		ReleaseActivationInput();
		UE_LOGF(LogCommonUI, Verbose, "[%ls] destructed inside a replaced widget without a deactivation", *GetName());
	}
	else
#endif
	if (UGameInstance* GameInstance = GetGameInstance<UGameInstance>())
	{
		// Deactivations might rely on members of the game instance to validly run.
		// If there's no game instance, any cleanup done in Deactivation will be irrelevant; we're shutting down the game
		DeactivateWidget();
	}
	Super::NativeDestruct();

#if WITH_EDITOR
	// The action router node still represents a widget that a compile replaced; the rebuilt widget removes this binding once the node represents it
	if (UUserWidget::IsLiveRebuildInProgress(this) && !IsValid(this))
	{
		return;
	}
#endif

	if (DefaultBackActionHandle.IsValid())
	{
		DefaultBackActionHandle.Unregister();
	}
}

UWidget* UCommonActivatableWidget::GetDesiredFocusTarget() const
{
	return NativeGetDesiredFocusTarget();
}

void UCommonActivatableWidget::ClearFocusRestorationTarget()
{
	if (TSharedPtr<FActivatableTreeNode> PinnedTreeNode = InputTreeNode.Pin())
	{
		PinnedTreeNode->ClearFocusRestorationTarget();
	}
}

TOptional<FActivationMetadata> UCommonActivatableWidget::GetActivationMetadata() const
{
	return TOptional<FActivationMetadata>();
}

UWidget* UCommonActivatableWidget::NativeGetDesiredFocusTarget() const
{
	// Prioritize BP implementation of this function.
	UWidget* DesiredFocusTarget = BP_GetDesiredFocusTarget();

	if (!DesiredFocusTarget)
	{
		// BP didn't specify focus target, fallback to DesiredFocusWidget property on UserWidget.
		DesiredFocusTarget = GetDesiredFocusWidget();
	}

	return DesiredFocusTarget;
}

TOptional<FUIInputConfig> UCommonActivatableWidget::GetDesiredInputConfig() const
{
	// Check if there is a BP implementation for input configs
	if (GetClass()->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UCommonActivatableWidget, BP_GetDesiredInputConfig)))
	{
		return BP_GetDesiredInputConfig();
	}

	// No particular config is desired by default
	return TOptional<FUIInputConfig>();
}

void UCommonActivatableWidget::RequestRefreshFocus()
{
	OnRequestRefreshFocusEvent.Broadcast();
}

void UCommonActivatableWidget::ActivateWidget()
{
	if (!bIsActive)
	{
		InternalProcessActivation();
	}
}

void UCommonActivatableWidget::InternalProcessActivation()
{
	UE_LOGF(LogCommonUI, Verbose, "[%ls] -> Activated", *GetName());

	bIsActive = true;
#if WITH_EDITOR
	OnAnyActivationChanged.Broadcast(*this, true);
#endif
	NativeOnActivated();
}

void UCommonActivatableWidget::DeactivateWidget()
{
	if (bIsActive)
	{
		InternalProcessDeactivation();
	}
}

void UCommonActivatableWidget::SetBindVisibilities(ESlateVisibility OnActivatedVisibility, ESlateVisibility OnDeactivatedVisibility, bool bInAllActive)
{
	ActivatedBindVisibility = OnActivatedVisibility;
	DeactivatedBindVisibility = OnDeactivatedVisibility;
	bAllActive = bInAllActive;
}

void UCommonActivatableWidget::BindVisibilityToActivation(UCommonActivatableWidget* ActivatableWidget)
{
	if (ActivatableWidget && !VisibilityBoundWidgets.Contains(ActivatableWidget))
	{
		VisibilityBoundWidgets.Add(ActivatableWidget);
		ActivatableWidget->OnActivated().AddUObject(this, &UCommonActivatableWidget::HandleVisibilityBoundWidgetActivations);
		ActivatableWidget->OnDeactivated().AddUObject(this, &UCommonActivatableWidget::HandleVisibilityBoundWidgetActivations);

		HandleVisibilityBoundWidgetActivations();
	}
}

void UCommonActivatableWidget::InternalProcessDeactivation()
{
	UE_LOGF(LogCommonUI, Verbose, "[%ls] -> Deactivated", *GetName());

	bIsActive = false;
#if WITH_EDITOR
	OnAnyActivationChanged.Broadcast(*this, false);
#endif
	NativeOnDeactivated();
}

TWeakPtr<FActivatableTreeNode> UCommonActivatableWidget::GetInputTreeNode() const
{
	return InputTreeNode;
}

void UCommonActivatableWidget::RegisterInputTreeNode(const TSharedPtr<FActivatableTreeNode>& OwnerNode)
{
	InputTreeNode = OwnerNode;
}

void UCommonActivatableWidget::ClearActiveHoldInputs()
{
	if (InputTreeNode.IsValid())
	{
		TSharedPtr<FActivatableTreeNode> Node = InputTreeNode.Pin();
		if (Node->HasHoldBindings())
		{
			// Iterate a copy: the progress callbacks can unregister bindings, which removes them from the node while we loop
			const TArray<FUIActionBindingHandle> NodeActionBindings = Node->GetActionBindings();
			for (const FUIActionBindingHandle& Handle : NodeActionBindings)
			{
				const TSharedPtr<FUIActionBinding>& UIActionBinding = FUIActionBinding::FindBinding(Handle);
				if (UIActionBinding.IsValid() && UIActionBinding->IsHoldActive())
				{
					// Holds started under this node end with it, even for bindings a callback moved or removed meanwhile
					UIActionBinding->CancelHold();
					UIActionBinding->OnHoldActionProgressed.Broadcast(0.0f);
				}
			}
		}
	}
}

TObjectPtr<UCommonInputActionDomain> UCommonActivatableWidget::GetCalculatedActionDomain()
{
	if (CalculatedActionDomainCache.IsSet())
	{
		return CalculatedActionDomainCache.GetValue().Get();
	}

	const ULocalPlayer* OwningLocalPlayer = GetOwningLocalPlayer();
	TSharedPtr<SWidget> CurrentWidget = GetCachedWidget();
	while (CurrentWidget)
	{
		if (CurrentWidget->GetMetaData<FCommonActivatableSlateMetaData>().IsValid())
		{
			const TSharedPtr<ICommonInputActionDomainMetaData> Metadata = CurrentWidget->GetMetaData<ICommonInputActionDomainMetaData>();
			if (Metadata.IsValid())
			{
				UCommonInputActionDomain* ActionDomain = Metadata->ActionDomain.Get();
				CalculatedActionDomainCache = ActionDomain;
				return ActionDomain;
			}

			if (UCommonActivatableWidget* CurrentActivatable = Cast<UCommonActivatableWidget>(StaticCastSharedPtr<SObjectWidget>(CurrentWidget)->GetWidgetObject()))
			{
				if (CurrentActivatable->bOverrideActionDomain)
				{
					UCommonInputActionDomain* CurrentActionDomain = CurrentActivatable->GetOwningLocalPlayer() == OwningLocalPlayer ? CurrentActivatable->ActionDomainOverride.Get() : nullptr;
					CalculatedActionDomainCache = CurrentActionDomain;
					return CurrentActionDomain;
				}
			}
		}

		CurrentWidget = CurrentWidget->GetParentWidget();
	}

	CalculatedActionDomainCache = nullptr;
	return nullptr;
}

void UCommonActivatableWidget::ResetCalculatedActionDomainCache()
{
	CalculatedActionDomainCache.Reset();
}

TSharedRef<SWidget> UCommonActivatableWidget::RebuildWidget()
{
	// Note: the scoped builder guards against design-time so we don't need to here (as it'd make the scoped lifetime more awkward to leverage)
	//FScopedActivatableTreeBuilder ScopedBuilder(*this);
	if (!IsDesignTime())
	{
#if WITH_EDITOR
		// The action router finds the node to keep through the listeners taken over here
		if (UUserWidget::IsLiveRebuildInProgress(this))
		{
			TakeOverFromLiveRebuild();
		}
#endif
		OnRebuilding.Broadcast(*this);
	}
	
	return Super::RebuildWidget();
}

void UCommonActivatableWidget::OnWidgetRebuilt()
{
	Super::OnWidgetRebuilt();

	TSharedPtr<SObjectWidget> GCWidget = MyGCWidget.Pin();
	if (GCWidget.IsValid() && !GCWidget->GetMetaData<FCommonActivatableSlateMetaData>().IsValid())
	{
		GCWidget->AddMetadata(MakeShared<FCommonActivatableSlateMetaData>());
	}
}

void UCommonActivatableWidget::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	OnSlateReleased().Broadcast();
}

#if WITH_EDITOR
void UCommonActivatableWidget::HandOverToLiveRebuild()
{
	UE::CommonUI::Private::FLiveRebuildHandOver& HandOver = UE::CommonUI::Private::LiveRebuildHandOvers.Add(this);
	HandOver.Host = MyGCWidget;
	HandOver.OnSlateReleased = MoveTemp(OnSlateReleasedEvent);
	HandOver.bWasActivated = bIsActive;
	if (WidgetTree)
	{
		UE::CommonUI::Private::ForEachNestedWidget(*WidgetTree, FString(), [&HandOver](UWidget& Widget, const FString& Path)
		{
			const UCommonActivatableWidget* Nested = Cast<UCommonActivatableWidget>(&Widget);
			if (Nested && Nested->IsActivated())
			{
				HandOver.ActivatedNestedWidgets.Add(Path);
			}
		});
	}
}

void UCommonActivatableWidget::TakeOverFromLiveRebuild()
{
	using namespace UE::CommonUI::Private;
	const TObjectKey<UCommonActivatableWidget> ReplacedKey = FindLiveRebuildHandOver(MyGCWidget.Pin());
	FLiveRebuildHandOver* HandOver = LiveRebuildHandOvers.Find(ReplacedKey);
	if (!HandOver)
	{
		return;
	}

	OnSlateReleasedEvent = MoveTemp(HandOver->OnSlateReleased);

	// A compile reinstanced the widget: its listeners and input bookkeeping move from the replaced object
	UCommonActivatableWidget* ReplacedWidget = ReplacedKey.ResolveObjectPtrEvenIfGarbage();
	if (ReplacedWidget && ReplacedWidget != this)
	{
		InputTreeNode = ReplacedWidget->InputTreeNode;
		OnActivatedEvent = MoveTemp(ReplacedWidget->OnActivatedEvent);
		OnDeactivatedEvent = MoveTemp(ReplacedWidget->OnDeactivatedEvent);
		OnRequestRefreshFocusEvent = MoveTemp(ReplacedWidget->OnRequestRefreshFocusEvent);

		// The bound widgets' activation listeners carry the binder as payload; the reinstancer copies none of the bind state
		VisibilityBoundWidgets = ReplacedWidget->VisibilityBoundWidgets;
		ActivatedBindVisibility = ReplacedWidget->ActivatedBindVisibility;
		DeactivatedBindVisibility = ReplacedWidget->DeactivatedBindVisibility;
		bAllActive = ReplacedWidget->bAllActive;
		for (TWeakObjectPtr<UCommonActivatableWidget>& BoundWidget : VisibilityBoundWidgets)
		{
			// The reinstancer leaves the replaced binder's references as they were, so a bound widget the same compile reinstanced first is found here
			if (const TWeakObjectPtr<UCommonActivatableWidget>* Replacement = LiveRebuildReplacements.Find(BoundWidget.Get(true)))
			{
				BoundWidget = *Replacement;
			}

			UCommonActivatableWidget* Bound = BoundWidget.Get();
			if (Bound && !Bound->OnActivatedEvent.IsBoundToObject(this))
			{
				Bound->OnActivatedEvent.AddUObject(this, &UCommonActivatableWidget::HandleVisibilityBoundWidgetActivations);
				Bound->OnDeactivatedEvent.AddUObject(this, &UCommonActivatableWidget::HandleVisibilityBoundWidgetActivations);
			}
		}

		// Binders that the same compile reinstanced before this widget still name the replaced widget
		for (const TPair<TObjectKey<UCommonActivatableWidget>, TWeakObjectPtr<UCommonActivatableWidget>>& Replacement : LiveRebuildReplacements)
		{
			UCommonActivatableWidget* Binder = Replacement.Value.Get();
			TWeakObjectPtr<UCommonActivatableWidget>* BinderEntry = Binder ? Binder->VisibilityBoundWidgets.FindByPredicate(
				[ReplacedWidget](const TWeakObjectPtr<UCommonActivatableWidget>& Entry) { return Entry.Get(true) == ReplacedWidget; }) : nullptr;
			if (BinderEntry)
			{
				*BinderEntry = this;
				OnActivatedEvent.AddUObject(Binder, &UCommonActivatableWidget::HandleVisibilityBoundWidgetActivations);
				OnDeactivatedEvent.AddUObject(Binder, &UCommonActivatableWidget::HandleVisibilityBoundWidgetActivations);
			}
		}

		for (auto It = LiveRebuildReplacements.CreateIterator(); It; ++It)
		{
			if (!It.Key().ResolveObjectPtrEvenIfGarbage())
			{
				It.RemoveCurrent();
			}
		}
		LiveRebuildReplacements.Add(ReplacedKey, this);
	}
}

void UCommonActivatableWidget::FinishLiveRebuild()
{
	using namespace UE::CommonUI::Private;
	const TObjectKey<UCommonActivatableWidget> ReplacedKey = FindLiveRebuildHandOver(MyGCWidget.Pin());
	FLiveRebuildHandOver HandOver;
	const bool bReinstanced = LiveRebuildHandOvers.RemoveAndCopyValue(ReplacedKey, HandOver) && ReplacedKey != this;
	if (bReinstanced)
	{
		for (TObjectIterator<UCommonActivatableWidgetContainerBase> It; It; ++It)
		{
			It->HandleWidgetReinstanced(*this);
		}

		// The action router node represents this widget now, so the replaced widget's back action leaves it
		UCommonActivatableWidget* ReplacedWidget = ReplacedKey.ResolveObjectPtrEvenIfGarbage();
		if (ReplacedWidget && ReplacedWidget->DefaultBackActionHandle.IsValid())
		{
			ReplacedWidget->DefaultBackActionHandle.Unregister();
		}

		// The replaced widget never deactivated, so its input setup goes before this widget applies its own
		if (ReplacedWidget)
		{
			ReplacedWidget->ReleaseActivationInput();
		}
	}

	// Activation of the nested widgets came from events that the rebuild does not run again
	TArray<UCommonActivatableWidget*> NestedWidgetsToActivate;
	if (WidgetTree && !HandOver.ActivatedNestedWidgets.IsEmpty())
	{
		ForEachNestedWidget(*WidgetTree, FString(), [&HandOver, &NestedWidgetsToActivate](UWidget& Widget, const FString& Path)
		{
			UCommonActivatableWidget* Nested = Cast<UCommonActivatableWidget>(&Widget);
			if (Nested && !Nested->IsActivated() && HandOver.ActivatedNestedWidgets.Contains(Path))
			{
				NestedWidgetsToActivate.AddUnique(Nested);
			}
		});
	}
	for (UCommonActivatableWidget* Nested : NestedWidgetsToActivate)
	{
		Nested->ActivateWidget();
	}

	if (bIsActive)
	{
		// The activation work of the class and its On Activated event, such as the action bindings they register, ran on the replaced object
		if (bReinstanced && HandOver.bWasActivated)
		{
			NativeOnActivated();
		}

		// A visibility bound to other widgets' activation keeps the value its bindings set
		if (!VisibilityBoundWidgets.IsEmpty())
		{
			if (bReinstanced)
			{
				HandleVisibilityBoundWidgetActivations();
			}
		}
		else if (bSetVisibilityOnActivated)
		{
			SetVisibility(ActivatedVisibility);
		}

		// The kept action router node selects its root's leaf and applies its input config again, which the rebuilt widget may change
		const TSharedPtr<FActivatableTreeNode> Node = InputTreeNode.Pin();
		if (bReinstanced && Node)
		{
			Node->RefreshLeafAfterLiveRebuild();
		}
		RequestRefreshFocus();
	}
}

void UCommonActivatableWidget::ReleaseActivationInput()
{
	if (bIsActive)
	{
		bIsActive = false;
		DeactivateMappingContext();
		UpdateInputModeTags();
	}
}
#endif

#if !UE_BUILD_SHIPPING
void UCommonActivatableWidget::WarnIfActivatableMappingContextFilteredOut()
{
	// Do Not Filter contexts are never dropped. Short-circuit before GetInputModeQuery(), which ensures against being called for that option.
	if (!InputMapping || !InputMapping->ShouldFilterMappingByInputMode())
	{
		return;
	}

	// Input-mode filtering must be enabled for the filter to drop anything.
	if (!GetDefault<UEnhancedInputDeveloperSettings>()->bEnableInputModeFiltering)
	{
		return;
	}

	const ULocalPlayer* LocalPlayer = GetOwningLocalPlayer();
	if (!LocalPlayer)
	{
		return;
	}

	const UEnhancedInputLocalPlayerSubsystem* InputSystem = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
	if (!InputSystem)
	{
		return;
	}

	// Same predicate RebuildControlMappings uses to decide whether to apply this context's mappings.
	const FGameplayTagContainer CurrentInputMode = InputSystem->GetInputMode();
	const bool bFilteredOut = !InputMapping->GetInputModeQuery().Matches(CurrentInputMode);
	if (bFilteredOut && !bWarnedInputMappingContextFilteredOut)
	{
		UE_LOGF(LogCommonUI, Warning,
			"[%ls] pushed input mapping context [%ls], but the current input mode [%ls] filters it out — it will stop processing input "
			"while this widget is active. If this widget's input is meant to work in this mode, set the context's Input Mode Filter Options "
			"to Use Custom Query with a query that matches this input mode.",
			*GetName(), *InputMapping->GetName(), *CurrentInputMode.ToString());
	}
	bWarnedInputMappingContextFilteredOut = bFilteredOut;
}
#endif // !UE_BUILD_SHIPPING

void UCommonActivatableWidget::HandleEnhancedInputMappingsRebuilt()
{
#if !UE_BUILD_SHIPPING
	WarnIfActivatableMappingContextFilteredOut();
#endif
}

void UCommonActivatableWidget::NativeOnActivated()
{
	if (ensureMsgf(bIsActive, TEXT("[%s] has called NativeOnActivated, but isn't actually activated! Never call this directly - call ActivateWidget()"), *GetName()))
	{
		if (bSetVisibilityOnActivated)
		{
			SetVisibility(ActivatedVisibility);
			UE_LOGF(LogCommonUI, Verbose, "[%ls] set visibility to [%ls] on activation", *GetName(), *StaticEnum<ESlateVisibility>()->GetDisplayValueAsText(ActivatedVisibility).ToString());
		}

		ActivateMappingContext();
		UpdateInputModeTags();
#if !UE_BUILD_SHIPPING
		if (CommonUI::IsEnhancedInputSupportEnabled() && InputMapping)
		{
			bWarnedInputMappingContextFilteredOut = false;
			if (ULocalPlayer* LocalPlayer = GetOwningLocalPlayer())
			{
				if (UEnhancedInputLocalPlayerSubsystem* InputSystem = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
				{
					InputSystem->ControlMappingsRebuiltDelegate.AddUniqueDynamic(this, &UCommonActivatableWidget::HandleEnhancedInputMappingsRebuilt);
				}
			}
		}
#endif
		BP_OnActivated();
		OnActivated().Broadcast();
		BP_OnWidgetActivated.Broadcast();
	}
}

void UCommonActivatableWidget::NativeOnDeactivated()
{
	if (ensure(!bIsActive))
	{
		if (bSetVisibilityOnDeactivated)
		{
			SetVisibility(DeactivatedVisibility);
			UE_LOGF(LogCommonUI, Verbose, "[%ls] set visibility to [%ls] on deactivation", *GetName(), *StaticEnum<ESlateVisibility>()->GetDisplayValueAsText(DeactivatedVisibility).ToString());
		}

		DeactivateMappingContext();
		UpdateInputModeTags();
#if !UE_BUILD_SHIPPING
		// Stop re-checking now that this widget's context is no longer applied.
		if (ULocalPlayer* LocalPlayer = GetOwningLocalPlayer())
		{
			if (UEnhancedInputLocalPlayerSubsystem* InputSystem = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
			{
				InputSystem->ControlMappingsRebuiltDelegate.RemoveDynamic(this, &UCommonActivatableWidget::HandleEnhancedInputMappingsRebuilt);
			}
		}
		bWarnedInputMappingContextFilteredOut = false;
#endif

		// Cancel any holds that were active
		ClearActiveHoldInputs();

		BP_OnDeactivated();
		OnDeactivated().Broadcast();
		BP_OnWidgetDeactivated.Broadcast();
	}
}

void UCommonActivatableWidget::ActivateMappingContext()
{
	if (CommonUI::IsEnhancedInputSupportEnabled() && InputMapping)
	{
		if (const ULocalPlayer* LocalPlayer = GetOwningLocalPlayer())
		{
			if (UEnhancedInputLocalPlayerSubsystem* InputSystem = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
			{
				InputSystem->AddMappingContext(InputMapping, InputMappingPriority);
			}
		}
	}
}

void UCommonActivatableWidget::DeactivateMappingContext()
{
	if (CommonUI::IsEnhancedInputSupportEnabled() && InputMapping)
	{
		if (const ULocalPlayer* LocalPlayer = GetOwningLocalPlayer())
		{
			if (UEnhancedInputLocalPlayerSubsystem* InputSystem = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
			{
				InputSystem->RemoveMappingContext(InputMapping);
			}
		}
	}
}

void UCommonActivatableWidget::UpdateInputModeTags()
{
	if (!bIsActive)
	{
		// Released even with the CVar off or without a local player, so no count outlives the activation that recorded it
		UE::CommonUI::Private::UnregisterInputModeTags(this);
	}

	if (CommonUI::IsEnhancedInputSupportEnabled() && (!InputModeTagsToAdd.IsEmpty() || !InputModeTagsToRemove.IsEmpty()))
	{
		if (const ULocalPlayer* LocalPlayer = GetOwningLocalPlayer())
		{
			if (UEnhancedInputLocalPlayerSubsystem* InputSystem = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
			{
				if (bIsActive)
				{
					if (bKeepSharedInputModeTags)
					{
						UE::CommonUI::Private::RegisterInputModeTags(this, LocalPlayer, InputModeTagsToAdd, InputModeTagsToRemove);
					}

					if (!InputModeTagsToAdd.IsEmpty())
					{
						InputSystem->AppendTagsToInputMode(InputModeTagsToAdd);
					}

					if (!InputModeTagsToRemove.IsEmpty())
					{
						InputSystem->RemoveTagsFromInputMode(InputModeTagsToRemove);
					}
				}
				else
				{
					FGameplayTagContainer TagsToRestore = InputModeTagsToRemove;
					FGameplayTagContainer TagsToClear = InputModeTagsToAdd;
					if (bKeepSharedInputModeTags)
					{
						if (const UE::CommonUI::Private::FInputModeTagCounts* Counts = UE::CommonUI::Private::InputModeTagCounts.Find(LocalPlayer))
						{
							for (const FGameplayTag& Tag : InputModeTagsToRemove)
							{
								if (Counts->Removed.Contains(Tag))
								{
									TagsToRestore.RemoveTag(Tag);
								}
							}

							for (const FGameplayTag& Tag : InputModeTagsToAdd)
							{
								if (Counts->Added.Contains(Tag))
								{
									TagsToClear.RemoveTag(Tag);
								}
							}
						}
					}

					if (!TagsToRestore.IsEmpty())
					{
						InputSystem->AppendTagsToInputMode(TagsToRestore);
					}

					if (!TagsToClear.IsEmpty())
					{
						InputSystem->RemoveTagsFromInputMode(TagsToClear);
					}
				}
			}
		}
	}
}

bool UCommonActivatableWidget::NativeOnHandleBackAction()
{
	if (bIsBackHandler)
	{
		if (!BP_OnHandleBackAction())
		{
			// Default behavior is unconditional deactivation
			UE_LOGF(LogCommonUI, Verbose, "[%ls] handled back with default implementation. Deactivating immediately.", *GetName());
			DeactivateWidget();
		}
		return true;
	}
	return false;
}

void UCommonActivatableWidget::HandleBackAction()
{
	NativeOnHandleBackAction();
}

void UCommonActivatableWidget::HandleVisibilityBoundWidgetActivations()
{
	ESlateVisibility OldDeactivatedVisibility = DeactivatedBindVisibility;
	OldDeactivatedVisibility = bSetVisibilityOnActivated && IsActivated() ? ActivatedVisibility : OldDeactivatedVisibility;
	OldDeactivatedVisibility = bSetVisibilityOnDeactivated  && !IsActivated() ? DeactivatedVisibility : OldDeactivatedVisibility;

	for (const TWeakObjectPtr<UCommonActivatableWidget>& VisibilityBoundWidget : VisibilityBoundWidgets)
	{
		if (VisibilityBoundWidget.IsValid())
		{
			if (bAllActive)
			{
				if (!VisibilityBoundWidget->IsActivated())
				{
					SetVisibility(OldDeactivatedVisibility);
					return;
				}
			}
			else 
			{
				if (VisibilityBoundWidget->IsActivated())
				{
					SetVisibility(ActivatedBindVisibility);
					return;
				}
			}
		}
	}

	SetVisibility(bAllActive ? ActivatedBindVisibility : OldDeactivatedVisibility);
}

void UCommonActivatableWidget::Reset()
{
	bIsActive = false;

	// Reset skips deactivation, so a reset widget would otherwise hold its input mode tag counts forever
	UE::CommonUI::Private::UnregisterInputModeTags(this);

	BP_OnWidgetActivated.Clear();
	BP_OnWidgetDeactivated.Clear();
}

