// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Debug/MeshCustomPrimitiveDataTestGrid.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "SceneGraphMassCVarNames.h"
#include "UObject/UObjectGlobals.h"

#define MESH_CPD_TEST_ROOT "System.Engine.EntityFramework.Component.Mesh.CustomPrimitiveData"

/**
 * Drift guard for the material the custom primitive data test grid renders with.
 *
 * The grid only proves that authored custom primitive data reaches the draw when its material reads the slot the
 * grid writes. Editor builds author that material in code; cooked builds load the project asset named by
 * SceneGraph.Mass.Test.CustomPrimitiveData.GridMaterialPath. Both are held to ValidateTestGridMaterialContract here,
 * since either can drift on its own.
 */
namespace MeshCustomPrimitiveDataTestGridTests
{

static bool TestMaterialMeetsContract(FAutomationTestBase& Test, const UMaterialInterface& Material)
{
	FString FailureReason;
	if (UE::SceneGraphDebug::ValidateTestGridMaterialContract(Material, FailureReason))
	{
		return true;
	}

	Test.AddError(FString::Printf(TEXT("Grid material '%s' cannot show the grid's colors: %s"), *Material.GetPathName(), *FailureReason));
	return false;
}

} // namespace MeshCustomPrimitiveDataTestGridTests

#if WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshCustomPrimitiveDataTestGridAuthoredMaterialTest, MESH_CPD_TEST_ROOT ".AuthoredMaterialMeetsContract", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshCustomPrimitiveDataTestGridAuthoredMaterialTest::RunTest(const FString& Parameters)
{
	using namespace MeshCustomPrimitiveDataTestGridTests;

	UMaterial* AuthoredMaterial = UE::SceneGraphDebug::BuildCustomPrimitiveDataDebugMaterial();
	UTEST_NOT_NULL(TEXT("The editor authors a debug material"), AuthoredMaterial);

	TestMaterialMeetsContract(*this, *AuthoredMaterial);
	return true;
}

#endif // WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshCustomPrimitiveDataTestGridConfiguredMaterialTest, MESH_CPD_TEST_ROOT ".ConfiguredMaterialMeetsContract", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMeshCustomPrimitiveDataTestGridConfiguredMaterialTest::RunTest(const FString& Parameters)
{
	using namespace MeshCustomPrimitiveDataTestGridTests;

	// The engine cannot name a project asset, so this half only has something to check where a project configured one.
	const IConsoleVariable* MaterialPathVariable = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::MassTestCustomPrimitiveDataGridMaterialPathCVarName);
	UTEST_NOT_NULL(TEXT("The test grid material path console variable exists"), MaterialPathVariable);
	const FString MaterialPath = MaterialPathVariable->GetString();
	if (MaterialPath.IsEmpty())
	{
		AddInfo(FString::Printf(TEXT("%s is not set: this project configures no grid material, nothing to validate"),
			UE::SceneGraphConfig::MassTestCustomPrimitiveDataGridMaterialPathCVarName));
		return true;
	}

	UMaterialInterface* ConfiguredMaterial = LoadObject<UMaterialInterface>(nullptr, *MaterialPath);
	if (!TestNotNull(*FString::Printf(TEXT("The configured grid material '%s' loads (a cooked build needs it in the cook)"), *MaterialPath), ConfiguredMaterial))
	{
		return false;
	}

	TestMaterialMeetsContract(*this, *ConfiguredMaterial);
	return true;
}

#undef MESH_CPD_TEST_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
