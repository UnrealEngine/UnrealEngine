// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/ARFilter.h"
#include "Async/Mutex.h"
#include "Containers/Map.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/AssetRegistryInterface.h"
#include "UObject/NameTypes.h"

struct FAssetData;
class ITargetPlatform;

#define UE_API COOKER_API

namespace UE::CookAssetRegistryAccessTracker
{
	struct FRecord
	{
		FARFilter Filter;
		const ITargetPlatform* Platform;

		/** 
		 * If true, when the dependency for the asset registry query is created, it will also create a package dependency for each package
		 * returned by the query.
		*/
		bool bAddPackageDependencies = false;

		UE_API bool operator==(const FRecord& Other) const;
		UE_API bool operator<(const FRecord& Other) const;
	};

	class FCookAssetRegistryAccessTracker : public FNoncopyable
	{
	public:
		UE_API static FCookAssetRegistryAccessTracker& Get();

		UE_API void Init();
		UE_API void Shutdown();

		UE_API TArray<FRecord> GetRecords(const FName& PackageName, const ITargetPlatform* Platform) const;

	private:
		FCookAssetRegistryAccessTracker();
		virtual ~FCookAssetRegistryAccessTracker();

		void OnEnumerateAssets(const FARCompiledFilter& Filter, UE::AssetRegistry::EEnumerateAssetsFlags Flag);

		static FCookAssetRegistryAccessTracker Singleton;

		TMap<FName, TSet<FRecord>> AccessRecords;

		FDelegateHandle Handle;

		// Use a mutex rather than a critical section for synchronization.  Calls into system libraries, such as windows critical section
		// functions, are 50 times more expensive on build farm VMs, radically affecting cook times, which this avoids. 
		mutable UE::FMutex RecordsMutex;
		bool bEnabled = false;
	};
}

#undef UE_API
