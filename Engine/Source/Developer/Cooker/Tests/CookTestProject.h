// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Cooker/DefaultCookHost.h"
#include "Templates/Function.h"
#include "TestPackageStore.h"
#include "UObject/NameTypes.h"

class UObject;
namespace UE::Cook { class FCookDirector; }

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

	// Saves the package of Asset, a top level object in /CookerTests/.
	void SaveAsset(UObject* Asset);

	// Cooks the named assets and what they reference with a new server. Returns the packages it committed, sorted.
	TArray<FName> Cook(std::initializer_list<const TCHAR*> Names);

	// Called by Cook when the cook has started, before its first tick.
	TFunction<void(FCookDirector&)> OnCookStarted;
	FTestPackageStore Store;
	// Cooks save unversioned properties, the way a shipping cook does.
	bool bUnversioned = false;
	// Cooks add the game default and input packages the host names, without NoDefaultMaps and NoInputPackages.
	bool bAddGameDefaults = false;
	// The host cooks run with, if not the default host. Not owned.
	ICookHost* Host = &DefaultHost;

private:
	FString RootDir;
	FString ContentDir;
	FDefaultCookHost DefaultHost;
};

}
