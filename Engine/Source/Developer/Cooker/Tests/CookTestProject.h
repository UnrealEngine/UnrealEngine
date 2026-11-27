// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Cooker/DefaultCookHost.h"
#include "Templates/Function.h"
#include "TestPackageStore.h"
#include "UObject/NameTypes.h"

class UCookOnTheFlyServer;

namespace UE::Cook::Tests
{

// A project of test assets mounted at /CookerTests/, and the store its cooks commit to.
class FCookTestProject
{
public:
	FCookTestProject();
	~FCookTestProject();

	// Saves /CookerTests/<Name> holding Value and a hard reference to /CookerTests/<Reference>.
	void SaveAsset(const TCHAR* Name, int32 Value, const TCHAR* Reference = nullptr);

	// Cooks the named assets and what they reference with a new server. Returns the packages it committed, sorted.
	TArray<FName> Cook(std::initializer_list<const TCHAR*> Names);

	// Called by Cook when the cook has started, before its first tick.
	TFunction<void(UCookOnTheFlyServer&)> OnCookStarted;
	FTestPackageStore Store;

private:
	FString RootDir;
	FString ContentDir;
	FDefaultCookHost Host;
};

}
