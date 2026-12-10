// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintAdapterFactory.h"
#include "MeshPaintComponentAdapterFactory.h"
#include "MeshPaintGeometryCollectionAdapter.h"
#include "MeshPaintingCoreTypes.h"
#include "MeshPaintSkeletalMeshAdapter.h"
#include "MeshPaintSplineMeshAdapter.h"
#include "MeshPaintStaticMeshAdapter.h"
#include "Modules/ModuleManager.h"
#include "PixelFormat.h"

namespace UE::MeshPaintingCore
{
	int32 GetMaxSupportedBytesPerPixelForPainting()
	{
		return GPixelFormats[PF_B8G8R8A8].BlockBytes;
	}
}

class FMeshPaintingCoreModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Factories are tried in registration order and the first one that builds an adapter wins, so register the most
		// specialized first. Spline meshes are static mesh components, so the spline factory must come before the static one.
		RegisterAdapterFactory(MakeShared<FMeshPaintSplineMeshComponentAdapterFactory>());
		RegisterAdapterFactory(MakeShared<FMeshPaintStaticMeshComponentAdapterFactory>());
		RegisterAdapterFactory(MakeShared<FMeshPaintSkeletalMeshComponentAdapterFactory>());
		RegisterAdapterFactory(MakeShared<FMeshPaintGeometryCollectionComponentAdapterFactory>());
	}

	virtual void ShutdownModule() override
	{
		for (TSharedRef<IMeshPaintComponentAdapterFactory> const& Factory : RegisteredFactories)
		{
			FMeshPaintComponentAdapterFactory::FactoryList.Remove(Factory);
		}
		RegisteredFactories.Reset();
	}

private:
	void RegisterAdapterFactory(TSharedRef<IMeshPaintComponentAdapterFactory> InFactory)
	{
		FMeshPaintComponentAdapterFactory::FactoryList.Add(InFactory);
		RegisteredFactories.Add(MoveTemp(InFactory));
	}

	TArray<TSharedRef<IMeshPaintComponentAdapterFactory>> RegisteredFactories;
};

IMPLEMENT_MODULE(FMeshPaintingCoreModule, MeshPaintingCore)
