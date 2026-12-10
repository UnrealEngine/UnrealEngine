// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"
#include "PlayCheckSceneLogCapture.h"
#include "PlayCheckSceneTypes.h"

DEFINE_LOG_CATEGORY(LogPlayCheckScene);

class FPlayCheckSceneModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Registered once, idle until a recording subscribes, so recordings never add or remove a device while
		// other threads are logging.
		UE::PlayCheckScene::FLogCapture::Get().Register();
	}

	virtual void ShutdownModule() override
	{
		UE::PlayCheckScene::FLogCapture::Get().Unregister();
	}
};

IMPLEMENT_MODULE(FPlayCheckSceneModule, PlayCheckScene)
