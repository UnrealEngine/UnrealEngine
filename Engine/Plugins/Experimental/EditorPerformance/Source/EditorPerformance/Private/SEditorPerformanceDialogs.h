// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Input/Reply.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"

#include "SEditorPerformanceDialogs.generated.h"

class SWidget;

UENUM()
enum class EEditorPerformanceNotificationOptions : uint8
{
	Notify,
	Ignore
};

UENUM()
enum class EEditorPerformanceFilterOptions : uint8
{
	ShowAll,
	WarningsOnly
};


class SEditorPerformanceReportDialog : public SCompoundWidget
{
	SLATE_BEGIN_ARGS(SEditorPerformanceReportDialog) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	
	EActiveTimerReturnType UpdateGridPanels(double InCurrentTime, float InDeltaTime);
	
	TSharedRef<SWidget> GetKPIGridPanel();
	TSharedRef<SWidget> GetSettingsGridPanel();
	TSharedRef<SWidget> GetHintGridPanel();

	SVerticalBox::FSlot* SettingsGridSlot = nullptr;
	SVerticalBox::FSlot* KPIGridSlot = nullptr;
	SVerticalBox::FSlot* HintGridSlot = nullptr;
	uint32 CurrentHintIndex = 0;
};

