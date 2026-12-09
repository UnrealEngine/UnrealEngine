// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShallowWaterRiverActor.h"

#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraDataInterfaceArrayFunctionLibrary.h"
#include "NiagaraDataInterfaceLandscape.h"

#include "WaterBodyActor.h"
#include "WaterBodyRiverComponent.h"
#include "BuoyancySubsystem.h"
#include "Chaos/HeightField.h"
#include "Chaos/ImplicitObjectTransformed.h"
#include "Chaos/ShapeInstance.h"
#include "Physics/PhysicsFiltering.h"
#include "Physics/PhysicsInterfaceCore.h"
#include "Physics/PhysicsInterfaceScene.h"
#include "PhysicsPublic.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Engine/Engine.h"
#include "WaterSplineComponent.h"
#include "WaterSubsystem.h"

#include "BakedShallowWaterSimulationComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Engine/Canvas.h"
#include "Components/SplineMeshComponent.h"
#include "PhysicsEngine/ConvexElem.h"
#include "PhysicsEngine/BodySetup.h"
#include "Engine/OverlapResult.h"
#if WITH_EDITOR
#include "Misc/ScopeExit.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveViewRelevance.h"
#include "SceneManagement.h"
#include "SceneView.h"
#endif // WITH_EDITOR

#include "TextureResource.h"
#include "RenderUtils.h"
#include "RHIGPUReadback.h"
#include "ImageCore.h"
#include "Async/ParallelFor.h"
#include "Containers/ArrayView.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "UObject/UnrealType.h"
#include "Misc/ScopedSlowTask.h"
#include "Templates/UnrealTemplate.h"
#include "ShallowWaterCommon.h"
#include "FFTOceanPatchSubsystem.h"
#include "Engine/World.h"
#include "Engine/Texture2D.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectThreadContext.h"
#include "UObject/ObjectSaveContext.h"
#include "Math/Float16Color.h"
#include "Kismet/GameplayStatics.h"
#include "Landscape.h"
#include "LandscapeProxy.h"
#include "LandscapeStreamingProxy.h"

#include "EngineUtils.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#if WITH_EDITOR
#include "Editor.h"
#include "Framework/Notifications/NotificationManager.h"
#include "ShallowWaterConvergenceMonitor.h"
#include "TextureCompiler.h"
#include "Widgets/Notifications/SNotificationList.h"
#endif


#include UE_INLINE_GENERATED_CPP_BY_NAME(ShallowWaterRiverActor)

bool bShallowWaterRiverDebugVisualize = false;
FAutoConsoleVariableRef CVarShallowWaterRiverDebugVisualize(TEXT("r.ShallowWater.RiverDebugVisualize"), bShallowWaterRiverDebugVisualize, TEXT(""));

bool bShallowWaterDebugHeightfieldCollision = false;
FAutoConsoleVariableRef CVarShallowWaterDebugHeightfieldCollision(TEXT("r.Water.DebugHeightfieldCollision"), bShallowWaterDebugHeightfieldCollision, TEXT("Draw debug wireframe for water heightfield collision surfaces."));

UShallowWaterRiverComponent::UShallowWaterRiverComponent(const FObjectInitializer& Initializer)
	: Super(Initializer)
{
	PrimaryComponentTick.bCanEverTick = true;	

	bIsInitialized = false;
	bRenderStateTickInitialize = false;

	bCollisionBuiltThisSession = false;

	ResolutionMaxAxis = 512;
	SourceSize = 1000;
	
#if WITH_EDITORONLY_DATA
	bTickInEditor = true;

	// Initialize landscape array with all landscapes.
	// Guard with IsInGameThread() because TActorIterator asserts game-thread access,
	// and this constructor can run on the async loading thread. During async loading
	// the serialized BottomContourLandscapeActors will be restored from disk anyway.
	if (IsInGameThread() && GetWorld())
	{
		for (TActorIterator<ALandscape> It(GetWorld(), ALandscape::StaticClass()); It; ++It)
		{
			BottomContourLandscapeActors.Add(*It);
		}

		for (TActorIterator<ALandscapeStreamingProxy> It(GetWorld(), ALandscapeStreamingProxy::StaticClass()); It; ++It)
		{
			BottomContourLandscapeActors.Add(*It);
		}
	}
#endif // WITH_EDITORONLY_DATA
}

TObjectPtr<UTextureRenderTarget2D> UShallowWaterRiverComponent::GetSharedFFTOceanPatchNormalRTFromSubsystem(UWorld* World)
{
	if (World != nullptr)
	{
		UFFTOceanPatchSubsystem *OceanPatchSubsystem = World->GetSubsystem<UFFTOceanPatchSubsystem>();

		if (OceanPatchSubsystem != nullptr)
		{
			return OceanPatchSubsystem->GetOceanNormalRT(World);
		}
		else
		{
			UE_LOGF(LogShallowWater, Warning, "No valid FFT ocean patch subsystem.");	
		}
	}
	else
	{
		UE_LOGF(LogShallowWater, Warning, "No valid World.");
	}

	return nullptr;
}

#if WITH_EDITOR
FBoxSphereBounds UShallowWaterRiverComponent::InitializeCaptureDI(const FName& DIName, const TArray<AActor*>& RawActorPtrArray, FIntPoint Resolution, bool bExclusionMode)
{
	UNiagaraFunctionLibrary::SetSceneCapture2DDataInterfaceManagedMode(RiverSimSystem, DIName,
				ESceneCaptureSource::SCS_SceneDepth,
				Resolution,
				ETextureRenderTargetFormat::RTF_R32f,
				ECameraProjectionMode::Orthographic,
				90.0f,
				FMath::Max(WorldGridSize.X, WorldGridSize.Y),
				!bCaptureOnlyOnReset,
				false,
				RawActorPtrArray,
				SceneCaptureLODDistanceFactor,
				bExclusionMode);

	// accumulate bounding box for river water bodies
	FBoxSphereBounds::Builder BottomContourCombinedWorldBoundsBuilder;
	for (AActor *BottomContourActor : RawActorPtrArray)
	{
		if (BottomContourActor != nullptr)
		{
			// accumulate bounds
			FBoxSphereBounds WorldBounds;
			BottomContourActor->GetActorBounds(false, WorldBounds.Origin, WorldBounds.BoxExtent);

			BottomContourCombinedWorldBoundsBuilder += WorldBounds;
		}
		else
		{
			UE_LOGF(LogShallowWater, Verbose, "UShallowWaterRiverComponent::Rebuild() - skipping null bottom contour boundary actor found");
			continue;
		}
	}
	return FBoxSphereBounds(BottomContourCombinedWorldBoundsBuilder);	
}
#endif // WITH_EDITOR

void UShallowWaterRiverComponent::ConvertToVirtualTextures()
{
#if WITH_EDITOR
	bool HasChanged = false;

	bUseVirtualTextures = true;

	if (BakedWaterSurfaceTexture != NULL && !BakedWaterSurfaceTexture->VirtualTextureStreaming && bUseVirtualTextures)
	{	
		SimRes = FVector2D(BakedWaterSurfaceTexture->GetPartial<FTextureBuildData>().Source.GetSizeX(), BakedWaterSurfaceTexture->GetPartial<FTextureBuildData>().Source.GetSizeY());

		// Runs from PostLoad, before anything builds a system, and WaterComponent rivers legitimately have none
		// at all - Rebuild() re-pushes SimRes when it next builds one.
		if (RiverSimSystem != nullptr)
		{
			RiverSimSystem->SetVariableVec2(FName("SimRes"), SimRes);
		}

		InitializeVirtualTexture(BakedWaterSurfaceTexture);
		UE_LOGF(LogShallowWater, Warning, "Baked water surface texture was not virtual- converting.  Recommended resave.");

		HasChanged = true;
	}
	else if (BakedWaterSurfaceTexture != NULL && BakedWaterSurfaceTexture->VirtualTextureStreaming && 
		BakedWaterSurfaceTexture->GetPartial<FTextureBuildData>().PowerOfTwoMode != ETexturePowerOfTwoSetting::StretchToPowerOfTwo && bUseVirtualTextures)
	{
		InitializeVirtualTexture(BakedWaterSurfaceTexture);
		UE_LOGF(LogShallowWater, Warning, "Baked water surface texture wrong power of two mode - converting.  Recommended resave.");

		HasChanged = true;
	}
	
	if (bUseNormalMapVirtualTexture)
	{
		if (BakedWaterSurfaceNormalTexture != NULL && !BakedWaterSurfaceNormalTexture->VirtualTextureStreaming && bUseVirtualTextures)
		{
			InitializeVirtualTexture(BakedWaterSurfaceNormalTexture);
			UE_LOGF(LogShallowWater, Warning, "Baked water surface normal texture was not virtual- converting.  Recommended resave.");

			HasChanged = true;
		}
		else if (BakedWaterSurfaceNormalTexture != NULL && BakedWaterSurfaceNormalTexture->VirtualTextureStreaming &&
			BakedWaterSurfaceNormalTexture->GetPartial<FTextureBuildData>().PowerOfTwoMode != ETexturePowerOfTwoSetting::StretchToPowerOfTwo && bUseVirtualTextures)
		{
			InitializeVirtualTexture(BakedWaterSurfaceNormalTexture);
			UE_LOGF(LogShallowWater, Warning, "Baked water surface normal texture wrong power of two mode - converting.  Recommended resave.");

			HasChanged = true;
		}
	}

	if (BakedWaterHeightTexture != NULL && !BakedWaterHeightTexture->VirtualTextureStreaming && bUseVirtualTextures)
	{
		InitializeVirtualTexture(BakedWaterHeightTexture);
		UE_LOGF(LogShallowWater, Warning, "Baked water height texture was not virtual- converting.  Recommended resave.");

		HasChanged = true;
	}
	else if (BakedWaterHeightTexture != NULL && BakedWaterHeightTexture->VirtualTextureStreaming &&
		BakedWaterHeightTexture->GetPartial<FTextureBuildData>().PowerOfTwoMode != ETexturePowerOfTwoSetting::StretchToPowerOfTwo && bUseVirtualTextures)
	{
		InitializeVirtualTexture(BakedWaterHeightTexture);
		UE_LOGF(LogShallowWater, Warning, "Baked water height texture wrong power of two mode - converting.  Recommended resave.");

		HasChanged = true;
	}

	if (HasChanged)
	{
		PostEditChange();
	}
#endif
}

void UShallowWaterRiverComponent::PostLoad()
{
	Super::PostLoad();

	// Match the header's ClampMin. That only constrains Details panel edits, and rivers saved before it existed can
	// still hold values Rebuild() rejects, leaving the live sim unable to start.
	SimSpeed = FMath::Max(SimSpeed, 0.01f);
	NumSteps = FMath::Max(NumSteps, 1);

	// Push our heightfield setting onto the baked sim, where the water bodies read it from. This component is the
	// authority; the copy on BakedSim is only a cache the Water module can see. Doing it here, in every build and
	// before component registration, means a river never needs re-saving or re-baking for its water bodies to get
	// the right answer - and a stale cached value cannot survive a load.
	if (BakedSim != nullptr)
	{
		BakedSim->bUseHeightfieldCollision = bUseHeightfieldCollision;
	}

#if WITH_EDITOR
	// Migrate legacy single-RGBA16F-surface + separate-foam bakes to the split R16F height + RGBA8 packed layout,
	// re-deriving the textures from the serialized sparse sim data (+ legacy foam texture) - no re-bake needed.
	//
	// Triggered on the *content state* (has a baked surface texture but no split height texture), not on the
	// custom version: Serialize() stamps the WaterAdvanced version on every save, so a package saved once by a
	// versioned build would be marked "migrated" forever - even for a river that never actually converted -
	// permanently skipping it if we gated on version. The content check is version-independent and self-correcting.
	//
	// Deferred to the next tick: building/compressing textures (and the streaming waits / PostEditChange inside
	// InitializeVirtualTexture) is unsafe to run inline here, since PostLoad executes inside the async loading flush.
	if (BakedWaterSurfaceTexture != nullptr && BakedWaterHeightTexture == nullptr)
	{
		TWeakObjectPtr<UShallowWaterRiverComponent> WeakThis(this);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis](float) -> bool
		{
			if (UShallowWaterRiverComponent* StrongThis = WeakThis.Get())
			{
				StrongThis->MigrateBakedTexturesToSplitLayout();
			}
			return false; // one-shot
		}));
	}
#endif

#if WITH_EDITOR
	// Bakes made before the raw foam copy existed may carry a falloff in their alpha without recording it. Assume the
	// saved distance was applied, so re-applying asks for a bake instead of extrapolating already-extrapolated foam.
	if (BakedFoamSourceTexture == nullptr && BakedFoamFalloffDistance <= 0.f && FoamFalloffDistance > 0.f)
	{
		BakedFoamFalloffDistance = FoamFalloffDistance;
	}

	// Render-time normal path: drop a baked normal texture left over from an earlier bake made with
	// "Use Normal Map Texture" enabled. Nothing samples it when bUseNormalMapVirtualTexture is false
	// (the render bindings pass an empty texture), so it is dead weight that still cooks until cleared.
	// It is referenced from two places that both cook: this property, and RiverSimSystem's persistent
	// override store (bound by an earlier Bake()/Rebuild() and re-saved with the RF_Public sim, since a
	// baked-state river does not Rebuild on load). Clear both so a resave - and any cook - drops it.
	if (!bUseNormalMapVirtualTexture)
	{
		if (RiverSimSystem != nullptr)
		{
			RiverSimSystem->SetVariableTexture(FName("BakedWaterSurfaceNormalTexture"), nullptr);
		}
		BakedWaterSurfaceNormalTexture = nullptr;
	}

	// Legacy bakes stored signed XYZ in an uncompressed RGBA16F normal texture, but the material now decodes 0-1
	// encoded XY via UnpackNormalMap and would double-transform them. Transcode instead of forcing a re-bake.
	// Deferred like the split-layout migration: texture builds are unsafe inside the async-loading PostLoad flush.
	if (BakedWaterSurfaceNormalTexture != nullptr && BakedWaterSurfaceNormalTexture->CompressionSettings != TC_Normalmap)
	{
		TWeakObjectPtr<UShallowWaterRiverComponent> WeakThis(this);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis](float) -> bool
		{
			if (UShallowWaterRiverComponent* StrongThis = WeakThis.Get())
			{
				StrongThis->MigrateBakedNormalTextureEncoding();
			}
			return false; // one-shot
		}));
	}
#endif

	// ensure all baked textures are virtual for backwards compatibility
	ConvertToVirtualTextures();

	if (IsLiveSimRenderState() || RiverSimSystem == nullptr)
	{
	#if WITH_EDITOR
		bIsInitialized = false;

		Rebuild();
	#endif
	}
	else
	{
		RiverSimSystem->ReinitializeSystem();
		RiverSimSystem->Activate();
	}

	bRenderStateTickInitialize = false;
}

void UShallowWaterRiverComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	// nothing to do on a server
	if (!FApp::CanEverRender() || IsRunningDedicatedServer())
	{
		return;
	}
	else if (UWorld* World = GetWorld()) // PIE server
	{
		if (World->IsNetMode(NM_DedicatedServer))
		{
			return;
		}
	}

#if WITH_EDITOR
	// lots of tick ordering issues, so we try to initialize on the first tick too. Rebuild() bails cheaply and
	// retries next tick while the world or the ocean patch subsystem is still coming up, so this keeps firing
	// until the system exists.
	if (RiverSimSystem == nullptr || (IsLiveSimRenderState() && !bIsInitialized))
	{
		Rebuild();
	}
	else if (bIsInitialized)
	{
		if (RiverSimSystem)
		{
			RiverSimSystem->Activate();	
		}
		else
		{
			UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::TickComponent() - null Niagara sim when trying to activate. Please reset.");
		}
	}
	else
	{
		// System is in a bad state
		// UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::TickComponent() - null Niagara sim when trying to activate. Please reset.");
	}
#endif

	if (!bRenderStateTickInitialize)
	{
		UpdateRenderState();
	}

#if WITH_EDITOR
	UpdateConvergenceMonitor(DeltaTime);

	// Build heightfield collision on first tick in editor (covers level load).
	if (!bCollisionBuiltThisSession && bUseHeightfieldCollision && BakedSim != nullptr)
	{		
		BuildCollision();
	}

#if ENABLE_DRAW_DEBUG
	// Draw the heightfield collision wireframe from the baked sim's cached geometry.	
	if (bShallowWaterDebugHeightfieldCollision && bUseHeightfieldCollision && CachedHeightField.IsValid())
	{
		const FColor WireColor = FColor::Cyan;
		const FVector Origin = CachedHeightFieldOrigin;

		// Query bounds covering the entire heightfield in local space
		const Chaos::FAABB3 LocalQueryBounds = CachedHeightField->BoundingBox();
		const Chaos::FRigidTransform3 ShapeTransform(Chaos::FRigidTransform3::Identity);

		CachedHeightField->VisitTriangles(LocalQueryBounds, ShapeTransform,
			[&](const Chaos::FTriangle& Tri, const int32 TriangleIndex, const int32 VertexIndex0, const int32 VertexIndex1, const int32 VertexIndex2)
			{
				const FVector A = Origin + FVector(Tri[0]);
				const FVector B = Origin + FVector(Tri[1]);
				const FVector C = Origin + FVector(Tri[2]);
				DrawDebugLine(GetWorld(), A, B, WireColor);
				DrawDebugLine(GetWorld(), B, C, WireColor);
				DrawDebugLine(GetWorld(), C, A, WireColor);
			});
	}
#endif
#endif
}

void UShallowWaterRiverComponent::BeginPlay()
{
	Super::BeginPlay();

	// Nothing to do on a dedicated server
	// Always build heightfield collision — needed on dedicated servers for
	// gameplay traces, swimming detection, and buoyancy.
	if (bUseHeightfieldCollision)
	{
		BuildHeightfieldGeometry(HeightfieldCollisionResolution);
		CreateHeightfieldPhysicsActor();
	}

	// Skip rendering setup on dedicated servers
	const bool bIsDedicatedServer = !FApp::CanEverRender() || IsRunningDedicatedServer()
		|| (GetWorld() && GetWorld()->IsNetMode(NM_DedicatedServer));

	if (bIsDedicatedServer)
	{
		return;
	}

	bRenderStateTickInitialize = false;

	UpdateRenderState();

	// make sure the simulation is not going to be run in case of various initialization edge cases
	bool bReadBakedSim = ShouldReadBakedSim();
	if (RiverSimSystem != nullptr && bReadBakedSim)
	{
		RiverSimSystem->SetVariableBool(FName("ReadCachedSim"), bReadBakedSim);
		RiverSimSystem->ReinitializeSystem();
		RiverSimSystem->Activate();
	}
}

void UShallowWaterRiverComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// Clear the heightfield flag so the water bodies aren't left with suppressed collision after this
	// ShallowWaterRiver goes away. Just the flag — no PostEditChange or physics rebuild. The water body's
	// next natural UpdateSplineMesh call (from property change, spline edit, or level reload) will recreate
	// convex physics.
	if (BakedSim != nullptr)
	{
		BakedSim->bUseHeightfieldCollision = false;
	}

	Super::EndPlay(EndPlayReason);
}

void UShallowWaterRiverComponent::OnUnregister()
{
	DestroyHeightfieldPhysicsActor();

#if WITH_EDITOR
	// Re-registering in the editor (Render State edits, undo, the end of PIE) destroys the heightfield above, and only
	// the editor's first-tick BuildCollision() creates one there. Re-arm it so the next tick rebuilds, as on map open.
	// Game worlds build in BeginPlay and are untouched.
	if (const UWorld* World = GetWorld(); World != nullptr && !World->IsGameWorld())
	{
		bCollisionBuiltThisSession = false;
	}
#endif

	Super::OnUnregister();
}

#if WITH_EDITOR

void UShallowWaterRiverComponent::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
	Super::PreSave(ObjectSaveContext);

	// Keep editor/live-sim-only data out of cooked packages. RiverSimSystem is RF_Public (it must exist
	// at runtime for secondary effects), so its OverrideParameters store cooks - and every UObject it
	// references is harvested into the package. Clear the refs that must not ship.
	if (ObjectSaveContext.IsCooking())
	{
		if (RiverSimSystem != nullptr)
		{
			// SimPaintTexture is the editor-only painted sim input, bound into the sim's override store by
			// Rebuild() for the live editor sim. The component is inactive during cook, so SetVariableTexture
			// writes to the persistent store - nulling it overwrites the harvested ref. Rebuild() re-binds it
			// on the next edit, so this is cook-only.
			RiverSimSystem->SetVariableTexture(FName("SimPaintTexture"), nullptr);
		}

		// Un-resaved assets on the render-time normal path can still carry a stale baked normal (PostLoad
		// clears it, but only takes effect on the next resave). Drop it here - property and sim override
		// both - so it never cooks even when the asset hasn't been resaved.
		if (!bUseNormalMapVirtualTexture)
		{
			if (RiverSimSystem != nullptr)
			{
				RiverSimSystem->SetVariableTexture(FName("BakedWaterSurfaceNormalTexture"), nullptr);
			}
			BakedWaterSurfaceNormalTexture = nullptr;
		}
	}
}

void UShallowWaterRiverComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	FName PropertyName;
	if (PropertyChangedEvent.Property)
	{
		PropertyName = PropertyChangedEvent.Property->GetFName();
	}

	// Only shapes the baked foam, so re-apply it to the bake instead of falling through to the Rebuild() below, which
	// would restart the live sim. Texture rebuilds take seconds, so skip the in-progress steps of a slider drag.
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UShallowWaterRiverComponent, FoamFalloffDistance))
	{
		if (PropertyChangedEvent.ChangeType != EPropertyChangeType::Interactive)
		{
			ReapplyFoamFalloff();
		}
		return;
	}

	// Velocity vector options only shape the arrows, which are rebuilt from the CPU-side bake whenever the render state
	// is recreated, so recreate it instead of falling through to the Rebuild() below. The member name is used because
	// editing one channel of the color reports the channel as Property.
	const FName MemberPropertyName = PropertyChangedEvent.GetMemberPropertyName();
	if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(UShallowWaterRiverComponent, bNormalizeVelocityVectors)
		|| MemberPropertyName == GET_MEMBER_NAME_CHECKED(UShallowWaterRiverComponent, VelocityVectorLengthMultiplier)
		|| MemberPropertyName == GET_MEMBER_NAME_CHECKED(UShallowWaterRiverComponent, VelocityVectorStride)
		|| MemberPropertyName == GET_MEMBER_NAME_CHECKED(UShallowWaterRiverComponent, VelocityVectorMinDepth)
		|| MemberPropertyName == GET_MEMBER_NAME_CHECKED(UShallowWaterRiverComponent, VelocityVectorColor))
	{
		MarkRenderStateDirty();
		return;
	}

	// this should go before rebuild not after...something is wrong
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UShallowWaterRiverComponent, RenderState) && RiverSimSystem != nullptr && RiverSimSystem->IsActive())
	{
		bool bReadBakedSim = ShouldReadBakedSim();
		RiverSimSystem->SetVariableBool(FName("ReadCachedSim"), bReadBakedSim);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UShallowWaterRiverComponent, bUseHeightfieldCollision)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(UShallowWaterRiverComponent, HeightfieldCollisionResolution))
	{
		BuildCollision();
		return;
	}
	else
	{
		bIsInitialized = false;
	}

	bRenderStateTickInitialize = false;

	Rebuild();
	UpdateRenderState();

	// Skipped while unregistered, which is the undo path: undo runs AActor::PreEditChange(), which unregisters every
	// component before the transaction is applied, and the owner's PostEditChangeProperty() registers them again after
	// this returns, so ReregisterComponent() would only log that it aborted.
	if (IsRegistered())
	{
		ReregisterComponent();
	}

#if WITH_EDITOR
	// While painting, any property edit (incl. RenderState) reassigns the water-body materials back to
	// normal via the Rebuild()/UpdateRenderState() above, wiping the live preview swap. The preview also
	// only renders in WaterComponent, so pin the render state there and re-apply the swap so leaving the
	// preview is impossible until the user exits paint mode.
	if (bInputPaintPreviewActive)
	{
		if (RenderState != EShallowWaterRenderState::WaterComponent)
		{
			RenderState = EShallowWaterRenderState::WaterComponent;
			UpdateRenderState();
		}
		ApplyInputPaintPreview();
	}
#endif
}

// The sim domain covers the water body component and its collision components (a river's spline meshes). It does not
// use AActor::GetActorBounds(), which takes every colliding component on the actor: MeshPartition terrain modifiers
// are among them, and their bounds include a terrain falloff that reaches far past the water (about 100 m in Z), which
// inflated the domain and moved baked water away from its bake.
static FBox GetWaterBodySimBounds(const AWaterBody& WaterBody)
{
	FBox Bounds(ForceInit);
	if (const UWaterBodyComponent* WaterBodyComponent = WaterBody.GetWaterBodyComponent())
	{
		if (WaterBodyComponent->IsRegistered())
		{
			Bounds += WaterBodyComponent->Bounds.GetBox();
		}
		Bounds += WaterBodyComponent->GetCollisionComponentBounds();
	}
	return Bounds;
}

bool UShallowWaterRiverComponent::ComputeSimTransform(FVector& OutOrigin, FVector2D& OutWorldSize, FIntPoint& OutRes) const
{
	if (ResolutionMaxAxis <= 0)
	{
		return false;
	}

	// Accumulate bounds over the valid source and sink water bodies. This mirrors Rebuild()'s
	// accumulation over AllWaterBodies (which is the union of valid sources and sinks), but is
	// self-contained and const so it can run before any sim exists. NOTE: TSoftObjectPtr's
	// operator bool() tests whether the object is loaded, not whether a path is set, so an
	// unloaded body is simply skipped here.
	FBoxSphereBounds::Builder CombinedWorldBoundsBuilder;
	auto AccumulateBody = [&CombinedWorldBoundsBuilder](const TSoftObjectPtr<AWaterBody>& CurrWaterBody)
	{
		if (const AWaterBody* WaterBody = CurrWaterBody.Get())
		{
			const FBox WaterBodyBounds = GetWaterBodySimBounds(*WaterBody);
			if (WaterBodyBounds.IsValid)
			{
				CombinedWorldBoundsBuilder += WaterBodyBounds;
			}
		}
	};

	for (const TSoftObjectPtr<AWaterBody>& CurrWaterBody : SourceRiverWaterBodies)
	{
		AccumulateBody(CurrWaterBody);
	}
	for (const TSoftObjectPtr<AWaterBody>& CurrWaterBody : SinkRiverWaterBodies)
	{
		AccumulateBody(CurrWaterBody);
	}

	const FBoxSphereBounds CombinedBounds(CombinedWorldBoundsBuilder);
	if (CombinedBounds.BoxExtent.Length() < SMALL_NUMBER)
	{
		return false;
	}

	const FVector Origin = CombinedBounds.Origin - FVector(0, 0, CombinedBounds.BoxExtent.Z);
	const FVector2D WorldSize = 2.0f * FVector2D(CombinedBounds.BoxExtent.X, CombinedBounds.BoxExtent.Y);
	if (WorldSize.X < SMALL_NUMBER || WorldSize.Y < SMALL_NUMBER)
	{
		return false;
	}

	// Resolution along each axis, scaled to the longest axis. Mirrors the SimRes math in Rebuild().
	const double CellSize = FMath::Max(WorldSize.X, WorldSize.Y) / ResolutionMaxAxis;
	FIntPoint Res(ResolutionMaxAxis, FMath::FloorToInt(ResolutionMaxAxis * WorldSize.Y / WorldSize.X));
	if (WorldSize.Y > WorldSize.X)
	{
		Res = FIntPoint(FMath::FloorToInt(ResolutionMaxAxis * WorldSize.X / WorldSize.Y), ResolutionMaxAxis);
	}
	if (WorldSize.X > WorldSize.Y && FMath::Abs(CellSize * Res.Y - WorldSize.Y) > SMALL_NUMBER)
	{
		Res.Y++;
	}
	if (WorldSize.X < WorldSize.Y && FMath::Abs(CellSize * Res.X - WorldSize.X) > SMALL_NUMBER)
	{
		Res.X++;
	}

	OutOrigin = Origin;
	OutWorldSize = WorldSize;
	OutRes = Res;
	return true;
}

void UShallowWaterRiverComponent::Rebuild()
{	
	bIsInitialized = false;

	// This bail is routine, not exceptional: the tick path retries every frame until the sim exists, so during
	// the async-load window after a level opens it would fire once per frame at Warning.
	if (!GetWorld() || !GetWorld()->bIsWorldInitialized)
	{
		UE_LOGF(LogShallowWater, Verbose, "UShallowWaterRiverComponent::Rebuild() - World not initialized");
		return;
	}

	if (NiagaraRiverSimulation == nullptr)
	{
		NiagaraRiverSimulation = LoadObject<UNiagaraSystem>(nullptr, TEXT("/WaterAdvanced/Niagara/Systems/Grid2D_SW_River.Grid2D_SW_River"));
	}

	if (OceanPatchSystem == nullptr)
	{
		OceanPatchSystem = LoadObject<UNiagaraSystem>(nullptr, TEXT("/WaterAdvanced/Niagara/Systems/Grid2D_OceanPatch.Grid2D_OceanPatch"));
	}

	if (ResolutionMaxAxis <= 0)
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Rebuild() - resolution must be greater than 0");
		return;
	}

	if (NumSteps <= 0)
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Rebuild() - num steps must be greater than 0");
		return;
	}

	if (SimSpeed <= 1e-8)
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Rebuild() - speed must be greater than zero");
		return;
	}

	if (NiagaraRiverSimulation == nullptr)
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Rebuild() - null Niagara system asset");
		return;
	}

	AllWaterBodies.Empty();

	// collect all the water bodies
	TArray<FString> UnloadedSourceNames;
	if (SourceRiverWaterBodies.Num() != 0)
	{
		for (TSoftObjectPtr<AWaterBody > CurrWaterBody : SourceRiverWaterBodies)
		{
			if (CurrWaterBody.IsLoaded())
			{
				AllWaterBodies.Add(CurrWaterBody);
			}
			else
			{
				UnloadedSourceNames.Add(CurrWaterBody.ToSoftObjectPath().GetSubPathString());
				continue;
			}
		}
	}
	else	
	{
		UE_LOGF(LogShallowWater, Verbose, "UShallowWaterRiverComponent::Rebuild() - No source water bodies specified");
		return;
	}
	
	if (AllWaterBodies.Num() == 0)
	{
		UE_LOGF(LogShallowWater, Verbose, "UShallowWaterRiverComponent::Rebuild() - No valid source water bodies specified");
		return;
	}

	bool HasValidSinks = false;
	for (TSoftObjectPtr<AWaterBody> CurrWaterBody : SinkRiverWaterBodies)
	{
		if (CurrWaterBody != nullptr)
		{
			HasValidSinks = true;
			AllWaterBodies.Add(CurrWaterBody);			
		}
		else
		{
			UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Rebuild() - skipping null sink water body actor found");
			continue;
		}
	}

	// flush all debug draw lines
#if ENABLE_DRAW_DEBUG
	if (bShallowWaterRiverDebugVisualize)
	{
		FlushPersistentDebugLines(GetWorld());
	}
#endif

	if (!HasValidSinks)
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Rebuild() - no valid sinks, using the first source as a sink");
		SinkRiverWaterBodies.Add(*AllWaterBodies.CreateConstIterator());
	}

	// accumulate bounding box for river water bodies
	FBoxSphereBounds::Builder CombinedWorldBoundsBuilder;
	for (TSoftObjectPtr<AWaterBody > CurrWaterBody : AllWaterBodies)
	{
		if (const AWaterBody* WaterBody = CurrWaterBody.Get())
		{
			const FBox WaterBodyBounds = GetWaterBodySimBounds(*WaterBody);
			if (WaterBodyBounds.IsValid)
			{
				CombinedWorldBoundsBuilder += WaterBodyBounds;
			}
		}
	}
	FBoxSphereBounds CombinedBounds(CombinedWorldBoundsBuilder);

	if (CombinedBounds.BoxExtent.Length() < SMALL_NUMBER)
	{
		UE_LOGF(LogShallowWater, Verbose, "UShallowWaterRiverComponent::Rebuild() - river bodies have zero bounds");
		return;
	}

	// Only needed to bind NormalDetailRT on the system built below, but checked here so that - like every other
	// bail in this function - it happens before anything is allocated or the running simulation is touched.
	TObjectPtr<UTextureRenderTarget2D> OceanPatchNormalRT = GetSharedFFTOceanPatchNormalRTFromSubsystem(GetWorld());
	if (OceanPatchNormalRT == nullptr)
	{
		UE_LOGF(LogShallowWater, Verbose, "UShallowWaterRiverComponent::Rebuild() - ocean patch normal RT is not initialized");
		return;
	}

	// Derive the sim region (origin, world size, resolution) from ComputeSimTransform so the grid sizing math
	// lives in one place. CombinedBounds is still used below for the source box Z extent (FinalSourceHeight).
	FIntPoint SimResolution(ResolutionMaxAxis, ResolutionMaxAxis);

	// Snapshot the domain the current baked input paint lives in BEFORE ComputeSimTransform overwrites SystemPos/
	// WorldGridSize. The paint textures are UV-space over the sim region; if the bounding box changed they would
	// otherwise slide/rescale in world space, so we resample them into the new domain below. (SystemPos/
	// WorldGridSize are written only here, from ComputeSimTransform or the bake, so their prior value is exactly the
	// domain the paint was authored against.)
	const FVector OldSystemPos = SystemPos;
	const FVector2D OldWorldGridSize = WorldGridSize;

	if (!ComputeSimTransform(SystemPos, WorldGridSize, SimResolution))
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Rebuild() - Simulation grid has (0,0) size.");
		return;
	}

	// A baked state renders the bake, whose textures cover exactly the domain and grid it was baked over. The water
	// bodies can change after a bake (spline edits, components added to the actor), and a domain recomputed from them
	// would move and stretch the baked water, so baked states keep the bake's.
	const bool bReadBakedSim = ShouldReadBakedSim();
	const UShallowWaterSimulationDataBase* BakedSimData = BakedSim != nullptr ? BakedSim->BakedSimulationData.Get() : nullptr;
	if (bReadBakedSim && BakedSimData != nullptr && BakedSimData->HasValidData())
	{
		SystemPos = BakedSimData->Position;
		WorldGridSize = BakedSimData->Size;
		SimResolution = FIntPoint(BakedSimData->NumCells.X, BakedSimData->NumCells.Y);
	}

	// Logged here rather than in the loop above because the tick retries the earlier bails every frame while the world
	// comes up; an unloaded source only matters once the sim is built without it.
	if (!UnloadedSourceNames.IsEmpty())
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Rebuild() - %d source water bodies are not loaded and are left out of the simulation: %ls",
			UnloadedSourceNames.Num(), *FString::Join(UnloadedSourceNames, TEXT(", ")));
	}
	
	// Keep painted strokes fixed in world space across a bbox-changing rebuild (no-op when the domain is
	// unchanged or nothing is painted).
	ResampleInputPaintForNewDomain(OldSystemPos, OldWorldGridSize, SystemPos, WorldGridSize, SimResolution);

	// Everything that can fail has been checked, so tearing down and rebuilding is atomic from here: a bail
	// above this point leaves the running simulation untouched rather than killing it on a streaming hiccup.
	//
	// RiverSimSystem and the render targets recreated below are NonTransactional, so this is the only place they
	// change hands. An undo arrives here through PostEditUndo() -> PostEditChange() still holding the live system.
	// Had the transaction restored them instead, it would hand back the system an earlier Rebuild() destroyed and
	// leave the live one registered under the actor with nothing referencing it, still simulating and rendering
	// the pre-undo capture setup - and no later Rebuild() could reach it.
	//
	// For the same reason none of it may be recorded in the caller's transaction. The system's data interfaces are
	// transactional, so an edit would record them as created by it; undo then marks them garbage under the live
	// system instance, which skips destroying their per-instance data, and redo's PostEditChange() on them walks
	// the freed memory.
	TGuardValue<ITransaction*> SuppressTransaction(GUndo, nullptr);

	if (RiverSimSystem != nullptr)
	{
		RiverSimSystem->SetActive(false);
		RiverSimSystem->DestroyComponent();
		RiverSimSystem = nullptr;
	}

	RiverSimSystem = NewObject<UNiagaraComponent>(this, NAME_None, RF_Public);

	if (RiverSimSystem == nullptr)
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Rebuild() - Cannot spawn river system");
		return;
	}

	RiverSimSystem->bUseAttachParentBound = false;
	RiverSimSystem->SetWorldLocation(SystemPos);

	if (!RiverSimSystem->IsRegistered())
	{
		RiverSimSystem->RegisterComponentWithWorld(GetWorld());
	}

	RiverSimSystem->SetVisibleFlag(true);
	RiverSimSystem->SetAsset(NiagaraRiverSimulation);

	// convert to raw ptr array for function library
	if (!bReadBakedSim && bUseCapture)
	{
		// Landscape capture is always ShowOnly/inclusive
		TArray<AActor*> LandscapeBottomContourActorsRawPtr;
		LandscapeBottomContourActorsRawPtr.Add(nullptr);
		for (TSoftObjectPtr<AActor> CurrLandscapeActor : BottomContourLandscapeActors)
		{
			// only accept Landscapes and LandscapeStreamingProxies
			if (!Cast<ALandscape>(CurrLandscapeActor.Get()) && !Cast<ALandscapeStreamingProxy>(CurrLandscapeActor.Get()))
			{
				UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Rebuild() - Landscape bottom contour actors can only be ALandscape actors or ALandscapeStreamingProxy actors");
				continue;
			}

			LandscapeBottomContourActorsRawPtr.Add(CurrLandscapeActor.Get());
		}

		// A ShowOnly array always holds a leading null sentinel - that entry is what forces PRM_UseShowOnlyList, so
		// an actor-less capture draws nothing instead of the whole scene. More than one entry means real actors.
		// With nothing to draw the depth buffer stays at its far-plane clear value, which is uniform, so 1x1 holds
		// exactly the same information as ResolutionMaxAxis squared. The capture must still be created: an
		// unconfigured data interface falls back to GWhiteTexture, which reads as 1cm rather than far away.
		auto CaptureResolutionFor = [this](const TArray<AActor*>& ShowOnlyActors)
		{
			return ShowOnlyActors.Num() > 1 ? FIntPoint(ResolutionMaxAxis, ResolutionMaxAxis) : FIntPoint(1, 1);
		};

		FBoxSphereBounds LandscapeBottomContourBounds = InitializeCaptureDI("User.LandscapeBottomCapture", LandscapeBottomContourActorsRawPtr,
			CaptureResolutionFor(LandscapeBottomContourActorsRawPtr));

		// User.Landscape is the fallback for landscape collisions with incorrect depths
		if (UNiagaraDataInterfaceLandscape* LandscapeDI = UNiagaraFunctionLibrary::GetDataInterface<UNiagaraDataInterfaceLandscape>(RiverSimSystem, "User.Landscape"))
		{
			for (AActor* LandscapeActor : LandscapeBottomContourActorsRawPtr)
			{
				ALandscapeProxy* LandscapeProxy = Cast<ALandscapeProxy>(LandscapeActor);
				if (ALandscape* SourceLandscape = LandscapeProxy ? LandscapeProxy->GetLandscapeActor() : nullptr)
				{
					LandscapeDI->SourceLandscape = SourceLandscape;
					LandscapeDI->SourceMode = ENDILandscape_SourceMode::Source;
					break;
				}
			}
			LandscapeDI->bVirtualTexturesSupported = false;
		}

		// Dilated captures are always ShowOnly/inclusive
		TArray<AActor*> DilatedBottomContourActorsRawPtr;
		DilatedBottomContourActorsRawPtr.Add(nullptr);
		AddActorsToRawArray(DilatedBottomContourActors, DilatedBottomContourActorsRawPtr);
		AddTaggedActorsToArray(DilatedBottomContourTags, DilatedBottomContourActorsRawPtr);

		const FIntPoint DilatedCaptureResolution = CaptureResolutionFor(DilatedBottomContourActorsRawPtr);
		FBoxSphereBounds DilatedCombinedBottomContourBounds = InitializeCaptureDI("User.DilatedBottomCapture", DilatedBottomContourActorsRawPtr, DilatedCaptureResolution);
		FBoxSphereBounds DilatedCombinedBottomContourBoundsUnder = InitializeCaptureDI("User.DilatedBottomCaptureUnder", DilatedBottomContourActorsRawPtr, DilatedCaptureResolution);

		FBoxSphereBounds CombinedBottomContourBounds(ForceInit);
		FBoxSphereBounds CombinedBottomContourBoundsUnder(ForceInit);

		if (bBottomContourExclusionMode)
		{
			// Exclusion mode for bottom contour: capture full scene minus water bodies, landscapes, dilated actors, and explicit exclusions.
			// Water bodies, landscapes, and dilated actors are always excluded — they are handled by their own dedicated capture passes.
			TArray<AActor*> ActorsToExcludeArray;
			for (const TSoftObjectPtr<AWaterBody>& WaterBody : AllWaterBodies)
			{
				if (AWaterBody* WaterActor = WaterBody.Get())
				{
					ActorsToExcludeArray.Add(WaterActor);

					// The water surface is drawn by the zone's water mesh, not by the water body actor. Left in, the
					// capture records the surface as bottom contour, and with a live sim that feeds back every frame.
					const UWaterBodyComponent* WaterBodyComponent = WaterActor->GetWaterBodyComponent();
					if (AWaterZone* WaterZone = WaterBodyComponent ? WaterBodyComponent->GetWaterZone() : nullptr)
					{
						ActorsToExcludeArray.AddUnique(WaterZone);
					}
				}
			}
			for (const TSoftObjectPtr<AActor>& LandscapeActor : BottomContourLandscapeActors)
			{
				if (AActor* Actor = LandscapeActor.Get())
				{
					ActorsToExcludeArray.AddUnique(Actor);
				}
			}
			for (AActor* DilatedActor : DilatedBottomContourActorsRawPtr)
			{
				if (DilatedActor != nullptr)
				{
					ActorsToExcludeArray.AddUnique(DilatedActor);
				}
			}
			// Flatten containers: HiddenActors hides an actor's own components only (see CollectCaptureActors).
			AddActorsToRawArray(ExcludedCaptureActors, ActorsToExcludeArray);

			// Full resolution regardless of count: an exclusion list has no sentinel, and an empty one means
			// "capture everything", which is the opposite of the ShowOnly case - there is always scene to draw.
			const FIntPoint ExclusionCaptureResolution(ResolutionMaxAxis, ResolutionMaxAxis);
			FBoxSphereBounds TmpUnused = InitializeCaptureDI("User.BottomCapture", ActorsToExcludeArray, ExclusionCaptureResolution, /*bExclusionMode=*/ true);
			FBoxSphereBounds TmpUnusedUnder = InitializeCaptureDI("User.BottomCaptureUnder", ActorsToExcludeArray, ExclusionCaptureResolution, /*bExclusionMode=*/ true);

			// override the combined bottom contour bounds to be that of the landscapes and water bodies since we don't have anything useful for excluded actors
			CombinedBottomContourBounds = LandscapeBottomContourBounds + CombinedBounds;
			CombinedBottomContourBoundsUnder = CombinedBottomContourBounds;

		}
		else
		{
			// ShowOnly mode for bottom contour: capture only specified actors
			TArray<AActor*> BottomContourActorsRawPtr;
			BottomContourActorsRawPtr.Add(nullptr);
			AddActorsToRawArray(BottomContourActors, BottomContourActorsRawPtr);
			AddTaggedActorsToArray(BottomContourTags, BottomContourActorsRawPtr);
			
			const FIntPoint BottomCaptureResolution = CaptureResolutionFor(BottomContourActorsRawPtr);
			CombinedBottomContourBounds = InitializeCaptureDI("User.BottomCapture", BottomContourActorsRawPtr, BottomCaptureResolution);
			CombinedBottomContourBoundsUnder = InitializeCaptureDI("User.BottomCaptureUnder", BottomContourActorsRawPtr, BottomCaptureResolution);
		}

		// reinitialize and set variables on the system
		RiverSimSystem->ReinitializeSystem();

		RiverSimSystem->SetVariableFloat(FName("LandscapeCaptureOffset"), LandscapeBottomContourBounds.Origin.Z + LandscapeBottomContourBounds.BoxExtent.Z + BottomContourCaptureOffset);
		// A landscape capture sample that resolves below this height is a miss (nothing drawn there), not terrain.
		RiverSimSystem->SetVariableFloat(FName("LandscapeBottomContourMinZ"), LandscapeBottomContourBounds.Origin.Z - LandscapeBottomContourBounds.BoxExtent.Z);

		RiverSimSystem->SetVariableFloat(FName("CaptureOffset"), CombinedBottomContourBounds.Origin.Z + CombinedBottomContourBounds.BoxExtent.Z + BottomContourCaptureOffset);
		RiverSimSystem->SetVariableFloat(FName("DilatedCaptureOffset"), DilatedCombinedBottomContourBounds.Origin.Z + DilatedCombinedBottomContourBounds.BoxExtent.Z + BottomContourCaptureOffset);

		RiverSimSystem->SetVariableFloat(FName("CaptureOffsetUnder"), CombinedBottomContourBoundsUnder.Origin.Z - CombinedBottomContourBoundsUnder.BoxExtent.Z - BottomContourCaptureOffset);
		RiverSimSystem->SetVariableFloat(FName("DilatedCaptureOffsetUnder"), DilatedCombinedBottomContourBounds.Origin.Z - DilatedCombinedBottomContourBounds.BoxExtent.Z - BottomContourCaptureOffset);
	}
	else
	{
		RiverSimSystem->ReinitializeSystem();
	}

	// look for the water info texture
	for (TSoftObjectPtr<AWaterBody > CurrWaterBody : AllWaterBodies)
	{
		TObjectPtr<UWaterBodyComponent> CurrWaterBodyComponent = CurrWaterBody->GetWaterBodyComponent();

		if (CurrWaterBodyComponent != nullptr)
		{
			if (AWaterZone* WaterZone = CurrWaterBodyComponent->GetWaterZone())
			{			
				const TObjectPtr<UTextureRenderTarget2DArray> NewWaterInfoTexture = WaterZone->WaterInfoTextureArray;
				if (NewWaterInfoTexture == nullptr)
				{
					WaterZone->GetOnWaterInfoTextureArrayCreated().RemoveDynamic(this, &UShallowWaterRiverComponent::OnWaterInfoTextureArrayCreated);
					WaterZone->GetOnWaterInfoTextureArrayCreated().AddDynamic(this, &UShallowWaterRiverComponent::OnWaterInfoTextureArrayCreated);
				}
				else
				{
					OnWaterInfoTextureArrayCreated(NewWaterInfoTexture);
				}			

				const int32 PlayerIndex = 0;
				FVector ZoneLocation;
				WaterZone->GetDynamicWaterInfoCenter(PlayerIndex, ZoneLocation);
				const FVector2D ZoneExtent = FVector2D(WaterZone->GetDynamicWaterInfoExtent());
				const FVector2D WaterHeightExtents = FVector2D(WaterZone->GetWaterHeightExtents());
				const float GroundZMin = WaterZone->GetGroundZMin();

				RiverSimSystem->SetVariableVec2(FName("WaterZoneLocation"), FVector2D(ZoneLocation));
				RiverSimSystem->SetVariableVec2(FName("WaterZoneExtent"), ZoneExtent);
				RiverSimSystem->SetVariableInt(FName("WaterZoneIdx"), WaterZone->GetWaterZoneIndex());
			
				break;
			}
		}
	}

	RiverSimSystem->Activate();
	
	RiverSimSystem->SetVariableVec2(FName("WorldGridSize"), WorldGridSize);
	RiverSimSystem->SetVariableInt(FName("ResolutionMaxAxis"), ResolutionMaxAxis);

	// Resolution comes from ComputeSimTransform above (single source of the grid-sizing math).
	SimRes = FVector2D(SimResolution.X, SimResolution.Y);
	RiverSimSystem->SetVariableVec2(FName("SimRes"), SimRes);

	// pad out source's box height a so it intersects the sim plane.  This value doesn't matter much so we hardcode it
	float Overshoot = 1000.f;
	float FinalSourceHeight = 2. * CombinedBounds.BoxExtent.Z + Overshoot;

	// Get sources	
	TArray<FVector> SourcePosArray;
	TArray<FVector3f> FullSourceSizeArray;
	TArray<float> FullSourceAngleArray;
	for (TSoftObjectPtr<AWaterBody> CurrWaterBody : SourceRiverWaterBodies)
	{
		// Unloaded sources were reported above; querying them would only add a failure warning per source.
		if (!CurrWaterBody.IsLoaded())
		{
			continue;
		}

		FVector CurrSourcePos;
		float CurrSourceWidth;
		float CurrSourceDepth;
		FVector CurrSourceDir;
		if (!QueryWaterAtSplinePoint(CurrWaterBody, 0, CurrSourcePos, CurrSourceDir, CurrSourceWidth, CurrSourceDepth))
		{
			UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Rebuild() - water source query failed");
			continue;
		}		
		
		FVector FullSourcePos = CurrSourcePos - FVector(0, 0, .5 * FinalSourceHeight) + FVector(CurrSourceDir.X, CurrSourceDir.Y, 0) * .5 * SourceSize;
		FVector FullSourceSize = FVector(CurrSourceWidth, SourceSize, FinalSourceHeight); 
		
		CurrSourceDir = FVector(CurrSourceDir.X, CurrSourceDir.Y, 0);
		CurrSourceDir.Normalize();
		
		FVector BaseVector = {0,1,0};	
		double FullSourceAngle =  FMath::Acos(FVector::DotProduct(BaseVector, CurrSourceDir));
		
		FVector AxisToUse = FVector::CrossProduct(BaseVector, CurrSourceDir);
		AxisToUse.Normalize();

#if ENABLE_DRAW_DEBUG
		if (bShallowWaterRiverDebugVisualize)
		{
			FQuat TmpQ = FQuat::MakeFromRotationVector(AxisToUse * FullSourceAngle);		
			DrawDebugBox(GetWorld() , (FVector) FullSourcePos, .5 * FullSourceSize, TmpQ, FColor::Green, true);		
		}
#endif

		// flip axis so we don't need to store the vector itself
		if (AxisToUse.Z < 0)
		{
			FullSourceAngle *= -1;
		}


		SourcePosArray.Add(FullSourcePos);
		FullSourceSizeArray.Add(FVector3f(FullSourceSize));
		FullSourceAngleArray.Add(FullSourceAngle);				
	}
	UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayPosition(RiverSimSystem, "User.SourcePosArray",SourcePosArray);
	UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayVector(RiverSimSystem, "User.SourceSizeArray", FullSourceSizeArray);
	UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayFloat(RiverSimSystem, "User.SourceAngleArray", FullSourceAngleArray);	

	// get sinks		
	TArray<FVector> SinkPosArray;
	TArray<FVector3f> FullSinkSizeArray;
	TArray<float> FullSinkAngleArray;

	for (TSoftObjectPtr<AWaterBody> CurrWaterBody : SinkRiverWaterBodies)
	{
		FVector SinkPos(0, 0, 0);
		float SinkWidth = 1;
		float SinkDepth = 1;
		FVector SinkDir(1, 0, 0);
		if (!QueryWaterAtSplinePoint(CurrWaterBody, -1, SinkPos, SinkDir, SinkWidth, SinkDepth))
		{
			UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Rebuild() - water sink query failed");
			continue;
		}

		// height of the sink box doesn't matter
		float SinkBoxHeight = 100000;
		FVector FullSinkSize = FVector(SinkWidth, SourceSize, SinkBoxHeight);
		
		SinkDir = FVector(SinkDir.X, SinkDir.Y, 0);
		SinkDir.Normalize();
		
		FVector BaseVector = {0,1,0};	
		double FullSinkAngle =  FMath::Acos(FVector::DotProduct(BaseVector, SinkDir));
		
		FVector AxisToUse = FVector::CrossProduct(BaseVector, SinkDir);
		AxisToUse.Normalize();

#if ENABLE_DRAW_DEBUG
		if (bShallowWaterRiverDebugVisualize)
		{
			FQuat TmpQ = FQuat::MakeFromRotationVector(AxisToUse * FullSinkAngle);		
			DrawDebugBox(GetWorld() , (FVector) SinkPos, .5 * FullSinkSize, TmpQ, FColor::Red, true);		
		}
#endif

		// flip axis so we don't need to store the vector itself
		if (AxisToUse.Z < 0)
		{
			FullSinkAngle *= -1;
		}
		
		SinkPosArray.Add(SinkPos);
		FullSinkSizeArray.Add(FVector3f(FullSinkSize));
		FullSinkAngleArray.Add(FullSinkAngle);				
	}
	UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayPosition(RiverSimSystem, "User.SinkPosArray",SinkPosArray);
	UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayVector(RiverSimSystem, "User.SinkSizeArray", FullSinkSizeArray);
	UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayFloat(RiverSimSystem, "User.SinkAngleArray", FullSinkAngleArray);		

	RiverSimSystem->SetVariableFloat(FName("SimSpeed"), SimSpeed);
	RiverSimSystem->SetVariableInt(FName("NumSteps"), NumSteps);

	RiverSimSystem->SetVariableBool(FName("MatchSpline"), bMatchSpline);
	RiverSimSystem->SetVariableFloat(FName("RemoveOutsideSplineAmount"), RemoveOutsideSplineAmount);
	RiverSimSystem->SetVariableFloat(FName("SplineHeightMatchingAmount"), MatchSplineHeightAmount);
	
	// Painted sim input (R=acceleration, G=drag, B=sink; alpha unused - additive canvas draws are CW_RGB),
	// sampled over the sim grid. Editor-only / editor-live-sim only; consumed at bake time.
	// See ClaudeProjects/WaterInputPainting.
#if WITH_EDITORONLY_DATA
	if (SimPaintTexture)
	{
		RiverSimSystem->SetVariableTexture(FName("SimPaintTexture"), SimPaintTexture);
	}
#endif
	
	// Released and recreated rather than reused: Niagara's Grid2D data interface only re-inits a bound target
	// when its size or format changes (UpdateTargetTexture), so handing back an existing target whose resource
	// was released would leave the simulation writing to nothing. Fresh 1x1 targets force the re-init.
	//
	// These are fresh objects, so anything already holding the old ones is now pointing at released targets -
	// WaterComponentWithLiveSim binds them straight into the water body MIDs. Clear the render state latch so
	// the tick re-runs UpdateRenderState() and re-binds; the tick path calls Rebuild() on its own and would
	// otherwise never follow up.
	bRenderStateTickInitialize = false;

	if (BakedWaterSurfaceRT != nullptr)
	{
		BakedWaterSurfaceRT->ReleaseResource();
		BakedWaterSurfaceRT = nullptr;
	}

	// The new target starts at 1x1 and Niagara resizes it, so the probe's snapshot of the old grid is meaningless.
	ResetConvergenceMonitor();

	BakedWaterSurfaceRT = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
	BakedWaterSurfaceRT->InitAutoFormat(1, 1);
	RiverSimSystem->SetVariableTextureRenderTarget(FName("SimGridRT"), BakedWaterSurfaceRT);

	if (BakedFoamRT != nullptr)
	{
		BakedFoamRT->ReleaseResource();
		BakedFoamRT = nullptr;
	}

	BakedFoamRT = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
	BakedFoamRT->InitAutoFormat(1, 1);
	RiverSimSystem->SetVariableTextureRenderTarget(FName("FoamRT"), BakedFoamRT);

	if (BakedWaterSurfaceNormalRT != nullptr)
	{
		BakedWaterSurfaceNormalRT->ReleaseResource();
		BakedWaterSurfaceNormalRT = nullptr;
	}

	BakedWaterSurfaceNormalRT = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
	BakedWaterSurfaceNormalRT->InitAutoFormat(1, 1);
	RiverSimSystem->SetVariableTextureRenderTarget(FName("NormalRT"), BakedWaterSurfaceNormalRT);

	RiverSimSystem->SetVariableBool(FName("ReadCachedSim"), bReadBakedSim);

	RiverSimSystem->SetVariableFloat(FName("BottomContourCollisionDilation"), BottomContourCollisionDilation);
	
	RiverSimSystem->SetVariableInt(FName("ExtrapolationHalfWidth"), SmoothingWidth);
	RiverSimSystem->SetVariableFloat(FName("SmoothingHeightCutoff"), SmoothingCutoff);

	if (BakedWaterHeightTexture != nullptr && BakedWaterSurfaceTexture != nullptr)
	{
		// Feed the cached baked textures back as sim inputs. Foam now rides in the packed texture's alpha; the
		// NS decodes depth/velocity using BakedDepthMax / BakedVelocityMaxSpeed (also set below). The normal
		// texture is optional (absent when normals are computed at render time).
		RiverSimSystem->SetVariableTexture(FName("BakedHeightTexture"), BakedWaterHeightTexture);
		RiverSimSystem->SetVariableTexture(FName("BakedSimTexture"), BakedWaterSurfaceTexture);
		if (BakedWaterSurfaceNormalTexture != nullptr)
		{
			RiverSimSystem->SetVariableTexture(FName("BakedWaterSurfaceNormalTexture"), BakedWaterSurfaceNormalTexture);
		}
		RiverSimSystem->SetVariableFloat(FName("BakedWaterDepthMax"), BakedDepthMax);
		RiverSimSystem->SetVariableFloat(FName("BakedWaterVelocityMaxSpeed"), BakedVelocityMaxSpeed);
	}

	NormalDetailRT = OceanPatchNormalRT;
	RiverSimSystem->SetVariableTextureRenderTarget(FName("NormalDetailRT"), NormalDetailRT);

#if WITH_EDITOR
	// run the live sim and make sure that we enable/disable cpu throttling.
	// Always drop our previous entry first: only the newest handle is tracked, so adding without removing left
	// every earlier registration in the list permanently - and each one kept answering "don't throttle", so after
	// two live-sim rebuilds the editor stopped idle-throttling for the rest of the session.
	// GEditor is null under commandlets, which PostLoad() - and so this function - still runs beneath.
	if (GEditor != nullptr)
	{
		GEditor->ShouldDisableCPUThrottlingDelegates.RemoveAll([this](const UEditorEngine::FShouldDisableCPUThrottling& Delegate)
		{
			return Delegate.GetHandle() == ShouldDisableCPUThrottlingDelegateHandle;
		});

		// Only the !bReadBakedSim path below reassigns this, so clear it here or the baked path keeps a handle
		// to a delegate that no longer exists.
		ShouldDisableCPUThrottlingDelegateHandle.Reset();

		if (!bReadBakedSim)
		{
			GEditor->ShouldDisableCPUThrottlingDelegates.Add(UEditorEngine::FShouldDisableCPUThrottling::CreateUObject(this, &UShallowWaterRiverComponent::ShouldDisableCPUThrottling));
			ShouldDisableCPUThrottlingDelegateHandle = GEditor->ShouldDisableCPUThrottlingDelegates.Last().GetHandle();
		}
	}
#endif

	bIsInitialized = true;
}

void UShallowWaterRiverComponent::CollectCaptureActors(AActor* InActor, TArray<AActor*>& OutActorsRawPtr, TSet<const AActor*>& VisitedActors)
{
	if (InActor == nullptr)
	{
		return;
	}

	// Level instances share contents and can nest; this also terminates recursion on an attachment cycle.
	bool bAlreadyVisited = false;
	VisitedActors.Add(InActor, &bAlreadyVisited);
	if (bAlreadyVisited)
	{
		return;
	}

	OutActorsRawPtr.Add(InActor);

	// A scene capture resolves ShowOnly/Hidden actor lists through AActor::GetComponents() alone, so container
	// actors must be flattened into the list. Via the virtual, not Cast<ALevelInstance>: ABuildingLevelInstance
	// and the Fort/Juno prefabs implement ILevelInstanceInterface on ABuildingActor and would be missed.
	TSet<AActor*> UnderlyingActors;
	InActor->EditorGetUnderlyingActors(UnderlyingActors);
	for (AActor* UnderlyingActor : UnderlyingActors)
	{
		CollectCaptureActors(UnderlyingActor, OutActorsRawPtr, VisitedActors);
	}

	if (bRecursivelyAddAttachedActors)
	{
		TArray<AActor*> AttachedActors;
		InActor->GetAttachedActors(AttachedActors);
		for (AActor* AttachedActor : AttachedActors)
		{
			CollectCaptureActors(AttachedActor, OutActorsRawPtr, VisitedActors);
		}
	}
}

void UShallowWaterRiverComponent::AddActorsToRawArray(const TArray<TSoftObjectPtr<AActor>> &ActorsArray, TArray<AActor*>& BottomContourActorsRawPtr)
{
	// Seed from what the caller already added so a hand-built entry isn't duplicated by an expansion reaching it.
	TSet<const AActor*> VisitedActors;
	VisitedActors.Reserve(BottomContourActorsRawPtr.Num());
	for (const AActor* ExistingActor : BottomContourActorsRawPtr)
	{
		if (ExistingActor != nullptr)
		{
			VisitedActors.Add(ExistingActor);
		}
	}

	for (const TSoftObjectPtr<AActor>& CurrActor : ActorsArray)
	{
		AActor* CurrActorRawPtr = CurrActor.Get();

		// A listed actor only resolves while World Partition has it loaded, so an unresolved entry is
		// routine rather than exceptional. It still has to be named: the capture is silently shaped
		// without it, so a bake can differ between sessions purely by what happened to be streamed in.
		if (CurrActorRawPtr == nullptr)
		{
			UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::AddActorsToRawArray() - skipping unloaded bottom contour actor '%ls'", *CurrActor.ToString());
			continue;
		}

		CollectCaptureActors(CurrActorRawPtr, BottomContourActorsRawPtr, VisitedActors);
	}
}

void UShallowWaterRiverComponent::AddTaggedActorsToArray(TArray<FName> &TagsToUse, TArray<AActor*>& BottomContourActorsRawPtr)
{
	// if we have a tag set
	// do an overlap test
	//  filter by tag and add to the bottomcontour actors list
	//  if a level instance is tagged, loop over the contained actors

	if (!TagsToUse.IsEmpty())
	{
		FCollisionQueryParams Params(SCENE_QUERY_STAT(ShallowWaterRiverActorQuery), false);

		TArray<FOverlapResult> Overlaps;
		GetWorld()->OverlapMultiByChannel(Overlaps, SystemPos, FQuat::Identity, ECollisionChannel::ECC_WorldStatic,
			FCollisionShape::MakeBox(0.5f * FVector(WorldGridSize.X, WorldGridSize.Y, 100000)), Params);

		TSet<const AActor*> VisitedActors;
		VisitedActors.Reserve(BottomContourActorsRawPtr.Num() + Overlaps.Num());
		for (const AActor* ExistingActor : BottomContourActorsRawPtr)
		{
			if (ExistingActor != nullptr)
			{
				VisitedActors.Add(ExistingActor);
			}
		}

		for (const FOverlapResult& OverlapResult : Overlaps)
		{
			if (UPrimitiveComponent* PrimitiveComponent = OverlapResult.GetComponent())
			{
				if (AActor* ComponentActor = PrimitiveComponent->GetOwner())
				{
					if (TagsToUse.ContainsByPredicate([&](const FName& Tag) { return Tag == NAME_None || ComponentActor->Tags.Contains(Tag); }))
					{
						CollectCaptureActors(ComponentActor, BottomContourActorsRawPtr, VisitedActors);
					}
				}
			}
		}
	}
}

// ----------------------------------------------------------------------------------
// Convex collision expansion + Heightfield geometry building (editor-only)
// ----------------------------------------------------------------------------------

void UShallowWaterRiverComponent::ExpandConvexCollisionToWaterSurface()
{
	if (BakedSim == nullptr || BakedSim->BakedSimulationData == nullptr
		|| !BakedSim->BakedSimulationData->HasValidData())
	{
		return;
	}

	const UShallowWaterSimulationDataSparse* BakedSimulationData = Cast<UShallowWaterSimulationDataSparse>(BakedSim->BakedSimulationData);
	if (BakedSimulationData == nullptr)
	{
		return;
	}

	// Gather all convex elements from water body spline meshes
	struct FConvexInfo
	{
		FKConvexElem* Convex;
		FTransform Transform;
		FBox AABBox;
		USplineMeshComponent* SplineComponent;
	};
	TArray<FConvexInfo> AllConvexes;

	for (TSoftObjectPtr<AWaterBody> CurrWaterBody : AllWaterBodies)
	{
		if (TObjectPtr<UWaterBodyComponent> CurrWaterBodyComponent = CurrWaterBody->GetWaterBodyComponent())
		{
			TArray<UPrimitiveComponent*> CollisionComponents = CurrWaterBodyComponent->GetCollisionComponents();

			for (UPrimitiveComponent* CurrCollisionComponent : CollisionComponents)
			{
				if (USplineMeshComponent* CurrSplineComponent = Cast<USplineMeshComponent>(CurrCollisionComponent))
				{
					if (TObjectPtr<UBodySetup> CurrBodySetup = CurrSplineComponent->BodySetup)
					{
						const FTransform CurrMeshTransform = CurrCollisionComponent->GetComponentTransform();
						for (FKConvexElem& ConvexElem : CurrBodySetup->AggGeom.ConvexElems)
						{
							const FBox CurrBox = ConvexElem.CalcAABB(CurrMeshTransform, FVector(1, 1, 1));
							AllConvexes.Add({ &ConvexElem, CurrMeshTransform, CurrBox, CurrSplineComponent });
						}
					}
				}
			}
		}
	}

	if (AllConvexes.Num() == 0)
	{
		UE_LOGF(LogShallowWater, Warning,
			"ExpandConvexCollisionToWaterSurface: No convexes found to expand.  Broken convex collision state.");

		return;
	}

	// Map each convex to the maximum water height found within its bounds
	TMap<FKConvexElem*, float> ConvexToMaxHeight;

	for (const auto& BlockPair : BakedSimulationData->GridIndexToBlockIndex)
	{
		const FIntVector2 BlockIndex = BlockPair.Key;

		const int32 StartX = BlockIndex.X * UShallowWaterSimulationDataSparse::BlockSize;
		const int32 StartY = BlockIndex.Y * UShallowWaterSimulationDataSparse::BlockSize;
		const int32 EndX = FMath::Min(StartX + UShallowWaterSimulationDataSparse::BlockSize, BakedSimulationData->NumCells.X);
		const int32 EndY = FMath::Min(StartY + UShallowWaterSimulationDataSparse::BlockSize, BakedSimulationData->NumCells.Y);

		for (int32 y = StartY; y < EndY; ++y) {
		for (int32 x = StartX; x < EndX; ++x) {
			FVector WorldPos = BakedSimulationData->IndexToWorld(FIntVector2(x, y));

			FVector Vel;
			float Height, Depth;
			BakedSimulationData->QueryShallowWaterSimulationAtIndex(FIntVector2(x, y), Vel, Height, Depth);
			WorldPos.Z = Height;

			if (Depth > 1e-5)
			{
				for (const FConvexInfo& ConvexInfo : AllConvexes)
				{
					if (ConvexInfo.AABBox.IsInsideXY(FBox(WorldPos, WorldPos)))
					{
						float* TmpMaxHeight = ConvexToMaxHeight.Find(ConvexInfo.Convex);
						if (TmpMaxHeight == nullptr)
						{
							ConvexToMaxHeight.Emplace(ConvexInfo.Convex, WorldPos.Z);
						}
						else
						{
							*TmpMaxHeight = FMath::Max(*TmpMaxHeight, WorldPos.Z);
						}
					}
				}
			}
		}}
	}

	// Apply the maximum water heights to convex collision geometry
	TSet<USplineMeshComponent*> ModifiedSplineComponents;
	for (const FConvexInfo& ConvexInfo : AllConvexes)
	{
		if (const float* WorldMaxZForConvex = ConvexToMaxHeight.Find(ConvexInfo.Convex))
		{
			TArray<FVector>& VertexData = ConvexInfo.Convex->VertexData;

			int32 Idx = 0;
			for (FVector& Vertex : VertexData)
			{
				// Only top vertices are 4,5,6,7
				if (Idx >= 4)
				{
					FVector VWorld = ConvexInfo.Transform.TransformPosition(Vertex);
					VWorld.Z = FMath::Max(VWorld.Z, *WorldMaxZForConvex);

					const FVector VLocal = ConvexInfo.Transform.InverseTransformPosition(VWorld);
					Vertex.X = VLocal.X;
					Vertex.Y = VLocal.Y;
					Vertex.Z = VLocal.Z;
				}

#if ENABLE_DRAW_DEBUG
				if (bShallowWaterRiverDebugVisualize)
				{
					const FVector VWorld = ConvexInfo.Transform.TransformPosition(Vertex);
					const FColor DebugColor = FLinearColor::IntToDistinctColor(Idx).ToFColor(false);
					DrawDebugSphere(GetWorld(), VWorld, 10., Idx + 2, DebugColor, true);
				}
#endif
				Idx++;
			}

			ModifiedSplineComponents.Add(ConvexInfo.SplineComponent);
		}
	}

	for (USplineMeshComponent* SplineComponent : ModifiedSplineComponents)
	{
		SplineComponent->PostEditChange();
	}
}

void UShallowWaterRiverComponent::SetHeightfieldCollisionActive(bool bActive)
{
	// Only act on an actual change. PostEditChange rebuilds the water body's water info static mesh, which marks its
	// package dirty, so notifying unconditionally prompts users to save actors they never touched - most visibly on
	// the first-tick BuildCollision that runs for every map open.
	if (BakedSim == nullptr || BakedSim->bUseHeightfieldCollision == bActive)
	{
		return;
	}

	BakedSim->bUseHeightfieldCollision = bActive;

	// Drives UpdateAll -> OnUpdateBody -> UpdateSplineMesh, which re-reads the flag above and either drops or
	// rebuilds the spline-mesh convex physics.
	for (const TSoftObjectPtr<AWaterBody>& WaterBody : AllWaterBodies)
	{
		if (!WaterBody.IsLoaded())
		{
			continue;
		}
		else if (UWaterBodyRiverComponent* WaterBodyComponent = Cast<UWaterBodyRiverComponent>(WaterBody->GetWaterBodyComponent()))
		{
			WaterBodyComponent->PostEditChange();
		}
	}
}

void UShallowWaterRiverComponent::BuildCollision()
{
	bCollisionBuiltThisSession = true;

	if (bUseHeightfieldCollision)
	{
		// Tear down any existing heightfield and rebuild from baked sim data.
		DestroyHeightfieldPhysicsActor();
		CachedHeightField = nullptr;

		BuildHeightfieldGeometry(HeightfieldCollisionResolution);
		CreateHeightfieldPhysicsActor();

		// Only suppress the spline-mesh convexes if there is actually a heightfield to replace them with,
		// otherwise a failed create leaves the river with no collision at all.
		if (bHeightfieldPhysicsActive)
		{
			// Set the flag and force spline meshes to re-evaluate collision.
			SetHeightfieldCollisionActive(true);
		}
	}
	else
	{
		// Tear down heightfield if it was active, restore spline mesh convex
		// collision on water bodies, and expand convexes to match the water surface.
		DestroyHeightfieldPhysicsActor();
		CachedHeightField = nullptr;


		SetHeightfieldCollisionActive(false);

		ExpandConvexCollisionToWaterSurface();
	}
}

#endif // WITH_EDITOR

// ----------------------------------------------------------------------------------
// Heightfield geometry + physics actor — available at runtime
// ----------------------------------------------------------------------------------

void UShallowWaterRiverComponent::BuildHeightfieldGeometry(float ResolutionMultiplier)
{
	CachedHeightField = nullptr;

	if (BakedSim == nullptr || BakedSim->BakedSimulationData == nullptr
		|| !BakedSim->BakedSimulationData->HasValidData())
	{
		return;
	}

	const UShallowWaterSimulationDataBase* SimData = BakedSim->BakedSimulationData;
	const int32 SrcNX = SimData->NumCells.X;
	const int32 SrcNY = SimData->NumCells.Y;

	if (SrcNX < 2 || SrcNY < 2)
	{
		return;
	}

	const FVector& SimPos = SimData->Position;
	const FVector2D& SimSz = SimData->Size;
	const float RM = FMath::Clamp(ResolutionMultiplier, 0.0f, 1.0f);
	int32 NX, NY;
	if (RM >= 1.0f) 
	{ 
		NX = SrcNX; NY = SrcNY; 
	}
	else
	{
		const float EM = FMath::Max(RM, 16.0f / static_cast<float>(FMath::Max(SrcNX, SrcNY)));
		NX = FMath::Max(2, FMath::RoundToInt32(SrcNX * EM));
		NY = FMath::Max(2, FMath::RoundToInt32(SrcNY * EM));
	}

	const Chaos::FReal SpX = SimSz.X / NX;
	const Chaos::FReal SpY = SimSz.Y / NY;
	TArray<Chaos::FReal> Heights;
	Heights.SetNumUninitialized(NX * NY);
	TArray<float> Depths;
	Depths.SetNumUninitialized(NX * NY);

	for (int32 y = 0; y < NY; ++y)
	{
		for (int32 x = 0; x < NX; ++x)
		{
			const FVector2D SI((static_cast<double>(x) + 0.5) * SrcNX / NX - 0.5,
				(static_cast<double>(y) + 0.5) * SrcNY / NY - 0.5);
			FVector V; float H, D;
			SimData->SampleShallowWaterSimulationAtIndex(SI, V, H, D);
			Heights[x + y * NX] = H;
			Depths[x + y * NX] = D;
		}
	}

	TArray<uint8> MI;
	MI.SetNumUninitialized((NX - 1) * (NY - 1));
	for (int32 y = 0; y < NY - 1; ++y)
	{
		for (int32 x = 0; x < NX - 1; ++x)
		{
			const bool bHole = (Depths[x+y*NX] < 0.01f || Depths[(x+1)+y*NX] < 0.01f ||
				Depths[x+(y+1)*NX] < 0.01f || Depths[(x+1)+(y+1)*NX] < 0.01f);
			MI[x + y * (NX - 1)] = bHole ? TNumericLimits<uint8>::Max() : 0;
		}
	}

	CachedHeightField = Chaos::FHeightFieldPtr(new Chaos::FHeightField(
		MoveTemp(Heights), MoveTemp(MI), NY, NX, Chaos::FVec3(1)));
	CachedHeightField->SetScale(Chaos::FVec3(SpX, SpY, 1.0));
	CachedHeightFieldOrigin = FVector(SimPos.X - SimSz.X*0.5 + SpX*0.5,
		SimPos.Y - SimSz.Y*0.5 + SpY*0.5, 0.0);

	UE_LOGF(LogShallowWater, Log, "Built heightfield (%dx%d, from %dx%d, mult %.2f)", NX, NY, SrcNX, SrcNY, RM);
}

void UShallowWaterRiverComponent::CreateHeightfieldPhysicsActor()
{
	if (bHeightfieldPhysicsActive)
	{
		return;
	}

	if (!CachedHeightField.IsValid())
	{
		UE_LOGF(LogShallowWater, Warning,
			"CreateHeightfieldPhysicsActor: No cached heightfield geometry. Was BuildHeightfieldGeometry called?");
		return;
	}

	UWorld* World = GetWorld();
	if (World == nullptr || World->GetPhysicsScene() == nullptr)
	{
		UE_LOGF(LogShallowWater, Warning,
			"CreateHeightfieldPhysicsActor: No valid world or physics scene");
		return;
	}

	// Find the first valid water body's river component for hit resolution wiring.
	// Traces/overlaps must resolve to AWaterBody, which means
	// BodyInstance.OwnerComponent must be a component owned by AWaterBody.
	// AllWaterBodies is serialized (populated during editor Rebuild).
	UWaterBodyRiverComponent* HitResolutionComponent = nullptr;
	for (const TSoftObjectPtr<AWaterBody>& WaterBody : AllWaterBodies)
	{			
		if (!WaterBody.IsLoaded())
		{	
			continue;
		}
		else if (UWaterBodyRiverComponent* WaterBodyComponent = Cast<UWaterBodyRiverComponent>(WaterBody->GetWaterBodyComponent()))
		{
			HitResolutionComponent = WaterBodyComponent;
			break;
		}
	}

	if (HitResolutionComponent == nullptr)
	{
		UE_LOGF(LogShallowWater, Warning,
			"CreateHeightfieldPhysicsActor: No valid WaterBodyRiverComponent found for hit resolution");
		return;
	}

	// Spline mesh convexes are cleared at bake time (serialized with empty AggGeom).
	// No runtime stripping needed — they load with no collision.

	// Create Chaos physics actor with query + probe.
	FActorCreationParams Params;
	Params.InitialTM = FTransform(CachedHeightFieldOrigin);
	Params.InitialTM.SetScale3D(FVector(1)); // actual scale is on the heightfield geometry
	Params.bQueryOnly = false; // need sim broadphase for probe overlaps
	Params.bStatic = true;
	Params.Scene = World->GetPhysicsScene();

	FPhysicsActorHandle PhysHandle;
	FPhysicsInterface::CreateActor(Params, PhysHandle);
	Chaos::FRigidBodyHandle_External& Body_External = PhysHandle->GetGameThreadAPI();

	// Wrap the heightfield in a transformed implicit object
	Chaos::FImplicitObjectPtr ImplicitHeightField(CachedHeightField);
	Chaos::FImplicitObjectPtr TransformedHeightField =
		MakeImplicitObjectPtr<Chaos::TImplicitObjectTransformed<Chaos::FReal, 3>>(
			ImplicitHeightField, Chaos::FRigidTransform3(FTransform::Identity));

	TUniquePtr<Chaos::FPerShapeData> NewShape =
		Chaos::FShapeInstanceProxy::Make(0, TransformedHeightField);

	// Build filter data using the water body's collision profile.
	FPhysicsFilterBuilder Builder;
	AActor* WaterBodyOwner = HitResolutionComponent->GetOwner();
	Builder.SetOwnerID(GetOwner() ? GetOwner()->GetUniqueID() : 0);
	Builder.SetComponentID(GetUniqueID());
	Builder.SetCollisionChannelIndex(HitResolutionComponent->BodyInstance.GetObjectType());
	Builder.SetResponses(HitResolutionComponent->BodyInstance.GetResponseToChannels());
	Builder.SetFlags(Chaos::EFilterFlags::SimpleCollision, true);
	Builder.SetFlags(Chaos::EFilterFlags::ComplexCollision, true);
	Builder.SetFlags(Chaos::EFilterFlags::CCD, HitResolutionComponent->BodyInstance.bUseCCD);
	Builder.SetFlags(Chaos::EFilterFlags::StaticShape, true);

	NewShape->SetShapeFilterData(Builder.BuildShapeFilterData());
	NewShape->SetFilterInstanceData(Builder.BuildInstanceData());

	// Query + Probe: responds to traces/sweeps AND generates probe contacts
	// for overlap detection without applying collision forces.
	NewShape->SetQueryEnabled(true);
	NewShape->SetSimEnabled(true);
	NewShape->SetIsProbe(true);

	// Physical material
	UPhysicalMaterial* PhysMat = HitResolutionComponent->BodyInstance.GetSimplePhysicalMaterial();
	if (PhysMat == nullptr) 
	{
		PhysMat = GEngine->GetDefaultPhysMaterial();
	}
	
	if (PhysMat)
	{
		TArray<Chaos::FMaterialHandle> Materials;
		Materials.Add(PhysMat->GetPhysicsMaterial());
		NewShape->SetMaterials(Materials);
	}

	Body_External.SetGeometry(TransformedHeightField);

	Chaos::FRigidTransform3 WorldTransform(Body_External.X(), Body_External.R());
	NewShape->UpdateShapeBounds(WorldTransform);

	Chaos::FShapesArray ShapeArray;
	ShapeArray.Emplace(MoveTemp(NewShape));
	Body_External.MergeShapesArray(MoveTemp(ShapeArray));

	// Body setup — transient, never needs cooking
	if (HeightfieldBodySetup == nullptr)
	{
		HeightfieldBodySetup = NewObject<UBodySetup>(GetTransientPackage(), NAME_None, RF_Transient);
		HeightfieldBodySetup->CollisionTraceFlag = CTF_UseSimpleAsComplex;
		HeightfieldBodySetup->bNeverNeedsCookedCollisionData = true;
		HeightfieldBodySetup->bCreatedPhysicsMeshes = true;
	}

	// Wire HeightfieldBodyInstance (NOT the inherited BodyInstance) to the
	// heightfield physics actor. Using a separate FBodyInstance avoids conflicts
	// with the base class OnDestroyPhysicsState/OnCreatePhysicsState lifecycle
	// which would stomp on the inherited BodyInstance during re-registration.
	// OwnerComponent points to the water body for trace hit resolution
	// (FHitResult.GetActor() returns AWaterBody).
	HeightfieldBodyInstance.BodySetup = HeightfieldBodySetup;
	HeightfieldBodyInstance.PhysicsUserData = FPhysicsUserData(&HeightfieldBodyInstance);
	HeightfieldBodyInstance.OwnerComponent = HitResolutionComponent;
	HeightfieldBodyInstance.SetPhysicsActor(PhysHandle);
	Body_External.SetUserData(&HeightfieldBodyInstance.PhysicsUserData);

	// The heightfield lives in this FBodyInstance, not in the water body's own body, so the cached-overlap
	// fast path re-test (ConvertSweptOverlapsToCurrentOverlaps -> ComponentOverlapComponent) finds nothing
	// and discards the overlap, which kills NotifyActorBeginOverlap and everything downstream of it.
	// bMultiBodyOverlap makes that path bail to a real ComponentOverlapMulti instead. This relies on the
	// "Not handled yet" early-out in PrimitiveComponent.h; if that is ever implemented this stops working.
	HitResolutionComponent->bMultiBodyOverlap = true;

	// Add to physics scene
	FPhysScene* PhysScene = World->GetPhysicsScene();
	FPhysicsCommand::ExecuteWrite(PhysScene, [PhysHandle, PhysScene]()
	{
		TArray<FPhysicsActorHandle> Actors = { PhysHandle };
		constexpr bool bImmediateAccelStructureInsertion = true;
		PhysScene->AddActorsToScene_AssumesLocked(Actors, bImmediateAccelStructureInsertion);
	});

	// Map to the water body component so both traces and probe overlaps
	// resolve to AWaterBody consistently.
	PhysScene->AddToComponentMaps(HitResolutionComponent, PhysHandle);

	HeightfieldPhysicsActor = PhysHandle;
	bHeightfieldPhysicsActive = true;

	// Register with buoyancy subsystem so the heightfield is recognized as a
	// water surface during physics-thread mid-phase processing.
	if (UBuoyancySubsystem* BuoyancySub = World->GetSubsystem<UBuoyancySubsystem>())
	{
		BuoyancySub->RegisterExternalWaterCollision(&HeightfieldBodyInstance, HitResolutionComponent);
	}

	UE_LOGF(LogShallowWater, Log, "Heightfield collision active (resolves to: %ls)",
		WaterBodyOwner ? *WaterBodyOwner->GetActorNameOrLabel() : TEXT("(null)"));
}

void UShallowWaterRiverComponent::DestroyHeightfieldPhysicsActor()
{
	if (!bHeightfieldPhysicsActive)
	{
		return;
	}

	// Paired with the set in CreateHeightfieldPhysicsActor - the water body outlives the heightfield.
	if (UPrimitiveComponent* HitResolutionComponent = HeightfieldBodyInstance.OwnerComponent.Get())
	{
		HitResolutionComponent->bMultiBodyOverlap = false;
	}

	if (UWorld* World = GetWorld())
	{
		// unregister from buoyancy
		if (UBuoyancySubsystem* BuoyancySub = World->GetSubsystem<UBuoyancySubsystem>())
		{
			BuoyancySub->UnregisterExternalWaterCollision(&HeightfieldBodyInstance);
		}

		// Remove from component maps
		if (HeightfieldPhysicsActor != nullptr)
		{
			if (FPhysScene* PhysScene = World->GetPhysicsScene())
			{
				PhysScene->RemoveFromComponentMaps(HeightfieldPhysicsActor);
			}
		}
	}

	// Terminate the physics body
	if (HeightfieldBodyInstance.IsValidBodyInstance())
	{
		HeightfieldBodyInstance.TermBody(/*bNeverDeferRelease=*/true);
	}
	else if (HeightfieldPhysicsActor != nullptr)
	{
		// TermBody was skipped but the physics actor handle is still valid
		// release to avoid a leak
		UE_LOGF(LogShallowWater, Warning,
			"DestroyHeightfieldPhysicsActor: BodyInstance invalid but physics actor still exists. Releasing directly.");
		FPhysicsInterface::ReleaseActor(HeightfieldPhysicsActor, GetWorld() ? GetWorld()->GetPhysicsScene() : nullptr);
	}

	// Always reset state — never leave in a half-destroyed condition
	HeightfieldPhysicsActor = nullptr;
	bHeightfieldPhysicsActive = false;

	UE_LOGF(LogShallowWater, Log, "Heightfield collision destroyed");
}

#if WITH_EDITOR

bool UShallowWaterRiverComponent::ReadFoamRenderTargetR16F(int32 SizeX, int32 SizeY, TArray<FFloat16>& OutFoamValues) const
{
	OutFoamValues.Reset();

	if (SizeX <= 0 || SizeY <= 0)
	{
		return false;
	}

	// Sized (and zero-filled) up front so callers always get a grid-sized array to index, even if the RT read
	// below fails - foam simply reads as 0 in that case.
	OutFoamValues.SetNumZeroed(SizeX * SizeY);

	FTextureRenderTargetResource* FoamResource = BakedFoamRT ? BakedFoamRT->GameThread_GetRenderTargetResource() : nullptr;
	if (FoamResource == nullptr)
	{
		return false;
	}

	// ReadFloat16Pixels hard-requires PF_FloatRGBA (see D3D12RenderTarget.cpp), so the single-channel R16F foam RT
	// is read raw. The readback staging buffer pads each row to an alignment boundary, hence the per-row copy.
	ENQUEUE_RENDER_COMMAND(ReadShallowWaterFoamR16F)(
		[FoamResource, &OutFoamValues, SizeX, SizeY](FRHICommandListImmediate& RHICmdList)
		{
			FRHITexture* FoamTexture = FoamResource->GetRenderTargetTexture();
			if (FoamTexture == nullptr)
			{
				return;
			}

			RHICmdList.Transition(FRHITransitionInfo(FoamTexture, ERHIAccess::SRVMask, ERHIAccess::CopySrc));

			FRHIGPUTextureReadback Readback(TEXT("ShallowWaterFoamReadback"));
			Readback.EnqueueCopy(RHICmdList, FoamTexture, FIntVector::ZeroValue, 0, FIntVector(SizeX, SizeY, 1));
			RHICmdList.SubmitAndBlockUntilGPUIdle();

			int32 SrcRowPitchInPixels = 0;
			if (const FFloat16* Src = static_cast<const FFloat16*>(Readback.Lock(SrcRowPitchInPixels, nullptr)))
			{
				FFloat16* Dst = OutFoamValues.GetData();
				for (int32 Y = 0; Y < SizeY; ++Y, Dst += SizeX, Src += SrcRowPitchInPixels)
				{
					FMemory::Memcpy(Dst, Src, SizeX * sizeof(FFloat16));
				}
				Readback.Unlock();
			}

			RHICmdList.Transition(FRHITransitionInfo(FoamTexture, ERHIAccess::CopySrc, ERHIAccess::SRVMask));
		});
	FlushRenderingCommands();

	return true;
}

/** Value at Percentile (0-1) of Values, which is sorted in place. Returns 0 for an empty set. */
static float ComputeSortedPercentile(TArray<float>& Values, float Percentile)
{
	if (Values.IsEmpty())
	{
		return 0.f;
	}

	Values.Sort();

	const int32 LastIndex = Values.Num() - 1;
	return Values[FMath::Clamp(FMath::RoundToInt(Percentile * LastIndex), 0, LastIndex)];
}

/** Peak-preserving falloff extrapolation, in place, of a row-major SizeX x SizeY single-channel image (values >= 0):
 *  Out(p) = max over q of In(q) * exp(-|p - q|^2 / (2 * Sigma^2)). Every texel keeps at least its own value, and foam
 *  spreads outward with a Gaussian shoulder, falling to ~1% at 3 Sigma. Max distributes over non-negative products and
 *  the Gaussian factors per axis, so this runs as two 1D passes and stays isotropic. RadiusTexels is the per-axis 3 Sigma
 *  distance; an axis under one texel is left untouched. */
static void ExtrapolateFoamChannel(TArray<float>& Values, int32 SizeX, int32 SizeY, const FVector2f& RadiusTexels)
{
	if (!ensure(Values.Num() == SizeX * SizeY))
	{
		return;
	}

	auto BuildKernel = [](float RadiusInTexels, TArray<float>& OutKernel) -> int32
	{
		const float Sigma = RadiusInTexels / 3.f;
		const int32 Radius = FMath::CeilToInt32(RadiusInTexels);
		OutKernel.SetNumUninitialized(2 * Radius + 1);
		for (int32 Offset = -Radius; Offset <= Radius; ++Offset)
		{
			OutKernel[Offset + Radius] = FMath::Exp(-0.5f * FMath::Square(Offset / Sigma));
		}
		return Radius;
	};

	TArray<float> Scratch;
	Scratch.SetNumUninitialized(Values.Num());
	TArray<float> Kernel;

	if (RadiusTexels.X >= 1.f)
	{
		const int32 Radius = BuildKernel(RadiusTexels.X, Kernel);
		ParallelFor(SizeY, [&Values, &Scratch, &Kernel, Radius, SizeX](int32 Y)
		{
			const float* InRow = Values.GetData() + Y * SizeX;
			float* OutRow = Scratch.GetData() + Y * SizeX;
			for (int32 X = 0; X < SizeX; ++X)
			{
				float Peak = 0.f;
				const int32 FirstOffset = FMath::Max(-Radius, -X);
				const int32 LastOffset = FMath::Min(Radius, SizeX - 1 - X);
				for (int32 Offset = FirstOffset; Offset <= LastOffset; ++Offset)
				{
					Peak = FMath::Max(Peak, Kernel[Offset + Radius] * InRow[X + Offset]);
				}
				OutRow[X] = Peak;
			}
		});
		Swap(Values, Scratch);
	}

	if (RadiusTexels.Y >= 1.f)
	{
		const int32 Radius = BuildKernel(RadiusTexels.Y, Kernel);
		// Offset-outer so the inner loop walks whole rows contiguously rather than striding down a column.
		ParallelFor(SizeY, [&Values, &Scratch, &Kernel, Radius, SizeX, SizeY](int32 Y)
		{
			float* OutRow = Scratch.GetData() + Y * SizeX;
			FMemory::Memzero(OutRow, SizeX * sizeof(float));
			const int32 FirstOffset = FMath::Max(-Radius, -Y);
			const int32 LastOffset = FMath::Min(Radius, SizeY - 1 - Y);
			for (int32 Offset = FirstOffset; Offset <= LastOffset; ++Offset)
			{
				const float Weight = Kernel[Offset + Radius];
				const float* InRow = Values.GetData() + (Y + Offset) * SizeX;
				for (int32 X = 0; X < SizeX; ++X)
				{
					OutRow[X] = FMath::Max(OutRow[X], Weight * InRow[X]);
				}
			}
		});
		Swap(Values, Scratch);
	}
}

/** Applies a FalloffDistance (cm) foam extrapolation in place to a grid of TexelSize (cm) cells. Returns false, leaving
 *  InOutFoam untouched, when there is no falloff to apply. */
static bool ApplyFoamFalloff(TArray<float>& InOutFoam, int32 SizeX, int32 SizeY, float FalloffDistance, float TexelSize)
{
	if (FalloffDistance <= 0.f || TexelSize <= UE_SMALL_NUMBER)
	{
		return false;
	}

	for (float& Value : InOutFoam)
	{
		Value = FMath::Max(Value, 0.f);
	}
	ExtrapolateFoamChannel(InOutFoam, SizeX, SizeY, FVector2f(FalloffDistance / TexelSize));
	return true;
}

void UShallowWaterRiverComponent::BuildBakedSurfaceTextures(const TArray<FFloat16Color>& SimGrid, const TArray<FFloat16>& FoamValues, int32 SizeX, int32 SizeY)
{
	const int32 NumTexels = SizeX * SizeY;
	if (NumTexels <= 0 || SimGrid.Num() != NumTexels)
	{
		return;
	}

	const EObjectFlags TextureObjectFlags = RF_Public;

	// Percentile rather than peak: one deep hole or fast rapid would otherwise set the 8-bit quantization step for
	// the whole river. Dry texels excluded - on a rectangle around a winding river they are usually the majority.
	TArray<float> WetDepths;
	TArray<float> WetSpeeds;
	WetDepths.Reserve(NumTexels);
	WetSpeeds.Reserve(NumTexels);

	for (const FFloat16Color& Texel : SimGrid)
	{
		const float Depth = Texel.G.GetFloat();
		if (Depth <= UE_KINDA_SMALL_NUMBER)
		{
			continue;
		}

		WetDepths.Add(Depth);

		// Max component, not magnitude: the channels are normalized independently, so the component must fit.
		WetSpeeds.Add(FMath::Max(FMath::Abs(Texel.B.GetFloat()), FMath::Abs(Texel.A.GetFloat())));
	}

	// The ceilings backstop a river whose fast/deep water is a big enough share of the surface to survive the
	// percentile. Epsilon-guarded against a degenerate sim; the material and NS decode with these same scalars.
	const float DepthRange = ComputeSortedPercentile(WetDepths, DepthEncodePercentile);
	const float SpeedRange = ComputeSortedPercentile(WetSpeeds, VelocityEncodePercentile);

	BakedDepthMax = FMath::Clamp(DepthRange, UE_KINDA_SMALL_NUMBER, FMath::Max(MaxEncodedDepth, UE_KINDA_SMALL_NUMBER));
	BakedVelocityMaxSpeed = FMath::Clamp(SpeedRange, UE_KINDA_SMALL_NUMBER, FMath::Max(MaxEncodedSpeed, UE_KINDA_SMALL_NUMBER));

	// First thing to check when baked depth or flow bands: a range far above the water on screen wants lowering.
	UE_LOGF(LogShallowWater, Log,
		"Baked encode ranges over %d wet of %d texels: depth %.1f cm (p%.0f %.1f, ceiling %.1f), speed %.1f cm/s (p%.0f %.1f, ceiling %.1f)",
		WetDepths.Num(), NumTexels,
		BakedDepthMax, DepthEncodePercentile * 100.f, DepthRange, MaxEncodedDepth,
		BakedVelocityMaxSpeed, VelocityEncodePercentile * 100.f, SpeedRange, MaxEncodedSpeed);

	// ConstructTexture2D cannot swizzle/merge channels, so the split (R16F height) and repack (RGBA8 depth/vel/foam)
	// textures are built from the CPU grid via Source.Init, then converted by the editor texture build.
	auto FinalizeBakedTexture = [this](UTexture2D* Texture, TextureCompressionSettings Compression, bool bVirtualTexture)
	{
		Texture->SRGB = false;
		// Opt out of Oodle RDO (on for Final encodes at lambda 20): it can collapse a 4x4 block of the low-amplitude
		// depth channel to one value, and depth drives a hard opacity mask, so that reads as a hole in the water.
		// Inert while both textures are uncompressed; kept so a return to block compression can't reintroduce it.
		Texture->GetPartial<FTextureBuildData>().LossyCompressionAmount = TLCA_None;
		Texture->CompressionSettings = Compression;
		Texture->UpdateResource();
		if (bVirtualTexture)
		{
			InitializeVirtualTexture(Texture);
		}
	};

	// Height: R16F, full precision (this is the surface-displacement channel that most needs it).
	TArray<FFloat16> HeightSource;
	HeightSource.SetNumUninitialized(NumTexels);
	for (int32 Index = 0; Index < NumTexels; ++Index)
	{
		HeightSource[Index] = SimGrid[Index].R;
	}

	// NAME_None (not a fixed name): migration runs during async PostLoad while the legacy same-named subobjects
	// are still loading, and a fixed name would make NewObject try to replace a not-fully-loaded object (assert).
	BakedWaterHeightTexture = NewObject<UTexture2D>(this, NAME_None, TextureObjectFlags);
	BakedWaterHeightTexture->GetPartial<FTextureBuildData>().Source.Init(SizeX, SizeY, 1, 1, TSF_R16F, reinterpret_cast<const uint8*>(HeightSource.GetData()));
	FinalizeBakedTexture(BakedWaterHeightTexture, TC_HalfFloat, bUseVirtualTextures);

	// Packed: uncompressed RGBA8 (R=depth normalized, G/B=velXY biased into [0,1], A=foam). Not block compressed -
	// BC7 shares one index palette per block across RGB, and the uncorrelated depth/velocity channels terraced each
	// other. Float source so the build quantizes once. Foam optional (zero-filled when no matching grid).
	const float InvDepthMax = 1.f / BakedDepthMax;
	const float VelocityEncodeScale = 0.5f / BakedVelocityMaxSpeed;
	const bool bHasFoam = FoamValues.Num() == NumTexels;
	TArray<FFloat16Color> PackedSource;
	PackedSource.SetNumUninitialized(NumTexels);
	for (int32 Index = 0; Index < NumTexels; ++Index)
	{
		const FFloat16Color& Sim = SimGrid[Index];
		FFloat16Color& Out = PackedSource[Index];
		// Saturated here, not left to the texture build's clamp, so out-of-range water is a deliberate decision.
		// Velocity needs it as much as depth now: with a percentile range the fastest texels overflow by design.
		Out.R = FMath::Clamp(Sim.G.GetFloat() * InvDepthMax, 0.f, 1.f);                    // depth -> [0,1]
		Out.G = FMath::Clamp(Sim.B.GetFloat() * VelocityEncodeScale + 0.5f, 0.f, 1.f);     // velX -> [0,1]
		Out.B = FMath::Clamp(Sim.A.GetFloat() * VelocityEncodeScale + 0.5f, 0.f, 1.f);     // velY -> [0,1]
		Out.A = bHasFoam ? FoamValues[Index].GetFloat() : 0.f;                             // foam passthrough
	}

	BakedWaterSurfaceTexture = NewObject<UTexture2D>(this, NAME_None, TextureObjectFlags);
	BakedWaterSurfaceTexture->GetPartial<FTextureBuildData>().Source.Init(SizeX, SizeY, 1, 1, TSF_RGBA16F, reinterpret_cast<const uint8*>(PackedSource.GetData()));
	FinalizeBakedTexture(BakedWaterSurfaceTexture, TC_VectorDisplacementmap, bUseVirtualTextures);
}

void UShallowWaterRiverComponent::ApplyBakedNormalTextureSettings(UTexture2D* Texture)
{
	// One gated edit for compression + VT settings; a second cycle re-registers mid-postcompilation (see BuildPaintTexturesFromRTs).
	FTextureCompilingManager::Get().FinishCompilation({ Texture });
	Texture->Modify();
	Texture->PreEditChange(nullptr);

	Texture->SRGB = false;
	Texture->CompressionSettings = TC_Normalmap;

	if (bUseVirtualTextures)
	{
		Texture->GetPartial<FTextureBuildData>().MipGenSettings = TextureMipGenSettings::TMGS_SimpleAverage;
		Texture->GetPartial<FTextureBuildData>().PowerOfTwoMode = ETexturePowerOfTwoSetting::StretchToPowerOfTwo;
		Texture->VirtualTextureStreaming = true;
	}

	Texture->PostEditChange();
	Texture->WaitForStreaming(UStreamableRenderAsset::ETickStreamingFlags::SendCompletionEvents);
	Texture->BlockOnAnyAsyncBuild();
	FTextureCompilingManager::Get().FinishCompilation({ Texture });
}

void UShallowWaterRiverComponent::MigrateBakedNormalTextureEncoding()
{
	// TC_Normalmap is the marker for the current encoding: legacy bakes left CompressionSettings at TC_Default,
	// which on the float source resolved to uncompressed RGBA16F and so stored signed XYZ verbatim.
	if (BakedWaterSurfaceNormalTexture == nullptr || BakedWaterSurfaceNormalTexture->CompressionSettings == TC_Normalmap)
	{
		return;
	}

	// Drain the build the load already queued for the legacy encoding before touching Source, rather than relying on
	// the gate inside ApplyBakedNormalTextureSettings below: FTextureSource::Init re-hashes the source GUID, so
	// replacing the source mid-build leaves the in-flight compile's PostCompilation recomputing a DDC key that no
	// longer matches its own, which re-registers the texture from inside PostCompilation and fails any test treating
	// a log error as a failure. Racy - it only reproduces when the build is still queued when this runs.
	FTextureCompilingManager::Get().FinishCompilation({ BakedWaterSurfaceNormalTexture });

	FImage SourceImage;
	if (!BakedWaterSurfaceNormalTexture->GetPartial<FTextureBuildData>().Source.IsValid() || !BakedWaterSurfaceNormalTexture->GetPartial<FTextureBuildData>().Source.GetMipImage(SourceImage, 0))
	{
		UE_LOGF(LogShallowWater, Warning, "%ls has a legacy baked water surface normal texture with no readable Source to transcode - please re-bake.", *GetName());
		return;
	}

	FImage LinearImage;
	SourceImage.CopyTo(LinearImage, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
	const TArrayView64<FLinearColor> Pixels = LinearImage.AsRGBA32F();

	// Only XY survive: BC5 drops the third channel and UnpackNormalMap rebuilds Z as sqrt(1 - x^2 - y^2), which is
	// the same value for the upward-facing normals a water surface produces. Saturated because the legacy source is
	// unbounded float, and anything outside [-1,1] would otherwise wrap into a valid-looking encoded value.
	TArray<FFloat16Color> Encoded;
	Encoded.SetNumUninitialized(Pixels.Num());
	for (int64 Index = 0; Index < Pixels.Num(); ++Index)
	{
		const FLinearColor& Normal = Pixels[Index];
		FFloat16Color& Out = Encoded[Index];
		Out.R = FMath::Clamp(Normal.R * 0.5f + 0.5f, 0.f, 1.f);
		Out.G = FMath::Clamp(Normal.G * 0.5f + 0.5f, 0.f, 1.f);
		Out.B = 0.f;
		Out.A = 1.f;
	}

	// Paired with the settings edit below, which re-opens the gate and closes both with a single PostEditChange:
	// Source.Init queues no build of its own, so the transcoded source and TC_Normalmap land in one rebuild.
	BakedWaterSurfaceNormalTexture->Modify();
	BakedWaterSurfaceNormalTexture->PreEditChange(nullptr);
	BakedWaterSurfaceNormalTexture->GetPartial<FTextureBuildData>().Source.Init(LinearImage.SizeX, LinearImage.SizeY, 1, 1, TSF_RGBA16F, reinterpret_cast<const uint8*>(Encoded.GetData()));
	ApplyBakedNormalTextureSettings(BakedWaterSurfaceNormalTexture);

	UE_LOGF(LogShallowWater, Log, "%ls: transcoded a legacy signed-XYZ baked water surface normal texture to encoded XY (BC5).", *GetName());
}

void UShallowWaterRiverComponent::MigrateBakedTexturesToSplitLayout()
{
	// Only migrate a real legacy-format bake: the old single RGBA16F surface texture is present but the new
	// R16F height texture is not. New/never-baked components (no surface texture) and already-migrated ones
	// (height texture present) are left alone.
	if (BakedWaterSurfaceTexture == nullptr || BakedWaterHeightTexture != nullptr)
	{
		return;
	}

	// Height/depth/velocity come from the serialized sparse sim data (true values, no VT/GPU work needed).
	UShallowWaterSimulationDataBase* Data = BakedSim ? BakedSim->BakedSimulationData : nullptr;
	if (Data == nullptr || !Data->HasValidData())
	{
		UE_LOGF(LogShallowWater, Warning, "%ls has a legacy baked shallow water simulation with no valid sim data to migrate from - please re-bake.", *GetName());
		return;
	}

	const FIntVector2 NumCells = Data->NumCells;
	const int32 SizeX = NumCells.X;
	const int32 SizeY = NumCells.Y;
	const int32 NumTexels = SizeX * SizeY;

	TArray<FFloat16Color> SimGrid;
	SimGrid.SetNumUninitialized(NumTexels);
	for (int32 Y = 0; Y < SizeY; ++Y)
	{
		for (int32 X = 0; X < SizeX; ++X)
		{
			// Sparse grid layout matches the texture: X=height, Y=depth, Z=velX, W=velY.
			const FVector4 Cell = Data->QueryLowLevelGridAtIndex(FIntVector2(X, Y));
			SimGrid[X + Y * SizeX] = FFloat16Color(FLinearColor(Cell.X, Cell.Y, Cell.Z, Cell.W));
		}
	}

	// Foam isn't stored in the sparse data - recover it from the legacy foam texture's editor Source (the
	// authored, uncompressed pixels) when present and dimensionally matching; otherwise foam migrates as 0.
	TArray<FFloat16> FoamValues;
	if (BakedFoamTexture != nullptr && BakedFoamTexture->GetPartial<FTextureBuildData>().Source.IsValid())
	{
		FImage FoamImage;
		if (BakedFoamTexture->GetPartial<FTextureBuildData>().Source.GetMipImage(FoamImage, 0) && FoamImage.SizeX == SizeX && FoamImage.SizeY == SizeY)
		{
			FImage LinearFoam;
			FoamImage.CopyTo(LinearFoam, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
			TArrayView64<FLinearColor> FoamPixels = LinearFoam.AsRGBA32F();
			FoamValues.SetNumUninitialized(NumTexels);
			for (int32 Index = 0; Index < NumTexels; ++Index)
			{
				FoamValues[Index] = FoamPixels[Index].R;
			}
		}
	}

	BuildBakedSurfaceTextures(SimGrid, FoamValues, SizeX, SizeY);

	// Point the sim data at the new textures + decode scalars, and drop the now-folded foam texture.
	Data->BakedTexture = BakedWaterSurfaceTexture;
	Data->BakedHeightTexture = BakedWaterHeightTexture;
	Data->BakedDepthMax = BakedDepthMax;
	Data->BakedVelocityMaxSpeed = BakedVelocityMaxSpeed;
	BakedFoamTexture = nullptr;

	// Re-bind the sim system's baked texture inputs to the migrated textures. The legacy single surface
	// texture is still held by an override in RiverSimSystem's OverrideParameters store (serialized from the
	// old package), which keeps it - and its FloatRGBA VT producer - resident even after the component's own
	// pointers move to the split textures. SetVariableTexture writes straight to the override store, so
	// overwriting these entries drops that last reference and lets the old texture GC. The regular bind at
	// Rebuild() is gated on the height texture being present, so it never fired for a legacy asset at load.
	if (RiverSimSystem != nullptr)
	{
		RiverSimSystem->SetVariableTexture(FName("BakedHeightTexture"), BakedWaterHeightTexture);
		RiverSimSystem->SetVariableTexture(FName("BakedSimTexture"), BakedWaterSurfaceTexture);
		RiverSimSystem->SetVariableFloat(FName("BakedWaterDepthMax"), BakedDepthMax);
		RiverSimSystem->SetVariableFloat(FName("BakedWaterVelocityMaxSpeed"), BakedVelocityMaxSpeed);
	}

	// Re-bind the water-body materials to the new textures. Without this, the MIDs still hold the legacy
	// surface texture bound at load-time UpdateRenderState, which keeps it resident (and a FloatRGBA VT
	// producer) even though the component now points at the split textures. Rebinding drops that last
	// reference so the old texture can be GC'd.
	UpdateRenderState();

	// Persist the migration on the next save (in-editor only; cooked builds must ship pre-migrated assets).
	MarkPackageDirty();
	UE_LOGF(LogShallowWater, Log, "%ls migrated baked shallow water textures to the split R16F height + RGBA8 packed layout - resave to persist.", *GetName());
}

void UShallowWaterRiverComponent::Bake()
{
	EObjectFlags TextureObjectFlags = EObjectFlags::RF_Public;

	if (!RiverSimSystem || !BakedWaterSurfaceRT || !BakedFoamRT || !BakedWaterSurfaceNormalRT)
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Bake() - No simulation to bake");
		return;
	}

	if (!IsLiveSimRenderState())
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Bake() - Must be in live sim mode to bake");
		return;
	}

	if (SourceRiverWaterBodies.Num() != 0)
	{
		for (TSoftObjectPtr<AWaterBody > CurrWaterBody : SourceRiverWaterBodies)
		{
			if (CurrWaterBody == nullptr)
			{			
				UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Bake() - Cannot bake with a null water body.  Please make sure all water bodies are loaded and that all entries on the actor are valid");
				return;
			}
		}
	}

	// Validation has passed and baking is about to begin. Drive a modal progress
	// dialog through the bake phases below. Bake() runs synchronously on the game
	// thread, so EnterProgressFrame is what pumps Slate to repaint the bar.
	constexpr float TotalBakeTaskSteps = 7.0f;
	FScopedSlowTask BakeTask(TotalBakeTaskSteps, NSLOCTEXT("ShallowWaterRiver", "BakeRiverTask", "Baking shallow water river..."));
	BakeTask.MakeDialog(); // No cancel button: bake mutates textures/collision/water bodies as an atomic unit.

	BakeTask.EnterProgressFrame(1.0f, NSLOCTEXT("ShallowWaterRiver", "BakePhaseTextures", "Preparing simulation textures..."));

	// Persist the painted input canvases (if any) alongside the sim bake so the material's
	// normal blend mask is kept in sync. No-ops when nothing has been painted this session.
	BakeInputPaintTextures();

	// Without a canvas this session the painted mask would keep whatever falloff it was last baked with. A seed exists
	// whenever the current mask could carry a stale falloff, so rebuilding from it covers both applying and removing.
	if (MaterialPaintRT == nullptr && MaterialPaintTexture != nullptr && (FoamFalloffDistance > 0.f || MaterialPaintSeedTexture != nullptr))
	{
		RebuildMaterialPaintFromSeed();
	}

	SimRes = FVector2D(BakedWaterSurfaceRT->SizeX, BakedWaterSurfaceRT->SizeY);
	RiverSimSystem->SetVariableVec2(FName("SimRes"), SimRes);

	if (WorldGridSize.X > WorldGridSize.Y)
	{
		SimDx = WorldGridSize.X / ResolutionMaxAxis;
	}
	else
	{
		SimDx = WorldGridSize.Y / ResolutionMaxAxis;
	}		

	BakeTask.EnterProgressFrame(1.0f, NSLOCTEXT("ShallowWaterRiver", "BakePhaseReadback", "Reading back simulation data..."));

	// Read the sim grid back at full precision: RGBA16F (R=height, G=depth, B=velX, A=velY), true signed values.
	// This single readback feeds the CPU sparse sim (below, unchanged) and the CPU-side encode of the baked
	// textures - so the sparse sim keeps full precision regardless of the lossy 8-bit packing used for rendering.
	TArray<FFloat16Color> TmpShallowWaterSimArrayValues;
	BakedWaterSurfaceRT->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(TmpShallowWaterSimArrayValues);

	const int32 SizeX = BakedWaterSurfaceRT->SizeX;
	const int32 SizeY = BakedWaterSurfaceRT->SizeY;
	const int32 NumTexels = SizeX * SizeY;

	// Foam lives in a single-channel R16F RT; read it back so it can be folded into the packed texture's alpha
	// (see ReadFoamRenderTargetR16F for why ReadFloat16Pixels can't be used here).
	TArray<FFloat16> FoamValues;
	ReadFoamRenderTargetR16F(SizeX, SizeY, FoamValues);

	// Extrapolated here rather than in BuildBakedSurfaceTextures so the legacy-layout migration doesn't apply a
	// falloff to foam that was baked before this setting existed. The raw foam is kept so the falloff can be
	// re-applied later without re-simulating.
	BakedFoamFalloffDistance = 0.f;
	if (FoamValues.Num() == NumTexels)
	{
		StoreBakedFoamSource(FoamValues, SizeX, SizeY);

		TArray<float> Foam;
		Foam.SetNumUninitialized(NumTexels);
		for (int32 Index = 0; Index < NumTexels; ++Index)
		{
			Foam[Index] = FoamValues[Index].GetFloat();
		}

		if (ApplyFoamFalloff(Foam, SizeX, SizeY, FoamFalloffDistance, SimDx))
		{
			for (int32 Index = 0; Index < NumTexels; ++Index)
			{
				FoamValues[Index] = Foam[Index];
			}
			BakedFoamFalloffDistance = FoamFalloffDistance;
		}
	}
	else
	{
		BakedFoamSourceTexture = nullptr;
	}

	BakeTask.EnterProgressFrame(1.0f, NSLOCTEXT("ShallowWaterRiver", "BakePhaseFoamNormal", "Constructing baked textures..."));

	// Encode the readback into the R16F height + RGBA8 packed textures (shared with the legacy-layout migration).
	BuildBakedSurfaceTextures(TmpShallowWaterSimArrayValues, FoamValues, SizeX, SizeY);

	// Those are brand new texture objects, so anything already holding the previous ones is now stale - baking
	// from WaterComponentWithLiveSim leaves the water body's WaterInfoMID bound to the replaced textures. Clear
	// the render state latch so the tick re-runs UpdateRenderState() and re-binds, matching what Rebuild() does
	// when it recreates the simulation's render targets.
	bRenderStateTickInitialize = false;

	// Feed the freshly baked textures back to the sim as cached inputs (the NS reads/decodes these when
	// ReadCachedSim is set). Height and the packed depth/velocity/foam texture; the material/NS decode using
	// BakedDepthMax / BakedVelocityMaxSpeed.
	RiverSimSystem->SetVariableTexture(FName("BakedHeightTexture"), BakedWaterHeightTexture);
	RiverSimSystem->SetVariableTexture(FName("BakedSimTexture"), BakedWaterSurfaceTexture);

	// Bake the normal to a texture only when requested; otherwise normals are computed at render time and no
	// normal texture is written out. Routes through the VT or non-VT path per bUseVirtualTextures.
	if (bUseNormalMapVirtualTexture)
	{
		// CTF_Compress only sets DeferCompression; CTF_SkipPostEdit would strand ConstructTexture's own edits mid-build.
		const uint32 NormalTextureFlags = CTF_Compress | CTF_AllowMips;

		BakedWaterSurfaceNormalTexture = BakedWaterSurfaceNormalRT->ConstructTexture2D(this, TEXT("BakedWaterSurfaceNormalTexture"), TextureObjectFlags, NormalTextureFlags);

		if (ensure(BakedWaterSurfaceNormalTexture != nullptr))
		{
			ApplyBakedNormalTextureSettings(BakedWaterSurfaceNormalTexture);
		}

		RiverSimSystem->SetVariableTexture(FName("BakedWaterSurfaceNormalTexture"), BakedWaterSurfaceNormalTexture);
	}
	else
	{
		BakedWaterSurfaceNormalTexture = nullptr;
	}

	BakeTask.EnterProgressFrame(1.0f, NSLOCTEXT("ShallowWaterRiver", "BakePhaseSimData", "Building simulation data..."));

	// clear references to old baked sim on water body actors
	if (BakedSim != nullptr)
	{ 
		for (TSoftObjectPtr<AWaterBody > CurrWaterBody : BakedSim->WaterBodies)
		{
			if (CurrWaterBody != nullptr)
			{
				TObjectPtr<UWaterBodyComponent> CurrWaterBodyComponent = CurrWaterBody->GetWaterBodyComponent();

				if (CurrWaterBodyComponent != nullptr)
				{
					CurrWaterBodyComponent->SetBakedShallowWaterSimulation(nullptr);
					CurrWaterBodyComponent->PostEditChange();
				}
			}
		}
	}

	BakedSim = NewObject<UBakedShallowWaterSimulationComponent>(this, NAME_None, RF_Public);
	
	TObjectPtr<UShallowWaterSimulationDataSparse> BakedSimulationData = NewObject<UShallowWaterSimulationDataSparse>(BakedSim, NAME_None, RF_Public);	
	BakedSim->BakedSimulationData = BakedSimulationData;

	BakedSimulationData->Build(TmpShallowWaterSimArrayValues, FIntVector2(BakedWaterSurfaceRT->SizeX, BakedWaterSurfaceRT->SizeY));
	
	if (BakedSimulationData->GetTotalNumCells() > 0)
	{
		UE_LOGF(LogShallowWater, Log, "Baked Shallow Water Simulation: Sparseness: %f", ((float) BakedSimulationData->GetNumAllocatedCells()) / BakedSimulationData->GetTotalNumCells());
	}
	UE_LOGF(LogShallowWater, Log, "Baked Shallow Water Simulation: CPU Memory Usage: %d", BakedSimulationData->GetMemoryInBytes());

	BakedSimulationData->Position = SystemPos;
	BakedSimulationData->Size = WorldGridSize;
	BakedSimulationData->BakedTexture = BakedWaterSurfaceTexture;
	BakedSimulationData->BakedHeightTexture = BakedWaterHeightTexture;
	BakedSimulationData->BakedDepthMax = BakedDepthMax;
	BakedSimulationData->BakedVelocityMaxSpeed = BakedVelocityMaxSpeed;

	BakedSim->WaterBodies = AllWaterBodies;

	BakeTask.EnterProgressFrame(1.0f, NSLOCTEXT("ShallowWaterRiver", "BakePhaseCollision", "Building collision..."));

	if (!bUseHeightfieldCollision)
	{
		// Expand convex collision to match the baked water surface height.
		ExpandConvexCollisionToWaterSurface();
	}
	// Build collision BEFORE PostEditChange on water bodies — BuildCollision sets the baked sim's heightfield
	// flag, and PostEditChange triggers UpdateSplineMesh which reads that flag to decide whether to skip
	// convex physics.
	BuildCollision();

	BakeTask.EnterProgressFrame(1.0f, NSLOCTEXT("ShallowWaterRiver", "BakePhaseAssign", "Assigning to water bodies..."));

	// Set the sim texture on each water body
	for (TSoftObjectPtr<AWaterBody> CurrWaterBody : AllWaterBodies)
	{
		if (TObjectPtr<UWaterBodyComponent> CurrWaterBodyComponent = CurrWaterBody->GetWaterBodyComponent())
		{
			CurrWaterBodyComponent->SetBakedShallowWaterSimulation(BakedSim);
			CurrWaterBodyComponent->PostEditChange();
		}
	}

	BakeTask.EnterProgressFrame(1.0f, NSLOCTEXT("ShallowWaterRiver", "BakePhaseRenderState", "Switching to baked rendering..."));

	// Staying in a live state would keep the sim running and restart it on the next rebuild, hiding what was just
	// baked. Rebuild() binds the new baked textures into the Niagara system and UpdateRenderState() rebinds the water
	// body materials. Deliberately not the PostEditChangeProperty path: its ReregisterComponent() runs OnUnregister(),
	// which destroys the heightfield collision BuildCollision() just created, and nothing would recreate it.
	// Modify() dirties the package so the new state saves; the bake itself is not undoable.
	Modify();
	RenderState = EShallowWaterRenderState::WaterComponentWithBakedSim;
	bRenderStateTickInitialize = false;
	Rebuild();
	UpdateRenderState();

	// The tick does not retry Rebuild() in a baked state, so a bail-out here would leave Niagara's secondary effects
	// reading the previous bake with nothing to say so.
	if (!bIsInitialized)
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::Bake() - Rebuild() did not complete after baking; the new baked textures are not bound to the Niagara system. Press Reset or re-select the Render State.");
	}
}

void UShallowWaterRiverComponent::ResetConvergenceMonitor()
{
	if (ConvergenceMonitor.IsValid())
	{
		ConvergenceMonitor->Reset();
	}

	ConvergenceVelocityResidual = 0.f;
	ConvergenceDepthResidual = 0.f;
	ConvergenceChange = 0.f;
	ConvergenceElapsedTime = 0.f;
	bConverged = false;
}

bool UShallowWaterRiverComponent::IsConvergenceMonitorActive() const
{
	// PIE copies of a live river tick too; readbacks and "ready to bake" toasts there would only be noise.
	const UWorld* World = GetWorld();
	return bMonitorConvergence && IsLiveSimRenderState() && World != nullptr && !World->IsGameWorld();
}

void UShallowWaterRiverComponent::UpdateConvergenceMonitor(float DeltaTime)
{
	if (!IsConvergenceMonitorActive())
	{
		if (ConvergenceMonitor.IsValid())
		{
			ResetConvergenceMonitor();
			ConvergenceMonitor.Reset();
		}
		return;
	}

	if (!bIsInitialized || RiverSimSystem == nullptr || BakedWaterSurfaceRT == nullptr)
	{
		return;
	}

	FTextureRenderTargetResource* SimGridResource = BakedWaterSurfaceRT->GameThread_GetRenderTargetResource();
	if (SimGridResource == nullptr)
	{
		return;
	}

	if (!ConvergenceMonitor.IsValid())
	{
		ConvergenceMonitor = MakeShared<FShallowWaterConvergenceMonitor>();
	}

	FShallowWaterConvergenceSettings Settings;
	Settings.SampleIntervalSeconds = ConvergenceSampleInterval;
	Settings.PlateauWindowSeconds = ConvergencePlateauWindow;
	Settings.PlateauTolerance = ConvergencePlateauTolerance;
	Settings.SamplesRequired = ConvergenceSamplesRequired;

	// Paused time does not advance the sim, so it must not count toward the sample interval or the windows.
	ConvergenceMonitor->Update(SimGridResource, RiverSimSystem->IsPaused() ? 0.f : DeltaTime, Settings);

	const FShallowWaterConvergenceState& State = ConvergenceMonitor->GetState();
	ConvergenceVelocityResidual = State.VelocityResidual;
	ConvergenceDepthResidual = State.DepthResidual;
	ConvergenceChange = State.Change;
	ConvergenceElapsedTime = State.ElapsedSeconds;
	bConverged = State.bConverged;

	// Several results can land in one update after a hitch; don't announce a convergence a later one already undid.
	if (ConvergenceMonitor->HasJustConverged() && bConverged)
	{
		FNotificationInfo Info(FText::Format(NSLOCTEXT("ShallowWaterRiver", "ConvergedNotification", "Shallow water river converged after {0}s. Ready to bake."), FText::AsNumber(FMath::RoundToInt(ConvergenceElapsedTime))));
		Info.ExpireDuration = 8.0f;
		Info.bUseSuccessFailIcons = true;
		if (TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Notification->SetCompletionState(SNotificationItem::CS_Success);
		}
	}
}

// Material-canvas channels live on MaterialPaintRT (R=NormalMask, G=Foam, B=Custom); the rest live on the sim
// canvas SimPaintRT (R=Acceleration, G=Drag, B=SplineMatch).
static bool IsMaterialPaintChannel(EWaterInputPaintChannel Channel)
{
	return Channel == EWaterInputPaintChannel::NormalMask
		|| Channel == EWaterInputPaintChannel::Foam
		|| Channel == EWaterInputPaintChannel::Custom;
}

// RGBA selector for a channel (1 in its canvas component, 0 elsewhere). Used both to tint the additive
// paint stamp and to build the channel-isolated modulate erase brush. The two packed canvases share the same
// R/G/B layout (sim: accel/drag/spline-match; material: normal/foam/custom), so the component mask repeats.
// Alpha is never a channel: the additive canvas blend is CW_RGB and cannot write it.
FLinearColor UShallowWaterRiverComponent::WaterInputPaintChannelMask(EWaterInputPaintChannel Channel)
{
	switch (Channel)
	{
	case EWaterInputPaintChannel::Acceleration: return FLinearColor(1, 0, 0, 0);
	case EWaterInputPaintChannel::Drag:         return FLinearColor(0, 1, 0, 0);
	case EWaterInputPaintChannel::SplineMatch:  return FLinearColor(0, 0, 1, 0);
	case EWaterInputPaintChannel::NormalMask:   return FLinearColor(1, 0, 0, 0);
	case EWaterInputPaintChannel::Foam:         return FLinearColor(0, 1, 0, 0);
	case EWaterInputPaintChannel::Custom:       return FLinearColor(0, 0, 1, 0);
	default:                                    return FLinearColor(1, 0, 0, 0);
	}
}

void UShallowWaterRiverComponent::EnsureInputPaintCollision()
{
	// The paint brush finds the water surface by line-tracing against the river's collision
	// (see UWaterInputPaintTool::TraceToWater). Editor actions that re-register the component -
	// most notably a Render State edit (PostEditChangeProperty -> ReregisterComponent) or a PIE
	// round-trip - run OnUnregister -> DestroyHeightfieldPhysicsActor() but never rebuild it: there
	// is no OnRegister rebuild, and the first-tick build is latched off by bCollisionBuiltThisSession.
	// While heightfield collision is in use the water bodies' spline-mesh collision is suppressed, so
	// the river is then left with no traceable surface and the brush silently falls through to camera
	// navigation. Re-establish a traceable surface whenever paint mode starts.
	if (bUseHeightfieldCollision)
	{
		if (!bHeightfieldPhysicsActive)
		{
			BuildHeightfieldGeometry(HeightfieldCollisionResolution);
			if (CachedHeightField.IsValid())
			{
				CreateHeightfieldPhysicsActor();
			}
		}
	}
	else
	{
		// Spline-mesh convex collision is the trace target here; make sure a prior heightfield bake
		// hasn't left it suppressed. Only touch water bodies whose flag actually needs changing so we
		// don't dirty their packages (mirrors BuildCollision()).
		SetHeightfieldCollisionActive(false);
	}
}

bool UShallowWaterRiverComponent::EnsureInputPaintCanvases()
{
	FVector Origin;
	FVector2D WorldSize;
	FIntPoint Res;
	if (!ComputeSimTransform(Origin, WorldSize, Res))
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::EnsureInputPaintCanvases() - invalid sim region (no valid water bodies?)");
		return false;
	}

	const int32 SizeX = FMath::Max(1, FMath::RoundToInt(Res.X * InputPaintResolutionScale));
	const int32 SizeY = FMath::Max(1, FMath::RoundToInt(Res.Y * InputPaintResolutionScale));

	auto EnsureCanvas = [&](TObjectPtr<UTextureRenderTarget2D>& RT, EPixelFormat Format, UTexture2D* SeedTexture)
	{
		// (Re)build the canvas when there isn't one yet, or when the paint resolution changed
		// (InputPaintResolutionScale edit). The resize case recreates the target rather than calling
		// ResizeTarget(): ResizeTarget reallocates it empty, so routing through the create+seed path below
		// restores prior strokes from the baked texture (resampled to the new size) instead of wiping them.
		// Reaching here always follows a paint-mode exit, which bakes, so SeedTexture is current.
		const bool bNeedsBuild = (RT == nullptr) || (RT->SizeX != SizeX) || (RT->SizeY != SizeY);
		if (!bNeedsBuild)
		{
			return;
		}

		// Reassigning drops the prior canvas (if any) for GC; we rebuild from the baked seed below.
		RT = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
		// Clear fully to zero so every painted channel (R=accel, G=drag, B=spline match) starts empty. Use
		// (0,0,0,0) rather than FLinearColor::Black (0,0,0,1) to keep alpha at 0 too; alpha is unused
		// (additive draws are CW_RGB) but a stray 1 there would be misleading.
		RT->ClearColor = FLinearColor(0, 0, 0, 0);
		RT->bAutoGenerateMips = false;
		RT->InitCustomFormat(SizeX, SizeY, Format, /*bForceLinearGamma=*/true);
		RT->UpdateResourceImmediate(true);
		UKismetRenderingLibrary::ClearRenderTarget2D(this, RT, FLinearColor(0, 0, 0, 0));

		// Seed from the previously baked texture so re-entering paint after a bake - or changing the paint
		// resolution - restores prior strokes. A plain Canvas copy (BLEND_Opaque, stretched to the RT)
		// suffices - no copy material needed; on a resolution change this resamples the baked strokes to the
		// new size. Callers pass a non-VT seed (a VT can't be Canvas-sampled; the material mask uses
		// MaterialPaintSeedTexture).
		if (SeedTexture)
		{
			UCanvas* Canvas = nullptr;
			FVector2D CanvasSize(0, 0);
			FDrawToRenderTargetContext Context;
			UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(this, RT, Canvas, CanvasSize, Context);
			if (Canvas)
			{
				Canvas->K2_DrawTexture(SeedTexture, FVector2D::ZeroVector, CanvasSize, FVector2D::ZeroVector, FVector2D(1, 1), FLinearColor::White, BLEND_Opaque);
			}
			UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(this, Context);
		}
	};

	EnsureCanvas(SimPaintRT, PF_FloatRGBA, SimPaintTexture);

	// MaterialPaintTexture is a VT under bUseVirtualTextures and can't be Canvas-sampled; seed from the
	// editor-only non-VT companion when it exists, else directly from the (non-VT) MaterialPaintTexture.
	// RGBA so the three material channels pack into R=NormalMask, G=Foam, B=Custom (mirrors the sim canvas).
	const TObjectPtr<UTexture2D> MaterialSeed = MaterialPaintSeedTexture ? MaterialPaintSeedTexture : MaterialPaintTexture;
	EnsureCanvas(MaterialPaintRT, PF_FloatRGBA, MaterialSeed);
	return true;
}

// Side length of the procedurally-built brush stamp textures (additive paint + modulate erase).
static constexpr int32 InputPaintBrushTextureSize = 64;

// Map a normalized distance from the brush centre (0 = centre, 1 = rim) to a [0,1] weight via a falloff
// EXPONENT: weight = (1 - dist)^Exponent. This is a continuous, unbounded control (unlike a 0-1 ratio):
//   Exponent = 1   -> linear cone
//   Exponent > 1   -> softer, weight concentrated near the centre with a long taper (crank it for a sharp peak)
//   Exponent -> 0  -> flat / hard-edged disc
// 1 at the centre, 0 at the rim for any positive exponent.
static double ComputeInputPaintBrushWeight(double NormalizedDist, float FalloffExponent)
{
	if (NormalizedDist >= 1.0)
	{
		return 0.0;
	}
	const double Base = 1.0 - NormalizedDist; // 1 at centre -> 0 at rim
	return FMath::Pow(Base, FMath::Max(FalloffExponent, UE_KINDA_SMALL_NUMBER));
}

// Lazily build a soft radial brush whose edge profile is driven by the falloff exponent (see
// ComputeInputPaintBrushWeight). Cached in a strong pointer (GC-safe) and rebuilt only when the exponent
// changes (constant within a single drag stroke). Not reflected, so this remains a pure .cpp change
// (Live Coding friendly).
static UTexture2D* GetRadialPaintBrushTexture(float FalloffExponent)
{
	static TStrongObjectPtr<UTexture2D> BrushTexture;
	static float CachedFalloff = -1.0f;
	if (BrushTexture.IsValid() && CachedFalloff == FalloffExponent)
	{
		return BrushTexture.Get();
	}

	constexpr int32 Size = InputPaintBrushTextureSize;
	UTexture2D* Texture = UTexture2D::CreateTransient(Size, Size, PF_B8G8R8A8);
	if (!Texture)
	{
		return nullptr;
	}
	Texture->SRGB = false;
	Texture->Filter = TF_Bilinear;
	Texture->AddressX = TA_Clamp;
	Texture->AddressY = TA_Clamp;

	FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
	uint8* Data = static_cast<uint8*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
	const double Center = (Size - 1) * 0.5;
	for (int32 Y = 0; Y < Size; ++Y)
	{
		for (int32 X = 0; X < Size; ++X)
		{
			const double Dx = (X - Center) / Center;
			const double Dy = (Y - Center) / Center;
			const double Dist = FMath::Sqrt(Dx * Dx + Dy * Dy);
			// (1 - dist)^Exponent radial profile (see ComputeInputPaintBrushWeight).
			const double Falloff = ComputeInputPaintBrushWeight(Dist, FalloffExponent);
			const uint8 V = static_cast<uint8>(FMath::RoundToInt(Falloff * 255.0));
			uint8* Pixel = Data + (Y * Size + X) * 4;
			Pixel[0] = V; // B
			Pixel[1] = V; // G
			Pixel[2] = V; // R
			Pixel[3] = V; // A
		}
	}
	Mip.BulkData.Unlock();
	Texture->UpdateResource();

	BrushTexture.Reset(Texture);
	CachedFalloff = FalloffExponent;
	return BrushTexture.Get();
}

// Lazily build a channel-isolated MODULATE erase brush for the given channel/strength. Each texel is
// (1 - falloff*Strength) in the active channel and 1 in the others, so a BLEND_Modulate draw drives the
// active channel toward 0 while leaving the other packed channels untouched. Cached and rebuilt only when
// the channel or strength changes (both are constant within a single drag stroke). Mirrors the additive
// radial brush: procedural, not reflected, Live Coding friendly.
static UTexture2D* GetInputPaintEraseBrushTexture(EWaterInputPaintChannel Channel, const FLinearColor& Mask, float Strength, float FalloffExponent)
{
	static TStrongObjectPtr<UTexture2D> EraseBrush;
	static EWaterInputPaintChannel CachedChannel = EWaterInputPaintChannel::Acceleration;
	static float CachedStrength = -1.0f;
	static float CachedFalloff = -1.0f;

	if (EraseBrush.IsValid() && CachedChannel == Channel && CachedStrength == Strength && CachedFalloff == FalloffExponent)
	{
		return EraseBrush.Get();
	}

	constexpr int32 Size = InputPaintBrushTextureSize;
	UTexture2D* Texture = UTexture2D::CreateTransient(Size, Size, PF_B8G8R8A8);
	if (!Texture)
	{
		return nullptr;
	}
	Texture->SRGB = false;
	Texture->Filter = TF_Bilinear;
	Texture->AddressX = TA_Clamp;
	Texture->AddressY = TA_Clamp;

	// Mask is 1 in the active channel's BGRA component, 0 elsewhere (sim canvas Acceleration->R, Drag->G,
	// SplineMatch->B; material canvas NormalMask->R, Foam->G, Custom->B).
	const float ClampedStrength = FMath::Clamp(Strength, 0.0f, 1.0f);

	FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
	uint8* Data = static_cast<uint8*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
	const double Center = (Size - 1) * 0.5;
	for (int32 Y = 0; Y < Size; ++Y)
	{
		for (int32 X = 0; X < Size; ++X)
		{
			const double Dx = (X - Center) / Center;
			const double Dy = (Y - Center) / Center;
			const double Dist = FMath::Sqrt(Dx * Dx + Dy * Dy);
			const double Falloff = ComputeInputPaintBrushWeight(Dist, FalloffExponent); // matches the additive paint brush

			// Per-channel modulate factor: active channel scaled toward 0 by falloff*strength, others = 1.
			auto FactorFor = [&](float ChannelMask) -> uint8
			{
				const double Factor = 1.0 - (Falloff * ClampedStrength * ChannelMask);
				return static_cast<uint8>(FMath::RoundToInt(FMath::Clamp(Factor, 0.0, 1.0) * 255.0));
			};

			uint8* Pixel = Data + (Y * Size + X) * 4;
			Pixel[0] = FactorFor(Mask.B); // B
			Pixel[1] = FactorFor(Mask.G); // G
			Pixel[2] = FactorFor(Mask.R); // R
			Pixel[3] = 255;               // A: modulate writes CW_RGB only, but keep alpha neutral (1)
		}
	}
	Mip.BulkData.Unlock();
	Texture->UpdateResource();

	EraseBrush.Reset(Texture);
	CachedChannel = Channel;
	CachedStrength = Strength;
	CachedFalloff = FalloffExponent;
	return EraseBrush.Get();
}

void UShallowWaterRiverComponent::StampInputPaint(EWaterInputPaintChannel Channel, const FVector2D& UV, const FVector2D& RadiusUV, float Strength, float FalloffExponent, bool bErase)
{
	UTextureRenderTarget2D* RT = IsMaterialPaintChannel(Channel) ? MaterialPaintRT : SimPaintRT;
	if (!RT)
	{
		return;
	}

	const FVector2D SizePx(RT->SizeX, RT->SizeY);
	const FVector2D ExtentPx = RadiusUV * SizePx;
	const FVector2D TopLeftPx = (UV * SizePx) - ExtentPx;
	const FVector2D QuadPx = 2.0 * ExtentPx;

	const FLinearColor Mask = WaterInputPaintChannelMask(Channel); // 1 in the active channel, 0 elsewhere

	UCanvas* Canvas = nullptr;
	FVector2D CanvasSize(0, 0);
	FDrawToRenderTargetContext Context;
	// BeginDrawCanvasToRenderTarget does NOT clear, so successive stamps build on the existing canvas
	// (paint lerps each channel toward its target, erase toward 0 - both stay within [0,1]).
	UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(this, RT, Canvas, CanvasSize, Context);
	if (Canvas)
	{
		if (bErase)
		{
			// Erase toward zero. The brush can't simply subtract (BLEND_Additive clamps at 0), so we
			// MODULATE (dest *= src): a channel-isolated brush carries (1 - falloff*Strength) in the active
			// channel and 1 in the others, so dest's active channel is driven toward 0 while the other packed
			// channels are left untouched. Overlapping stamps compound (1-f*s)^n -> 0 over a drag. Modulate
			// writes CW_RGB (alpha unwritten), which is fine - nothing reads the canvas alpha.
			UTexture2D* EraseBrush = GetInputPaintEraseBrushTexture(Channel, Mask, Strength, FalloffExponent);
			Canvas->K2_DrawTexture(EraseBrush, TopLeftPx, QuadPx, FVector2D::ZeroVector, FVector2D(1, 1), FLinearColor::White, BLEND_Modulate);
		}
		else
		{
			// Paint = lerp the active channel TOWARD the target level (Strength) by the brush weight, so values
			// build up to ~Strength and stay in [0,1] (the two 8-bit-quantized draws can settle ~1 LSB above
			// Strength, never runs away) - far more useful for a control mask than unbounded additive.
			// lerp(dest, Strength, w) = dest*(1-w) + w*Strength, done as two draws that touch
			// only the active packed channel (leaving the others intact):
			//   1) MODULATE by (1-w) on the active channel, 1 elsewhere -> dest.active *= (1-w)
			//   2) ADDITIVE of w*Strength on the active channel, 0 elsewhere -> dest.active += w*Strength
			// The attenuation brush is just the erase brush at full strength (its (1 - w*Strength) profile
			// becomes (1-w) at Strength=1), so reusing it keeps the channel isolation with no extra brush.
			UTexture2D* AttenuateBrush = GetInputPaintEraseBrushTexture(Channel, Mask, /*Strength=*/1.0f, FalloffExponent);
			Canvas->K2_DrawTexture(AttenuateBrush, TopLeftPx, QuadPx, FVector2D::ZeroVector, FVector2D(1, 1), FLinearColor::White, BLEND_Modulate);

			// Soft radial brush (procedural) tinted by the channel mask * target, added on top of the attenuated
			// channel to complete the lerp. Its falloff makes a round, soft-edged stamp.
			const FLinearColor StampColor = Mask * Strength;
			UTexture2D* BrushTexture = GetRadialPaintBrushTexture(FalloffExponent);
			Canvas->K2_DrawTexture(BrushTexture, TopLeftPx, QuadPx, FVector2D::ZeroVector, FVector2D(1, 1), StampColor, BLEND_Additive);
		}
	}
	UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(this, Context);
}

void UShallowWaterRiverComponent::ClearInputPaintCanvas(EWaterInputPaintChannel Channel)
{
	UTextureRenderTarget2D* RT = IsMaterialPaintChannel(Channel) ? MaterialPaintRT : SimPaintRT;
	if (RT)
	{
		// Clears the whole canvas the channel lives on (sim R/G/B = accel/drag/spline-match, or material
		// R/G/B = normal/foam/custom); alpha unused. (0,0,0,0), not Black's (0,0,0,1).
		UKismetRenderingLibrary::ClearRenderTarget2D(this, RT, FLinearColor(0, 0, 0, 0));
	}
}

void UShallowWaterRiverComponent::BakeInputPaintTextures()
{
	BuildPaintTexturesFromRTs(SimPaintRT, MaterialPaintRT);
}

void UShallowWaterRiverComponent::BuildPaintTexturesFromRTs(UTextureRenderTarget2D* SimRT, UTextureRenderTarget2D* MaterialRT)
{
	const EObjectFlags TextureObjectFlags = RF_Public;

	// ConstructTexture2D kicks off an async texture build. Changing build settings (compression / VT) and
	// rebuilding without first draining that build - and without a PreEditChange to gate the edit - re-registers
	// the texture while its prior build's postcompilation is still running (LogTexture error: "Registering a
	// texture to the compile manager from inside a texture postcompilation"). So for each texture: drain the
	// initial build, PreEditChange, apply ALL final settings in one edit, PostEditChange (single rebuild), then
	// drain again before constructing/mutating the next one.
	if (SimRT)
	{
		SimPaintTexture = SimRT->ConstructTexture2D(this, TEXT("SimPaintTexture"), TextureObjectFlags);
		if (SimPaintTexture)
		{
			FTextureCompilingManager::Get().FinishCompilation({ SimPaintTexture });
			SimPaintTexture->PreEditChange(nullptr);
			SimPaintTexture->SRGB = false;
			SimPaintTexture->CompressionSettings = TC_HDR;
			SimPaintTexture->GetPartial<FTextureBuildData>().MipGenSettings = TMGS_NoMipmaps;
			SimPaintTexture->PostEditChange();
			FTextureCompilingManager::Get().FinishCompilation({ SimPaintTexture });
		}
	}

	if (MaterialRT)
	{
		MaterialPaintTexture = MaterialRT->ConstructTexture2D(this, TEXT("MaterialPaintTexture"), TextureObjectFlags);
		if (MaterialPaintTexture)
		{
			FTextureCompilingManager::Get().FinishCompilation({ MaterialPaintTexture });
			MaterialPaintTexture->Modify();
			MaterialPaintTexture->PreEditChange(nullptr);

			// Extrapolate only the foam channel (G). The canvas spans the sim domain, so its world size converts the
			// cm falloff distance into texels per axis.
			bool bExtrapolatedPaintedFoam = false;
			FVector PaintDomainOrigin;
			FVector2D PaintDomainWorldSize;
			FIntPoint PaintDomainSimRes;
			FImage PaintImage;
			if (FoamFalloffDistance > 0.f
				&& ComputeSimTransform(PaintDomainOrigin, PaintDomainWorldSize, PaintDomainSimRes)
				&& MaterialPaintTexture->GetPartial<FTextureBuildData>().Source.GetMipImage(PaintImage, 0))
			{
				PaintImage.ChangeFormat(ERawImageFormat::RGBA32F, EGammaSpace::Linear);
				TArrayView64<FLinearColor> Pixels = PaintImage.AsRGBA32F();

				TArray<float> Foam;
				Foam.SetNumUninitialized(Pixels.Num());
				for (int32 Index = 0; Index < Foam.Num(); ++Index)
				{
					Foam[Index] = FMath::Max(Pixels[Index].G, 0.f);
				}

				const FVector2f RadiusTexels(
					FoamFalloffDistance * PaintImage.SizeX / PaintDomainWorldSize.X,
					FoamFalloffDistance * PaintImage.SizeY / PaintDomainWorldSize.Y);
				ExtrapolateFoamChannel(Foam, PaintImage.SizeX, PaintImage.SizeY, RadiusTexels);

				for (int32 Index = 0; Index < Foam.Num(); ++Index)
				{
					Pixels[Index].G = Foam[Index];
				}

				PaintImage.ChangeFormat(ERawImageFormat::RGBA16F, EGammaSpace::Linear);
				MaterialPaintTexture->GetPartial<FTextureBuildData>().Source.Init(PaintImage);
				bExtrapolatedPaintedFoam = true;
			}

			// The mask packs three independent 0-1 channels (R=normal, G=foam, B=custom) that the water
			// material samples at render time. Compress as BC7 (LDR, linear) rather than the float RGBA that
			// ConstructTexture2D derives from the canvas RT: ~8x smaller and VT-streamable via the PF_BC7 pool
			// added in DefaultEngine.ini. BC7's RGB coupling is harmless here because the channels occupy
			// disjoint regions, and 8-bit is ample for blend weights. SRGB off: these are linear control values.
			MaterialPaintTexture->SRGB = false;
			MaterialPaintTexture->CompressionSettings = TC_BC7;

			if (bUseVirtualTextures)
			{
				// Apply the VT settings in the SAME edit as BC7 so there is one rebuild (mirrors
				// InitializeVirtualTexture, inlined here to avoid a second PreEditChange/PostEditChange cycle and
				// the reentrant re-registration it caused).
				MaterialPaintTexture->GetPartial<FTextureBuildData>().MipGenSettings = TextureMipGenSettings::TMGS_SimpleAverage;
				MaterialPaintTexture->GetPartial<FTextureBuildData>().PowerOfTwoMode = ETexturePowerOfTwoSetting::StretchToPowerOfTwo;
				MaterialPaintTexture->VirtualTextureStreaming = true;
				MaterialPaintTexture->PostEditChange();
				MaterialPaintTexture->WaitForStreaming(UStreamableRenderAsset::ETickStreamingFlags::SendCompletionEvents);
				MaterialPaintTexture->BlockOnAnyAsyncBuild();
				FTextureCompilingManager::Get().FinishCompilation({ MaterialPaintTexture });
			}
			else
			{
				// Non-VT: rebuild so the BC7 setting takes effect.
				MaterialPaintTexture->PostEditChange();
				FTextureCompilingManager::Get().FinishCompilation({ MaterialPaintTexture });
			}

			// Re-seeding the paint canvas on paint re-entry (and sourcing domain resamples and Bake's rebuild) needs
			// an unextrapolated, Canvas-sampleable copy. MaterialPaintTexture can't serve when it is a VT, or when it
			// carries the foam falloff, which would otherwise compound every paint session. Left as
			// ConstructTexture2D's float output (no BC7) so the re-seed stays exact.
			if (bUseVirtualTextures || bExtrapolatedPaintedFoam)
			{
				MaterialPaintSeedTexture = MaterialRT->ConstructTexture2D(this, TEXT("MaterialPaintSeedTexture"), TextureObjectFlags);
				if (MaterialPaintSeedTexture)
				{
					FTextureCompilingManager::Get().FinishCompilation({ MaterialPaintSeedTexture });
				}
			}
			else
			{
				MaterialPaintSeedTexture = nullptr;
			}
		}
	}
}

void UShallowWaterRiverComponent::RebuildMaterialPaintFromSeed()
{
	// Same seed rule as EnsureInputPaintCanvases: the companion when present, else the mask itself, which is then
	// guaranteed to be non-VT and unextrapolated.
	UTexture2D* Seed = MaterialPaintSeedTexture ? MaterialPaintSeedTexture.Get() : MaterialPaintTexture.Get();
	if (Seed == nullptr || !Seed->GetPartial<FTextureBuildData>().Source.IsValid())
	{
		return;
	}

	if (Seed->VirtualTextureStreaming)
	{
		UE_LOGF(LogShallowWater, Warning, "%ls: the painted mask is a virtual texture with no non-VT companion, so the foam falloff can't be re-applied to painted foam. Enter and leave paint mode once to regenerate the companion, then re-bake.", *GetName());
		return;
	}

	// A Canvas draw samples the GPU resource, so every mip must be resident or the copy comes out blurred.
	FTextureCompilingManager::Get().FinishCompilation({ Seed });
	Seed->SetForceMipLevelsToBeResident(30.f);
	Seed->WaitForStreaming();

	UTextureRenderTarget2D* SeedCanvas = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
	SeedCanvas->ClearColor = FLinearColor(0, 0, 0, 0);
	SeedCanvas->bAutoGenerateMips = false;
	SeedCanvas->InitCustomFormat(Seed->GetPartial<FTextureBuildData>().Source.GetSizeX(), Seed->GetPartial<FTextureBuildData>().Source.GetSizeY(), PF_FloatRGBA, /*bForceLinearGamma=*/true);
	SeedCanvas->UpdateResourceImmediate(true);

	UCanvas* Canvas = nullptr;
	FVector2D CanvasSize(0, 0);
	FDrawToRenderTargetContext Context;
	UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(this, SeedCanvas, Canvas, CanvasSize, Context);
	if (Canvas)
	{
		Canvas->K2_DrawTexture(Seed, FVector2D::ZeroVector, CanvasSize, FVector2D::ZeroVector, FVector2D(1, 1), FLinearColor::White, BLEND_Opaque);
	}
	UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(this, Context);

	BuildPaintTexturesFromRTs(nullptr, SeedCanvas);
}

void UShallowWaterRiverComponent::StoreBakedFoamSource(const TArray<FFloat16>& FoamValues, int32 SizeX, int32 SizeY)
{
	// NAME_None for the same reason as the other baked textures (no collision with a still-loading same-named
	// subobject). Not RF_Public: only this component references it.
	BakedFoamSourceTexture = NewObject<UTexture2D>(this, NAME_None, RF_NoFlags);
	BakedFoamSourceTexture->GetPartial<FTextureBuildData>().Source.Init(SizeX, SizeY, 1, 1, TSF_R16F, reinterpret_cast<const uint8*>(FoamValues.GetData()));
	BakedFoamSourceTexture->SRGB = false;
	BakedFoamSourceTexture->CompressionSettings = TC_HalfFloat;
	BakedFoamSourceTexture->GetPartial<FTextureBuildData>().MipGenSettings = TMGS_NoMipmaps;
	BakedFoamSourceTexture->GetPartial<FTextureBuildData>().LossyCompressionAmount = TLCA_None;
	BakedFoamSourceTexture->NeverStream = true;
	BakedFoamSourceTexture->UpdateResource();
}

void UShallowWaterRiverComponent::ReapplyBakedFoamFalloff()
{
	if (BakedWaterSurfaceTexture == nullptr || !BakedWaterSurfaceTexture->GetPartial<FTextureBuildData>().Source.IsValid()
		|| FMath::IsNearlyEqual(BakedFoamFalloffDistance, FoamFalloffDistance))
	{
		return;
	}

	// A falloff needs the texel size; without it ApplyFoamFalloff would report "nothing to apply" and the raw foam
	// would be written back, silently stripping the falloff the bake carries.
	if (FoamFalloffDistance > 0.f && SimDx <= UE_SMALL_NUMBER)
	{
		UE_LOGF(LogShallowWater, Warning, "%ls: this bake has no texel size recorded, so Foam Falloff Distance can't be re-applied to the simulated foam. Bake once to record it.", *GetName());
		return;
	}

	FImage Packed;
	if (!BakedWaterSurfaceTexture->GetPartial<FTextureBuildData>().Source.GetMipImage(Packed, 0))
	{
		return;
	}
	Packed.ChangeFormat(ERawImageFormat::RGBA32F, EGammaSpace::Linear);
	TArrayView64<FLinearColor> Pixels = Packed.AsRGBA32F();
	const int32 SizeX = Packed.SizeX;
	const int32 SizeY = Packed.SizeY;
	const int32 NumTexels = SizeX * SizeY;

	TArray<float> Foam;
	FImage RawFoam;
	if (BakedFoamSourceTexture != nullptr && BakedFoamSourceTexture->GetPartial<FTextureBuildData>().Source.IsValid()
		&& BakedFoamSourceTexture->GetPartial<FTextureBuildData>().Source.GetMipImage(RawFoam, 0) && RawFoam.SizeX == SizeX && RawFoam.SizeY == SizeY)
	{
		RawFoam.ChangeFormat(ERawImageFormat::R32F, EGammaSpace::Linear);
		const TArrayView64<float> RawPixels = RawFoam.AsR32F();
		Foam.Append(RawPixels.GetData(), NumTexels);
	}
	else if (BakedFoamFalloffDistance <= 0.f)
	{
		// Bakes from before the raw copy existed are assumed to carry no falloff, so their alpha is taken as the raw
		// foam. One baked with a falloff and later set back to zero without re-baking is indistinguishable from that
		// and would have the falloff compounded; the log line is the only trace of the assumption.
		UE_LOGF(LogShallowWater, Log, "%ls: no stored unextrapolated foam; taking this bake's foam as unextrapolated. Re-bake if the falloff looks doubled.", *GetName());
		Foam.SetNumUninitialized(NumTexels);
		TArray<FFloat16> RawValues;
		RawValues.SetNumUninitialized(NumTexels);
		for (int32 Index = 0; Index < NumTexels; ++Index)
		{
			Foam[Index] = Pixels[Index].A;
			RawValues[Index] = Pixels[Index].A;
		}
		StoreBakedFoamSource(RawValues, SizeX, SizeY);
	}
	else
	{
		UE_LOGF(LogShallowWater, Warning, "%ls: this bake has no stored unextrapolated foam, so Foam Falloff Distance can't be re-applied to the simulated foam. Bake once to capture it.", *GetName());
		return;
	}

	// With no falloff to apply, Foam stays raw and writing it back removes the previous falloff.
	const bool bApplied = ApplyFoamFalloff(Foam, SizeX, SizeY, FoamFalloffDistance, SimDx);
	for (int32 Index = 0; Index < NumTexels; ++Index)
	{
		Pixels[Index].A = Foam[Index];
	}
	Packed.ChangeFormat(ERawImageFormat::RGBA16F, EGammaSpace::Linear);

	// Rebuilt in place, so the baked sim data, the sim's BakedSimTexture binding, and the water MIDs keep pointing at
	// it. The source is float, so depth/velocity in RGB come back exactly as baked.
	BakedWaterSurfaceTexture->Modify();
	BakedWaterSurfaceTexture->PreEditChange(nullptr);
	BakedWaterSurfaceTexture->GetPartial<FTextureBuildData>().Source.Init(Packed);
	BakedWaterSurfaceTexture->PostEditChange();
	BakedWaterSurfaceTexture->WaitForStreaming(UStreamableRenderAsset::ETickStreamingFlags::SendCompletionEvents);
	BakedWaterSurfaceTexture->BlockOnAnyAsyncBuild();
	FTextureCompilingManager::Get().FinishCompilation({ BakedWaterSurfaceTexture });

	BakedFoamFalloffDistance = bApplied ? FoamFalloffDistance : 0.f;
}

void UShallowWaterRiverComponent::ReapplyFoamFalloff()
{
	FScopedSlowTask ReapplyTask(2.f, NSLOCTEXT("ShallowWaterRiver", "ReapplyFoamFalloffTask", "Applying foam falloff..."));
	ReapplyTask.MakeDialog();

	ReapplyTask.EnterProgressFrame(1.f, NSLOCTEXT("ShallowWaterRiver", "ReapplyFoamFalloffSim", "Re-extrapolating simulated foam..."));
	ReapplyBakedFoamFalloff();

	// Same rule as Bake(): the working canvas when there is one this session, else the seed whenever the mask could
	// carry a stale falloff.
	ReapplyTask.EnterProgressFrame(1.f, NSLOCTEXT("ShallowWaterRiver", "ReapplyFoamFalloffPainted", "Rebuilding painted foam..."));
	if (MaterialPaintRT != nullptr)
	{
		BuildPaintTexturesFromRTs(nullptr, MaterialPaintRT);
	}
	else if (MaterialPaintTexture != nullptr && (FoamFalloffDistance > 0.f || MaterialPaintSeedTexture != nullptr))
	{
		RebuildMaterialPaintFromSeed();
	}

	// The paint preview owns the water-body materials until paint mode exits, which re-binds them anyway. Only the
	// material parameters are refreshed here: UpdateRenderState(), directly or via the render-state tick latch, would
	// also reinitialize the Niagara system and restart a live sim, which a foam-only edit must not do.
	if (!bInputPaintPreviewActive)
	{
		RefreshWaterBodyMaterialParameters();
	}
}

void UShallowWaterRiverComponent::RefreshWaterBodyMaterialParameters()
{
	// Mirrors the parameter binding in UpdateRenderState() without its material reassignment and Niagara
	// reinitialization. The baked texture is rebuilt in place, but the painted mask can be a new object.
	const bool bLiveSim = RenderState == EShallowWaterRenderState::WaterComponentWithLiveSim;
	const bool bBakedSimWaterBody = RenderState == EShallowWaterRenderState::WaterComponentWithBakedSim
		|| RenderState == EShallowWaterRenderState::BakedSimWithVelocityVectors;
	if (!bBakedSimWaterBody && !bLiveSim)
	{
		return;
	}

	for (TSoftObjectPtr<AWaterBody> CurrWaterBody : AllWaterBodies)
	{
		if (!CurrWaterBody.IsLoaded())
		{
			continue;
		}

		UWaterBodyRiverComponent* CurrWaterBodyComponent = Cast<UWaterBodyRiverComponent>(CurrWaterBody->GetWaterBodyComponent());
		if (CurrWaterBodyComponent == nullptr)
		{
			continue;
		}

		SetWaterMIDParameters(CurrWaterBodyComponent->GetWaterMaterialInstance(), bLiveSim);
		if (!bLiveSim)
		{
			SetWaterMIDParameters(CurrWaterBodyComponent->GetUnderwaterPostProcessMaterialInstance());
			SetWaterMIDParameters(CurrWaterBodyComponent->GetRiverToLakeTransitionMaterialInstance());
			SetWaterMIDParameters(CurrWaterBodyComponent->GetRiverToOceanTransitionMaterialInstance());
		}
	}
}

void UShallowWaterRiverComponent::ResampleInputPaintForNewDomain(const FVector& OldOrigin, const FVector2D& OldWorldSize, const FVector& NewOrigin, const FVector2D& NewWorldSize, const FIntPoint& NewRes)
{
	// Nothing painted -> nothing to realign.
	if (SimPaintTexture == nullptr && MaterialPaintTexture == nullptr)
	{
		return;
	}

	// Rebuilding the textures here runs InitializeVirtualTexture's streaming waits + PostEditChange, which are
	// unsafe inside the async-loading PostLoad flush (same reason MigrateBakedTexturesToSplitLayout defers). A
	// cleanly-saved asset always loads with a matching domain, so skipping during PostLoad only skips a resample
	// that would tolerance-out anyway; genuine domain changes come from interactive edits, well outside load.
	if (FUObjectThreadContext::Get().IsRoutingPostLoad)
	{
		return;
	}

	// Old domain must be valid to map from (zero on a never-baked / never-rebuilt component), and the new domain
	// must be non-degenerate to map into.
	if (OldWorldSize.X < SMALL_NUMBER || OldWorldSize.Y < SMALL_NUMBER ||
		NewWorldSize.X < SMALL_NUMBER || NewWorldSize.Y < SMALL_NUMBER)
	{
		return;
	}

	// Skip when the domain is effectively unchanged - a plain rebuild (render-state edit, PIE round-trip, etc.)
	// recomputes an identical box and needs no resample. Tolerance is in world units (cm).
	constexpr double DomainTolerance = 1.0;
	if (FMath::Abs(OldOrigin.X - NewOrigin.X) < DomainTolerance &&
		FMath::Abs(OldOrigin.Y - NewOrigin.Y) < DomainTolerance &&
		FMath::Abs(OldWorldSize.X - NewWorldSize.X) < DomainTolerance &&
		FMath::Abs(OldWorldSize.Y - NewWorldSize.Y) < DomainTolerance)
	{
		return;
	}

	// New paint canvas size, matching EnsureInputPaintCanvases (sim resolution * InputPaintResolutionScale).
	const int32 SizeX = FMath::Max(1, FMath::RoundToInt(NewRes.X * InputPaintResolutionScale));
	const int32 SizeY = FMath::Max(1, FMath::RoundToInt(NewRes.Y * InputPaintResolutionScale));

	// Where the old domain's [0,1] UV footprint lands in the NEW domain's UV space. World<->UV uses the shared
	// convention (Origin = region centre, WorldSize = full size): uv = (worldXY - Origin)/WorldSize + 0.5. So a
	// texel at new-UV u maps to worldXY = NewOrigin + (u-0.5)*NewWorldSize, and the old texture (its own [0,1])
	// occupies the new-UV rect centred at CentreUV with size QuadUV below.
	const FVector2D QuadUV(OldWorldSize.X / NewWorldSize.X, OldWorldSize.Y / NewWorldSize.Y);
	const FVector2D CentreUV(
		(OldOrigin.X - NewOrigin.X) / NewWorldSize.X + 0.5,
		(OldOrigin.Y - NewOrigin.Y) / NewWorldSize.Y + 0.5);

	// Report how much painted content the new (clipped) domain drops, so a shrink/shift that loses strokes is
	// visible rather than silent. Fraction of the old footprint that survives the [0,1] clip.
	const double OverlapU = FMath::Max(0.0, FMath::Min(CentreUV.X + 0.5 * QuadUV.X, 1.0) - FMath::Max(CentreUV.X - 0.5 * QuadUV.X, 0.0));
	const double OverlapV = FMath::Max(0.0, FMath::Min(CentreUV.Y + 0.5 * QuadUV.Y, 1.0) - FMath::Max(CentreUV.Y - 0.5 * QuadUV.Y, 0.0));
	const double RetainedFraction = (QuadUV.X * QuadUV.Y > SMALL_NUMBER) ? (OverlapU * OverlapV) / (QuadUV.X * QuadUV.Y) : 0.0;
	if (RetainedFraction < 0.999)
	{
		UE_LOGF(LogShallowWater, Log, "UShallowWaterRiverComponent::ResampleInputPaintForNewDomain() - sim bbox changed; resampling input paint (%.1f%% of painted area retained, remainder clipped to unpainted)", RetainedFraction * 100.0);
	}

	// Build a transient RGBA16F canvas (matching EnsureInputPaintCanvases) cleared to zero (fully unpainted),
	// then draw the old texture into the sub-rect computed above. Canvas bilinear resamples; the cleared
	// remainder leaves newly-covered / off-old-domain area unpainted.
	auto MakeCanvas = [this](int32 InSizeX, int32 InSizeY) -> UTextureRenderTarget2D*
	{
		UTextureRenderTarget2D* RT = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
		RT->ClearColor = FLinearColor(0, 0, 0, 0);
		RT->bAutoGenerateMips = false;
		RT->InitCustomFormat(InSizeX, InSizeY, PF_FloatRGBA, /*bForceLinearGamma=*/true);
		RT->UpdateResourceImmediate(true);
		UKismetRenderingLibrary::ClearRenderTarget2D(this, RT, FLinearColor(0, 0, 0, 0));
		return RT;
	};

	auto ResampleInto = [this, CentreUV, QuadUV](UTextureRenderTarget2D* DstRT, UTexture2D* SrcTex)
	{
		if (DstRT == nullptr || SrcTex == nullptr)
		{
			return;
		}
		const FVector2D DstSizePx(DstRT->SizeX, DstRT->SizeY);
		const FVector2D TopLeftPx = (CentreUV - QuadUV * 0.5) * DstSizePx;
		const FVector2D QuadPx = QuadUV * DstSizePx;

		UCanvas* Canvas = nullptr;
		FVector2D CanvasSize(0, 0);
		FDrawToRenderTargetContext Context;
		UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(this, DstRT, Canvas, CanvasSize, Context);
		if (Canvas)
		{
			Canvas->K2_DrawTexture(SrcTex, TopLeftPx, QuadPx, FVector2D::ZeroVector, FVector2D(1, 1), FLinearColor::White, BLEND_Opaque);
		}
		UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(this, Context);
	};

	// SimPaintTexture is always non-VT (TC_HDR), so it is its own Canvas-sampleable source.
	UTextureRenderTarget2D* SimResampleRT = (SimPaintTexture != nullptr) ? MakeCanvas(SizeX, SizeY) : nullptr;
	ResampleInto(SimResampleRT, SimPaintTexture);

	// MaterialPaintTexture may be a VT (bUseVirtualTextures), which Canvas cannot sample. Source it from the
	// unextrapolated non-VT MaterialPaintSeedTexture companion (regenerated on every VT or foam-falloff bake) when
	// present, otherwise from MaterialPaintTexture directly (valid only when it is itself non-VT and unextrapolated). If
	// the only copy is a VT with no companion (a pre-companion legacy bake), skip the material remap rather than
	// corrupt it - re-baking the paint regenerates the companion. Either way, BuildPaintTexturesFromRTs writes the
	// result back as a VT.
	UTexture2D* MaterialSource = MaterialPaintSeedTexture ? MaterialPaintSeedTexture.Get() : MaterialPaintTexture.Get();
	if (MaterialSource != nullptr && MaterialSource->VirtualTextureStreaming)
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::ResampleInputPaintForNewDomain() - MaterialPaintTexture is a virtual texture with no non-VT companion to resample from; skipping material paint remap. Re-bake the input paint to realign it.");
		MaterialSource = nullptr;
	}
	UTextureRenderTarget2D* MaterialResampleRT = (MaterialSource != nullptr) ? MakeCanvas(SizeX, SizeY) : nullptr;
	ResampleInto(MaterialResampleRT, MaterialSource);

	// Rebuild the baked textures from the resampled canvases (re-BC7 + re-VT for the material mask). A null
	// canvas leaves its texture untouched, so an unresampled material mask is preserved as-is.
	BuildPaintTexturesFromRTs(SimResampleRT, MaterialResampleRT);
}

bool UShallowWaterRiverComponent::IsPaintableWaterBody(const AActor* HitActor) const
{
	if (!HitActor)
	{
		return false;
	}

	for (const TSoftObjectPtr<AWaterBody>& WaterBody : SourceRiverWaterBodies)
	{
		if (static_cast<const AActor*>(WaterBody.Get()) == HitActor)
		{
			return true;
		}
	}
	for (const TSoftObjectPtr<AWaterBody>& WaterBody : SinkRiverWaterBodies)
	{
		if (static_cast<const AActor*>(WaterBody.Get()) == HitActor)
		{
			return true;
		}
	}
	return false;
}

void UShallowWaterRiverComponent::BeginInputPaintPreview(EWaterInputPaintChannel Channel)
{
	// Restore any existing preview first, then capture fresh restore state per water body.
	EndInputPaintPreview();
	InputPaintPreviewStates.Reset();

	// The preview works by swapping the water-body materials, which are only rendered in the
	// WaterComponent render state. Capture the current render state so we can restore it on exit, then
	// force WaterComponent so the swap is visible (capture the water-component material as the per-body
	// restore state below).
	InputPaintPriorRenderState = RenderState;
	if (RenderState != EShallowWaterRenderState::WaterComponent)
	{
		RenderState = EShallowWaterRenderState::WaterComponent;
		UpdateRenderState();
	}

	auto CaptureBody = [this](const TSoftObjectPtr<AWaterBody>& CurrWaterBody)
	{
		AWaterBody* WaterBodyActor = CurrWaterBody.Get();
		if (!WaterBodyActor)
		{
			return;
		}
		TObjectPtr<UWaterBodyComponent> CurrWaterBodyComponent = WaterBodyActor->GetWaterBodyComponent();
		if (!CurrWaterBodyComponent)
		{
			return;
		}
		for (const FWaterBodyPaintPreviewState& Existing : InputPaintPreviewStates)
		{
			if (Existing.WaterBodyComp.Get() == CurrWaterBodyComponent)
			{
				return; // dedup (a body can appear in both source and sink lists)
			}
		}
		FWaterBodyPaintPreviewState State;
		State.WaterBodyComp = CurrWaterBodyComponent;
		State.PriorMaterial = CurrWaterBodyComponent->GetWaterMaterial();
		State.bPriorVisible = CurrWaterBodyComponent->IsVisible();
		InputPaintPreviewStates.Add(State);
	};

	for (const TSoftObjectPtr<AWaterBody>& CurrWaterBody : SourceRiverWaterBodies)
	{
		CaptureBody(CurrWaterBody);
	}
	for (const TSoftObjectPtr<AWaterBody>& CurrWaterBody : SinkRiverWaterBodies)
	{
		CaptureBody(CurrWaterBody);
	}

	bInputPaintPreviewActive = true;
	InputPaintPreviewChannel = Channel;
	ApplyInputPaintPreview();
}

void UShallowWaterRiverComponent::SetInputPaintPreviewChannel(EWaterInputPaintChannel Channel)
{
	if (!bInputPaintPreviewActive)
	{
		return;
	}
	InputPaintPreviewChannel = Channel;
	ApplyInputPaintPreview();
}

void UShallowWaterRiverComponent::ApplyInputPaintPreview()
{
	// The preview material just samples its PaintRT texture parameter, so the same material previews either
	// canvas - we feed whichever the active channel routes to. NormalMask/Foam/Custom live on the material
	// canvas; accel/drag/spline-match on sim.
	const bool bMaterialChannel = IsMaterialPaintChannel(InputPaintPreviewChannel);

	// Resolve the preview material: a user-assigned PaintPreviewMaterial wins; otherwise fall back to a
	// lazily-loaded default. The default is cached in a Transient member rather than written back into the
	// EditAnywhere PaintPreviewMaterial, so entering paint preview never dirties the user's level/actor.
	if (!PaintPreviewMaterial && !DefaultPaintPreviewMaterial)
	{
		DefaultPaintPreviewMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/WaterAdvanced/Materials/M_SW_PaintPreview.M_SW_PaintPreview"));
	}

	TObjectPtr<UMaterialInterface> PreviewMat = PaintPreviewMaterial ? PaintPreviewMaterial : DefaultPaintPreviewMaterial;
	TObjectPtr<UTextureRenderTarget2D> PaintRT = bMaterialChannel ? MaterialPaintRT : SimPaintRT;
	// Which RGBA component the channel occupies within its canvas (R=0, G=1, B=2), taken from the same mask the
	// brush stamps with so there is one source of truth. Sim: accel/drag/spline-match; material: normal/foam/custom.
	const FLinearColor PreviewMask = WaterInputPaintChannelMask(InputPaintPreviewChannel);
	const int32 ChannelIndex = (PreviewMask.G > 0.f) ? 1 : ((PreviewMask.B > 0.f) ? 2 : 0);

	if (!PreviewMat)
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::ApplyInputPaintPreview() - PaintPreviewMaterial is not assigned");
		return;
	}

	FVector Origin;
	FVector2D WorldSize;
	FIntPoint Res;
	const bool bHaveTransform = ComputeSimTransform(Origin, WorldSize, Res);

	for (const FWaterBodyPaintPreviewState& State : InputPaintPreviewStates)
	{
		TObjectPtr<UWaterBodyComponent> CurrWaterBodyComponent = State.WaterBodyComp.Get();
		if (!CurrWaterBodyComponent)
		{
			continue;
		}

		CurrWaterBodyComponent->SetWaterMaterial(PreviewMat);
		CurrWaterBodyComponent->SetVisibility(true);

		if (TObjectPtr<UMaterialInstanceDynamic> MID = CurrWaterBodyComponent->GetWaterMaterialInstance())
		{
			MID->SetTextureParameterValue(FName("PaintRT"), PaintRT);
			MID->SetScalarParameterValue(FName("PreviewChannel"), (float)ChannelIndex);
			if (bHaveTransform)
			{
				// Same convention as SetWaterMIDParameters / the brush: Origin is the region centre.
				MID->SetVectorParameterValue(FName("BakedWaterSimLocation"), Origin);
				MID->SetDoubleVectorParameterValue(FName("BakedWaterSimLocationDouble"), Origin);
				MID->SetVectorParameterValue(FName("BakedWaterSimSize"), FVector(WorldSize.X, WorldSize.Y, 1.0));
			}
		}
	}
}

void UShallowWaterRiverComponent::EndInputPaintPreview()
{
	if (!bInputPaintPreviewActive)
	{
		return;
	}

	for (const FWaterBodyPaintPreviewState& State : InputPaintPreviewStates)
	{
		if (TObjectPtr<UWaterBodyComponent> CurrWaterBodyComponent = State.WaterBodyComp.Get())
		{
			CurrWaterBodyComponent->SetWaterMaterial(State.PriorMaterial.Get());
			CurrWaterBodyComponent->SetVisibility(State.bPriorVisible);
		}
	}

	InputPaintPreviewStates.Reset();
	bInputPaintPreviewActive = false;

	// Restore the render state that was active before painting forced WaterComponent. UpdateRenderState()
	// reassigns the correct water-body materials/visibility for that state (superseding the per-body restore
	// above, which only matters when the prior state was already WaterComponent). Clearing
	// bInputPaintPreviewActive first ensures PostEditChangeProperty's re-pin guard doesn't fight this.
	if (RenderState != InputPaintPriorRenderState)
	{
		RenderState = InputPaintPriorRenderState;
		UpdateRenderState();
	}
}

void UShallowWaterRiverComponent::InitializeVirtualTexture(TObjectPtr<UTexture2D> InTexture)
{	
	InTexture->Modify();
	InTexture->GetPartial<FTextureBuildData>().MipGenSettings = TextureMipGenSettings::TMGS_SimpleAverage;
	InTexture->GetPartial<FTextureBuildData>().PowerOfTwoMode = ETexturePowerOfTwoSetting::StretchToPowerOfTwo;
	InTexture->VirtualTextureStreaming = true;

	InTexture->UpdateResource();	
	InTexture->WaitForStreaming(UStreamableRenderAsset::ETickStreamingFlags::SendCompletionEvents);
	InTexture->BlockOnAnyAsyncBuild();
	InTexture->PostEditChange();
}

bool UShallowWaterRiverComponent::QueryWaterAtSplinePoint(TSoftObjectPtr<AWaterBody> WaterBody, int SplinePoint, FVector& OutPos, FVector& OutTangent, float& OutWidth, float& OutDepth)
{	
	if (WaterBody != nullptr)
	{
		TObjectPtr<UWaterBodyComponent> CurrWaterBodyComponent = WaterBody->GetWaterBodyComponent();

		UWaterSplineComponent* CurrSpline = WaterBody->GetWaterSpline();
		
		if (CurrSpline != nullptr)
		{
			// -1 means last spline point
			if (SplinePoint == -1)
			{
				SplinePoint = CurrSpline->GetNumberOfSplinePoints() - 1;
			}

			UWaterSplineMetadata* Metadata = WaterBody->GetWaterSplineMetadata();

			if (Metadata != nullptr)
			{
				OutPos = CurrSpline->GetLocationAtSplineInputKey(SplinePoint, ESplineCoordinateSpace::Local);
				OutPos = CurrSpline->GetComponentTransform().TransformPosition(OutPos);

				OutWidth = Metadata->RiverWidth.Points[SplinePoint].OutVal;
				OutDepth = Metadata->Depth.Points[SplinePoint].OutVal;

				OutTangent = CurrSpline->GetLeaveTangentAtSplinePoint(SplinePoint, ESplineCoordinateSpace::Local);

				OutTangent = CurrSpline->GetComponentTransform().TransformVector(OutTangent);
				OutTangent.Normalize();
			}
			else
			{
				UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::QueryWaterAtSplinePoint() - Water spline metadata is null");
				return false;
			}
		}
		else
		{
			UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::QueryWaterAtSplinePoint() - Water spline component is null");
			return false;
		}
	}
	else
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::QueryWaterAtSplinePoint() - Water actor is null");
		return false;
	}

	return true;
}

void UShallowWaterRiverComponent::OnWaterInfoTextureArrayCreated(const UTextureRenderTarget2DArray* InWaterInfoTexture)
{	
	if (InWaterInfoTexture == nullptr)
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::OnWaterInfoTextureCreated was called with NULL WaterInfoTexture");
		return;
	}
	
	WaterInfoTexture = InWaterInfoTexture;
	if (RiverSimSystem)
	{
		UTexture* WITTextureArray = Cast<UTexture>(const_cast<UTextureRenderTarget2DArray*>(WaterInfoTexture.Get()));
		if (WITTextureArray == nullptr)
		{
			UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::OnWaterInfoTextureCreated was called with Water Info Texture that isn't valid");
			return;
		}

		RiverSimSystem->SetVariableTexture(FName("WaterInfoTexture"), WITTextureArray);
	}
	else
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::OnWaterInfoTextureCreated was called with NULL ShallowWaterNiagaraSimulation");
		return;
	}
}
#endif

void UShallowWaterRiverComponent::SetPaused(bool Pause)
{
	if (RiverSimSystem)
	{
		RiverSimSystem->SetPaused(Pause);
	}

	UFFTOceanPatchSubsystem *OceanPatchSubsystem = GetWorld()->GetSubsystem<UFFTOceanPatchSubsystem>();
	if (OceanPatchSubsystem != nullptr)
	{
		TObjectPtr<UNiagaraComponent> OceanSystem = OceanPatchSubsystem->GetOceanSystem();
		if (OceanSystem)
		{
			OceanSystem->SetPaused(Pause);
		}
	}
}

void UShallowWaterRiverComponent::GetBakedWaterSimTextureSampleParameters(FVector& OutSystemPos, FVector2D& OutWorldGridSize, UTexture2D*& OutBakedWaterHeightTexture, UTexture2D*& OutBakedWaterSurfaceTexture, float& OutDepthMax, float& OutVelocityMaxSpeed) const
{
	OutSystemPos = SystemPos;
	OutWorldGridSize = WorldGridSize;
	OutBakedWaterHeightTexture = BakedWaterHeightTexture;
	OutBakedWaterSurfaceTexture = BakedWaterSurfaceTexture;
	OutDepthMax = BakedDepthMax;
	OutVelocityMaxSpeed = BakedVelocityMaxSpeed;
}

void UShallowWaterRiverComponent::SetBakedWaterSimTextureSampleParametersOnMID(UMaterialInstanceDynamic* MID) const
{
	if (MID == nullptr)
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::SetBakedWaterSimTextureSampleParametersOnMID() - MID is null");
		return;
	}

	// Write the baked height + packed textures into the virtual or non-virtual slots to match this component's
	// render path, clearing the unused slots - mirrors SetWaterMIDParameters().
	UTexture2D* EmptyPtr = nullptr;
	if (bUseVirtualTextures)
	{
		MID->SetTextureParameterValue("BakedWaterHeightTexVT", BakedWaterHeightTexture);
		MID->SetTextureParameterValue("BakedWaterSimTexVT", BakedWaterSurfaceTexture);

		MID->SetTextureParameterValue("BakedWaterHeightTex", EmptyPtr);
		MID->SetTextureParameterValue("BakedWaterSimTex", EmptyPtr);
	}
	else
	{
		MID->SetTextureParameterValue("BakedWaterHeightTex", BakedWaterHeightTexture);
		MID->SetTextureParameterValue("BakedWaterSimTex", BakedWaterSurfaceTexture);

		MID->SetTextureParameterValue("BakedWaterHeightTexVT", EmptyPtr);
		MID->SetTextureParameterValue("BakedWaterSimTexVT", EmptyPtr);
	}

	MID->SetVectorParameterValue("BakedWaterSimLocation", SystemPos);
	MID->SetDoubleVectorParameterValue("BakedWaterSimLocationDouble", SystemPos);
	MID->SetVectorParameterValue("BakedWaterSimSize", FVector(WorldGridSize.X, WorldGridSize.Y, 1));

	// Packed-texture decode scalars: depth = R * DepthMax; velXY = (GB - 0.5) * 2 * VelocityMaxSpeed.
	MID->SetScalarParameterValue("BakedWaterDepthMax", BakedDepthMax);
	MID->SetScalarParameterValue("BakedWaterVelocityMaxSpeed", BakedVelocityMaxSpeed);
}

void UShallowWaterRiverComponent::UpdateRenderState()
{
#if WITH_EDITOR
	// The velocity vector arrows exist only in BakedSimWithVelocityVectors and follow the current bake. Recreating the
	// render state rebuilds them, which covers callers that change RenderState or the bake without re-registering the
	// component. On scope exit so the early returns below refresh them too.
	ON_SCOPE_EXIT
	{
		if (IsRegistered())
		{
			MarkRenderStateDirty();
		}
	};
#endif // WITH_EDITOR

	TObjectPtr<UTextureRenderTarget2D> OceanPatchNormalRT = GetSharedFFTOceanPatchNormalRTFromSubsystem(GetWorld());

	if (OceanPatchNormalRT == nullptr)
	{
		// Same routine-bail reasoning as Rebuild(): this return leaves bRenderStateTickInitialize false, so the
		// tick path re-enters here every frame until the ocean patch subsystem has streamed its system in.
		UE_LOGF(LogShallowWater, Verbose, "UShallowWaterRiverComponent::UpdateRenderState() - ocean patch normal RT is not initialized");
		return;
	}

	NormalDetailRT = OceanPatchNormalRT;

	if (BakedSimMaterial == nullptr)
	{
		BakedSimMaterial = LoadObject<UMaterialInstance>(nullptr, TEXT("/WaterAdvanced/Niagara/Materials/SW_Water_Material_River.SW_Water_Material_River"));
	}
	
	// A live sim only exists in the editor: Rebuild() builds the system and creates the render targets the live
	// material samples, and it is WITH_EDITOR. This function is not, so a river left in a live state outside the
	// editor renders as a plain water body rather than showing LiveSimMaterial bound to targets nothing creates.
	// Deciding it here (rather than rewriting RenderState on cook) keeps the authored state intact.
#if WITH_EDITOR
	const bool bUseLiveSimRendering = RenderState == EShallowWaterRenderState::WaterComponentWithLiveSim;
#else
	const bool bUseLiveSimRendering = false;
#endif

	// Defaulted like every other material slot so a newly created river shows it populated and overridable,
	// rather than reading None until someone selects the live state. The property itself is editor-only data,
	// so this neither runs nor cooks outside the editor.
#if WITH_EDITORONLY_DATA
	if (LiveSimMaterial == nullptr)
	{
		LiveSimMaterial = LoadObject<UMaterialInstance>(nullptr, TEXT("/WaterAdvanced/Niagara/Materials/SW_Water_Material_River_LiveSim.SW_Water_Material_River_LiveSim"));
	}
#endif

	if (BakedSimUnderWaterMaterial == nullptr)
	{
		BakedSimUnderWaterMaterial = LoadObject<UMaterialInstance>(nullptr, TEXT("/WaterAdvanced/Materials/M_UnderWater_PostProcess_Volume_SW.M_UnderWater_PostProcess_Volume_SW"));
	}

	if (BakedSimRiverToLakeTransitionMaterial == nullptr)
	{
		BakedSimRiverToLakeTransitionMaterial = LoadObject<UMaterialInstance>(nullptr, TEXT("/WaterAdvanced/Niagara/Materials/SW_Water_Material_River_To_Lake_Transition.SW_Water_Material_River_To_Lake_Transition"));
	}

	if (BakedSimRiverToOceanTransitionMaterial == nullptr)
	{
		BakedSimRiverToOceanTransitionMaterial = LoadObject<UMaterialInstance>(nullptr, TEXT("/WaterAdvanced/Niagara/Materials/SW_Water_Material_River_To_Ocean_Transition.SW_Water_Material_River_To_Ocean_Transition"));
	}
	
	if (SplineRiverMaterial == nullptr)
	{
		SplineRiverMaterial = LoadObject<UMaterialInstance>(nullptr, TEXT("/WaterAdvanced/Niagara/Materials/SW_Water_Material_River_Spline.SW_Water_Material_River_Spline"));
	}

	if (SplineRiverToLakeTransitionMaterial == nullptr)
	{
		SplineRiverToLakeTransitionMaterial = LoadObject<UMaterialInstance>(nullptr, TEXT("/WaterAdvanced/Niagara/Materials/SW_Water_Material_River_To_Lake_Transition_Spline.SW_Water_Material_River_To_Lake_Transition_Spline"));
	}

	if (SplineRiverToOceanTransitionMaterial == nullptr)
	{
		SplineRiverToOceanTransitionMaterial = LoadObject<UMaterialInstance>(nullptr, TEXT("/WaterAdvanced/Niagara/Materials/SW_Water_Material_River_To_Ocean_Transition_Spline.SW_Water_Material_River_To_Ocean_Transition_Spline"));
	}

	if (SplineRiverUnderWaterMaterial == nullptr)
	{
		SplineRiverUnderWaterMaterial = LoadObject<UMaterialInstance>(nullptr, TEXT("/WaterAdvanced/Materials/M_UnderWater_PostProcess_Volume_Spline.M_UnderWater_PostProcess_Volume_Spline"));
	}

	bool bReadBakedSim = ShouldReadBakedSim();
	// BakedSimWithVelocityVectors renders the water exactly as WaterComponentWithBakedSim does; its arrows come from the
	// scene proxy (see CreateSceneProxy()).
	const bool bBakedSimWaterBody = RenderState == EShallowWaterRenderState::WaterComponentWithBakedSim || RenderState == EShallowWaterRenderState::BakedSimWithVelocityVectors;
	bool RenderWaterBody = RenderState == EShallowWaterRenderState::WaterComponent || bBakedSimWaterBody || RenderState == EShallowWaterRenderState::WaterComponentWithLiveSim;
	// WaterComponentWithLiveSim contributes through bUseLiveSimRendering rather than the render state, so the
	// non-editor fallback matches WaterComponent (which asks for no secondary effects) all the way through.
	// BeginPlay() only activates the system when bReadBakedSim, which excludes every live state, so asking an
	// inactive system for secondary effects is inert today - but it would emit them off a simulation that never
	// ran if anything later activates the system at runtime.
	bool RenderSecondary =
		bBakedSimWaterBody ||
		RenderState == EShallowWaterRenderState::BakedSim ||
		RenderState == EShallowWaterRenderState::LiveSim ||
		bUseLiveSimRendering;

	if (RiverSimSystem != nullptr)
	{
		RiverSimSystem->SetVariableVec2(FName("SimRes"), SimRes);

		RiverSimSystem->SetVariableBool(FName("RenderWaterSurface"), !RenderWaterBody);
		RiverSimSystem->SetVariableBool(FName("RenderSecondary"), RenderSecondary);
		RiverSimSystem->SetVariableBool(FName("DebugRenderBottomContour"), RenderState == EShallowWaterRenderState::DebugRenderBottomContour);
		RiverSimSystem->SetVariableBool(FName("DebugRenderFoam"), RenderState == EShallowWaterRenderState::DebugRenderFoam);
		RiverSimSystem->SetVariableBool(FName("ReadCachedSim"), bReadBakedSim);
		
		RiverSimSystem->SetVariableTextureRenderTarget("OceanNormalRT", NormalDetailRT);
		RiverSimSystem->ReinitializeSystem();
	}

	if ((RenderState == EShallowWaterRenderState::BakedSim || bBakedSimWaterBody) && 
		(BakedWaterSurfaceTexture == nullptr || BakedWaterSurfaceTexture->GetSizeX() == 0 || BakedWaterSurfaceTexture->GetSizeY() == 0))
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::UpdateRenderState() - No baked sim to render");		
	}

	for (TSoftObjectPtr<AWaterBody > CurrWaterBody : AllWaterBodies)
	{
		if (!CurrWaterBody.IsLoaded())
		{
			UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::UpdateRenderState() - Water Body Actor is null- skipping setting render state");
			continue;
		}

		TObjectPtr<UWaterBodyRiverComponent> CurrWaterBodyComponent = Cast<UWaterBodyRiverComponent>(CurrWaterBody->GetWaterBodyComponent());

		if (CurrWaterBodyComponent != nullptr)
		{
			CurrWaterBodyComponent->SetVisibility(RenderWaterBody);

			if (bBakedSimWaterBody || bUseLiveSimRendering)
			{
				const bool bLiveSim = bUseLiveSimRendering;

				// LiveSimMaterial is editor-only data, and bLiveSim can only be true where it exists.
				UMaterialInstance* SurfaceMaterial = BakedSimMaterial;
#if WITH_EDITORONLY_DATA
				if (bLiveSim)
				{
					SurfaceMaterial = LiveSimMaterial;
				}
#endif
				CurrWaterBodyComponent->SetWaterMaterial(SurfaceMaterial);
				UMaterialInstanceDynamic* WaterMID = CurrWaterBodyComponent->GetWaterMaterialInstance();
				SetWaterMIDParameters(WaterMID, bLiveSim);

				if (bLiveSim)
				{
					// Neither the underwater volume nor the transition materials have a LiveSim path -
					// M_UnderWater_PostProcess_Volume_SW does not route through MF_ShallowWaterRiver, and there are
					// no LiveSim transition instances - so use the spline set rather than leave a baked one bound
					// against render targets it cannot decode.
					CurrWaterBodyComponent->SetUnderwaterPostProcessMaterial(SplineRiverUnderWaterMaterial);
					CurrWaterBodyComponent->SetLakeTransitionMaterial(SplineRiverToLakeTransitionMaterial);
					CurrWaterBodyComponent->SetOceanTransitionMaterial(SplineRiverToOceanTransitionMaterial);
				}
				else
				{
					CurrWaterBodyComponent->SetUnderwaterPostProcessMaterial(BakedSimUnderWaterMaterial);
					UMaterialInstanceDynamic* UnderWaterMID = CurrWaterBodyComponent->GetUnderwaterPostProcessMaterialInstance();
					SetWaterMIDParameters(UnderWaterMID);

					CurrWaterBodyComponent->SetLakeTransitionMaterial(BakedSimRiverToLakeTransitionMaterial);
					UMaterialInstanceDynamic* WaterLakeTransitionMID = CurrWaterBodyComponent->GetRiverToLakeTransitionMaterialInstance();
					SetWaterMIDParameters(WaterLakeTransitionMID);

					CurrWaterBodyComponent->SetOceanTransitionMaterial(BakedSimRiverToOceanTransitionMaterial);
					UMaterialInstanceDynamic* WaterOceanTransitionMID = CurrWaterBodyComponent->GetRiverToOceanTransitionMaterialInstance();
					SetWaterMIDParameters(WaterOceanTransitionMID);
				}

				UMaterialInstanceDynamic* WaterInfoMID = CurrWaterBodyComponent->GetWaterInfoMaterialInstance();
				if (WaterInfoMID)
				{
					// WaterInfoMID always samples the non-VT slots. Foam now rides in the packed texture's alpha,
					// so there is no separate foam texture to bind. The normal texture is optional (absent when
					// normals are computed at render time).
					//
					// The baked textures are bound even in the live state. Unlike the water material there is no
					// LiveSim instance to swap to here - the Water Info material is authored on the water body and
					// carries no "LiveSim" switch - so it would decode the live targets, whose channel layout and
					// encoding differ (RGBA16F height/depth/velXY versus RGBA8 depth/velXY/foam), with the baked
					// decode. This texture feeds height, depth and flow queries, so stale-but-coherent baked data
					// beats a live target read through the wrong decode.
					UTexture2D* EmptyNormalPtr = nullptr;
					WaterInfoMID->SetTextureParameterValue("BakedWaterHeightTex", BakedWaterHeightTexture);
					WaterInfoMID->SetTextureParameterValue("BakedWaterSimTex", BakedWaterSurfaceTexture);
					WaterInfoMID->SetTextureParameterValue("BakedWaterSimNormalTex", bUseNormalMapVirtualTexture ? BakedWaterSurfaceNormalTexture.Get() : EmptyNormalPtr);
					WaterInfoMID->SetVectorParameterValue("BakedWaterSimLocation", SystemPos);
					WaterInfoMID->SetDoubleVectorParameterValue("BakedWaterSimLocationDouble", SystemPos);
					WaterInfoMID->SetVectorParameterValue("BakedWaterSimSize", FVector(WorldGridSize.X, WorldGridSize.Y, 1));
					WaterInfoMID->SetScalarParameterValue("BakedWaterDepthMax", BakedDepthMax);
					WaterInfoMID->SetScalarParameterValue("BakedWaterVelocityMaxSpeed", BakedVelocityMaxSpeed);
				}
				else
				{
					// Not a timing problem, so there is nothing to wait for: GetWaterInfoMaterialInstance() builds the
					// MID on demand and only returns null when the water body's Water Info material is unset. Retrying
					// would never converge, and would re-run the ReinitializeSystem() above - recycling the whole
					// system instance - every frame for the rest of the session.
					UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::UpdateRenderState() - '%ls' has no Water Info material, leaving its baked sim textures unbound", *GetNameSafe(CurrWaterBody.Get()));
				}
			}
			// WaterComponentWithLiveSim lands here too when bUseLiveSimRendering is false - see above, that is the
			// non-editor fallback to plain water body rendering.
			else if (RenderState == EShallowWaterRenderState::WaterComponent
				|| RenderState == EShallowWaterRenderState::WaterComponentWithLiveSim)
			{
				CurrWaterBodyComponent->SetWaterMaterial(SplineRiverMaterial);
				CurrWaterBodyComponent->SetLakeTransitionMaterial(SplineRiverToLakeTransitionMaterial);
				CurrWaterBodyComponent->SetOceanTransitionMaterial(SplineRiverToOceanTransitionMaterial);
				CurrWaterBodyComponent->SetUnderwaterPostProcessMaterial(SplineRiverUnderWaterMaterial);

#if WITH_EDITOR
				// Water Component mode uses the spline-mesh convex as its collision. A prior heightfield bake
				// suppresses that convex and only EndPlay/BuildCollision ever clear it, so on return here it
				// stays suppressed and the underwater post-process sweep finds no water body. Restore it - the
				// call is a no-op when nothing is suppressed, so untouched water body packages stay clean.
				SetHeightfieldCollisionActive(false);
#endif // WITH_EDITOR
			}

			CurrWaterBodyComponent->SetUseBakedSimulationForQueriesAndPhysics(
				bBakedSimWaterBody || RenderState == EShallowWaterRenderState::BakedSim);

			/*
			// #todo(dmp): I'd prefer if we could set an editor time only static switch to control using baked sims in the material or not
			TArray<FMaterialParameterInfo> OutMaterialParameterInfos;
			TArray<FGuid> Guids;
			WaterMID->GetAllStaticSwitchParameterInfo(OutMaterialParameterInfos, Guids);

			for (FMaterialParameterInfo& MaterialParameterInfo : OutMaterialParameterInfos)
			{
				if (MaterialParameterInfo.Name == "UseBakedSim")
				{
					WaterMID->SetStaticSwitchParameterValueEditorOnly(MaterialParameterInfo, RenderState == EShallowWaterRenderState::WaterComponentWithBakedSim);
				}
			}
			*/			
		}
	}

	bRenderStateTickInitialize = true;
}

void UShallowWaterRiverComponent::SetWaterMIDParameters(UMaterialInstanceDynamic* WaterMID, bool bLiveSim)
{
	if (WaterMID)
	{
		if (bLiveSim)
		{
			// The running simulation writes render targets rather than virtual textures, so the VT slots stay
			// empty regardless of bUseVirtualTextures - there is no feedback or mip residency to manage here.
			// The targets themselves are only created by Rebuild(), so they are null until it has run (and in
			// any non-editor build); binding null simply leaves the material sampling nothing. Height rides the
			// sim target's R channel rather than a separate texture, and the material's "LiveSim" static switch
			// selects the matching decode - the packed-texture scalars below are inert on this path.
			UTexture2D* EmptyPtr = nullptr;

			WaterMID->SetTextureParameterValue("BakedWaterSimTex", BakedWaterSurfaceRT);
			WaterMID->SetTextureParameterValue("BakedWaterSimNormalTex", BakedWaterSurfaceNormalRT);
			WaterMID->SetTextureParameterValue("BakedWaterHeightTex", EmptyPtr);

			WaterMID->SetTextureParameterValue("BakedWaterHeightTexVT", EmptyPtr);
			WaterMID->SetTextureParameterValue("BakedWaterSimTexVT", EmptyPtr);
			WaterMID->SetTextureParameterValue("BakedWaterSimNormalTexVT", EmptyPtr);

			// The painted masks are still baked textures, so they follow the usual VT routing.
			WaterMID->SetTextureParameterValue(bUseVirtualTextures ? "MaterialPaintTextureVT" : "MaterialPaintTexture", MaterialPaintTexture);
			WaterMID->SetTextureParameterValue(bUseVirtualTextures ? "MaterialPaintTexture" : "MaterialPaintTextureVT", EmptyPtr);
		}
		else if (bUseVirtualTextures)
		{
			// Foam is packed into BakedWaterSurfaceTexture's alpha - no separate foam texture to bind.
			WaterMID->SetTextureParameterValue("BakedWaterHeightTexVT", BakedWaterHeightTexture);
			WaterMID->SetTextureParameterValue("BakedWaterSimTexVT", BakedWaterSurfaceTexture);

			UTexture2D *EmptyPtr = nullptr;
			WaterMID->SetTextureParameterValue("BakedWaterHeightTex", EmptyPtr);
			WaterMID->SetTextureParameterValue("BakedWaterSimTex", EmptyPtr);

			if (bUseNormalMapVirtualTexture)
			{
				WaterMID->SetTextureParameterValue("BakedWaterSimNormalTexVT", BakedWaterSurfaceNormalTexture);
				WaterMID->SetTextureParameterValue("BakedWaterSimNormalTex", EmptyPtr);
			}
			else // compute normals in the shader
			{
				WaterMID->SetTextureParameterValue("BakedWaterSimNormalTex", EmptyPtr);
				WaterMID->SetTextureParameterValue("BakedWaterSimNormalTexVT", EmptyPtr);
			}

			// Painted material mask is baked as a VT under bUseVirtualTextures, so bind it through the VT slot.
			WaterMID->SetTextureParameterValue("MaterialPaintTextureVT", MaterialPaintTexture);
			WaterMID->SetTextureParameterValue("MaterialPaintTexture", EmptyPtr);
		}
		else
		{
			UTexture2D *EmptyPtr = nullptr;

			WaterMID->SetTextureParameterValue("BakedWaterHeightTex", BakedWaterHeightTexture);
			WaterMID->SetTextureParameterValue("BakedWaterSimTex", BakedWaterSurfaceTexture);
			// Normal texture is optional: bound when baked, cleared when normals are computed at render time.
			WaterMID->SetTextureParameterValue("BakedWaterSimNormalTex", bUseNormalMapVirtualTexture ? BakedWaterSurfaceNormalTexture.Get() : EmptyPtr);

			WaterMID->SetTextureParameterValue("BakedWaterHeightTexVT", EmptyPtr);
			WaterMID->SetTextureParameterValue("BakedWaterSimTexVT", EmptyPtr);
			WaterMID->SetTextureParameterValue("BakedWaterSimNormalTexVT", EmptyPtr);

			WaterMID->SetTextureParameterValue("MaterialPaintTexture", MaterialPaintTexture);
			WaterMID->SetTextureParameterValue("MaterialPaintTextureVT", EmptyPtr);
		}

		// Packed-texture decode scalars: depth = R * DepthMax; velXY = (GB - 0.5) * 2 * VelocityMaxSpeed.
		WaterMID->SetScalarParameterValue("BakedWaterDepthMax", BakedDepthMax);
		WaterMID->SetScalarParameterValue("BakedWaterVelocityMaxSpeed", BakedVelocityMaxSpeed);


		WaterMID->SetVectorParameterValue("BakedWaterSimLocation", SystemPos);
		WaterMID->SetDoubleVectorParameterValue("BakedWaterSimLocationDouble", SystemPos);
		WaterMID->SetVectorParameterValue("BakedWaterSimSize", FVector(WorldGridSize.X, WorldGridSize.Y, 1));

		WaterMID->SetTextureParameterValue("NormalDetailTex", NormalDetailRT);

		WaterMID->SetScalarParameterValue("BakedWaterSimDx", SimDx);		

		WaterMID->SetVectorParameterValue("SimRes", FVector(SimRes.X, SimRes.Y, 0));

		// Note: the painted material mask (MaterialPaintTexture / ...VT) is bound in the VT/non-VT branches
		// above. It shares the baked sim transform (BakedWaterSimLocation / BakedWaterSimSize), so it needs
		// no extra transform params here.
	}
	else
	{
		UE_LOGF(LogShallowWater, Warning, "UShallowWaterRiverComponent::UpdateRenderState() - Water Component MID is null");
		return;
	}
}

#if WITH_EDITOR
namespace UE::ShallowWaterRiver::Private
{
	/** Height, in cm, the vectors are lifted above the baked water surface so they do not z-fight with it. */
	constexpr float VelocityVectorSurfaceOffset = 5.f;

	/** Arrowhead length as a fraction of the vector length. */
	constexpr float VelocityVectorHeadFraction = 0.3f;

	/** Angle between the arrowhead barbs and the shaft. */
	constexpr float VelocityVectorHeadAngleDegrees = 25.f;

	/** Screen-space line thickness, in pixels. */
	constexpr float VelocityVectorThickness = 2.f;

	/** Padding, in cm, that keeps the bounds from collapsing to zero height over flat water. */
	constexpr double VelocityVectorBoundsPadding = 1.;

	/** Draws the BakedSimWithVelocityVectors arrows from line vertices the component built on the game thread. */
	class FShallowWaterVelocityVectorSceneProxy final : public FPrimitiveSceneProxy
	{
	public:
		virtual SIZE_T GetTypeHash() const override
		{
			static size_t UniquePointer;
			return reinterpret_cast<size_t>(&UniquePointer);
		}

		FShallowWaterVelocityVectorSceneProxy(const UShallowWaterRiverComponent* InComponent, TSharedRef<const TArray<FVector>, ESPMode::ThreadSafe> InLineVertices)
			: FPrimitiveSceneProxy(InComponent)
			, LineVertices(MoveTemp(InLineVertices))
			, Color(InComponent->VelocityVectorColor)
		{
			bWillEverBeLit = false;
		}

		virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override
		{
			QUICK_SCOPE_CYCLE_COUNTER(STAT_ShallowWaterVelocityVectorSceneProxy_GetDynamicMeshElements);

			const TArray<FVector>& Vertices = *LineVertices;
			for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
			{
				if (VisibilityMap & (1 << ViewIndex))
				{
					FPrimitiveDrawInterface* PDI = Collector.GetPDI(ViewIndex);
					const uint8 DepthPriorityGroup = GetDepthPriorityGroup(Views[ViewIndex]);
					for (int32 VertexIndex = 0; VertexIndex + 1 < Vertices.Num(); VertexIndex += 2)
					{
						PDI->DrawLine(Vertices[VertexIndex], Vertices[VertexIndex + 1], Color, DepthPriorityGroup, VelocityVectorThickness, /*DepthBias*/ 0.f, /*bScreenSpace*/ true);
					}
				}
			}
		}

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			// Scene captures are skipped: the arrows write depth, and the river's bottom captures record scene depth.
			FPrimitiveViewRelevance Result;
			Result.bDrawRelevance = IsShown(View) && !View->bIsSceneCapture;
			Result.bDynamicRelevance = true;
			Result.bShadowRelevance = false;
			Result.bEditorPrimitiveRelevance = UseEditorCompositing(View);
			return Result;
		}

		virtual uint32 GetMemoryFootprint() const override
		{
			return sizeof(*this) + GetAllocatedSize();
		}

		uint32 GetAllocatedSize() const
		{
			return FPrimitiveSceneProxy::GetAllocatedSize() + LineVertices->GetAllocatedSize();
		}

	private:
		TSharedRef<const TArray<FVector>, ESPMode::ThreadSafe> LineVertices;
		FLinearColor Color;
	};
}

void UShallowWaterRiverComponent::RebuildVelocityVectorLines()
{
	using namespace UE::ShallowWaterRiver::Private;

	VelocityVectorLineVertices.Reset();
	VelocityVectorBounds = FBox(ForceInit);

	if (RenderState != EShallowWaterRenderState::BakedSimWithVelocityVectors || BakedSim == nullptr)
	{
		return;
	}

	// Read the CPU-side bake (the same data queries and collision use) rather than the baked textures, which may be
	// virtual or not yet streamed in, and whose 8-bit velocity is coarser than the sim grid's half floats.
	const UShallowWaterSimulationDataBase* SimData = BakedSim->BakedSimulationData;
	if (SimData == nullptr || !SimData->HasValidData())
	{
		return;
	}

	// A UPROPERTY clamp only binds the Details panel; Python or C++ can still write 0, which would never advance.
	const int32 Stride = FMath::Max(VelocityVectorStride, 1);
	const double CellSize = FMath::Min(SimData->Size.X / SimData->NumCells.X, SimData->Size.Y / SimData->NumCells.Y);
	const double LengthMultiplier = FMath::Max(VelocityVectorLengthMultiplier, 0.f);
	const double NormalizedLength = CellSize * Stride * LengthMultiplier;
	const double HeadCos = FMath::Cos(FMath::DegreesToRadians(VelocityVectorHeadAngleDegrees));
	const double HeadSin = FMath::Sin(FMath::DegreesToRadians(VelocityVectorHeadAngleDegrees));

	// Samples sit at block centers, but a stride wider than the grid would start past its far edge and draw nothing,
	// so a narrow axis falls back to its middle cell.
	const int32 StartX = FMath::Min(Stride / 2, (SimData->NumCells.X - 1) / 2);
	const int32 StartY = FMath::Min(Stride / 2, (SimData->NumCells.Y - 1) / 2);

	// One arrow per Stride x Stride block of cells, as three segments: the shaft, centered on its sample, and the two
	// barbs of the head. The sim grid is axis aligned and its velocity is in cm/s, so a non-normalized arrow at a
	// multiplier of 1 spans the distance the water covers in one second.
	TArray<FVector> LineVertices;
	LineVertices.Reserve((SimData->NumCells.X / Stride + 1) * (SimData->NumCells.Y / Stride + 1) * 6);
	for (int32 Y = StartY; Y < SimData->NumCells.Y; Y += Stride)
	{
		for (int32 X = StartX; X < SimData->NumCells.X; X += Stride)
		{
			const FIntVector2 Index(X, Y);

			FVector Velocity = FVector::ZeroVector;
			float Height = 0.f;
			float Depth = 0.f;
			SimData->QueryShallowWaterSimulationAtIndex(Index, Velocity, Height, Depth);
			if (Depth < VelocityVectorMinDepth)
			{
				continue;
			}

			const FVector2D Velocity2D(Velocity.X, Velocity.Y);
			const double Speed = Velocity2D.Size();
			if (Speed <= UE_KINDA_SMALL_NUMBER)
			{
				continue;
			}

			const FVector2D Direction = Velocity2D / Speed;
			const double Length = bNormalizeVelocityVectors ? NormalizedLength : Speed * LengthMultiplier;
			if (Length <= UE_KINDA_SMALL_NUMBER)
			{
				continue;
			}

			FVector Position = SimData->IndexToWorld(Index);
			Position.Z = Height + VelocityVectorSurfaceOffset;

			const FVector Shaft = FVector(Direction.X, Direction.Y, 0.) * Length;
			const FVector Tail = Position - Shaft * 0.5;
			const FVector Tip = Position + Shaft * 0.5;

			// The barbs point back from the tip, rotated off the shaft by the head angle either way within the surface.
			const double HeadLength = Length * VelocityVectorHeadFraction;
			const FVector BarbLeft(-(Direction.X * HeadCos - Direction.Y * HeadSin), -(Direction.X * HeadSin + Direction.Y * HeadCos), 0.);
			const FVector BarbRight(-(Direction.X * HeadCos + Direction.Y * HeadSin), -(-Direction.X * HeadSin + Direction.Y * HeadCos), 0.);

			LineVertices.Add(Tail);
			LineVertices.Add(Tip);
			LineVertices.Add(Tip);
			LineVertices.Add(Tip + BarbLeft * HeadLength);
			LineVertices.Add(Tip);
			LineVertices.Add(Tip + BarbRight * HeadLength);
		}
	}

	if (LineVertices.IsEmpty())
	{
		return;
	}

	// The reserve assumes every sample is wet; drop the slack before the proxy holds the array for the state's lifetime.
	LineVertices.Shrink();
	VelocityVectorBounds = FBox(LineVertices).ExpandBy(VelocityVectorBoundsPadding);
	VelocityVectorLineVertices = MakeShared<const TArray<FVector>, ESPMode::ThreadSafe>(MoveTemp(LineVertices));
}

void UShallowWaterRiverComponent::CreateRenderState_Concurrent(FRegisterComponentContext* Context)
{
	// Rebuilt here, once per render state, so the bounds update and the proxy that Super creates both see the current
	// state, bake, and options, while transform-only bounds updates reuse the cache.
	RebuildVelocityVectorLines();

	Super::CreateRenderState_Concurrent(Context);
}

FPrimitiveSceneProxy* UShallowWaterRiverComponent::CreateSceneProxy()
{
	// Only BakedSimWithVelocityVectors draws anything of its own; every other state renders through the water bodies
	// and the Niagara system, and keeps the proxy-less component it always had.
	if (VelocityVectorLineVertices.IsValid())
	{
		return new UE::ShallowWaterRiver::Private::FShallowWaterVelocityVectorSceneProxy(this, VelocityVectorLineVertices.ToSharedRef());
	}

	return nullptr;
}

FBoxSphereBounds UShallowWaterRiverComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	// The arrows are built in world space, so their bounds ignore LocalToWorld. Other states keep the base bounds.
	if (VelocityVectorBounds.IsValid)
	{
		return FBoxSphereBounds(VelocityVectorBounds);
	}

	return Super::CalcBounds(LocalToWorld);
}

FBox UShallowWaterRiverComponent::GetStreamingBounds() const
{
	// The arrows are a visualization, so they must not move the actor between World Partition streaming cells.
	return Super::CalcBounds(GetComponentTransform()).GetBox();
}
#endif // WITH_EDITOR

AShallowWaterRiver::AShallowWaterRiver(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ShallowWaterRiverComponent = CreateDefaultSubobject<UShallowWaterRiverComponent>(TEXT("ShallowWaterRiverComponent"));
	RootComponent = ShallowWaterRiverComponent;

	PrimaryActorTick.bCanEverTick = true;
	SetHidden(false);
}

