// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace UE::MTF::PluginTag
{
	/** The tag that names the plugin a test reports under: [MTFPlugin-<PluginName>]. The Gauntlet MTF nodes read it through ModularTestReportSplit. */
	FString MakeTag(const FString& PluginName);

	/** Returns Tags without any [MTFPlugin-...] segment, followed by the tag for PluginName. */
	FString AppendTag(const FString& Tags, const FString& PluginName);
}
