// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Cooker/CookHost.h"

namespace UE::Cook
{

class FEditorCookHost final : public ICookHost
{
public:
	virtual void SkipShaderCompilation(bool bSkip) override;
	virtual void SetAllowForIncompleteShaderMaps(bool bAllow) override;
	virtual bool IsCompilingShaders() const override;
	virtual int32 GetNumRemainingShaderJobs() const override;
	virtual void ProcessAsyncShaderResults(float TimeSlice) override;
	virtual void OnMachineResourcesChanged(int32 NumCores, int32 NumCoresIncludingHyperthreads) override;

	virtual void ProcessAsyncAssetTasks(TFunctionRef<void(UPackage*, bool)> PackageScope) override;
	virtual void TickCookObjects(float DeltaSeconds, bool bCookComplete) override;

	virtual bool IsMapClass(const UClass* Class) const override;
	virtual void LoadMapListFromIni(const FString& Section, TArray<FString>& OutMaps) override;
	virtual UObject* FindMap(UPackage* Package) override;
	virtual void FixupLoadedMap(UObject* Map) override;
	virtual void CollectMapTilesToCook(UObject* Map, TArray<FString>& OutPackages) override;

	virtual bool BeginMapValidation(UObject* Map) override;
	virtual void CheckMap(UObject* Map) override;
	virtual void EndMapValidation(UObject* Map) override;

	virtual bool BeginMapSaves(UObject* Map, bool& bOutForced) override;
	virtual void EndMapSaves(UObject* Map, bool bForced) override;

	virtual FSavePackageResultStruct SavePackage(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs) override;
	virtual UE::Tasks::TTask<FSavePackageResultStruct> SavePackageAsync(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs) override;
};

} // namespace UE::Cook
