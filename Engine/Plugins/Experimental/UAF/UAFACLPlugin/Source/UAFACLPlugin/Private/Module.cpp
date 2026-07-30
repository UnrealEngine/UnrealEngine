// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "CodecSpecializations.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

namespace UE::UAF
{
	class FACLPluginModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override
		{
			RegisterACLCodecSpecializations();
		}

		virtual void ShutdownModule() override
		{
			UnregisterACLCodecSpecializations();
		}
	};
}

IMPLEMENT_MODULE(UE::UAF::FACLPluginModule, UAFACLPlugin)
