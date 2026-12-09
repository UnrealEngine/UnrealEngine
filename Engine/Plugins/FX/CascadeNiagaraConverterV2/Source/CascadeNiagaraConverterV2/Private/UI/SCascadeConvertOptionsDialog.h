// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "CascadeConvOptions.h"
#include "Misc/MessageDialog.h"
#include "Widgets/SWindow.h"

class IStructureDetailsView;

/**
 * Modal dialog shown before a Cascade->Niagara (V2) conversion, letting the user pick conversion options in a
 * categorized details view. Run via ShowModal(); read GetOptions() after Ok.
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

	FCascadeConvOptions Options;
	TSharedPtr<IStructureDetailsView> DetailsView;
	EAppReturnType::Type UserResponse = EAppReturnType::Cancel;
};
