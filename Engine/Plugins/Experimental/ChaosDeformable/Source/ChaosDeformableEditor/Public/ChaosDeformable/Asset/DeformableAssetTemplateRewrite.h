// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

class UDeformableAsset;

namespace UE::Chaos::Deformable
{
	/** Replaces a cloth/flesh terminal in Asset's embedded UDataflow with Make*AssetNode + FDeformableAssetTerminalNode. */
	CHAOSDEFORMABLEEDITOR_API void RewriteTemplateTerminals(UDeformableAsset* Asset);

	/** ensureMsgf if any of the cloth/flesh/deformable node type names this file hard-codes are not registered. */
	void ValidateTemplateTypeNames();
}
