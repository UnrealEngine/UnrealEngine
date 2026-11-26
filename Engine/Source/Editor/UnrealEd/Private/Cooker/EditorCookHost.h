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
};

} // namespace UE::Cook
