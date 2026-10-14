// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "NessRoundtripTest.h"
#include "NessUObjectBindingsInternal.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////
NESSUOBJECT_API EBindMode		GetBindModeFromCommandLine();
void							PreCustomBindEngineTypes();
void							PreCustomBindNiagaraTypes();
void							CustomBindEngineTypes(EBindMode);
void							CustomBindAnimationTypes(EBindMode);
void							CustomBindNiagaraTypes(EBindMode);
void							CustomBindBlueprintTypes(EBindMode);
void							CustomBindStateTreeTypes(EBindMode Mode);
void							CustomBindRigVMTypes(EBindMode Mode);
void							CustomBindTestTypes(EBindMode);

////////////////////////////////////////////////////////////////////////////////

static void PreBindAllEngineTypes()
{
	BindUObjectModuleOnce();
	PreCustomBindEngineTypes();
	PreCustomBindNiagaraTypes();
}

static void BindAllEngineTypes()
{
	EBindMode Mode = GetBindModeFromCommandLine();
	if (Mode == EBindMode::None)
	{
		return;
	}

	CustomBindEngineTypes(Mode);
	CustomBindAnimationTypes(Mode);
	CustomBindNiagaraTypes(Mode);
	CustomBindBlueprintTypes(Mode);
	CustomBindStateTreeTypes(Mode);
	CustomBindRigVMTypes(Mode);
	CustomBindTestTypes(Mode);
}

static FDelegateHandle GBindEngineHandle;
static void BindEngine(FName Name, ECompiledInUObjectsRegisteredStatus Status)
{
	if (Status == ECompiledInUObjectsRegisteredStatus::PreCDO)
	{
		UE_CALL_ONCE(PreBindAllEngineTypes);
	}
	else if (Status == ECompiledInUObjectsRegisteredStatus::PostCDO)
	{
		BindAllEngineTypes();

		FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate.Remove(GBindEngineHandle);
		GBindEngineHandle.Reset();
	}
}

} // namespace UE::Ness

////////////////////////////////////////////////////////////////////////////////

class FNessEngineModule final : public IModuleInterface
{
	virtual void StartupModule() override
	{
		FModuleManager::Get().LoadModuleChecked<IModuleInterface>(TEXT("NessUObject"));
		UE::Ness::GBindEngineHandle = FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate.AddStatic(UE::Ness::BindEngine);
	}
};
IMPLEMENT_MODULE(FNessEngineModule, NessEngine);