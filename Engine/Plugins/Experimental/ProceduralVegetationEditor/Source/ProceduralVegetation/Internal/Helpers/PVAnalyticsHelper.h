// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"

#include "DataTypes/PVLODData.h"

struct FManagedArrayCollection;
struct FPVExportParams;
class FProperty;
struct FAnalyticsEventAttribute;

namespace PV::Analytics
{
	void PROCEDURALVEGETATION_API SendSessionStartedEvent();
	void PROCEDURALVEGETATION_API SendSessionEndedEvent(const double InTimeInSeconds);
	void SendNodeAddedEvent(const FString& InNodeType);
	void SendNodeTweakedEvent(const FString& InNodeType, const FProperty* InProperty);
	void SendMaterialChangeEvent(FString InMatPath);
	void SendFoliageMeshChangeEvent(FString InFoliageMeshPath);
	void SendWindSettingsChangeEvent(FString InPath);
	/**
	 * Builds the attribute set shared by the export started and export finished events. Mesh and foliage counters
	 * are reported for LOD 0, alongside whole-chain totals.
	 * @param InOriginalSkeleton The exported data's original pre-meshing skeleton. Only read when InLODs is empty.
	 * @param InExportParam      The export node's settings.
	 * @param InLODs             The LODs being exported, LOD 0 first.
	 */
	TArray<FAnalyticsEventAttribute> PROCEDURALVEGETATION_API GatherExportCommonAttributes(
		const FManagedArrayCollection& InOriginalSkeleton,
		const FPVExportParams& InExportParam,
		TConstArrayView<FPVLODData> InLODs);
	void PROCEDURALVEGETATION_API SendExportStartEvent(const TArray<FAnalyticsEventAttribute>& InCommonAttributes);

	enum class EExportResult
	{
		Failed,
		Success,
		Skipped
	};
	void PROCEDURALVEGETATION_API SendExportFinishedEvent(TArray<FAnalyticsEventAttribute> InCommonAttributes, float InTotalTimeInSeconds, EExportResult ExportResult);
}
