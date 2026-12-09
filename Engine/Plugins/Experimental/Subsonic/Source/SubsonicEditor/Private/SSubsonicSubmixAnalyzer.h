// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/SCompoundWidget.h"

class FSpawnTabArgs;
class SDockTab;
struct FAssetData;


namespace UE::Subsonic::Editor
{
	class FSubsonicSubmixAnalyzerRack;

	/**
	 * Analyzer rack for the Event Collection Editor, with a submix asset picker above it
	 * dictating which Submix is actively being analyzed and output thus displayed.
	 */
	class SSubsonicSubmixAnalyzer final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicSubmixAnalyzer) { }
		SLATE_END_ARGS()

		void Construct(
			const FArguments& InArgs,
			const TSharedRef<FSubsonicSubmixAnalyzerRack>& InAnalyzerRack,
			const TSharedRef<SDockTab>& InOwnerTab,
			const FSpawnTabArgs& InSpawnTabArgs);

	private:
		FString GetMonitoredSubmixPath() const;
		void HandleSubmixChanged(const FAssetData& InAssetData);

		TWeakPtr<FSubsonicSubmixAnalyzerRack> AnalyzerRackPtr;
	};
} // namespace UE::Subsonic::Editor
