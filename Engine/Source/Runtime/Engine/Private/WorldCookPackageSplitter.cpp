// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldCookPackageSplitter.h"

#if WITH_EDITOR
#include "Engine/World.h"

REGISTER_COOKPACKAGE_SPLITTER(FWorldCookPackageSplitter, UWorld);

TMap<UClass*, FWorldCookPackageSplitter::FSubSplitterFactory> FWorldCookPackageSplitter::RegisteredCookPackageSubSplitterFactories;

void FWorldCookPackageSplitter::RegisterCookPackageSubSplitterFactory(UClass* Class, FWorldCookPackageSplitter::FSubSplitterFactory Factory)
{
	check(!RegisteredCookPackageSubSplitterFactories.Contains(Class));
	RegisteredCookPackageSubSplitterFactories.Emplace(Class, MoveTemp(Factory));
}

void FWorldCookPackageSplitter::UnregisterCookPackageSubSplitterFactory(UClass* Class)
{
	check(RegisteredCookPackageSubSplitterFactories.Contains(Class));
	RegisteredCookPackageSubSplitterFactories.Remove(Class);
}

bool FWorldCookPackageSplitter::ShouldSplit(UObject* SplitData)
{
	bool bResult = false;
	if (UWorld* World = Cast<UWorld>(SplitData))
	{
		ForEachRegisteredCookPackageSubSplitterFactories(
			[&bResult, World](const FWorldCookPackageSplitter::FSubSplitterFactory& WorldCookPackageSplitterFactory)
			{
				bResult = WorldCookPackageSplitterFactory.ShouldSplit(World);
				return !bResult;
			});
	}
	return bResult;
}

void FWorldCookPackageSplitter::Teardown(ICookPackageSplitter::ETeardown Status)
{
	ForEachCookPackageSubSplitters(
		[Status](FWorldCookPackageSplitter::FSubSplitter* WorldCookPackageSplitter)
		{
			WorldCookPackageSplitter->Teardown(Status);
		});
}

bool FWorldCookPackageSplitter::UseInternalReferenceToAvoidGarbageCollect()
{
	return true;
}

ICookPackageSplitter::EGeneratedRequiresGenerator FWorldCookPackageSplitter::DoesGeneratedRequireGenerator()
{
	return EGeneratedRequiresGenerator::Populate;
}

bool FWorldCookPackageSplitter::RequiresGeneratorPackageDestructBeforeResplit()
{
	return true;
}

TArray<ICookPackageSplitter::FGeneratedPackage> FWorldCookPackageSplitter::GetGenerateList(const UPackage* OwnerPackage, const UObject* OwnerObject)
{
	const UWorld* OwnerWorld = CastChecked<const UWorld>(OwnerObject);

	check(!CookPackageSubSplitters.Num());
	ForEachRegisteredCookPackageSubSplitterFactories(
		[this, OwnerWorld](const FWorldCookPackageSplitter::FSubSplitterFactory& WorldCookPackageSplitterFactory)
		{
			if (WorldCookPackageSplitterFactory.ShouldSplit(OwnerWorld))
			{
				CookPackageSubSplitters.Emplace(WorldCookPackageSplitterFactory.MakeInstance());
			}
		});
	check(CookPackageSubSplitters.Num());

	TArray<ICookPackageSplitter::FGeneratedPackage> PackagesToGenerate;
	ForEachCookPackageSubSplitters(
		[&PackagesToGenerate, OwnerPackage, OwnerWorld](FWorldCookPackageSplitter::FSubSplitter* WorldCookPackageSplitter)
		{
			PackagesToGenerate.Append(WorldCookPackageSplitter->GetGenerateList(OwnerPackage, OwnerWorld));
		});
	return PackagesToGenerate;
}

bool FWorldCookPackageSplitter::PopulateGeneratedPackage(FPopulateContext& PopulateContext)
{
	bool bResult = false;
	ForEachCookPackageSubSplitters(
		[&bResult, &PopulateContext](FWorldCookPackageSplitter::FSubSplitter* WorldCookPackageSplitter)
		{
			bResult = WorldCookPackageSplitter->PopulateGeneratedPackage(PopulateContext);
			return bResult;
		});
	return bResult;
}

bool FWorldCookPackageSplitter::PopulateGeneratorPackage(FPopulateContext& PopulateContext)
{
	bool bResult = false;
	ForEachCookPackageSubSplitters(
		[&bResult, &PopulateContext](FWorldCookPackageSplitter::FSubSplitter* WorldCookPackageSplitter)
		{
			bResult = WorldCookPackageSplitter->PopulateGeneratorPackage(PopulateContext);
			return bResult;
		});
	return bResult;
}

void FWorldCookPackageSplitter::OnOwnerReloaded(UPackage* OwnerPackage, UObject* OwnerObject)
{
	const UWorld* OwnerWorld = CastChecked<const UWorld>(OwnerObject);
	ForEachCookPackageSubSplitters(
		[OwnerPackage, OwnerWorld](FWorldCookPackageSplitter::FSubSplitter* WorldCookPackageSplitter)
		{
			WorldCookPackageSplitter->OnOwnerReloaded(OwnerPackage, OwnerWorld);
		});
}

#endif // WITH_EDITOR