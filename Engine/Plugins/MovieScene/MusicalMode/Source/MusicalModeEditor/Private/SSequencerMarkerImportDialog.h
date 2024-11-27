// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Templates/SharedPointer.h"
#include "Styling/SlateTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "FrameBasedMusicMap.h"


struct FSequencerMarkerImportConfig
{
	bool bImport = false;
	bool bClearPreviouslyImported = false;
};

class SSequencerMarkerImportDialog : public SCompoundWidget
{
public:
	static FSequencerMarkerImportConfig GetMarkerImportOptions(const TArray<FMarkerProviderEntry>& AvailableMarkers);

	SLATE_BEGIN_ARGS(SSequencerMarkerImportDialog){}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TArray<FMarkerProviderEntry>& AvailableMarkers);

	FSequencerMarkerImportConfig GetResult() const { return Result; }

private:
	FReply Cancel();
	FReply DoImport();
	FSequencerMarkerImportConfig Result;
};