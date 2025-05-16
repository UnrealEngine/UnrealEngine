// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR
#include "CookPackageSplitter.h"
#include "OverrideVoidReturnInvoker.h"
#include "Engine/World.h"
#include "Templates/Function.h"
#endif

#define UE_API ENGINE_API

#if WITH_EDITOR
class FWorldCookPackageSplitter : public FGCObject, ICookPackageSplitter
{
	DEFINE_COOKPACKAGE_SPLITTER(FWorldCookPackageSplitter, UWorld);

public:
	~FWorldCookPackageSplitter();

	struct FSubSplitter
	{
		FSubSplitter(TNotNull<const UWorld*> InWorld)
			: World(InWorld)
		{}

		virtual ~FSubSplitter()
		{}

		//~Begin FSubSplitter interface
		virtual TArray<ICookPackageSplitter::FGeneratedPackage> GetGenerateList(const UPackage* OwnerPackage) = 0;
		virtual bool PopulateGeneratedPackage(ICookPackageSplitter::FPopulateContext& PopulateContext) = 0;
		virtual bool PopulateGeneratorPackage(ICookPackageSplitter::FPopulateContext& PopulateContext) = 0;
		virtual void Teardown(ICookPackageSplitter::ETeardown Status) = 0;
		//~End FSubSplitter interface

		TNotNull<const UWorld*> World;
	};

	struct FSubSplitterFactory
	{
		TFunction<bool(TNotNull<const UWorld*>)> ShouldSplit;
		TFunction<FSubSplitter*(TNotNull<const UWorld*>)> MakeInstance;
	};

	static UE_API void RegisterCookPackageSubSplitterFactory(UClass* Class, FSubSplitterFactory Factory);
	static UE_API void UnregisterCookPackageSubSplitterFactory(UClass* Class);

protected:
	static TMap<UClass*, FSubSplitterFactory> RegisteredCookPackageSubSplitterFactories;

	template<typename FuncType>
	static bool ForEachRegisteredCookPackageSubSplitterFactories(FuncType Func)
	{
		TOverrideVoidReturnInvoker Invoker(true, Func);
		for (const TPair<UClass*, FSubSplitterFactory>& RegisteredCookPackageSubSplitterFactory : RegisteredCookPackageSubSplitterFactories)
		{
			if (!Invoker(RegisteredCookPackageSubSplitterFactory.Value))
			{
				return false;
			}
		}
		return true;
	}

	//~Begin FGCObject interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	//~End FGCObject interface

	//~ Begin of ICookPackageSplitter
	static bool ShouldSplit(UObject* SplitData);
	static FString GetSplitterDebugName() { return TEXT("FWorldCookPackageSplitter"); }

	virtual bool UseInternalReferenceToAvoidGarbageCollect() override;
	virtual EGeneratedRequiresGenerator DoesGeneratedRequireGenerator() override;
	virtual bool RequiresGeneratorPackageDestructBeforeResplit() override;
	virtual TArray<ICookPackageSplitter::FGeneratedPackage> GetGenerateList(const UPackage* OwnerPackage, const UObject* OwnerObject) override;
	virtual bool PopulateGeneratedPackage(FPopulateContext& PopulateContext) override;
	virtual bool PopulateGeneratorPackage(FPopulateContext& PopulateContext) override;
	virtual void OnOwnerReloaded(UPackage* OwnerPackage, UObject* OwnerObject) override;
	virtual void Teardown(ETeardown Status) override;
	//~ End of ICookPackageSplitter

	TArray<TUniquePtr<FSubSplitter>> CookPackageSubSplitters;

	template<typename FuncType>
	bool ForEachCookPackageSubSplitters(FuncType Func)
	{
		TOverrideVoidReturnInvoker Invoker(true, Func);
		for (const TUniquePtr<FWorldCookPackageSplitter::FSubSplitter>& CookPackageSubSplitter : CookPackageSubSplitters)
		{
			if (!Invoker(CookPackageSubSplitter.Get()))
			{
				return false;
			}
		}
		return true;
	}

	void OnWorldCleanup(UWorld* InWorld, bool bSessionEnded, bool bCleanupResources);

	TObjectPtr<UWorld> ReferencedWorld = nullptr;
	bool bForceInitializedWorld = false;
	bool bInitializedPhysicsSceneForSave = false;
};
#endif // WITH_EDITOR

#undef UE_API