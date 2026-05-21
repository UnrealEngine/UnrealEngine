// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "NiagaraUIRendererProperties.h"

class FNiagaraUIRendererModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Process any deferred initialization of UNiagaraUIRendererProperties instances.
		UNiagaraUIRendererProperties::ProcessDeferredInit();
	}

	virtual void ShutdownModule() override
	{
	}
};

IMPLEMENT_MODULE(FNiagaraUIRendererModule, NiagaraUIRenderer)
