// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "PCGCommon.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "Elements/PCGHiGenGridSize.h"
#include "Graph/PCGGraphCompiler.h"
#include "Graph/PCGStackContext.h"
#include "Math/Vector.h"
#include "Tests/PCGTestsCommon.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#include <limits>

namespace PCGGridSizeScalingTest
{
	void SetMultiplier(UPCGGraph* Graph, double Multiplier)
	{
		FDoubleProperty* Property = FindFProperty<FDoubleProperty>(Graph->GetClass(), "HiGenGridSizeMultiplier");
		check(Property);
		Property->SetPropertyValue_InContainer(Graph, Multiplier);
	}

	double GetRequestedMultiplier(const UPCGGraph* Graph)
	{
		const FDoubleProperty* Property = FindFProperty<FDoubleProperty>(Graph->GetClass(), "HiGenGridSizeMultiplier");
		check(Property);
		return Property->GetPropertyValue_InContainer(Graph);
	}

	void ConfigureGraph(UPCGGraph* Graph, EPCGHiGenGrid DefaultGrid, double Multiplier)
	{
		FBoolProperty* EnabledProperty = FindFProperty<FBoolProperty>(Graph->GetClass(), "bUseHierarchicalGeneration");
		FEnumProperty* GridProperty = FindFProperty<FEnumProperty>(Graph->GetClass(), "HiGenGridSize");
		check(EnabledProperty && GridProperty);
		EnabledProperty->SetPropertyValue_InContainer(Graph, true);
		*GridProperty->ContainerPtrToValuePtr<EPCGHiGenGrid>(Graph) = DefaultGrid;
		SetMultiplier(Graph, Multiplier);
	}

	void SetGridSize(UPCGHiGenGridSizeSettings* Settings, EPCGHiGenGrid Grid)
	{
		FEnumProperty* Property = FindFProperty<FEnumProperty>(Settings->GetClass(), "HiGenGridSize");
		check(Property);
		*Property->ContainerPtrToValuePtr<EPCGHiGenGrid>(Settings) = Grid;
	}

	void InvalidateGridSizes(UPCGGraph* Graph)
	{
		FProperty* Property = FindFProperty<FProperty>(Graph->GetClass(), "HiGenGridSizeMultiplier");
		check(Property);
		FPropertyChangedEvent Event(Property);
		FEditPropertyChain PropertyChain;
		PropertyChain.AddHead(Property);
		FPropertyChangedChainEvent ChainEvent(PropertyChain, Event);
		Graph->PostEditChangeChainProperty(ChainEvent);
	}
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGGridSizeScalingExactTest, FPCGTestBaseClass, "Plugins.PCG.GridSizeScaling.ExactAlignment", PCGTestsCommon::TestFlags)

bool FPCGGridSizeScalingExactTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UPCGGraph> Graph(NewObject<UPCGGraph>());
	PCGGridSizeScalingTest::ConfigureGraph(Graph.Get(), EPCGHiGenGrid::Grid256, 0.79375);

	UPCGHiGenGridSizeSettings* GridSettings = nullptr;
	Graph->AddNodeOfType<UPCGHiGenGridSizeSettings>(GridSettings);
	PCGGridSizeScalingTest::SetGridSize(GridSettings, EPCGHiGenGrid::Grid128);
	PCGGridSizeScalingTest::InvalidateGridSizes(Graph.Get());

	UTEST_TRUE("Grid settings are valid", Graph->HasValidGridSizes());
	UTEST_EQUAL("Requested multiplier is preserved", PCGGridSizeScalingTest::GetRequestedMultiplier(Graph.Get()), 0.79375);
	UTEST_EQUAL("Effective multiplier preserves exact alignment", Graph->GetGridSizeMultiplier(), 0.79375);
	UTEST_EQUAL("Default grid matches the proxy width", Graph->GetDefaultGridSize(), 20320u);
	UTEST_EQUAL("Node grid matches one component width", GridSettings->GetScaledGridSize(), 10160u);
	UTEST_EQUAL("Representable smaller auxiliary grid", Graph->GetScaledGridSize(EPCGHiGenGrid::Grid8), 635u);
	UTEST_EQUAL("Fractional auxiliary grid is not silently rounded", Graph->GetScaledGridSize(EPCGHiGenGrid::Grid4), PCGHiGenGrid::UninitializedGridSize());

	PCGHiGenGrid::FSizeArray GridSizes;
	bool bHasUnbounded = false;
	Graph->GetGridSizes(GridSizes, bHasUnbounded);
	UTEST_TRUE("Partitioning uses the exact integer size", GridSizes.Contains(10160u));
	UTEST_FALSE("All nodes use bounded grids", bHasUnbounded);

	const uint32 ChildGridSize = GridSettings->GetScaledGridSize();
	const uint32 ParentGridSize = Graph->GetDefaultGridSize();
	for (int32 ParentCoordinate : { -1000000, -1, 0, 1, 1000000 })
	{
		const FVector ParentCenter = FVector(ParentCoordinate + 0.5) * ParentGridSize;
		const FVector FirstChildCenter = FVector(2 * ParentCoordinate + 0.5) * ChildGridSize;
		const FVector SecondChildCenter = FVector(2 * ParentCoordinate + 1.5) * ChildGridSize;
		UTEST_EQUAL("Parent and first child share an exact minimum", ParentCenter.X - ParentGridSize / 2.0, FirstChildCenter.X - ChildGridSize / 2.0);
		UTEST_EQUAL("Children share an exact boundary", FirstChildCenter.X + ChildGridSize / 2.0, SecondChildCenter.X - ChildGridSize / 2.0);
		UTEST_EQUAL("Parent and last child share an exact maximum", ParentCenter.X + ParentGridSize / 2.0, SecondChildCenter.X + ChildGridSize / 2.0);
	}

	PCGGridSizeScalingTest::InvalidateGridSizes(Graph.Get());
	UTEST_EQUAL("Editing does not overwrite the requested multiplier", PCGGridSizeScalingTest::GetRequestedMultiplier(Graph.Get()), 0.79375);

	PCGGridSizeScalingTest::ConfigureGraph(Graph.Get(), EPCGHiGenGrid::Grid4194304, 100.0 / 419430400.0);
	GridSettings->bEnabled = false;
	PCGGridSizeScalingTest::InvalidateGridSizes(Graph.Get());
	UTEST_TRUE("Small positive scales are valid for coarse grids", Graph->HasValidGridSizes());
	UTEST_EQUAL("Coarse grid can scale down to the minimum size", Graph->GetDefaultGridSize(), 100u);
	UTEST_EQUAL("Small positive scale round-trips to the original grid",
		PCGHiGenGrid::ScaledGridSizeToGrid(Graph->GetDefaultGridSize(), Graph->GetGridSizeMultiplier()), EPCGHiGenGrid::Grid4194304);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGGridSizeScalingRoundingTest, FPCGTestBaseClass, "Plugins.PCG.GridSizeScaling.RoundingAndInvalidation", PCGTestsCommon::TestFlags)

bool FPCGGridSizeScalingRoundingTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UPCGGraph> Graph(NewObject<UPCGGraph>());
	PCGGridSizeScalingTest::ConfigureGraph(Graph.Get(), EPCGHiGenGrid::Grid128, 0.79375);
	UTEST_EQUAL("Graph default establishes the initial rounding grid", Graph->GetDefaultGridSize(), 10160u);

	UPCGHiGenGridSizeSettings* GridSettings = nullptr;
	UPCGNode* GridNode = Graph->AddNodeOfType<UPCGHiGenGridSizeSettings>(GridSettings);
	PCGGridSizeScalingTest::SetGridSize(GridSettings, EPCGHiGenGrid::Grid4);
	AddExpectedMessage(TEXT("HiGen grid scaling rounds the smallest used grid"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	PCGGridSizeScalingTest::InvalidateGridSizes(Graph.Get());
	UTEST_EQUAL("Smallest used grid rounds to whole centimeters", GridSettings->GetScaledGridSize(), 318u);
	UTEST_EQUAL("Larger grid uses the integer ratio", Graph->GetScaledGridSize(EPCGHiGenGrid::Grid8), 636u);
	UTEST_EQUAL("Default grid follows the new smallest grid", Graph->GetDefaultGridSize(), 10176u);
	UTEST_EQUAL("Requested multiplier is not overwritten", PCGGridSizeScalingTest::GetRequestedMultiplier(Graph.Get()), 0.79375);
	UTEST_EQUAL("Effective multiplier includes rounding", Graph->GetGridSizeMultiplier(), 0.795);
	UTEST_EQUAL("Repeated queries use the cached scale without repeated warnings", Graph->GetDefaultGridSize(), 10176u);

	GridSettings->bEnabled = false;
	PCGGridSizeScalingTest::InvalidateGridSizes(Graph.Get());
	UTEST_EQUAL("Disabled nodes do not constrain rounding", Graph->GetDefaultGridSize(), 10160u);

	Graph->RemoveNode(GridNode);
	UTEST_EQUAL("Removing the smaller grid restores requested alignment", Graph->GetDefaultGridSize(), 10160u);

	PCGGridSizeScalingTest::SetMultiplier(Graph.Get(), 0.795);
	PCGGridSizeScalingTest::InvalidateGridSizes(Graph.Get());
	UTEST_EQUAL("Previously saved rounded multipliers retain their dimensions", Graph->GetDefaultGridSize(), 10176u);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGGridSizeScalingUnboundedTest, FPCGTestBaseClass, "Plugins.PCG.GridSizeScaling.UnboundedDefault", PCGTestsCommon::TestFlags)

bool FPCGGridSizeScalingUnboundedTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UPCGGraph> Graph(NewObject<UPCGGraph>());
	PCGGridSizeScalingTest::ConfigureGraph(Graph.Get(), EPCGHiGenGrid::Unbounded, 0.79375);

	UPCGHiGenGridSizeSettings* GridSettings = nullptr;
	Graph->AddNodeOfType<UPCGHiGenGridSizeSettings>(GridSettings);
	PCGGridSizeScalingTest::SetGridSize(GridSettings, EPCGHiGenGrid::Grid8);
	PCGGridSizeScalingTest::InvalidateGridSizes(Graph.Get());
	UTEST_EQUAL("Bounded node establishes rounding with unbounded default", GridSettings->GetScaledGridSize(), 635u);
	UTEST_EQUAL("Unbounded default is not scaled", Graph->GetDefaultGridSize(), PCGHiGenGrid::UnboundedGridSize());

	PCGGridSizeScalingTest::SetGridSize(GridSettings, EPCGHiGenGrid::Unbounded);
	PCGGridSizeScalingTest::InvalidateGridSizes(Graph.Get());
	UTEST_TRUE("An entirely unbounded graph is valid", Graph->HasValidGridSizes());
	UTEST_EQUAL("An entirely unbounded graph retains the requested multiplier", Graph->GetGridSizeMultiplier(), 0.79375);
	UTEST_EQUAL("Unbounded node is not scaled", GridSettings->GetScaledGridSize(), PCGHiGenGrid::UnboundedGridSize());

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGGridSizeScalingInvalidTest, FPCGTestBaseClass, "Plugins.PCG.GridSizeScaling.InvalidSettings", PCGTestsCommon::TestFlags)

bool FPCGGridSizeScalingInvalidTest::RunTest(const FString& Parameters)
{
	const double InvalidMultipliers[] = { 0.0, -1.0, 0.001, 1.0e100, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN() };
	AddExpectedMessage(TEXT("cannot partition:"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, UE_ARRAY_COUNT(InvalidMultipliers) + 1);

	for (double Multiplier : InvalidMultipliers)
	{
		TStrongObjectPtr<UPCGGraph> Graph(NewObject<UPCGGraph>());
		PCGGridSizeScalingTest::ConfigureGraph(Graph.Get(), EPCGHiGenGrid::Grid128, Multiplier);

		UTEST_FALSE("Invalid multiplier cannot be partitioned", Graph->HasValidGridSizes());
		UTEST_EQUAL("Invalid grid does not produce a partition size", Graph->GetDefaultGridSize(), PCGHiGenGrid::UninitializedGridSize());

		PCGHiGenGrid::FSizeArray GridSizes;
		bool bHasUnbounded = true;
		Graph->GetGridSizes(GridSizes, bHasUnbounded);
		UTEST_TRUE("No invalid grid reaches partition creation", GridSizes.IsEmpty());
		UTEST_FALSE("Invalid settings do not fall back to unbounded execution", bHasUnbounded);

		FPCGGraphCompiler Compiler;
		FPCGStackContext StackContext;
		UTEST_TRUE("Compiler rejects partitioned execution with invalid settings", Compiler.GetCompiledTasks(Graph.Get(), 12800u, StackContext).IsEmpty());
	}

	TStrongObjectPtr<UPCGGraph> Graph(NewObject<UPCGGraph>());
	PCGGridSizeScalingTest::ConfigureGraph(Graph.Get(), EPCGHiGenGrid::Grid4194304, 1.0);
	UPCGHiGenGridSizeSettings* GridSettings = nullptr;
	Graph->AddNodeOfType<UPCGHiGenGridSizeSettings>(GridSettings);
	PCGGridSizeScalingTest::SetGridSize(GridSettings, EPCGHiGenGrid::Grid4);
	PCGGridSizeScalingTest::SetMultiplier(Graph.Get(), 8.0);
	PCGGridSizeScalingTest::InvalidateGridSizes(Graph.Get());
	UTEST_FALSE("A valid smallest grid cannot hide overflow in larger grids", Graph->HasValidGridSizes());

	return true;
}

#endif // WITH_EDITOR
