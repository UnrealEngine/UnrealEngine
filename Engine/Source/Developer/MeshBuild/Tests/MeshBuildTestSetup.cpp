// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Starts the process the tests in this folder share: the object system, without Engine, an RHI or a render thread.
// A test executable built from a target such as an editor starts the process itself, and has room for one global setup only.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION

#include "Editor/IEditorMeshBuilderProvider.h"
#include "Misc/Optional.h"
#include "TestRunner.h"

#include <catch2/catch_test_macros.hpp>
#define UE_MAINLOOP_PROJECT_STEPS 0
#include "MainLoopSteps.inl"

namespace UE::MeshBuild::Tests
{

static TOptional<MainLoop::FContext> GContext;
static TOptional<MainLoop::FLoop> GLoop;

#if WITH_EDITORONLY_DATA

/**
 * Stands in for the MeshBuilder module, which depends on this module and isn't part of this process. With editor code, saving
 * a static mesh asks for the builder's version, for the schema of the class. Nothing here builds a mesh, so every build fails.
 */
class FTestMeshBuilderProvider : public IEditorMeshBuilderProvider
{
public:
	virtual void LoadForPlatform(const ITargetPlatform* TargetPlatform) override
	{
	}

	virtual void AppendToDDCKey(const ITargetPlatform* TargetPlatform, FString& DDCKey, EMeshBuilderDDCKeyFlags Flags) override
	{
		DDCKey += TEXT("MeshBuildTests");
	}

	virtual bool BuildMesh(const ITargetPlatform* TargetPlatform, FStaticMeshRenderData& OutRenderData, const FStaticMeshBuildParameters& BuildParameters) override
	{
		return false;
	}

	virtual bool BuildMeshVertexPositions(const ITargetPlatform* TargetPlatform, UObject* StaticMesh, TArray<uint32>& Indices, TArray<FVector3f>& Vertices, FStaticMeshSectionArray& Sections) override
	{
		return false;
	}

	virtual bool BuildSkeletalMesh(const ITargetPlatform* TargetPlatform, FSkeletalMeshRenderData& OutRenderData, const FSkeletalMeshBuildParameters& SkeletalMeshBuildParameters) override
	{
		return false;
	}

	virtual bool BuildSkeletalMeshLODs(const ITargetPlatform* TargetPlatform, FSkeletalMeshRenderData& OutRenderData, USkeletalMesh* SkeletalMesh) override
	{
		return false;
	}

	virtual void PostBuildSkeletalMesh(const ITargetPlatform* TargetPlatform, FSkeletalMeshRenderData* SkeletalMeshRenderData, USkinnedAsset* SkinnedAsset) override
	{
	}
};

static FTestMeshBuilderProvider GMeshBuilderProvider;

#endif // WITH_EDITORONLY_DATA

} // namespace UE::MeshBuild::Tests

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	using namespace UE::MainLoop;
	using namespace UE::MeshBuild::Tests;

#if WITH_EDITORONLY_DATA
	SetEditorMeshBuilderProvider(&GMeshBuilderProvider);
#endif // WITH_EDITORONLY_DATA

	GContext.Emplace(TEXTVIEW("-unattended"));
	GLoop.Emplace(*GContext);
	GLoop->Add(GetProcessSteps());
	GLoop->Add(GetCoreSteps());
	GLoop->Add(GetCoreUObjectSteps());
	GLoop->Require({ Steps::Config, Steps::Threads, Steps::ConsoleVariables, Steps::UObjectRegistration });
	verify(GLoop->Init());
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	using namespace UE::MeshBuild::Tests;

	GLoop.Reset();
	GContext.Reset();

#if WITH_EDITORONLY_DATA
	SetEditorMeshBuilderProvider(nullptr);
#endif // WITH_EDITORONLY_DATA
}

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION
