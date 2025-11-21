// Copyright Epic Games, Inc. All Rights Reserved.

#include "Factory/SystemFactory.h"

#include "Factory/SystemBuilderContext.h"
#include "Containers/StripedMap.h"
#include "Factory/UAFSystemBuilder.h"
#include "Module/AnimNextModule.h"
#include "Misc/CoreDelegates.h"

namespace UE::UAF::Private
{

static FDelegateHandle GSystemFactoryPreExitHandle;

// References to all generated factory systems, keyed by method
static TStripedMap<32, uint64, TWeakObjectPtr<const UAnimNextModule>> GSystemMap;

// All registered object -> param mappings
static TMap<FTopLevelAssetPath, TPair<FUAFSystemFactoryParams, FSystemFactory::FParamsInitializer>> GDefaultParamsForObject;
static TArray<UClass*> GAllFactoryClasses;

const TPair<FUAFSystemFactoryParams, FSystemFactory::FParamsInitializer>* FindSystemParamsForClass(const UClass* InClass)
{
	const UClass* CurrentClass = InClass;
	const TPair<FUAFSystemFactoryParams, FSystemFactory::FParamsInitializer>* FoundParams = nullptr;
	while (FoundParams == nullptr && CurrentClass != nullptr)
	{
		FoundParams = GDefaultParamsForObject.Find(CurrentClass->GetClassPathName());
		CurrentClass = CurrentClass->GetSuperClass();
	}

	return FoundParams;
}

}

namespace UE::UAF
{

uint64 ISystemBuilder::GetKey() const
{
	return 0;
}

const UAnimNextModule* FSystemFactory::BuildSystem(const ISystemBuilder& InBuilder)
{
	const uint64 Key = InBuilder.GetKey();
	if (Key == ISystemBuilder::InvalidKey)
	{
		return nullptr;
	}

	auto ProduceSystem = [&InBuilder]() -> TWeakObjectPtr<const UAnimNextModule>
	{
		FSystemBuilderContext Context;
		if (InBuilder.Build(Context))
		{
			return Context.Build();
		}
		return nullptr;
	};

	TWeakObjectPtr<const UAnimNextModule> System;
	auto ApplyWeakSystem = [&ProduceSystem, &System](TWeakObjectPtr<const UAnimNextModule>& InFoundSystem)
	{
		if (InFoundSystem.IsStale() || InFoundSystem.Get() == nullptr)
		{
			// Found a stale weak ptr, so regenerate (this may be a procedural system or a previously loaded system that has been GCed)
			InFoundSystem = ProduceSystem();
		}
		System = InFoundSystem;
	};

	Private::GSystemMap.FindOrProduceAndApplyForWrite(Key, ProduceSystem, ApplyWeakSystem);
	return System.Get();
}

const FUAFSystemFactoryParams& FSystemFactory::GetDefaultParamsForClass(const UClass* InClass)
{
	check(InClass);
	const TPair<FUAFSystemFactoryParams, FParamsInitializer>* ParamsTask = Private::FindSystemParamsForClass(InClass);
	check(ParamsTask != nullptr);	// Unregistered object type
	return ParamsTask->Key;
}

FUAFSystemFactoryParams FSystemFactory::GetDefaultParamsForObject(const UObject* InObject)
{
	check(InObject);
	const TPair<FUAFSystemFactoryParams, FParamsInitializer>* ParamsTask = Private::FindSystemParamsForClass(InObject->GetClass());
	check(ParamsTask != nullptr);	// Unregistered object type

	FUAFSystemFactoryParams ParamsCopy = ParamsTask->Key;
	if (ParamsCopy.Builder.ComponentStructs.Num() > 0 || ParamsCopy.Builder.VariablesStructs.Num() > 0)
	{
		FSystemFactoryParamsInitializerContext Context;
		Context.Object = InObject;
		Context.ComponentStructs = ParamsCopy.Builder.ComponentStructs;
		Context.VariablesStructs = ParamsCopy.Builder.VariablesStructs;
		ParamsTask->Value(Context);
	}
	return ParamsCopy;
}

void FSystemFactory::RegisterDefaultParamsForClass(const UClass* InClass, FUAFSystemFactoryParams&& InParams, FParamsInitializer&& InInitializer)
{
	Private::GDefaultParamsForObject.Add(InClass->GetClassPathName(), {MoveTemp(InParams), MoveTemp(InInitializer)});
	Private::GAllFactoryClasses.Add(const_cast<UClass*>(InClass));
}

TConstArrayView<UClass*> FSystemFactory::GetRegisteredClasses()
{
	return Private::GAllFactoryClasses;
}

void FSystemFactory::Init()
{
	Private::GSystemFactoryPreExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(&FSystemFactory::OnPreExit);
}

void FSystemFactory::Destroy()
{
	FCoreDelegates::OnEnginePreExit.Remove(Private::GSystemFactoryPreExitHandle);
	Private::GSystemFactoryPreExitHandle.Reset();
}

void FSystemFactory::OnPreExit()
{
	Private::GSystemMap.Empty();
	Private::GDefaultParamsForObject.Empty();
	Private::GAllFactoryClasses.Empty();
}

}
