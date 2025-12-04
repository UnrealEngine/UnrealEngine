// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FUICommandList;

namespace UE::SandboxedEditing
{
class FActiveSandboxDetailsViewModel;
class FSandboxMetaDataViewModel;

/** Widget displayed while in a sandbox */
class SActiveSandbox : public SCompoundWidget
{
public:
	
	struct FViewModels
	{
		TSharedRef<FActiveSandboxDetailsViewModel> ActiveSandboxViewModel;
		TSharedRef<FSandboxMetaDataViewModel> MetaDataViewModel;

		explicit FViewModels(
			const TSharedRef<FActiveSandboxDetailsViewModel>& InActiveSandboxViewModel,
			const TSharedRef<FSandboxMetaDataViewModel>& InMetaDataViewModel
			)
			: ActiveSandboxViewModel(InActiveSandboxViewModel)
			, MetaDataViewModel(InMetaDataViewModel)
		{}
	};
	
	SLATE_BEGIN_ARGS(SActiveSandbox) {}
		/** The command list to bind commands to. */
		SLATE_ARGUMENT(TSharedPtr<FUICommandList>, CommandList)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const FViewModels& InViewModels);
	
private:
	
	/** Details about the active sandbox. */
	TSharedPtr<FActiveSandboxDetailsViewModel> ActiveSandboxViewModel;
	
	/** Make the description widget. */
	TSharedRef<SWidget> MakeDescription(const FViewModels& InViewModels);
};
}

