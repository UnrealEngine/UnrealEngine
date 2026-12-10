// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class IDetailsView;
class SEditableTextBox;
class UMoviePipelineExecutorJob;
class UMoviePipelineExecutorShot;
class UObject;

/**
 * Details-panel header that names the single object shown by a details view. A job gets an always-visible, bordered text box that renames it;
 * a shot gets a read-only label. The widget collapses for anything else, including multiple selected jobs or shots, so several jobs are never
 * renamed at once. It reads the details view's objects every frame, so it follows selection, undo and renames made elsewhere without delegates.
 */
class SMoviePipelineJobNameBox : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMoviePipelineJobNameBox)
		: _ShowClassIcon(false)
	{}
		/** The details view whose displayed objects this widget names (respects details-view locking). */
		SLATE_ARGUMENT(TWeakPtr<IDetailsView>, DetailsView)
		/** Show the class icon of the job or shot, for sites that replace the whole details-view name area. */
		SLATE_ARGUMENT(bool, ShowClassIcon)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	/** Returns the job or shot shown by the details view, or null unless it shows exactly one job or shot. */
	UObject* GetDisplayedObject() const;

	/** Returns the job shown by the details view, or null unless it shows exactly one job. */
	UMoviePipelineExecutorJob* GetDisplayedJob() const;

	/** Returns the shot shown by the details view, or null unless it shows exactly one shot. */
	UMoviePipelineExecutorShot* GetDisplayedShot() const;

	EVisibility GetNameVisibility() const;
	int32 GetNameWidgetIndex() const;

	FText GetJobNameText() const;
	FText GetShotNameText() const;
	bool IsJobNameReadOnly() const;

	void OnJobNameChanged(const FText& InText);
	void OnJobNameCommitted(const FText& InText, ETextCommit::Type InCommitType);

	TWeakPtr<IDetailsView> WeakDetailsView;
	TSharedPtr<SEditableTextBox> JobNameTextBox;

	/** The job shown when the user started typing; a commit renames it, not whatever the details view shows by then. */
	TWeakObjectPtr<UMoviePipelineExecutorJob> EditingJob;
};
