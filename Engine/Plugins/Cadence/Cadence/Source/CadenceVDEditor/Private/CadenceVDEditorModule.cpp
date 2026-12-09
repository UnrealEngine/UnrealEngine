// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceVDExtension.h"
#include "ExtensionsSystem/ChaosVDExtensionsManager.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"

/** The Chaos Visual Debugger side of Cadence's game-thread tracks: registers FCadenceVDExtension, which shows each frame's FCadenceVDFrameInfo. */
class FCadenceVDEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		Extension = MakeShared<FCadenceVDExtension>();
		FChaosVDExtensionsManager::Get().RegisterExtension(Extension.ToSharedRef());
	}

	virtual void ShutdownModule() override
	{
		if (Extension.IsValid())
		{
			/** Leave the manager first: a listener on its events may hand the extension a details view, and the layouts come out after that. */
			FChaosVDExtensionsManager::Get().UnRegisterExtension(Extension.ToSharedRef());
			Extension->UnregisterCustomPropertyLayouts();
			Extension.Reset();
		}
	}

private:
	TSharedPtr<FCadenceVDExtension> Extension;
};

IMPLEMENT_MODULE(FCadenceVDEditorModule, CadenceVDEditor)
