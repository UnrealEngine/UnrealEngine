// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityMetaDataProxies.h"

#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Misc/PackageName.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/SoftObjectPath.h"

namespace UE::EntityMetaData
{
	namespace ProxyAssetsPrivate
	{
		/** A streamable handle, which keeps in memory the assets it was asked for, loaded by it or before it. */
		class FStreamableRequest final : public IProxyAssetRequest
		{
		public:
			explicit FStreamableRequest(TSharedRef<FStreamableHandle> InHandle)
				: Handle(MoveTemp(InHandle))
			{
			}

			virtual ~FStreamableRequest() override
			{
				// A canceled handle does not call its completion; one that completed only lets go of its assets
				Handle->CancelHandle();
			}

		private:
			TSharedRef<FStreamableHandle> Handle;
		};
	}

	TUniquePtr<IProxyAssetRequest> RequestProxyAssetLoad(TConstArrayView<FSoftObjectPath> AssetPaths, TFunction<void()> OnLoaded)
	{
		using namespace ProxyAssetsPrivate;

		TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::RequestProxyAssetLoad);

		// An asset whose package has no file is in memory already (never saved, or script) or missing. A missing one is not asked for:
		// it is reported once, when the proxy is created, rather than by every request that names it
		TArray<FSoftObjectPath> PathsToLoad;
		PathsToLoad.Reserve(AssetPaths.Num());
		for (const FSoftObjectPath& AssetPath : AssetPaths)
		{
			if (!AssetPath.IsNull() && (AssetPath.ResolveObject() || FPackageName::DoesPackageExist(AssetPath.GetLongPackageName())))
			{
				PathsToLoad.Add(AssetPath);
			}
		}

		// The streamable manager completes a request whatever became of its loads: an asset that failed to load is missing when the
		// proxy is created, and does not keep the others of the request from being there
		const TSharedPtr<FStreamableHandle> Handle = PathsToLoad.IsEmpty() ? nullptr : UAssetManager::GetStreamableManager().RequestAsyncLoad(
			MoveTemp(PathsToLoad), FStreamableDelegate(), FStreamableManager::DefaultAsyncLoadPriority, /*bManageActiveHandle*/ false, /*bStartStalled*/ false,
			TEXT("UE::EntityMetaData::RequestProxyAssetLoad"));
		if (!Handle)
		{
			OnLoaded();
			return nullptr;
		}

		TUniquePtr<IProxyAssetRequest> Request = MakeUnique<FStreamableRequest>(Handle.ToSharedRef());
		if (Handle->HasLoadCompleted())
		{
			// Everything was in memory: said now, rather than by the delegate the manager would call on a later frame
			OnLoaded();
		}
		else
		{
			Handle->BindCompleteDelegate(FStreamableDelegate::CreateLambda(
				[OnLoaded = MoveTemp(OnLoaded)]()
				{
					OnLoaded();
				}));
		}
		return Request;
	}
}
