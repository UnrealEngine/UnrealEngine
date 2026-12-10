// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialCache/MaterialCacheStats.h"
#include "Engine/Engine.h"
#include "Misc/CoreMisc.h"
#include "Misc/Parse.h"

DEFINE_STAT(STAT_MaterialCacheCpu);
DEFINE_STAT(STAT_MaterialCacheGpu);
DEFINE_STAT(STAT_MaterialCacheGpuGrid);

#if STATS

class FMaterialCacheStatsExec final : public FSelfRegisteringExec
{
protected:
	virtual bool Exec_Dev(UWorld* InWorld, const TCHAR* Cmd, FOutputDevice& Ar) override
	{
		if (!GEngine || !FParse::Command(&Cmd, TEXT("stat")))
		{
			return false;
		}

		FString Group;
		if (!FParse::Token(Cmd, Group, false) || !Group.Equals(TEXT("MaterialCache"), ESearchCase::IgnoreCase))
		{
			return false;
		}

		GEngine->Exec(InWorld, TEXT("stat MaterialCacheCPU"), Ar);
		GEngine->Exec(InWorld, TEXT("stat MaterialCacheGPU"), Ar);
		GEngine->Exec(InWorld, TEXT("stat MaterialCacheGPUGrid"), Ar);
		GEngine->Exec(InWorld, TEXT("stat MaterialCachePages"), Ar);

		return true;
	}
};

static FMaterialCacheStatsExec GMaterialCacheStatsExec;

#endif // STATS
