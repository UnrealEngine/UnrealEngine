// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

class UFbxExportOption;
struct FAnalyticsEventAttribute;

namespace UnFbx
{
	struct FFbxExportAnalyticsCounters;

	/**
	 * Records FBX export analytics events ("Editor.Usage.FBX.Export.<AssetType>"), mirroring the
	 * attributes the USD exporter records for its own export events: the exported asset type, the
	 * export options used, and counts of exported objects by type.
	 */
	namespace FbxExporterAnalytics
	{
		/** Appends one attribute per UFbxExportOption field. */
		UNREALED_API void AddExportOptionsAttributes(const UFbxExportOption& Options, TArray<FAnalyticsEventAttribute>& InOutAttributes);

		/** Appends one attribute per counter in Counters. */
		UNREALED_API void AddExportCountAttributes(const FFbxExportAnalyticsCounters& Counters, TArray<FAnalyticsEventAttribute>& InOutAttributes);

		/** Appends common attributes (automation, platform, engine version, timing) and records the event if FEngineAnalytics is available. */
		UNREALED_API void SendAnalytics(TArray<FAnalyticsEventAttribute>&& InAttributes, const FString& AssetType, bool bAutomated, double ElapsedSeconds, const FString& Extension);
	}
}
