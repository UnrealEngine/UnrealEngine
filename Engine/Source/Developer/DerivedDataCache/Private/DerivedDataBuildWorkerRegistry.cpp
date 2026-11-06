// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataBuildWorkerRegistry.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "DerivedDataBuildPrivate.h"
#include "DerivedDataBuildWorker.h"
#include "Features/IModularFeatures.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UniquePtr.h"

#include <atomic>

namespace UE::DerivedData::Private
{

class FBuildWorkerRegistry final : public IBuildWorkerRegistry
{
public:
	explicit FBuildWorkerRegistry(std::atomic<IBuildWorkerExecutor*>& OutExecutor);
	~FBuildWorkerRegistry();

	void BeginAsyncRegister(TNotNull<IBuildWorkerFactory*> Factory) final;
	void EndAsyncRegister(TNotNull<IBuildWorkerFactory*> Factory) final;

	void RegisterWorker(FBuildWorker&& Worker, TNotNull<IBuildWorkerFactory*> Factory) final;

	FBuildWorkerBuilder CreateWorker() const final { return {}; }

	TOptional<FBuildWorker> LoadWorker(FStringView PackagePath) const final { return FBuildWorker::Load(PackagePath); }

private:
	void OnModularFeatureRegistered(const FName& Type, IModularFeature* ModularFeature);
	void OnModularFeatureUnregistered(const FName& Type, IModularFeature* ModularFeature);

	void SetExecutor(IBuildWorkerExecutor* NewExecutor);

	void AddWorkers(IBuildWorkerFactory* Factory);
	void RemoveWorkers(IBuildWorkerFactory* Factory);

private:
	std::atomic<IBuildWorkerExecutor*>& Executor;
	TMap<IBuildWorkerFactory*, TArray<TUniquePtr<FBuildWorker>>> Workers;
	int32 AsyncRegisterCount = 0;
	FMutex Mutex;
};

FBuildWorkerRegistry::FBuildWorkerRegistry(std::atomic<IBuildWorkerExecutor*>& OutExecutor)
	: Executor(OutExecutor)
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	if (ModularFeatures.IsModularFeatureAvailable(IBuildWorkerExecutor::FeatureName))
	{
		Executor.store(&ModularFeatures.GetModularFeature<IBuildWorkerExecutor>(IBuildWorkerExecutor::FeatureName), std::memory_order_release);
	}
	for (IBuildWorkerFactory* Worker : ModularFeatures.GetModularFeatureImplementations<IBuildWorkerFactory>(IBuildWorkerFactory::FeatureName))
	{
		AddWorkers(Worker);
	}
	ModularFeatures.OnModularFeatureRegistered().AddRaw(this, &FBuildWorkerRegistry::OnModularFeatureRegistered);
	ModularFeatures.OnModularFeatureUnregistered().AddRaw(this, &FBuildWorkerRegistry::OnModularFeatureUnregistered);
}

FBuildWorkerRegistry::~FBuildWorkerRegistry()
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	ModularFeatures.OnModularFeatureUnregistered().RemoveAll(this);
	ModularFeatures.OnModularFeatureRegistered().RemoveAll(this);
}

void FBuildWorkerRegistry::OnModularFeatureRegistered(const FName& Type, IModularFeature* ModularFeature)
{
	if (!Executor.load(std::memory_order_acquire) && Type == IBuildWorkerExecutor::FeatureName)
	{
		SetExecutor(static_cast<IBuildWorkerExecutor*>(ModularFeature));
	}
	else if (Type == IBuildWorkerFactory::FeatureName)
	{
		AddWorkers(static_cast<IBuildWorkerFactory*>(ModularFeature));
	}
}

void FBuildWorkerRegistry::OnModularFeatureUnregistered(const FName& Type, IModularFeature* ModularFeature)
{
	if (Executor.load(std::memory_order_acquire) == ModularFeature && Type == IBuildWorkerExecutor::FeatureName)
	{
		IModularFeature* NextExecutor = nullptr;
		IModularFeatures& ModularFeatures = IModularFeatures::Get();
		if (ModularFeatures.IsModularFeatureAvailable(IBuildWorkerExecutor::FeatureName))
		{
			NextExecutor = &ModularFeatures.GetModularFeature<IBuildWorkerExecutor>(IBuildWorkerExecutor::FeatureName);
		}
		SetExecutor(static_cast<IBuildWorkerExecutor*>(NextExecutor));
	}
	else if (Type == IBuildWorkerFactory::FeatureName)
	{
		RemoveWorkers(static_cast<IBuildWorkerFactory*>(ModularFeature));
	}
}

void FBuildWorkerRegistry::SetExecutor(IBuildWorkerExecutor* NewExecutor)
{
	TUniqueLock Lock(Mutex);
	IBuildWorkerExecutor* OldExecutor = Executor.load(std::memory_order_acquire);
	if (OldExecutor == NewExecutor)
	{
		return;
	}
	// Add workers before publishing the new executor so that it never builds without its workers.
	if (NewExecutor)
	{
		if (AsyncRegisterCount > 0)
		{
			NewExecutor->SetWorkersPending(true);
		}
		for (const TPair<IBuildWorkerFactory*, TArray<TUniquePtr<FBuildWorker>>>& Pair : Workers)
		{
			for (const TUniquePtr<FBuildWorker>& Worker : Pair.Value)
			{
				NewExecutor->AddWorker(Worker.Get());
			}
		}
	}
	Executor.store(NewExecutor, std::memory_order_release);
	if (OldExecutor)
	{
		for (const TPair<IBuildWorkerFactory*, TArray<TUniquePtr<FBuildWorker>>>& Pair : Workers)
		{
			for (const TUniquePtr<FBuildWorker>& Worker : Pair.Value)
			{
				OldExecutor->RemoveWorker(Worker.Get());
			}
		}
		if (AsyncRegisterCount > 0)
		{
			OldExecutor->SetWorkersPending(false);
		}
	}
}

void FBuildWorkerRegistry::BeginAsyncRegister(TNotNull<IBuildWorkerFactory*> Factory)
{
	TUniqueLock Lock(Mutex);
	if (AsyncRegisterCount++ == 0)
	{
		if (IBuildWorkerExecutor* CurrentExecutor = Executor.load(std::memory_order_acquire))
		{
			CurrentExecutor->SetWorkersPending(true);
		}
	}
}

void FBuildWorkerRegistry::EndAsyncRegister(TNotNull<IBuildWorkerFactory*> Factory)
{
	TUniqueLock Lock(Mutex);
	checkf(AsyncRegisterCount > 0, TEXT("EndAsyncRegister was called without a matching call to BeginAsyncRegister."));
	if (--AsyncRegisterCount == 0)
	{
		if (IBuildWorkerExecutor* CurrentExecutor = Executor.load(std::memory_order_acquire))
		{
			CurrentExecutor->SetWorkersPending(false);
		}
	}
}

void FBuildWorkerRegistry::AddWorkers(IBuildWorkerFactory* Factory)
{
	Factory->CreateWorkers(*this);
}

void FBuildWorkerRegistry::RemoveWorkers(IBuildWorkerFactory* Factory)
{
	Factory->AbortCreateWorkers();

	TUniqueLock Lock(Mutex);
	if (TArray<TUniquePtr<FBuildWorker>>* WorkerPtrs = Workers.Find(Factory))
	{
		if (IBuildWorkerExecutor* CurrentExecutor = Executor.load(std::memory_order_acquire))
		{
			for (TUniquePtr<FBuildWorker>& Worker : *WorkerPtrs)
			{
				CurrentExecutor->RemoveWorker(Worker.Get());
			}
		}
		Workers.Remove(Factory);
	}
}

void FBuildWorkerRegistry::RegisterWorker(FBuildWorker&& InWorker, TNotNull<IBuildWorkerFactory*> Factory)
{
	TUniquePtr<FBuildWorker> Worker = MakeUnique<FBuildWorker>(MoveTemp(InWorker));
	TUniqueLock Lock(Mutex);
	if (IBuildWorkerExecutor* CurrentExecutor = Executor.load(std::memory_order_acquire))
	{
		CurrentExecutor->AddWorker(Worker.Get());
	}
	Workers.FindOrAdd(Factory).Emplace(MoveTemp(Worker));
}

IBuildWorkerRegistry* CreateBuildWorkerRegistry(std::atomic<IBuildWorkerExecutor*>& OutExecutor)
{
	return new FBuildWorkerRegistry(OutExecutor);
}

} // UE::DerivedData::Private
