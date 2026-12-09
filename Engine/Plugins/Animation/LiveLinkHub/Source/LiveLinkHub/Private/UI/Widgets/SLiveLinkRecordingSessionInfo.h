// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Widgets/SCompoundWidget.h"

class SEditableTextBox;


/** Display and edit the session name, slate name, take number. */
class SLiveLinkRecordingSessionInfo : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SLiveLinkRecordingSessionInfo) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	//~ Begin SWidget interface
	virtual void OnFocusChanging(const FWeakWidgetPath& InPreviousFocusPath, const FWidgetPath& InNewWidgetPath, const FFocusEvent& InFocusEvent) override;
	//~ End SWidget interface

private:
	/** Called on every keystroke in the session name field. */
	void HandleSessionNameChanged(const FText& InSessionName);

	/** Called when the session name field is committed with Enter or by losing keyboard focus. */
	void HandleSessionNameCommitted(const FText& InSessionName, ETextCommit::Type InCommitType);

	/** Called on every keystroke in the slate name field. */
	void HandleSlateNameChanged(const FText& InSlateName);

	/** Called when the slate name field is committed with Enter or by losing keyboard focus. */
	void HandleSlateNameCommitted(const FText& InSlateName, ETextCommit::Type InCommitType);

	/**
	 * Pushes InSessionName to the recording session, unless it is already the name held there. Pushing
	 * transacts the name to every connected device, so an unchanged name is not worth sending.
	 */
	void PushSessionName(const FText& InSessionName);

	/** Pushes InSlateName to the recording session, unless it is already the name held there. */
	void PushSlateName(const FText& InSlateName);

	/**
	 * Whether the session name, slate name and take number fields accept edits. They are locked for the
	 * duration of a recording because the recording is only named from them once it stops.
	 */
	bool CanEditSessionInfo() const;

	/** Tooltip shared by the three fields, explaining why they are locked, or empty when they are not. */
	FText GetSessionInfoToolTipText() const;

	/** Whether InField held keyboard focus before the focus change described by the two paths, but not after. */
	static bool HasFocusLeftField(const TSharedPtr<SEditableTextBox>& InField, const FWeakWidgetPath& InPreviousFocusPath, const FWidgetPath& InNewWidgetPath);

	/** Field holding the recording session name. */
	TSharedPtr<SEditableTextBox> SessionNameField;

	/** Field holding the recording slate name. */
	TSharedPtr<SEditableTextBox> SlateNameField;

	/** Text typed into the session name field, set until it has been pushed to the recording session. */
	TOptional<FText> PendingSessionName;

	/** Text typed into the slate name field, set until it has been pushed to the recording session. */
	TOptional<FText> PendingSlateName;
};
