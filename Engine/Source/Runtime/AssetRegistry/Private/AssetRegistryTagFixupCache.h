// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#if WITH_EDITOR

#include "AssetRegistry/AssetRegistryTagUpgrade.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"
#include "UObject/TopLevelAssetPath.h"

namespace UE::AssetRegistry::Private
{

/**
 * Everything needed to run the legacy tag fixups for assets of one class without reflection, so that packages old
 * enough to need them (see PackageMayNeedReflectionBasedTagFixup) can be processed on any thread instead of only the
 * game thread. Equivalent to running the FTagFixupClassInfo::ClassUpgraders and PostLoadAssetRegistrySearchableProperties
 * on the class's FTagFixupClassInfo::NativeClass.
 */
struct FTagFixupClassData
{
	TArray<FTagUpgrader> ClassUpgraders;
	TArray<FSearchablePropertyTagFixup> PropertyFixups;
};

/**
 * Threadsafe cache of FTagFixupClassData, keyed by asset class path.
 * Only native classes are resolved since their reflection data is fixed once a class default object is created.
 * Assets of other classes (e.g. blueprint classes) still take the game thread only upgrade path.
 */
class FTagFixupClassCache
{
public:
	static FTagFixupClassCache& Get();

	/**
	 * Returns the fixup data for AssetClassPath, resolving and caching it if AssetClassPath is a loaded native class.
	 * Returns null if it cannot be resolved (yet). Callable from any thread.
	 */
	TSharedPtr<const FTagFixupClassData> FindOrResolve(const FTopLevelAssetPath& AssetClassPath);

private:
	FRWLock Lock;
	TMap<FTopLevelAssetPath, TSharedPtr<const FTagFixupClassData>> DataByClassPath;
	/** FTagUpgraderRegistry::GetRegistrationGeneration when DataByClassPath was populated. */
	uint32 UpgraderRegistrationGeneration = 0;
};

} // namespace UE::AssetRegistry::Private

#endif // WITH_EDITOR
