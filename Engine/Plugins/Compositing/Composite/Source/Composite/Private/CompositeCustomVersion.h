// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Guid.h"

namespace UE::Composite
{
	/** Custom serialization version for changes made in the Composite plugin. */
	struct FCompositeCustomVersion
	{
		enum Type
		{
			/** Before any version changes were made in the plugin. */
			BeforeCustomVersionWasAdded = 0,

			/** Replaced UCompositeLayerSceneCapture::bCustomRenderPass with ECompositeSceneCaptureSettings::CustomRenderPass. */
			SceneCaptureSettings = 1,

			// -----<new versions can be added above this line>-------------------------------------------------
			VersionPlusOne,
			LatestVersion = VersionPlusOne - 1
		};

		/** Unique GUID for this custom version. */
		const static FGuid GUID;

	private:
		FCompositeCustomVersion() = delete;
	};
}
