// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataBuildWorkerRegistry.h"

#include "Algo/Find.h"
#include "Async/SharedLock.h"
#include "Async/SharedMutex.h"
#include "Async/UniqueLock.h"
#include "Containers/SharedString.h"
#include "Containers/StringView.h"
#include "DerivedDataBuildKey.h"
#include "DerivedDataBuildPrivate.h"
#include "DerivedDataBuildWorker.h"
#include "Features/IModularFeatures.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Templates/Function.h"

namespace UE::DerivedData
{

FBuildWorker::FBuildWorker(const FBuildWorkerKey& InKey, FCbObject&& InWorker, TUniquePtr<IBuildWorkerResolver> InResolver)
	: Worker(MoveTemp(InWorker))
	, Key(InKey)
	, Resolver(MoveTemp(InResolver))
{
}

FBuildWorkerKey FBuildWorker::GetKey() const
{
	return Key;
}

FUtf8StringView FBuildWorker::GetName() const
{
	return Worker.FindView(ANSITEXTVIEW("Name")).AsString();
}

FUtf8StringView FBuildWorker::GetPath() const
{
	return Worker.FindView(ANSITEXTVIEW("Path")).AsString();
}

FUtf8StringView FBuildWorker::GetHostPlatform() const
{
	return Worker.FindView(ANSITEXTVIEW("HostPlatform")).AsString();
}

FGuid FBuildWorker::GetBuildSystemVersion() const
{
	return Worker.FindView(ANSITEXTVIEW("BuildSystemVersion")).AsUuid();
}

void FBuildWorker::IterateFunctions(TFunctionRef<void (FUtf8StringView Name, const FGuid& Version)> Visitor) const
{
	for (FCbFieldView It : Worker.FindView(ANSITEXTVIEW("Functions")))
	{
		Visitor(It[ANSITEXTVIEW("Name")].AsString(), It[ANSITEXTVIEW("Version")].AsUuid());
	}
}

void FBuildWorker::IterateFiles(TFunctionRef<void (FUtf8StringView Path, const FIoHash& RawHash, uint64 RawSize)> Visitor) const
{
	for (FCbFieldView It : Worker.FindView(ANSITEXTVIEW("Files")))
	{
		Visitor(It[ANSITEXTVIEW("Path")].AsString(), It[ANSITEXTVIEW("RawHash")].AsHash(), It[ANSITEXTVIEW("RawSize")].AsUInt64());
	}
}

void FBuildWorker::IterateExecutables(TFunctionRef<void (FUtf8StringView Path, const FIoHash& RawHash, uint64 RawSize)> Visitor) const
{
	for (FCbFieldView It : Worker.FindView(ANSITEXTVIEW("Executables")))
	{
		Visitor(It[ANSITEXTVIEW("Path")].AsString(), It[ANSITEXTVIEW("RawHash")].AsHash(), It[ANSITEXTVIEW("RawSize")].AsUInt64());
	}
}

void FBuildWorker::IterateEnvironment(TFunctionRef<void (FUtf8StringView Name, FUtf8StringView Value)> Visitor) const
{
	for (FCbFieldView It : Worker.FindView(ANSITEXTVIEW("Environment")))
	{
		Visitor(It[ANSITEXTVIEW("Name")].AsString(), It[ANSITEXTVIEW("Value")].AsString());
	}
}

void FBuildWorker::Resolve(TConstArrayView<FIoHash> RawHashes, IRequestOwner& Owner, FOnBuildWorkerResolved&& OnResolved) const
{
	Resolver->Resolve(RawHashes, Owner, MoveTemp(OnResolved));
}

TOptional<FBuildWorker> FBuildWorker::Load(const FBuildWorkerKey& Key, FCbObject&& Worker, TUniquePtr<IBuildWorkerResolver> Resolver)
{
	if (Key.Hash == Worker.GetHash())
	{
		return FBuildWorker(Key, MoveTemp(Worker), MoveTemp(Resolver));
	}
	return {};
}

FBuildWorker FBuildWorkerBuilder::Build(TUniquePtr<IBuildWorkerResolver> Resolver)
{
	Functions.Sort();
	Files.Sort();
	Executables.Sort();
	Environment.Sort();

	TCbWriter<4096> Writer;
	Writer.BeginObject();

	Writer.AddString(ANSITEXTVIEW("Name"), WorkerName);
	Writer.AddString(ANSITEXTVIEW("Path"), WorkerPath);
	Writer.AddString(ANSITEXTVIEW("HostPlatform"), HostPlatform);
	Writer.AddUuid(ANSITEXTVIEW("BuildSystemVersion"), BuildSystemVersion);

	if (!Functions.IsEmpty())
	{
		Writer.BeginArray(ANSITEXTVIEW("Functions"));
		for (const TTuple<FUtf8String, FGuid>& Function : Functions)
		{
			const FUtf8String& Name = Function.Get<FUtf8String>();
			const FGuid& Version = Function.Get<FGuid>();
			UE_CLOGF(!Version.IsValid(), LogDerivedDataBuild, Error,
				"Version of zero is not allowed in build function with the name %s in build worker '%s'.",
				*WriteToUtf8String<32>(Name), *WorkerName);
			Writer.BeginObject();
			Writer.AddString(ANSITEXTVIEW("Name"), Name);
			Writer.AddUuid(ANSITEXTVIEW("Version"), Version);
			Writer.EndObject();
		}
		Writer.EndArray();
	}

	if (!Files.IsEmpty())
	{
		Writer.BeginArray(ANSITEXTVIEW("Files"));
		for (const TTuple<FUtf8String, FIoHash, uint64>& File : Files)
		{
			Writer.BeginObject();
			Writer.AddString(ANSITEXTVIEW("Path"), File.Get<FUtf8String>());
			Writer.AddBinaryAttachment(ANSITEXTVIEW("RawHash"), File.Get<FIoHash>());
			Writer.AddInteger(ANSITEXTVIEW("RawSize"), File.Get<uint64>());
			Writer.EndObject();
		}
		Writer.EndArray();
	}

	if (!Executables.IsEmpty())
	{
		Writer.BeginArray(ANSITEXTVIEW("Executables"));
		for (const TTuple<FUtf8String, FIoHash, uint64>& Executable : Executables)
		{
			Writer.BeginObject();
			Writer.AddString(ANSITEXTVIEW("Path"), Executable.Get<FUtf8String>());
			Writer.AddBinaryAttachment(ANSITEXTVIEW("RawHash"), Executable.Get<FIoHash>());
			Writer.AddInteger(ANSITEXTVIEW("RawSize"), Executable.Get<uint64>());
			Writer.EndObject();
		}
		Writer.EndArray();
	}

	if (!Environment.IsEmpty())
	{
		Writer.BeginArray(ANSITEXTVIEW("Environment"));
		for (const TTuple<FUtf8String, FUtf8String>& Var : Environment)
		{
			Writer.BeginObject();
			Writer.AddString(ANSITEXTVIEW("Name"), Var.Get<0>());
			Writer.AddString(ANSITEXTVIEW("Value"), Var.Get<1>());
			Writer.EndObject();
		}
		Writer.EndArray();
	}

	Writer.EndObject();
	FCbObject Worker = Writer.Save().AsObject();
	return FBuildWorker({Worker.GetHash()}, MoveTemp(Worker), MoveTemp(Resolver));
}

} // UE::DerivedData

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::DerivedData::Private
{

class FBuildWorkerRegistry final : public IBuildWorkerRegistry
{
public:
	FBuildWorkerRegistry();
	~FBuildWorkerRegistry();

	FBuildWorker* FindWorker(
		const FUtf8SharedString& Function,
		const FGuid& FunctionVersion,
		const FGuid& BuildSystemVersion,
		IBuildWorkerExecutor*& OutWorkerExecutor) const final;

private:
	void OnModularFeatureRegistered(const FName& Type, IModularFeature* ModularFeature);
	void OnModularFeatureUnregistered(const FName& Type, IModularFeature* ModularFeature);

	void AddWorker(IBuildWorkerFactory* Factory);
	void RemoveWorker(IBuildWorkerFactory* Factory);

private:
	IBuildWorkerExecutor* Executor = nullptr;
	TMap<IBuildWorkerFactory*, TUniquePtr<FBuildWorker>> Workers;
	TMultiMap<TTuple<FUtf8SharedString, FGuid>, FBuildWorker*> Functions;
	mutable FSharedMutex Mutex;
};

FBuildWorkerRegistry::FBuildWorkerRegistry()
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	if (ModularFeatures.IsModularFeatureAvailable(IBuildWorkerExecutor::FeatureName))
	{
		Executor = &ModularFeatures.GetModularFeature<IBuildWorkerExecutor>(IBuildWorkerExecutor::FeatureName);
	}
	for (IBuildWorkerFactory* Worker : ModularFeatures.GetModularFeatureImplementations<IBuildWorkerFactory>(IBuildWorkerFactory::FeatureName))
	{
		AddWorker(Worker);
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
	if (!Executor && Type == IBuildWorkerExecutor::FeatureName)
	{
		TUniqueLock Lock(Mutex);
		Executor = static_cast<IBuildWorkerExecutor*>(ModularFeature);
	}
	else if (Type == IBuildWorkerFactory::FeatureName)
	{
		AddWorker(static_cast<IBuildWorkerFactory*>(ModularFeature));
	}
}

void FBuildWorkerRegistry::OnModularFeatureUnregistered(const FName& Type, IModularFeature* ModularFeature)
{
	if (Executor == ModularFeature && Type == IBuildWorkerExecutor::FeatureName)
	{
		IModularFeature* NextExecutor = nullptr;
		IModularFeatures& ModularFeatures = IModularFeatures::Get();
		if (ModularFeatures.IsModularFeatureAvailable(IBuildWorkerExecutor::FeatureName))
		{
			NextExecutor = &ModularFeatures.GetModularFeature<IBuildWorkerExecutor>(IBuildWorkerExecutor::FeatureName);
		}
		TUniqueLock Lock(Mutex);
		Executor = static_cast<IBuildWorkerExecutor*>(NextExecutor);
	}
	else if (Type == IBuildWorkerFactory::FeatureName)
	{
		RemoveWorker(static_cast<IBuildWorkerFactory*>(ModularFeature));
	}
}

void FBuildWorkerRegistry::AddWorker(IBuildWorkerFactory* Factory)
{
	FBuildWorkerBuilder Builder;
	if (TOptional<FBuildWorker> OptionalWorker = Factory->Build(Builder))
	{
		TUniquePtr<FBuildWorker> Worker = MakeUnique<FBuildWorker>(MoveTemp(OptionalWorker.GetValue()));
		TUniqueLock Lock(Mutex);
		Worker->IterateFunctions([this, Worker = Worker.Get()](FUtf8StringView Name, const FGuid& Version)
		{
			Functions.Emplace(MakeTuple(FUtf8SharedString(Name), Version), Worker);
		});
		Workers.Emplace(Factory, MoveTemp(Worker));
	}
}

void FBuildWorkerRegistry::RemoveWorker(IBuildWorkerFactory* Factory)
{
	TUniqueLock Lock(Mutex);
	TUniquePtr<FBuildWorker>& Worker = Workers.FindChecked(Factory);
	Worker->IterateFunctions([this, Worker = Worker.Get()](FUtf8StringView Name, const FGuid& Version)
	{
		Functions.Remove(MakeTuple(FUtf8SharedString(Name), Version), Worker);
	});
	Workers.Remove(Factory);
}

FBuildWorker* FBuildWorkerRegistry::FindWorker(
	const FUtf8SharedString& Function,
	const FGuid& FunctionVersion,
	const FGuid& BuildSystemVersion,
	IBuildWorkerExecutor*& OutWorkerExecutor) const
{
	TSharedLock Lock(Mutex);
	if (Executor)
	{
		TConstArrayView<FUtf8StringView> ExecutorHostPlatforms = Executor->GetHostPlatforms();
		TArray<FBuildWorker*, TInlineAllocator<8>> FunctionWorkers;
		Functions.MultiFind(MakeTuple(Function, FunctionVersion), FunctionWorkers);
		for (FBuildWorker* Worker : FunctionWorkers)
		{
			if (Worker->GetBuildSystemVersion() == BuildSystemVersion &&
				Algo::Find(ExecutorHostPlatforms, Worker->GetHostPlatform()))
			{
				OutWorkerExecutor = Executor;
				return Worker;
			}
		}
	}
	OutWorkerExecutor = nullptr;
	return nullptr;
}

IBuildWorkerRegistry* CreateBuildWorkerRegistry()
{
	return new FBuildWorkerRegistry();
}

} // UE::DerivedData::Private
