// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/TestHarnessAdapter.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Hash/ShaderHash.h"
#include "Misc/Paths.h"
#include "ShaderCore.h"

TEST_CASE_NAMED(FAutoRTFMShaderFileHashTests, "AutoRTFM.RenderCore.ShaderFileHash", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext][SupportsAutoRTFM]")
{
	const FString VirtualShaderDirectory = TEXT("/AutoRTFMShaderFileHashTests");
	if (!AllShaderSourceDirectoryMappings().Contains(VirtualShaderDirectory))
	{
		AddShaderSourceDirectoryMapping(VirtualShaderDirectory, FPaths::EngineDir() / TEXT("Shaders"));
	}

	const FString VirtualShaderFile = VirtualShaderDirectory / TEXT("Private/ByteBuffer.ush");
	const FShaderHash FirstHash = GetShaderFileHashPlatformInvariant(*VirtualShaderFile);
	const FShaderHash CachedHash = GetShaderFileHashPlatformInvariant(*VirtualShaderFile);
	CHECK(!FirstHash.IsZero());
	CHECK(FirstHash == CachedHash);
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
