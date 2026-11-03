// Copyright Epic Games, Inc. All Rights Reserved.

#include <Modules/ModuleManager.h>

namespace UE::StylusInput::Private
{
	void RegisterModularFeature();
	void UnregisterModularFeature();

	class FStylusInputModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override
		{
			RegisterModularFeature();
		}

		virtual void ShutdownModule() override
		{
			UnregisterModularFeature();
		}
	};
}

IMPLEMENT_MODULE(UE::StylusInput::Private::FStylusInputModule, StylusInput);
