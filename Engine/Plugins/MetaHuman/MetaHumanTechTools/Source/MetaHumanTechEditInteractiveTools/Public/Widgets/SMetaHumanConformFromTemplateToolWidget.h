// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "Misc/NotifyHook.h"
#include "Misc/NotNull.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API METAHUMANTECHEDITINTERACTIVETOOLS_API

class FReply;
class IDetailsView;
class SWidget;
class UMetaHumanConformFromTemplateInteractiveTool;
class UObject;
struct FPropertyChangedEvent;

/**
 * Panel shown while the Conform From Template tool is active: the tool's property set on top, the actions
 * pinned below it so they stay reachable however far the options scroll.
 *
 * The body actions are collapsed on a head-only character, matching the property set's hidden body rows.
 */
class SMetaHumanConformFromTemplateToolWidget
	: public SCompoundWidget
	, public FNotifyHook
{
public:
	UE_API SMetaHumanConformFromTemplateToolWidget();
	UE_API virtual ~SMetaHumanConformFromTemplateToolWidget() override;

	SLATE_BEGIN_ARGS(SMetaHumanConformFromTemplateToolWidget)
		{}

	SLATE_END_ARGS()

	/** Constructs the panel around the interactive tool. */
	UE_API void Construct(const FArguments& InArgs, TNotNull<UMetaHumanConformFromTemplateInteractiveTool*> InTool);

	//~Begin FNotifyHook interface
	UE_API virtual void NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged) override;
	//~End FNotifyHook interface

private:
	/** Builds the pinned action row. */
	TSharedRef<SWidget> CreateActionSection();

	/** Re-reads which actions can run, caching each answer and the reason it cannot. */
	void RefreshActionState();

	/** Rebuilds the details view when the tool changes which rows apply. */
	void HandlePropertyModifiedDirectlyByTool(UObject* PropertySet);

	FReply HandleConformClicked();
	FReply HandleImportBodyMeshClicked();
	FReply HandleImportBodyJointsClicked();

	/** Collapses the body actions on a head-only character. */
	EVisibility GetBodyActionVisibility() const;

	/** The interactive tool this panel controls. Weak, because the tool manager owns its lifetime. */
	TWeakObjectPtr<UMetaHumanConformFromTemplateInteractiveTool> ToolWeak;

	/** Shows the tool's property set. */
	TSharedPtr<IDetailsView> DetailsView;

	/** Whether each action can run. Cached because the joints check reads the asset registry. */
	bool bCanConform = false;
	bool bCanImportBodyMesh = false;
	bool bCanImportBodyJoints = false;

	/** Reasons the matching action is blocked, for the buttons' tooltips. Empty when it is not. */
	FText CannotConformReason;
	FText CannotImportBodyMeshReason;
	FText CannotImportBodyJointsReason;

	/** Whether the character has a body, and so whether the body actions belong in the panel. */
	bool bHasBodyModel = false;
};

#undef UE_API
