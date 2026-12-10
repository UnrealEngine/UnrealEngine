// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InterchangeAssetUserData.h"

#if WITH_EDITOR
#include "Interfaces/IPluginManager.h"
#include "Interfaces/ITargetPlatform.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeAssetUserData)

#if WITH_EDITOR
namespace UE::Interchange::Private::AssetUserData
{
	/**
	 * Must agree with the cooker's import validation, which fails any package that imports a native class
	 * from a plugin that TargetPlatform doesn't enable (e.g. consoles, per Interchange.uplugin's SupportedTargetPlatforms).
	 */
	bool IsInterchangeEnabledForTargetPlatform(const ITargetPlatform* TargetPlatform)
	{
		if (!TargetPlatform)
		{
			return true;
		}

		const TSharedPtr<IPlugin> InterchangePlugin = IPluginManager::Get().FindPlugin(UE_PLUGIN_NAME);
		return !InterchangePlugin.IsValid() || TargetPlatform->IsEnabledForPlugin(*InterchangePlugin);
	}
}

bool UInterchangeAssetUserData::NeedsLoadForTargetPlatform(const ITargetPlatform* TargetPlatform) const
{
	return Super::NeedsLoadForTargetPlatform(TargetPlatform)
		&& UE::Interchange::Private::AssetUserData::IsInterchangeEnabledForTargetPlatform(TargetPlatform);
}

bool UInterchangeLevelAssetUserData::NeedsLoadForTargetPlatform(const ITargetPlatform* TargetPlatform) const
{
	return Super::NeedsLoadForTargetPlatform(TargetPlatform)
		&& UE::Interchange::Private::AssetUserData::IsInterchangeEnabledForTargetPlatform(TargetPlatform);
}
#endif // WITH_EDITOR
