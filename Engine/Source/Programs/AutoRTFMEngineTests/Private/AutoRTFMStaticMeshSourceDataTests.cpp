// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/TestHarnessAdapter.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/StaticMeshSourceData.h"
#include "RawMesh.h"

TEST_CASE_NAMED(FAutoRTFMStaticMeshSourceDataTests, "AutoRTFM.StaticMesh.SourceData", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext][SupportsAutoRTFM]")
{
	FStaticMeshSourceModel SourceModel;

	CHECK(!SourceModel.IsSourceModelInitialized());
	CHECK(SourceModel.GetMeshDescriptionBulkData() == nullptr);

}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
