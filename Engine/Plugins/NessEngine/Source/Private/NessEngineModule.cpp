// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "NessRoundtripTest.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////
NESSUOBJECT_API EBindMode	GetBindModeFromCommandLine();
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
	PreCustomBindEngineTypes();
	PreCustomBindNiagaraTypes();
}

////////////////////////////////////////////////////////////////////////////////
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

} // namespace UE::Ness



////////////////////////////////////////////////////////////////////////////////
class FNessEngineModule final
	: public IModuleInterface
{
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

IMPLEMENT_MODULE(FNessEngineModule, NessEngine);

////////////////////////////////////////////////////////////////////////////////
void FNessEngineModule::StartupModule()
{
	FModuleManager::Get().LoadModuleChecked<IModuleInterface>(TEXT("NessUObject"));
	
	using namespace UE::Ness;

	static FDelegateHandle BindAllDelegate;
	auto BindAllThunk = [] (FName Name, ECompiledInUObjectsRegisteredStatus Status)
	{
		if (static bool bOnce = false; !bOnce && Status == ECompiledInUObjectsRegisteredStatus::PreCDO)
		{
			PreBindAllEngineTypes();
			bOnce = true;
			return;
		}

		if (Status != ECompiledInUObjectsRegisteredStatus::PostCDO)
		{
			return;
		}

		BindAllEngineTypes();

		FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate.Remove(BindAllDelegate);
		BindAllDelegate.Reset();
	};
	BindAllDelegate = FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate.AddLambda(BindAllThunk);
}

////////////////////////////////////////////////////////////////////////////////
void FNessEngineModule::ShutdownModule()
{
}