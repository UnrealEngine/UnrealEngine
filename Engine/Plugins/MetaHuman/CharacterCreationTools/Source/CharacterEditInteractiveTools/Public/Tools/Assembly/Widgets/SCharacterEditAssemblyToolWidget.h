// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Internationalization/Text.h"
#include "Misc/NotifyHook.h"
#include "Misc/NotNull.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API CHARACTEREDITINTERACTIVETOOLS_API

class FReply;
class IDetailsView;
class SWidget;
class UCharacterEditAssemblyInteractiveTool;
class UCharacterEditAssemblyTool;
class UObject;
struct FPropertyChangedEvent;

/**
 * Panel shown while the Assembly tool is active: the tool's property set on top, the Assemble button
 * pinned below it.
 */
class SCharacterEditAssemblyToolWidget
	: public SCompoundWidget
	, public FNotifyHook
{
public:
	UE_API SCharacterEditAssemblyToolWidget();
	UE_API virtual ~SCharacterEditAssemblyToolWidget() override;

	SLATE_BEGIN_ARGS(SCharacterEditAssemblyToolWidget)
		{}

	SLATE_END_ARGS()

	/** Constructs the panel around the interactive tool  */
	UE_API void Construct(const FArguments& InArgs, TNotNull<UCharacterEditAssemblyInteractiveTool*> InTool);

	//~Begin FNotifyHook interface
	UE_API virtual void NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged) override;
	//~End FNotifyHook interface

private:
	/** Builds the pinned Assemble button. */
	TSharedRef<SWidget> CreateRunSection();

	/** Reads again whether the host tool can run. Caches the result and the reason it cannot. */
	void RefreshRunState();

	/**
	 * Rebuilds the details view after the tool changes the property set without this panel's knowledge.
	 * Undo is one example. Runs for any notification, since the tool publishes only one property set.
	 */
	void HandlePropertyModifiedDirectlyByTool(UObject* PropertySet);

	FReply HandleRunClicked();

	/** Assemble, or a progress label while a run is in flight. */
	FText GetRunButtonText() const;

	/** Why the button is disabled, or empty when it is not. */
	FText GetRunButtonToolTipText() const;

	/** The interactive tool that this panel controls. Weak, because the tool manager owns its lifetime. */
	TWeakObjectPtr<UCharacterEditAssemblyInteractiveTool> ToolWeak;

	/** The host model behind the tool, kept for its OnChanged binding and run-state queries. */
	TWeakObjectPtr<UCharacterEditAssemblyTool> HostToolWeak;

	/** Shows the tool's property set. */
	TSharedPtr<IDetailsView> DetailsView;

	/**
	 * Whether the tool can run right now, cached. Refreshed on OnChanged and on every edit made through
	 * this panel.
	 *
	 * Cached instead of read directly from the button's IsEnabled attribute: CanRunPipeline calls the
	 * selected pipeline's own CanBuild(), which can be costly if repeated every frame.
	 */
	bool bCanRun = false;

	/** Reason the run is blocked, for the button's tooltip. Empty when bCanRun is set. */
	FText CannotRunReason;
};

#undef UE_API
