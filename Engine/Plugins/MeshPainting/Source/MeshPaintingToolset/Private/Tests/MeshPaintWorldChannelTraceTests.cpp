// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/Selection.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Landscape.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "MeshPaintChannelSet.h"
#include "MeshPaintWorldChannelTrace.h"
#include "Misc/AutomationTest.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingToolset::Tests::WorldChannelTrace
{
	static UTexture2D* MakeTexture()
	{
		UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Texture->GetPartial<FTextureBuildData>().Source.Init(4, 4, 1, 1, TSF_BGRA8);
		return Texture;
	}

	/** A material whose emissive samples the texture. */
	static UMaterial* MakeSamplingMaterial(UTexture* InTexture)
	{
		UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
		UMaterialExpressionTextureSample* Sample = NewObject<UMaterialExpressionTextureSample>(Material);
		Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Sample);
		Sample->Material = Material;
		Sample->Texture = InTexture;
		Sample->AutoSetSampleType();
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Sample);
		Material->PostEditChange();
		return Material;
	}

	/** A flat box far from any level content, with collision. */
	static AStaticMeshActor* SpawnSlab(UWorld* InWorld, FVector const& InLocation, UMaterialInterface* InMaterial)
	{
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.ObjectFlags = RF_Transient;
		AStaticMeshActor* Actor = InWorld->SpawnActor<AStaticMeshActor>(InLocation, FRotator::ZeroRotator, SpawnParameters);
		UStaticMeshComponent* Component = Actor->GetStaticMeshComponent();
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetStaticMesh(Cube);
		Component->SetWorldScale3D(FVector(4.0, 4.0, 0.1));
		Component->SetMaterial(0, InMaterial);
		Component->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		Component->RecreatePhysicsState();
		return Actor;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelTraceFilterTest, "Editor.MeshPainting.Toolset.WorldChannel.Trace.Filters", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelTraceFilterTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingToolset;
	using namespace UE::MeshPaintingToolset::Tests::WorldChannelTrace;

	UWorld* World = GEditor->GetEditorWorldContext().World();
	UTexture2D* Texture = MakeTexture();
	const FMeshPaintWorldChannelHitFilter Unsampled(Texture, EMeshPaintWorldChannelTraceFilter::UsesChannelTexture);
	TestFalse(TEXT("No material samples a new texture"), Unsampled.HasSamplingMaterials());

	UMaterial* Sampling = MakeSamplingMaterial(Texture);
	const FMeshPaintWorldChannelHitFilter Sampled(Texture, EMeshPaintWorldChannelTraceFilter::UsesChannelTexture);
	TestTrue(TEXT("A material that samples the texture is found"), Sampled.HasSamplingMaterials());

	UMaterial* Other = MakeSamplingMaterial(MakeTexture());

	const FVector Far(5.0e6, 5.0e6, 1.0e5);
	AStaticMeshActor* Upper = SpawnSlab(World, Far, Other);
	AStaticMeshActor* Lower = SpawnSlab(World, Far - FVector(0.0, 0.0, 1000.0), Sampling);
	ON_SCOPE_EXIT
	{
		World->DestroyActor(Upper);
		World->DestroyActor(Lower);
	};

	const FMeshPaintWorldChannelHitFilter UsesTexture(Texture, EMeshPaintWorldChannelTraceFilter::UsesChannelTexture);
	TestTrue(TEXT("A material that samples the texture is accepted"), UsesTexture.Accepts(Lower->GetStaticMeshComponent()));
	TestFalse(TEXT("A material that does not is rejected"), UsesTexture.Accepts(Upper->GetStaticMeshComponent()));

	const FMeshPaintWorldChannelHitFilter Everything(Texture, EMeshPaintWorldChannelTraceFilter::Everything);
	TestTrue(TEXT("Everything accepts both"), Everything.Accepts(Lower->GetStaticMeshComponent()) && Everything.Accepts(Upper->GetStaticMeshComponent()));

	const FMeshPaintWorldChannelHitFilter TerrainOnly(Texture, EMeshPaintWorldChannelTraceFilter::TerrainOnly);
	TestFalse(TEXT("Terrain only rejects a static mesh"), TerrainOnly.Accepts(Lower->GetStaticMeshComponent()));
	TestFalse(TEXT("A static mesh is not terrain"), IsTerrainComponent(Lower->GetStaticMeshComponent()));

	const FRay Down(Far + FVector(0.0, 0.0, 5000.0), FVector(0.0, 0.0, -1.0));
	FHitResult Hit;
	TestTrue(TEXT("Everything hits the upper slab"), Everything.FindHit(World, Down, Hit) && Hit.GetComponent() == Upper->GetStaticMeshComponent());
	TestTrue(TEXT("Uses Channel Texture skips the upper slab and hits the lower one"), UsesTexture.FindHit(World, Down, Hit) && Hit.GetComponent() == Lower->GetStaticMeshComponent());
	TestFalse(TEXT("Terrain only hits nothing here"), TerrainOnly.FindHit(World, Down, Hit));

	// The selection of the user running the test comes back after it.
	TArray<AActor*> PreviousSelection;
	GEditor->GetSelectedActors()->GetSelectedObjects<AActor>(PreviousSelection);
	GEditor->SelectNone(false, true);
	GEditor->SelectActor(Lower, true, false);
	ON_SCOPE_EXIT
	{
		GEditor->SelectNone(false, true);
		for (AActor* Actor : PreviousSelection)
		{
			if (IsValid(Actor))
			{
				GEditor->SelectActor(Actor, true, false);
			}
		}
	};
	const FMeshPaintWorldChannelHitFilter SelectedOnly(Texture, EMeshPaintWorldChannelTraceFilter::SelectedOnly);
	TestTrue(TEXT("Selected only accepts the selected slab"), SelectedOnly.Accepts(Lower->GetStaticMeshComponent()));
	TestFalse(TEXT("Selected only rejects the other slab"), SelectedOnly.Accepts(Upper->GetStaticMeshComponent()));
	TestTrue(TEXT("Selected only skips the upper slab and hits the selected one"), SelectedOnly.FindHit(World, Down, Hit) && Hit.GetComponent() == Lower->GetStaticMeshComponent());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelTraceHasTerrainTest, "Editor.MeshPainting.Toolset.WorldChannel.Trace.HasTerrain", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelTraceHasTerrainTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingToolset;
	using namespace UE::MeshPaintingToolset::Tests::WorldChannelTrace;

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};
	SpawnSlab(World, FVector::ZeroVector, nullptr);
	TestFalse(TEXT("A world with only a static mesh has no terrain"), HasTerrainComponent(World));
	TestFalse(TEXT("No world has no terrain"), HasTerrainComponent(nullptr));

	// A landscape collision component is what the trace hits on a landscape. Its class must be outered to a landscape proxy.
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	ALandscape* Landscape = World->SpawnActor<ALandscape>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParameters);
	if (!TestNotNull(TEXT("The landscape spawns"), Landscape))
	{
		return false;
	}
	NewObject<ULandscapeHeightfieldCollisionComponent>(Landscape);
	TestTrue(TEXT("A landscape component in the world is terrain"), HasTerrainComponent(World));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelViewMaterialTest, "Editor.MeshPainting.Toolset.WorldChannel.ViewModeMaterial", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelViewMaterialTest::RunTest(const FString& Parameters)
{
	UMaterial const* Material = GEngine->MeshPaintWorldChannelMaterial;
	if (!TestNotNull(TEXT("The engine loads the view mode material"), Material))
	{
		return false;
	}
	// A special engine material compiles for every vertex factory. Landscape draws it through a landscape instance instead.
	TestFalse(TEXT("It is not a special engine material"), Material->bUsedAsSpecialEngineMaterial != 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintChannelSetWorldChannelTargetTest, "Editor.MeshPainting.Toolset.WorldChannel.ChannelSetTarget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintChannelSetWorldChannelTargetTest::RunTest(const FString& Parameters)
{
	UMeshPaintChannelSet* ChannelSet = NewObject<UMeshPaintChannelSet>(GetTransientPackage(), NAME_None, RF_Transient);
	UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
	FMeshPaintChannelDesc& Desc = ChannelSet->Channels.AddDefaulted_GetRef();
	Desc.ChannelName = TEXT("Snow");
	Desc.PaintTexture = Texture;
	Desc.bWriteBlue = true;
	Desc.UVToWorldScale = FVector2D(1000.0, 2000.0);
	Desc.WorldToUVBias = FVector2D(0.5, 0.25);
	Desc.ClampUVMin = FVector2D(0.5, 0.0);
	Desc.ClampUVMax = FVector2D(1.0, 0.5);

	const FMeshPaintWorldChannelTarget Target = ChannelSet->GetWorldChannelTarget(TEXT("Snow"));
	TestTrue(TEXT("The target paints the channel texture"), Target.Texture == Texture);
	TestTrue(TEXT("The target writes what the channel writes"), Target.bWriteBlue && !Target.bWriteRed && !Target.bWriteGreen && !Target.bWriteAlpha);
	TestEqual(TEXT("The target has the channel scale"), Target.UVToWorldScale, Desc.UVToWorldScale);
	TestEqual(TEXT("The target has the channel bias"), Target.WorldToUVBias, Desc.WorldToUVBias);
	TestEqual(TEXT("The target has the channel clamp min"), Target.ClampUVMin, Desc.ClampUVMin);
	TestEqual(TEXT("The target has the channel clamp max"), Target.ClampUVMax, Desc.ClampUVMax);

	AddExpectedError(TEXT("has no channel Rain."), EAutomationExpectedErrorFlags::Contains, 1, false);
	FMeshPaintWorldChannelTarget Missing;
	FScopedScriptExceptionCapture Capture;
	FScopedScriptExceptionCapture::CallWithinScriptContext([ChannelSet, &Missing]()
	{
		Missing = ChannelSet->GetWorldChannelTarget(TEXT("Rain"));
	});
	TestNull(TEXT("A channel the set doesn't have gives a target without a texture"), Missing.Texture.Get());
	TestTrue(TEXT("A channel the set doesn't have raises a script error"), Capture.GetCapturedMessage().Contains(TEXT("has no channel Rain.")));
	return true;
}

#endif
