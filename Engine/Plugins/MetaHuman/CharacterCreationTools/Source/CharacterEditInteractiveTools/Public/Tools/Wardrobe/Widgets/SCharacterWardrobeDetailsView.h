// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Delegates/IDelegateInstance.h"
#include "StructUtils/StructView.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

// Slate
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API CHARACTEREDITINTERACTIVETOOLS_API

class FEditPropertyChain;
class FScopedTransaction;
class IDetailsView;
class SVerticalBox;
class UCharacterWardrobeItemState;
class UCharacterWardrobeTool;
class UPropertyBag;
struct FInstancedPropertyBag;
struct FMetaHumanPaletteItemKey;
struct FPropertyChangedEvent;

/**
 * Details panel shown alongside the wardrobe browser while the Wardrobe tool is active. Mirrors MetaHuman
 * Creator's Costume tool view: one collapsible IDetailsView per worn item, bound to that item's
 * UCharacterWardrobeItemState so the item's override InstanceParameters bag expands inline
 * (ShowOnlyInnerProperties). Editing a value writes back through the host tool: interactive changes (mid-drag)
 * go to UCharacterWardrobeTool::PreviewInstanceParameters for an immediate, unpersisted preview, and the final
 * change commits through UCharacterWardrobeTool::SetInstanceParameters, so all persistence stays centralised in
 * the tool. One transaction is held open across the interaction so a drag is a single undo step.
 *
 * Refreshes when the tool broadcasts OnChanged, but only
 * rebuilds the panels when the worn item set or a parameter layout actually changes - editing a value leaves
 * the widgets in place so open editors (notably the colour picker) survive the write-back.
 *
 * Holds no collection / pipeline state of its own - a pure view over the host tool's item states.
 */
class SCharacterWardrobeDetailsView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCharacterWardrobeDetailsView)
		{}

	SLATE_END_ARGS()

	/**
	 * Both are defined out of line, and must stay that way: ParameterEditTransaction holds a forward-declared
	 * type, so its deleter can only be instantiated where that type is complete. Declaring them here keeps
	 * FScopedTransaction's header (and with it a private UnrealEd dependency) out of this public header.
	 */
	UE_API SCharacterWardrobeDetailsView();
	UE_API virtual ~SCharacterWardrobeDetailsView() override;

	/** Constructs the view around the host wardrobe model (may be null while it is unresolved). */
	UE_API void Construct(const FArguments& InArgs, UCharacterWardrobeTool* InWardrobeTool);

	//~Begin SWidget interface
	UE_API virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	//~End SWidget interface

private:
	/** Rebuilds one collapsible IDetailsView per item from the tool's current ItemStates. */
	void RebuildPanels();

	/** Requests a deferred rebuild (safe to call from within a details-view callback); runs on Tick. */
	void RequestRefresh(FConstStructView Payload);

	/**
	 * Routes an edit of one of our item states back through the tool: previews interactive changes and commits
	 * the final one. Bound to FCoreUObjectDelegates::OnObjectPropertyChanged because a details view reports
	 * mid-drag edits only through that delegate (OnFinishedChangingProperties fires on release alone).
	 */
	void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent);

	/** Capture the exact bag entry before nested edits lose their property-chain context. */
	void OnPreObjectPropertyChanged(UObject* Object, const FEditPropertyChain& PropertyChain);

	/**
	 * Builds a single-property bag holding the edited parameter's current value, so only that parameter becomes
	 * an override and its siblings keep their assembly defaults. False if the edit doesn't map to a bag entry.
	 */
	bool BuildChangedParameterBag(const UCharacterWardrobeItemState& ItemState, const FPropertyChangedEvent& PropertyChangedEvent, FInstancedPropertyBag& OutParameterBag, FName& OutParameterName) const;

	/** The item's unique key within the Collection (the terminal entry of its palette path). */
	FMetaHumanPaletteItemKey ResolveItemKey(const UCharacterWardrobeItemState& ItemState) const;

	/** The host-owned wardrobe model this view edits. Weak: the interactive tool owns its lifetime. */
	TWeakObjectPtr<UCharacterWardrobeTool> WardrobeToolWeak;

	/** Handle for the tool's OnChanged binding, removed on destruction. */
	FDelegateHandle OnChangedHandle;

	/** Container holding one collapsible details panel per item; rebuilt by RebuildPanels. */
	TSharedPtr<SVerticalBox> PanelsBox;

	/** The per-item detail views, kept alive for the lifetime of the current panel set. */
	TArray<TSharedPtr<IDetailsView>> DetailViews;

	/** Parameter identity retained across interactive post-change events, without borrowing bag memory. */
	TMap<FObjectKey, FName> EditedParameterNames;

	/** The parameter bag layout each detail view was built for, parallel to DetailViews. */
	TArray<TWeakObjectPtr<const UPropertyBag>> BoundParameterLayouts;

	/** Set by RequestRefresh, consumed on the next Tick to rebuild once at a safe point. */
	bool bRefreshRequested = false;

	/**
	 * True while this view is writing an edit back through the tool. The write broadcasts OnChanged, and
	 * honouring that would tear down the very widget the user is still interacting with, so refresh requests
	 * originating from our own edit are ignored.
	 */
	bool bIsApplyingEdit = false;

	/**
	 * Open for the duration of one interaction (a whole drag) so it collapses into a single undo step. Opened on
	 * the first change and released when the final, non-interactive change arrives.
	 */
	TUniquePtr<FScopedTransaction> ParameterEditTransaction;
};

#undef UE_API
