// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CascadeConvOptions.h"
#include "Misc/MessageDialog.h"
#include "Widgets/SWindow.h"

/**
 * Modal dialog shown before a Cascade->Niagara (V2) conversion, letting the user pick conversion options
 * (currently: whether to emit Lightweight/stateless emitters where eligible). Mirrors the engine's simple
 * SWindow-based option dialogs (e.g. SBatchExportOptionsDialog). Run via ShowModal(); read GetOptions() after Ok.
 */
class SCascadeConvertOptionsDialog : public SWindow
{
public:
	SLATE_BEGIN_ARGS(SCascadeConvertOptionsDialog) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Shows the dialog modally (blocks until OK/Cancel). Returns EAppReturnType::Ok or ::Cancel. */
	EAppReturnType::Type ShowModal();

	/** The options chosen by the user (valid after ShowModal returns Ok). */
	const FCascadeConvOptions& GetOptions() const { return Options; }

private:
	FReply OnButtonClick(EAppReturnType::Type ButtonID);

	ECheckBoxState GetLightweightCheckState() const;
	void OnLightweightCheckChanged(ECheckBoxState NewState);

	ECheckBoxState GetWorldSpaceLightweightCheckState() const;
	void OnWorldSpaceLightweightCheckChanged(ECheckBoxState NewState);
	bool IsWorldSpaceLightweightEnabled() const;

	ECheckBoxState GetShowWarningsCheckState() const;
	void OnShowWarningsCheckChanged(ECheckBoxState NewState);

	ECheckBoxState GetBindActorParametersCheckState() const;
	void OnBindActorParametersCheckChanged(ECheckBoxState NewState);

	FCascadeConvOptions Options;
	EAppReturnType::Type UserResponse = EAppReturnType::Cancel;
};
