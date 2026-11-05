// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataBuildFunctionRegistry.h"

#include "Algo/Find.h"
#include "Async/SharedLock.h"
#include "Async/SharedMutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/SharedString.h"
#include "DerivedDataBuildFunction.h"
#include "DerivedDataBuildFunctionFactory.h"
#include "DerivedDataBuildPrivate.h"
#include "Features/IModularFeatures.h"
#include "Misc/AsciiSet.h"
#include "Misc/Guid.h"
#include "Misc/StringBuilder.h"

namespace UE::DerivedData::Private
{

static FGuid GetFactoryFunctionVersion(const IBuildFunctionFactory* Factory)
{
	return Factory->GetFunction().GetVersion();
}

class FBuildFunctionRegistry : public IBuildFunctionRegistry
{
public:
	FBuildFunctionRegistry();
	~FBuildFunctionRegistry();

	const IBuildFunction* FindFunction(FUtf8StringView Function) const override;
	const IBuildFunction* FindFunction(FUtf8StringView Function, const FGuid& Version) const override;
	FGuid FindFunctionVersion(FUtf8StringView Function) const override;
	void IterateFunctionVersions(TFunctionRef<void(FUtf8StringView Function, const FGuid& Version)> Visitor) const override;

private:
	void OnModularFeatureRegistered(const FName& Type, IModularFeature* ModularFeature);
	void OnModularFeatureUnregistered(const FName& Type, IModularFeature* ModularFeature);

	void AddFunctionNoLock(IBuildFunctionFactory* Factory);
	void RemoveFunction(IBuildFunctionFactory* Factory);

private:
	mutable FSharedMutex Mutex;
	TMap<FUtf8SharedString, TArray<IBuildFunctionFactory*, TInlineAllocator<1>>> Functions;
};

FBuildFunctionRegistry::FBuildFunctionRegistry()
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	for (IBuildFunctionFactory* Factory : ModularFeatures.GetModularFeatureImplementations<IBuildFunctionFactory>(IBuildFunctionFactory::FeatureName))
	{
		AddFunctionNoLock(Factory);
	}
	ModularFeatures.OnModularFeatureRegistered().AddRaw(this, &FBuildFunctionRegistry::OnModularFeatureRegistered);
	ModularFeatures.OnModularFeatureUnregistered().AddRaw(this, &FBuildFunctionRegistry::OnModularFeatureUnregistered);
}

FBuildFunctionRegistry::~FBuildFunctionRegistry()
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	ModularFeatures.OnModularFeatureUnregistered().RemoveAll(this);
	ModularFeatures.OnModularFeatureRegistered().RemoveAll(this);
}

void FBuildFunctionRegistry::OnModularFeatureRegistered(const FName& Type, IModularFeature* ModularFeature)
{
	if (Type == IBuildFunctionFactory::FeatureName)
	{
		TUniqueLock Lock(Mutex);
		AddFunctionNoLock(static_cast<IBuildFunctionFactory*>(ModularFeature));
	}
}

void FBuildFunctionRegistry::OnModularFeatureUnregistered(const FName& Type, IModularFeature* ModularFeature)
{
	if (Type == IBuildFunctionFactory::FeatureName)
	{
		RemoveFunction(static_cast<IBuildFunctionFactory*>(ModularFeature));
	}
}

void FBuildFunctionRegistry::AddFunctionNoLock(IBuildFunctionFactory* Factory)
{
	const IBuildFunction& Function = Factory->GetFunction();
	const FUtf8SharedString& FunctionName = Function.GetName();
	const uint32 FunctionHash = GetTypeHash(FunctionName);
	UE_CLOGF(!Function.GetVersion().IsValid(), LogDerivedDataBuild, Error,
		"Version of zero is not allowed in build function with the name %s.", *FunctionName);
	TArray<IBuildFunctionFactory*, TInlineAllocator<1>>& Factories = Functions.FindOrAddByHash(FunctionHash, FunctionName);
	UE_CLOGF(Algo::FindBy(Factories, Function.GetVersion(), GetFactoryFunctionVersion), LogDerivedDataBuild, Error,
		"More than one build function has been registered with the name %s and version %s.",
		*FunctionName, *WriteToAnsiString<64>(Function.GetVersion()));
	Factories.Add(Factory);
}

void FBuildFunctionRegistry::RemoveFunction(IBuildFunctionFactory* Factory)
{
	const FUtf8SharedString& Function = Factory->GetFunction().GetName();
	const uint32 FunctionHash = GetTypeHash(Function);
	TUniqueLock Lock(Mutex);
	if (TArray<IBuildFunctionFactory*, TInlineAllocator<1>>* Factories = Functions.FindByHash(FunctionHash, Function))
	{
		Factories->RemoveSingle(Factory);
		if (Factories->IsEmpty())
		{
			Functions.RemoveByHash(FunctionHash, Function);
		}
	}
}

const IBuildFunction* FBuildFunctionRegistry::FindFunction(FUtf8StringView Function) const
{
	const uint32 FunctionHash = GetTypeHash(Function);
	TSharedLock Lock(Mutex);
	if (const TArray<IBuildFunctionFactory*, TInlineAllocator<1>>* Factories = Functions.FindByHash(FunctionHash, Function))
	{
		if (Factories->Num() == 1)
		{
			return &(*Factories)[0]->GetFunction();
		}
	}
	return nullptr;
}

const IBuildFunction* FBuildFunctionRegistry::FindFunction(FUtf8StringView Function, const FGuid& Version) const
{
	const uint32 FunctionHash = GetTypeHash(Function);
	TSharedLock Lock(Mutex);
	if (const TArray<IBuildFunctionFactory*, TInlineAllocator<1>>* Factories = Functions.FindByHash(FunctionHash, Function))
	{
		if (IBuildFunctionFactory* const* Factory = Algo::FindBy(*Factories, Version, GetFactoryFunctionVersion))
		{
			return &(**Factory).GetFunction();
		}
	}
	return nullptr;
}

FGuid FBuildFunctionRegistry::FindFunctionVersion(FUtf8StringView Function) const
{
	if (const IBuildFunction* BuildFunction = FindFunction(Function))
	{
		return BuildFunction->GetVersion();
	}
	return FGuid();
}

void FBuildFunctionRegistry::IterateFunctionVersions(TFunctionRef<void(FUtf8StringView Function, const FGuid& Version)> Visitor) const
{
	TArray<TPair<FUtf8SharedString, FGuid>> FunctionVersions;
	{
		TSharedLock Lock(Mutex);
		FunctionVersions.Reserve(Functions.Num());
		for (const TPair<FUtf8SharedString, TArray<IBuildFunctionFactory*, TInlineAllocator<1>>>& Function : Functions)
		{
			for (IBuildFunctionFactory* Factory : Function.Value)
			{
				FunctionVersions.Emplace(Function.Key, Factory->GetFunction().GetVersion());
			}
		}
	}

	for (const TPair<FUtf8SharedString, FGuid>& Function : FunctionVersions)
	{
		Visitor(Function.Key, Function.Value);
	}
}

IBuildFunctionRegistry* CreateBuildFunctionRegistry()
{
	return new FBuildFunctionRegistry();
}

bool IsValidBuildFunctionName(FUtf8StringView Function)
{
	constexpr FAsciiSet Valid("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789");
	return !Function.IsEmpty() && FAsciiSet::HasOnly(Function, Valid);
}

void AssertValidBuildFunctionName(FUtf8StringView Function, FStringView Name)
{
	checkf(IsValidBuildFunctionName(Function),
		TEXT("A build function name must be alphanumeric and non-empty for build of '%.*s' by '%s'."),
		Name.Len(), Name.GetData(), *WriteToString<32>(Function));
}

} // UE::DerivedData::Private
