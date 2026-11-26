// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Templates/FunctionFwd.h"

class UPackage;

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
};

} // namespace UE::Cook
