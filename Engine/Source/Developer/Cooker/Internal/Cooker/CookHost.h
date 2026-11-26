// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "CoreTypes.h"
#include "Templates/FunctionFwd.h"

class UClass;
class UObject;
class UPackage;
struct FSavePackageArgs;
struct FSavePackageResultStruct;
namespace UE::Tasks { template<typename ResultType> class TTask; }

namespace UE::Cook
{

/** What the cook server needs from the process it cooks in. The editor implements it. */
class ICookHost
{
public:
	virtual ~ICookHost() = default;

	virtual void SkipShaderCompilation(bool bSkip) = 0;
	virtual void SetAllowForIncompleteShaderMaps(bool bAllow) = 0;
	virtual bool IsCompilingShaders() const = 0;
	virtual int32 GetNumRemainingShaderJobs() const = 0;
	virtual void ProcessAsyncShaderResults(float TimeSlice) = 0;
	virtual void OnMachineResourcesChanged(int32 NumCores, int32 NumCoresIncludingHyperthreads) = 0;

	/** PackageScope is called, possibly from other threads, when work for a package starts (true) and ends (false). */
	virtual void ProcessAsyncAssetTasks(TFunctionRef<void(UPackage*, bool)> PackageScope) = 0;
	virtual void TickCookObjects(float DeltaSeconds, bool bCookComplete) = 0;

	virtual bool IsMapClass(const UClass* Class) const = 0;
	virtual void LoadMapListFromIni(const FString& Section, TArray<FString>& OutMaps) = 0;
	/** The map asset in the package, or null. The functions below take what this returns. */
	virtual UObject* FindMap(UPackage* Package) = 0;
	virtual void FixupLoadedMap(UObject* Map) = 0;
	virtual void CollectMapTilesToCook(UObject* Map, TArray<FString>& OutPackages) = 0;

	/** Returns whether EndMapValidation has to be called. */
	virtual bool BeginMapValidation(UObject* Map) = 0;
	virtual void CheckMap(UObject* Map) = 0;
	virtual void EndMapValidation(UObject* Map) = 0;

	/** Prepares a map for the saves of one platform. Returns whether EndMapSaves has to be called, with bOutForced. */
	virtual bool BeginMapSaves(UObject* Map, bool& bOutForced) = 0;
	virtual void EndMapSaves(UObject* Map, bool bForced) = 0;

	virtual FSavePackageResultStruct SavePackage(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs) = 0;
	virtual UE::Tasks::TTask<FSavePackageResultStruct> SavePackageAsync(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs) = 0;
};

} // namespace UE::Cook
