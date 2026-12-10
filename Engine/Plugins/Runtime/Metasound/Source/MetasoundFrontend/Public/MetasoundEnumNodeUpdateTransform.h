// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "MetasoundFrontendRegistries.h"
#include "UObject/NameTypes.h"

#define UE_API METASOUNDFRONTEND_API

namespace Metasound::Frontend
{
#if WITH_EDITORONLY_DATA
	/** Migrates one enum's two generated converter nodes onto the shared Enum From Int / Enum To Int
	 *  nodes. The generated classes no longer exist, but old graphs still reference them by name.
	 *
	 *  Called from data type registration, so any DECLARE_METASOUND_ENUM gets this for free. No-op
	 *  if the shared nodes are not registered.
	 */
	UE_API void RegisterEnumConverterNodeUpdateTransforms(const FName& InEnumDataTypeName);

	UE_API void UnregisterEnumConverterNodeUpdateTransforms(const FName& InEnumDataTypeName);
#endif // WITH_EDITORONLY_DATA
}

#undef UE_API
