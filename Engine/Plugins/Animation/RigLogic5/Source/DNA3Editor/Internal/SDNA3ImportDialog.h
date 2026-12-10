// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Input/Reply.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWidget.h"

class FDNA3ImportDialogModel;
class SDNA3CoordinateSystem;
class SWindow;

// The import dialog over a FDNA3ImportDialogModel, which takes each tick and applied coordinate system and
// decides whether the import may go ahead; the window's own rule: choices of the coordinate system widget
// neither applied nor reset disable Import.
class SDNA3ImportDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SDNA3ImportDialog)
		: _Model(nullptr)
	{
	}
		// Required; outlives the widget.
		SLATE_ARGUMENT(FDNA3ImportDialogModel*, Model)
		// The window Import and Cancel close; none for a dialog shown in no window.
		SLATE_ARGUMENT(TSharedPtr<SWindow>, Window)
	SLATE_END_ARGS()

	DNA3EDITOR_API void Construct(const FArguments& InArgs);

	// Whether Import closed the dialog.
	DNA3EDITOR_API bool WasConfirmed() const;

	// Shows the dialog in a modal window and answers whether Import closed it.
	static bool ShowModal(FDNA3ImportDialogModel& Model);

	// The tags of the widgets that carry the model's state: each composition's, each asset's and
	// each fragment's tick in the model's order, the refusal line and the two buttons.
	DNA3EDITOR_API static const FName CompositionTickTag;
	DNA3EDITOR_API static const FName AssetTickTag;
	DNA3EDITOR_API static const FName FragmentTickTag;
	DNA3EDITOR_API static const FName RefusalTag;
	DNA3EDITOR_API static const FName ImportTag;
	DNA3EDITOR_API static const FName CancelTag;

private:
	enum class EClosing : uint8
	{
		Import,
		Cancel,
	};

	TSharedRef<SWidget> MakeValidationSummary() const;
	TSharedRef<SWidget> MakeListing();
	// Why Import is disabled: the model's refusal - the choices awaiting Apply instead, where it is of the
	// coordinate system they would replace - else those choices; empty where it is not.
	FText GetRefusal() const;
	FReply Close(EClosing Closing);

	FDNA3ImportDialogModel* Model = nullptr;
	TSharedPtr<SDNA3CoordinateSystem> System;
	TWeakPtr<SWindow> Window;
	bool bConfirmed = false;
};
