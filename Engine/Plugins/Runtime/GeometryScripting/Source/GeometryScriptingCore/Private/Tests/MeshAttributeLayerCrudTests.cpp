// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/MeshBasicEditFunctions.h"
#include "GeometryScript/MeshPolygroupFunctions.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "GeometryScript/MeshQueryFunctions.h"
#include "Misc/AutomationTest.h"
#include "UDynamicMesh.h"

// Tests for UE-400825 (polygroup layer delete/rename) and UE-400826 (attached attribute CRUD).

namespace UE::GeometryScriptTests::AttributeLayerCrudLocals
{

static UDynamicMesh* MakeBoxMesh()
{
	UDynamicMesh* const Mesh = NewObject<UDynamicMesh>();
	FGeometryScriptPrimitiveOptions PrimitiveOptions;
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
		Mesh, PrimitiveOptions, FTransform::Identity, 50.0f, 50.0f, 50.0f);
	return Mesh;
}

} // namespace UE::GeometryScriptTests::AttributeLayerCrudLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptPolygroupLayerCrudTest,
	"GeometryScript.Polygroups.NamedLayerCrud",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptPolygroupLayerCrudTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::AttributeLayerCrudLocals;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
	UDynamicMesh* const Mesh = MakeBoxMesh();

	// Add two named layers
	FGeometryScriptGroupLayer LayerA, LayerB;
	bool bAlreadyExisted = true;
	UGeometryScriptLibrary_MeshPolygroupFunctions::AddNamedPolygroupLayer(Mesh, "LayerA", LayerA, bAlreadyExisted, Debug);
	UTEST_FALSE("LayerA was new", bAlreadyExisted);
	UGeometryScriptLibrary_MeshPolygroupFunctions::AddNamedPolygroupLayer(Mesh, "LayerB", LayerB, bAlreadyExisted, Debug);
	UTEST_FALSE("LayerB was new", bAlreadyExisted);
	UTEST_EQUAL("Two extended layers exist", Mesh->GetMeshRef().Attributes()->NumPolygroupLayers(), 2);

	// Adding an existing name reports bAlreadyExisted and returns the existing layer
	UGeometryScriptLibrary_MeshPolygroupFunctions::AddNamedPolygroupLayer(Mesh, "LayerA", LayerA, bAlreadyExisted, Debug);
	UTEST_TRUE("Duplicate add reported bAlreadyExisted", bAlreadyExisted);
	UTEST_EQUAL("Duplicate add did not add a layer", Mesh->GetMeshRef().Attributes()->NumPolygroupLayers(), 2);

	// Rename and verify it is findable under the new name only
	bool bFound = false;
	UGeometryScriptLibrary_MeshPolygroupFunctions::RenameNamedPolygroupLayer(Mesh, "LayerA", "LayerRenamed", bFound, Debug);
	UTEST_TRUE("Rename found the layer", bFound);
	FGeometryScriptGroupLayer FoundLayer;
	EGeometryScriptSearchOutcomePins Outcome = EGeometryScriptSearchOutcomePins::NotFound;
	UGeometryScriptLibrary_MeshPolygroupFunctions::FindExtendedPolygroupLayerByName(Mesh, "LayerRenamed", FoundLayer, Outcome, Debug);
	UTEST_TRUE("Renamed layer is findable", Outcome == EGeometryScriptSearchOutcomePins::Found);
	UGeometryScriptLibrary_MeshPolygroupFunctions::FindExtendedPolygroupLayerByName(Mesh, "LayerA", FoundLayer, Outcome, Debug);
	UTEST_TRUE("Old name is gone", Outcome == EGeometryScriptSearchOutcomePins::NotFound);

	// Renaming to the same name is a no-op success
	UGeometryScriptLibrary_MeshPolygroupFunctions::RenameNamedPolygroupLayer(Mesh, "LayerRenamed", "LayerRenamed", bFound, Debug);
	UTEST_TRUE("Same-name rename is a no-op success", bFound);

	// Delete the first layer; the second remains and is still findable after the index shift
	UGeometryScriptLibrary_MeshPolygroupFunctions::DeleteNamedPolygroupLayer(Mesh, "LayerRenamed", bFound, Debug);
	UTEST_TRUE("Delete found the layer", bFound);
	UTEST_EQUAL("One extended layer remains", Mesh->GetMeshRef().Attributes()->NumPolygroupLayers(), 1);
	UGeometryScriptLibrary_MeshPolygroupFunctions::FindExtendedPolygroupLayerByName(Mesh, "LayerB", FoundLayer, Outcome, Debug);
	UTEST_TRUE("Remaining layer is findable after the index shift", Outcome == EGeometryScriptSearchOutcomePins::Found);

	UTEST_EQUAL("No errors were reported on the success paths", Debug->Messages.Num(), 0);

	// Error paths: rename to an existing name, rename a missing layer, delete a missing layer
	FGeometryScriptGroupLayer LayerC;
	UGeometryScriptLibrary_MeshPolygroupFunctions::AddNamedPolygroupLayer(Mesh, "LayerC", LayerC, bAlreadyExisted, Debug);
	AddExpectedError(TEXT("RenameNamedPolygroupLayer: A PolyGroup layer named 'LayerB' already exists"), EAutomationExpectedErrorFlags::Contains, 1);
	UGeometryScriptLibrary_MeshPolygroupFunctions::RenameNamedPolygroupLayer(Mesh, "LayerC", "LayerB", bFound, Debug);
	UTEST_FALSE("Duplicate-name rename failed", bFound);
	AddExpectedError(TEXT("RenameNamedPolygroupLayer: No PolyGroup layer named 'NoSuchLayer'"), EAutomationExpectedErrorFlags::Contains, 1);
	UGeometryScriptLibrary_MeshPolygroupFunctions::RenameNamedPolygroupLayer(Mesh, "NoSuchLayer", "Whatever", bFound, Debug);
	UTEST_FALSE("Missing-layer rename failed", bFound);
	AddExpectedError(TEXT("DeleteNamedPolygroupLayer: No PolyGroup layer named 'NoSuchLayer'"), EAutomationExpectedErrorFlags::Contains, 1);
	UGeometryScriptLibrary_MeshPolygroupFunctions::DeleteNamedPolygroupLayer(Mesh, "NoSuchLayer", bFound, Debug);
	UTEST_FALSE("Missing-layer delete failed", bFound);
	UTEST_EQUAL("Each failed call appended exactly one error", Debug->Messages.Num(), 3);

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptAttachedAttributeCrudTest,
	"GeometryScript.MeshEdits.AttachedAttributeCrud",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptAttachedAttributeCrudTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::AttributeLayerCrudLocals;

	UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
	UDynamicMesh* const Mesh = MakeBoxMesh();

	TArray<FName> Names;
	UGeometryScriptLibrary_MeshQueryFunctions::GetAttachedAttributeList(Mesh, Names);
	UTEST_EQUAL("A fresh mesh has no attached attributes", Names.Num(), 0);

	// Add one attribute of each element type
	bool bAlreadyExisted = true;
	UGeometryScriptLibrary_MeshBasicEditFunctions::AddAttachedAttribute(Mesh, "VertexFloat", bAlreadyExisted,
		EGeometryScriptAttributeElementType::Vertex, EGeometryScriptAttributeDataType::Float, 1, Debug);
	UTEST_FALSE("VertexFloat was new", bAlreadyExisted);
	UGeometryScriptLibrary_MeshBasicEditFunctions::AddAttachedAttribute(Mesh, "TriInt", bAlreadyExisted,
		EGeometryScriptAttributeElementType::Triangle, EGeometryScriptAttributeDataType::Int32, 1, Debug);
	UTEST_FALSE("TriInt was new", bAlreadyExisted);

	UGeometryScriptLibrary_MeshQueryFunctions::GetAttachedAttributeList(Mesh, Names);
	UTEST_EQUAL("Both attributes are listed", Names.Num(), 2);
	UTEST_TRUE("VertexFloat is listed", Names.Contains(FName("VertexFloat")));
	UTEST_TRUE("TriInt is listed", Names.Contains(FName("TriInt")));

	// Adding a duplicate reports bAlreadyExisted and does not add a second attribute
	UGeometryScriptLibrary_MeshBasicEditFunctions::AddAttachedAttribute(Mesh, "VertexFloat", bAlreadyExisted,
		EGeometryScriptAttributeElementType::Vertex, EGeometryScriptAttributeDataType::Float, 1, Debug);
	UTEST_TRUE("Duplicate add reported bAlreadyExisted", bAlreadyExisted);
	UGeometryScriptLibrary_MeshQueryFunctions::GetAttachedAttributeList(Mesh, Names);
	UTEST_EQUAL("Duplicate add did not grow the list", Names.Num(), 2);

	// Rename, then verify under the new name
	bool bFound = false;
	UGeometryScriptLibrary_MeshBasicEditFunctions::RenameAttachedAttribute(Mesh, "VertexFloat", "VertexFloatRenamed", bFound, Debug);
	UTEST_TRUE("Rename found the attribute", bFound);
	UGeometryScriptLibrary_MeshQueryFunctions::GetAttachedAttributeList(Mesh, Names);
	UTEST_TRUE("Renamed attribute is listed", Names.Contains(FName("VertexFloatRenamed")));
	UTEST_FALSE("Old name is gone", Names.Contains(FName("VertexFloat")));

	// Renaming to the same name is a no-op success
	UGeometryScriptLibrary_MeshBasicEditFunctions::RenameAttachedAttribute(Mesh, "TriInt", "TriInt", bFound, Debug);
	UTEST_TRUE("Same-name rename is a no-op success", bFound);

	// Remove and verify
	UGeometryScriptLibrary_MeshBasicEditFunctions::RemoveAttachedAttribute(Mesh, "VertexFloatRenamed", bFound, Debug);
	UTEST_TRUE("Remove found the attribute", bFound);
	UGeometryScriptLibrary_MeshQueryFunctions::GetAttachedAttributeList(Mesh, Names);
	UTEST_EQUAL("One attribute remains", Names.Num(), 1);

	UTEST_EQUAL("No errors were reported on the success paths", Debug->Messages.Num(), 0);

	// Error paths: add an existing name with a different type, rename to an existing name, rename/remove a missing attribute
	UGeometryScriptLibrary_MeshBasicEditFunctions::AddAttachedAttribute(Mesh, "Other", bAlreadyExisted,
		EGeometryScriptAttributeElementType::Vertex, EGeometryScriptAttributeDataType::Float, 3, Debug);
	AddExpectedError(TEXT("AddAttachedAttribute: An attached attribute named 'Other' already exists with a different"), EAutomationExpectedErrorFlags::Contains, 1);
	UGeometryScriptLibrary_MeshBasicEditFunctions::AddAttachedAttribute(Mesh, "Other", bAlreadyExisted,
		EGeometryScriptAttributeElementType::Vertex, EGeometryScriptAttributeDataType::Float, 2, Debug);
	UTEST_TRUE("Mismatched duplicate add reported bAlreadyExisted", bAlreadyExisted);
	AddExpectedError(TEXT("RenameAttachedAttribute: An attached attribute named 'TriInt' already exists"), EAutomationExpectedErrorFlags::Contains, 1);
	UGeometryScriptLibrary_MeshBasicEditFunctions::RenameAttachedAttribute(Mesh, "Other", "TriInt", bFound, Debug);
	UTEST_FALSE("Duplicate-name rename failed", bFound);
	AddExpectedError(TEXT("RenameAttachedAttribute: No attached attribute named 'NoSuchAttr'"), EAutomationExpectedErrorFlags::Contains, 1);
	UGeometryScriptLibrary_MeshBasicEditFunctions::RenameAttachedAttribute(Mesh, "NoSuchAttr", "Whatever", bFound, Debug);
	UTEST_FALSE("Missing-attribute rename failed", bFound);
	AddExpectedError(TEXT("RemoveAttachedAttribute: No attached attribute named 'NoSuchAttr'"), EAutomationExpectedErrorFlags::Contains, 1);
	UGeometryScriptLibrary_MeshBasicEditFunctions::RemoveAttachedAttribute(Mesh, "NoSuchAttr", bFound, Debug);
	UTEST_FALSE("Missing-attribute remove failed", bFound);
	UTEST_EQUAL("Each failed call appended exactly one error", Debug->Messages.Num(), 4);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
