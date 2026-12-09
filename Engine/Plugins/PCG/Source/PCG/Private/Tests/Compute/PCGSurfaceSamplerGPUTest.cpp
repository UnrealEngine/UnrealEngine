// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGComponent.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGVolume.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGGather.h"
#include "Elements/PCGSurfaceSampler.h"
#include "Elements/PCGTypedGetter.h"
#include "Grid/PCGGridDescriptor.h"
#include "Grid/PCGPartitionActor.h"

#include "Landscape.h"
#include "Components/BrushComponent.h"
#include "Engine/World.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "PhysicsEngine/BoxElem.h"
#include "PhysicsEngine/ConvexElem.h"

namespace PCGSurfaceSamplerGPUTest
{
	void InitializeBoxVolume(APCGVolume* Volume, const FTransform& Transform)
	{
		UBrushComponent* Brush = Volume->GetBrushComponent();
		Brush->UnregisterComponent();
		Brush->BrushBodySetup = NewObject<UBodySetup>(Brush, NAME_None, RF_Transient);
		FKConvexElem& Convex = Brush->BrushBodySetup->AggGeom.ConvexElems.AddDefaulted_GetRef();
		Convex.ConvexFromBoxElem(FKBoxElem(1600.0f, 1600.0f, 2000.0f));
		Brush->BrushBodySetup->CreatePhysicsMeshes();
		Brush->SetCollisionProfileName(FName("OverlapAll"));
		Volume->SetActorTransform(Transform);
		Brush->RegisterComponent();
		Volume->PCGComponent->SetIsPartitioned(false);
		Volume->PCGComponent->DirtyGenerated(EPCGComponentDirtyFlag::All);
	}

	UPCGNode* BuildGraph(FPCGGPUGraphTestRunner& Runner, const FString& Case, bool bExecuteOnGPU)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags = RF_Transient;
		APCGVolume* Volume = Runner.TestWorld->SpawnActor<APCGVolume>(SpawnParams);
		check(Volume);

		const bool bBoundary = Case == TEXT("Boundary");
		const bool bAxisAligned = Case == TEXT("AxisAligned");
		const bool bScaled = Case == TEXT("Scaled");
		const FRotator Rotation = bBoundary ? FRotator(0.0, 90.0, 0.0) : (bAxisAligned ? FRotator::ZeroRotator : FRotator(13.0, 37.0, 7.0));
		const FVector Location = bBoundary ? FVector(3200.0, 3200.0, 0.0) : FVector(3157.125, 3163.875, 12.25);
		const FVector Scale = bScaled ? FVector(1.5, 0.75, 1.25) : FVector::OneVector;
		InitializeBoxVolume(Volume, FTransform(Rotation, Location, Scale));
		Runner.TestActor = Volume;
		Runner.TestPCGComponent = Volume->PCGComponent;

		UPCGSurfaceSamplerSettings* Settings = nullptr;
		UPCGNode* Sampler = Runner.Graph->AddNodeOfType<UPCGSurfaceSamplerSettings>(Settings);
		Settings->PointsPerSquaredMeter = bBoundary ? 1.0f : 0.25f;
		Settings->PointExtents = FVector(50.0);
		Settings->Looseness = bBoundary ? 0.0f : 0.6f;
		Settings->bUseLegacyGridCreationMethod = false;
		Settings->bKeepZeroDensityPoints = Case == TEXT("KeepZeroDensity");
		Settings->SetExecuteOnGPU(bExecuteOnGPU);

		if (Case == TEXT("CPUOverrides"))
		{
			PCGGPUTestCommon::AddOverride(Runner.Graph, Sampler, GET_MEMBER_NAME_CHECKED(UPCGSurfaceSamplerSettings, bApplyDensityToPoints), false);
			PCGGPUTestCommon::AddOverride(Runner.Graph, Sampler, GET_MEMBER_NAME_CHECKED(UPCGSurfaceSamplerSettings, PointSteepness), 0.3f);
		}
		else if (Case == TEXT("GPUOverrides"))
		{
			PCGGPUTestCommon::AddGPUOverride(Runner.Graph, Sampler, GET_MEMBER_NAME_CHECKED(UPCGSurfaceSamplerSettings, bApplyDensityToPoints), false);
			PCGGPUTestCommon::AddGPUOverride(Runner.Graph, Sampler, GET_MEMBER_NAME_CHECKED(UPCGSurfaceSamplerSettings, PointSteepness), 0.3f);
		}

		PCGTestsCommon::CreateFlatLandscape(Runner.TestWorld, FTransform::Identity);
		UPCGGetLandscapeSettings* LandscapeSettings = nullptr;
		UPCGNode* Landscape = Runner.Graph->AddNodeOfType<UPCGGetLandscapeSettings>(LandscapeSettings);
		LandscapeSettings->ActorSelector.ActorFilter = EPCGActorFilter::AllWorldActors;
		LandscapeSettings->ActorSelector.bMustOverlapSelf = false;
		LandscapeSettings->ActorSelector.ActorSelection = EPCGActorSelection::ByClass;
		LandscapeSettings->ActorSelector.ActorSelectionClass = ALandscapeProxy::StaticClass();
		LandscapeSettings->SamplingProperties.bGetLayerWeights = false;

		UPCGGatherSettings* GatherSettings = nullptr;
		UPCGNode* Gather = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
		Runner.Graph->AddEdge(Landscape, PCGPinConstants::DefaultOutputLabel, Sampler, PCGSurfaceSamplerConstants::SurfaceLabel);
		Runner.Graph->AddEdge(Sampler, PCGPinConstants::DefaultOutputLabel, Gather, PCGPinConstants::DefaultInputLabel);

		if (Case == TEXT("Partitioned"))
		{
			Volume->PCGComponent->SetGraph(Runner.Graph);
			APCGPartitionActor* Partition = Runner.TestWorld->SpawnActor<APCGPartitionActor>(FVector(4000.0, 4000.0, 0.0), FRotator::ZeroRotator, SpawnParams);
			check(Partition);
			FPCGGridDescriptor Descriptor;
			Descriptor.SetGridSize(1600).SetIs2DGrid(true);
			Partition->PostCreation(Descriptor);
			Partition->AddGraphInstance(Volume->PCGComponent);
			Runner.TestActor = Partition;
			Runner.TestPCGComponent = Cast<UPCGComponent>(Partition->GetLocalComponentBase(Volume->PCGComponent));
			check(Runner.TestPCGComponent);
		}

		return Gather;
	}
}

IMPLEMENT_CUSTOM_COMPLEX_AUTOMATION_TEST(FPCGSurfaceSamplerGPUBoxTest, FPCGTestBaseClass, "Plugins.PCG.Compute.SurfaceSampler", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

void FPCGSurfaceSamplerGPUBoxTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	OutTestCommands = { TEXT("AxisAligned"), TEXT("Rotated"), TEXT("Scaled"), TEXT("Partitioned"), TEXT("Boundary"), TEXT("KeepZeroDensity"), TEXT("CPUOverrides"), TEXT("GPUOverrides") };
	OutBeautifiedNames = OutTestCommands;
}

bool FPCGSurfaceSamplerGPUBoxTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner CPURunner;
	UPCGNode* CPUOutputNode = PCGSurfaceSamplerGPUTest::BuildGraph(CPURunner, Parameters, false);
	TArray<FPCGDataCollection> CPUOutput;
	UTEST_TRUE("CPU graph completed", CPURunner.Execute({ .Test = this, .CollectOutputDataForNodes = { CPUOutputNode } }, CPUOutput));

	FPCGGPUGraphTestRunner GPURunner;
	UPCGNode* GPUOutputNode = PCGSurfaceSamplerGPUTest::BuildGraph(GPURunner, Parameters, true);
	TArray<FPCGDataCollection> GPUOutput;
	UTEST_TRUE("GPU graph completed", GPURunner.Execute({ .Test = this, .CollectOutputDataForNodes = { GPUOutputNode } }, GPUOutput));
	UTEST_EQUAL("CPU data count", CPUOutput[0].TaggedData.Num(), 1);
	UTEST_EQUAL("GPU data count", GPUOutput[0].TaggedData.Num(), 1);
	const UPCGBasePointData* CPUPoints = Cast<UPCGBasePointData>(CPUOutput[0].TaggedData[0].Data);
	const UPCGBasePointData* GPUPoints = Cast<UPCGBasePointData>(GPUOutput[0].TaggedData[0].Data);
	UTEST_NOT_NULL("CPU points", CPUPoints);
	UTEST_NOT_NULL("GPU points", GPUPoints);
	UTEST_TRUE("Nonempty sample", CPUPoints->GetNumPoints() > 0);
	UTEST_EQUAL("Point count", GPUPoints->GetNumPoints(), CPUPoints->GetNumPoints());

	return true;
}

#endif // WITH_EDITOR
