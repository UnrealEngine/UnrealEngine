// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Extensions/UIComponent.h"
#include "UObject/ObjectMacros.h"

#include "ButtonEventComponent.generated.h"

#define UE_API COMMONUI_API

class UCommonButtonBase;
class UUserWidget;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnButtonComponentEvent);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnButtonComponentSelectedChanged, bool, bIsSelected);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnButtonComponentBoolEvent, bool, bValue);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnButtonComponentObjectEvent, UObject*, Object);

/**
 * A UIComponent that forwards every event raised by the enclosing UCommonButtonBase
 * to BlueprintAssignable delegates on this component.
 *
 * When the button sits inside a list entry hierarchy, the component also forwards the entry
 * lifecycle events (release, selection, expansion, item object set) from the enclosing
 * IUserListEntry widget, which may be the button itself or an ancestor container WBP.
 *
 * Intended use: attach this component to a widget inside a reusable focus-effect UUserWidget
 * (e.g. an outline image). When that effect widget is placed inside any UCommonButtonBase
 * subclass in the UMG Designer, the component auto-discovers the owning button at runtime
 * via the UObject outer chain and rebroadcasts the button's native FCommonButtonEvent
 * surface as dynamic multicast delegates the effect WBP can bind to in its Event Graph.
 *
 * No per-instance setup is required beyond binding the desired delegates.
 */
UCLASS(MinimalAPI, BlueprintType, Experimental, ClassGroup = "Common UI")
class UButtonEventComponent : public UUIComponent
{
	GENERATED_BODY()

public:
	/** Returns the UCommonButtonBase this component is currently forwarding events from, or nullptr if none was resolved. */
	UFUNCTION(BlueprintCallable, Category = "Button Event")
	UE_API UCommonButtonBase* GetParentButton() const;

	UPROPERTY(BlueprintAssignable, Category = "Button Event|Forwarded Events")
	FOnButtonComponentEvent OnParentClicked;

	UPROPERTY(BlueprintAssignable, Category = "Button Event|Forwarded Events")
	FOnButtonComponentEvent OnParentDoubleClicked;

	UPROPERTY(BlueprintAssignable, Category = "Button Event|Forwarded Events")
	FOnButtonComponentEvent OnParentPressed;

	UPROPERTY(BlueprintAssignable, Category = "Button Event|Forwarded Events")
	FOnButtonComponentEvent OnParentReleased;

	UPROPERTY(BlueprintAssignable, Category = "Button Event|Forwarded Events")
	FOnButtonComponentEvent OnParentHovered;

	UPROPERTY(BlueprintAssignable, Category = "Button Event|Forwarded Events")
	FOnButtonComponentEvent OnParentUnhovered;

	UPROPERTY(BlueprintAssignable, Category = "Button Event|Forwarded Events")
	FOnButtonComponentEvent OnParentFocusReceived;

	UPROPERTY(BlueprintAssignable, Category = "Button Event|Forwarded Events")
	FOnButtonComponentEvent OnParentFocusLost;

	UPROPERTY(BlueprintAssignable, Category = "Button Event|Forwarded Events")
	FOnButtonComponentEvent OnParentLockClicked;

	UPROPERTY(BlueprintAssignable, Category = "Button Event|Forwarded Events")
	FOnButtonComponentEvent OnParentLockDoubleClicked;

	UPROPERTY(BlueprintAssignable, Category = "Button Event|Forwarded Events")
	FOnButtonComponentEvent OnParentEnabled;

	UPROPERTY(BlueprintAssignable, Category = "Button Event|Forwarded Events")
	FOnButtonComponentEvent OnParentDisabled;

	UPROPERTY(BlueprintAssignable, Category = "Button Event|Forwarded Events")
	FOnButtonComponentSelectedChanged OnParentSelectedChanged;

	/** Broadcast when the enclosing list entry is released to the list-view pool. Fires when the parent button or any enclosing UUserWidget ancestor implements IUserListEntry. */
	UPROPERTY(BlueprintAssignable, Category = "Button Event|List Entry Forwarded Events")
	FOnButtonComponentEvent OnParentEntryReleased;

	/** Broadcast when the enclosing list entry's selection state changes. Fires when the parent button or any enclosing UUserWidget ancestor implements IUserListEntry. */
	UPROPERTY(BlueprintAssignable, Category = "Button Event|List Entry Forwarded Events")
	FOnButtonComponentBoolEvent OnParentItemSelectionChanged;

	/** Broadcast when the enclosing list entry's expansion state changes - tree view only. Fires when the parent button or any enclosing UUserWidget ancestor implements IUserListEntry. */
	UPROPERTY(BlueprintAssignable, Category = "Button Event|List Entry Forwarded Events")
	FOnButtonComponentBoolEvent OnParentItemExpansionChanged;

	/** Broadcast when the enclosing list entry is assigned a new UObject item to represent. Fires when the parent button or any enclosing UUserWidget ancestor implements IUserObjectListEntry. */
	UPROPERTY(BlueprintAssignable, Category = "Button Event|List Entry Forwarded Events")
	FOnButtonComponentObjectEvent OnParentListItemObjectSet;

	/** Returns true when the parent button currently has focus from any user. False if no parent button was resolved. */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Button Event|State")
	UE_API bool IsFocused() const;

	/** Returns the parent button's selected state. False if no parent button was resolved. */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Button Event|State")
	UE_API bool IsSelected() const;

	/** Returns the parent button's UWidget::GetIsEnabled() state - pairs with OnParentEnabled/OnParentDisabled. False if no parent button was resolved. */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Button Event|State")
	UE_API bool IsEnabled() const;

	/** Returns the parent button's CommonButton interaction-enabled state (the "soft disable" - focusable/hoverable but click-suppressed). False if no parent button was resolved. */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Button Event|State")
	UE_API bool IsInteractionEnabled() const;

	/** Returns the parent button's hovered state. False if no parent button was resolved. */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Button Event|State")
	UE_API bool IsHovered() const;

	/** Returns the parent button's pressed state. False if no parent button was resolved. */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Button Event|State")
	UE_API bool IsPressed() const;

	/** Returns the parent button's locked state. False if no parent button was resolved. */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Button Event|State")
	UE_API bool IsLocked() const;

protected:
	//~ Begin UUIComponent Interface
	UE_API virtual void OnConstruct() override;
	UE_API virtual void OnDestruct() override;
	//~ End UUIComponent Interface

private:
	UE_API void HandleParentClicked();
	UE_API void HandleParentDoubleClicked();
	UE_API void HandleParentPressed();
	UE_API void HandleParentReleased();
	UE_API void HandleParentHovered();
	UE_API void HandleParentUnhovered();
	UE_API void HandleParentFocusReceived();
	UE_API void HandleParentFocusLost();
	UE_API void HandleParentLockClicked();
	UE_API void HandleParentLockDoubleClicked();
	UE_API void HandleParentEnabled();
	UE_API void HandleParentDisabled();
	UE_API void HandleParentSelectedChanged(bool bIsSelected);
	UE_API void HandleParentEntryReleased();
	UE_API void HandleParentItemSelectionChanged(bool bIsSelected);
	UE_API void HandleParentItemExpansionChanged(bool bIsExpanded);
	UE_API void HandleParentListItemObjectSet(UObject* ListItemObject);

	/** Cached owning UCommonButtonBase resolved during OnConstruct via the UUserWidget-ancestor walk. */
	TWeakObjectPtr<UCommonButtonBase> ParentButton;

	/**
	 * Cached owning IUserListEntry-implementing UUserWidget resolved during OnConstruct. May be the
	 * same widget as ParentButton (entry-button case, e.g. UFortItemListEntryButton) or a strict
	 * ancestor (button nested inside an entry container WBP). nullptr when the component is not
	 * inside a list entry hierarchy. Used by OnDestruct to find the UListEntryEventExtension host
	 * for cleanup since the extension does not necessarily live on the button itself.
	 */
	TWeakObjectPtr<UUserWidget> ParentEntryWidget;
};

#undef UE_API
