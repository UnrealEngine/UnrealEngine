// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PlainPropsRoundtripTest.h"
#include "UObject/UObjectGlobals.h"

namespace PlainProps::UE
{

////////////////////////////////////////////////////////////////////////////////
PLAINPROPSUOBJECT_API EBindMode	GetBindModeFromCommandLine();
void							PreCustomBindEngineTypes();
void							PreCustomBindNiagaraTypes();
void							CustomBindEngineTypes(EBindMode);
void							CustomBindAnimationTypes(EBindMode);
void							CustomBindNiagaraTypes(EBindMode);
void							CustomBindBlueprintTypes(EBindMode);
void							CustomBindStateTreeTypes(EBindMode Mode);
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
	CustomBindTestTypes(Mode);
}

} // namespace PlainProps::UE



////////////////////////////////////////////////////////////////////////////////
class FPlainPropsEngineModule final
	: public IModuleInterface
{
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

IMPLEMENT_MODULE(FPlainPropsEngineModule, PlainPropsEngine);

////////////////////////////////////////////////////////////////////////////////
void FPlainPropsEngineModule::StartupModule()
{
	using namespace PlainProps::UE;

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
void FPlainPropsEngineModule::ShutdownModule()
{
}