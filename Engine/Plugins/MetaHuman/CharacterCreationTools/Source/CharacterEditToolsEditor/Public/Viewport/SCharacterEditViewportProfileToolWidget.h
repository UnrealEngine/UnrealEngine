// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "StructUtils/StructView.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Delegates/IDelegateInstance.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

class IDetailsView;
class UCharacterEditViewportProfileTool;
class SWidget;

/** Viewport profile picker and preview settings. */
class SCharacterEditViewportProfileToolWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCharacterEditViewportProfileToolWidget)
	{
	}
		/** The tool may become available after widget creation. */
		SLATE_ATTRIBUTE(TWeakObjectPtr<UCharacterEditViewportProfileTool>, Tool)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs);
	UE_API virtual void Tick(const FGeometry& AllottedGeometry, double InCurrentTime, float InDeltaTime) override;
	UE_API virtual ~SCharacterEditViewportProfileToolWidget() override;

private:
	void ResolveTool();
	void HandleToolChanged(FConstStructView Payload);
	void HandleSectionExpansionChanged(bool bIsExpanded);
	void UpdateCachedResetState(double InCurrentTime, bool bForce);
	UCharacterEditViewportProfileTool* GetUsableTool() const;
	bool IsToolAvailable() const;
	bool CanResetActiveProfile() const;
	EVisibility GetToolVisibility() const;
	FText GetActiveDisplayName() const;

	void RefreshProfileOptions();
	TSharedRef<SWidget> GenerateProfileOptionWidget(TSharedPtr<FName> InProfileName);
	FText GetProfileDisplayName(FName InProfileName) const;
	void SelectProfile(TSharedPtr<FName> InProfileName, ESelectInfo::Type InSelectInfo);
	FReply HandleResetClicked();

	TAttribute<TWeakObjectPtr<UCharacterEditViewportProfileTool>> Tool;
	TWeakObjectPtr<UCharacterEditViewportProfileTool> ResolvedTool;
	FDelegateHandle ToolChangedHandle;
	TWeakObjectPtr<UCharacterEditViewportProfileTool> OptionsTool;
	TArray<TSharedPtr<FName>> ProfileOptions;
	TSharedPtr<SComboBox<TSharedPtr<FName>>> ProfileComboBox;
	TSharedPtr<IDetailsView> DetailsView;
	TWeakObjectPtr<UCharacterEditViewportProfileTool> DetailsTool;
	double LastResetStateCheckTime = 0.0;
	bool bCachedCanResetActiveProfile = false;
	bool bIsSectionExpanded = true;
};

#undef UE_API
