// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The material cook host is RenderCooker's, in a process without Engine: its calls work on a material with no cooked
// resources, where the default host of RenderAssets asserts. The class default object is used, since a new material
// loads the default materials, and loading a material still needs Engine's build host.

#if WITH_LOW_LEVEL_TESTS && WITH_EDITOR

#include "Materials/Material.h"
#include "Materials/MaterialCookHost.h"
#include "MaterialShared.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "TestHarness.h"

namespace UE::Materials::Tests
{

TEST_CASE("RenderCooker::MaterialCook::The cook host serves a material without Engine", "[RenderCooker]")
{
	UMaterial* Material = GetMutableDefault<UMaterial>();
	IMaterialCookHost& Host = GetMaterialCookHost();

	TArray<const FMaterialResource*, TInlineAllocator<4>> Resources;
	Host.GetCookedCacheMaterialResources(*Material, Resources);
	CHECK(Resources.IsEmpty());
	CHECK_FALSE(Host.Material_IsCachedCookedPlatformDataLoaded(*Material, nullptr));

	TArray<uint8> Bytes;
	TArray<FMaterialResource> Loaded;
	FMemoryWriter Writer(Bytes);
	Host.SerializeInlineShaderMapsForCook(*Material, Writer, Loaded);
	CHECK(Bytes.Num() == sizeof(int32));

	FMemoryReader Reader(Bytes);
	Host.SerializeInlineShaderMapsForCook(*Material, Reader, Loaded);
	CHECK(Loaded.IsEmpty());
	CHECK(Reader.Tell() == Bytes.Num());

	Host.Material_ClearAllCachedCookedPlatformData(*Material);
}

} // namespace UE::Materials::Tests

#endif // WITH_LOW_LEVEL_TESTS && WITH_EDITOR
