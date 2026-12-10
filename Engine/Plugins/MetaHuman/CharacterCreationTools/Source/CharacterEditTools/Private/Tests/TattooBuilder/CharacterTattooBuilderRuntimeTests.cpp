// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include <atomic>

#include "CharacterTattooBuilderTestUtils.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/Float16Color.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "TextureResource.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderGPUCompositor.h"
#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderGPUPicker.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITOR
#include "Editor.h"
#include "TextureCompiler.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif
#endif

/**
 * The tool without a host, as a game would use it. Runs in -game (UnrealEditor-Cmd ... -game, uncooked, GIsEditor
 * false) and in the editor, where it asserts the same outputs and logs GIsEditor. GIsTransacting exists only with editor-only data
 * (the -game run of the editor binary); a cooked/Game build has no transaction system at all.
 * Further case: TraceSkin without host components (the reference pose in reference space, bPosed false; a component without CPU skin data =
 * the reference pose through its transform with a one-time warning), on the CPU picker and on the GPU picker when it is available.
 * Offline case: ValidateStateForAssembly and GenerateOutputsForState on the GPU without a live tool or editor service give the
 * live tool's maps (same state, body and resolution) and refuse an unsupported body with a reason; in -game no transaction is opened.
 */
namespace UE::CharacterEditTools::Tattoo::Tests::RuntimeTests
{
	const FName SyntheticBodyId = TEXT("SyntheticBody");

	/** Counts log lines containing InNeedle while alive (any thread). */
	class FScopedLogCounter final : public FOutputDevice
	{
	public:
		explicit FScopedLogCounter(const TCHAR* InNeedle)
			: Needle(InNeedle)
		{
			GLog->AddOutputDevice(this);
		}

		virtual ~FScopedLogCounter() override
		{
			GLog->RemoveOutputDevice(this);
		}

		virtual void Serialize(const TCHAR* InMessage, ELogVerbosity::Type InVerbosity, const FName& InCategory) override
		{
			if (InMessage && FCString::Strifind(InMessage, *Needle))
			{
				Count.fetch_add(1);
			}
		}

		virtual bool CanBeUsedOnAnyThread() const override
		{
			return true;
		}

		virtual bool CanBeUsedOnMultipleThreads() const override
		{
			return true;
		}

		int32 Get() const
		{
			return Count.load();
		}

	private:
		FString Needle;
		std::atomic<int32> Count{ 0 };
	};

	/** Number of pixels with a non-zero coverage (alpha) in the colour map; -1 when the target can't be read. */
	int64 CountCoveredPixels(UTextureRenderTarget2D* InTarget)
	{
		FTextureRenderTargetResource* Resource = InTarget ? InTarget->GameThread_GetRenderTargetResource() : nullptr;
		TArray<FFloat16Color> Pixels;
		if (!Resource || !UE::CharacterEditTools::Tattoo::OutputReadback::ReadTattooOutputFloat16(Resource, Pixels) || Pixels.Num() != InTarget->SizeX * InTarget->SizeY)
		{
			return -1;
		}
		int64 Covered = 0;
		for (const FFloat16Color& Pixel : Pixels)
		{
			Covered += Pixel.A.GetFloat() > 0.0f ? 1 : 0;
		}
		return Covered;
	}

	const FCharacterTattooBuilderSurfaceOutput* FindOutput(const TArray<FCharacterTattooBuilderSurfaceOutput>& InOutputs, FName InSurface)
	{
		return InOutputs.FindByPredicate([InSurface](const FCharacterTattooBuilderSurfaceOutput& InOutput) { return InOutput.Surface == InSurface; });
	}

	/** Pixels of a render target (Float16); false when it can't be read. */
	bool ReadRenderTargetPixels(UTextureRenderTarget2D* InTarget, TArray<FFloat16Color>& OutPixels)
	{
		FTextureRenderTargetResource* Resource = InTarget ? InTarget->GameThread_GetRenderTargetResource() : nullptr;
		OutPixels.Reset();
		return Resource && UE::CharacterEditTools::Tattoo::OutputReadback::ReadTattooOutputFloat16(Resource, OutPixels) && OutPixels.Num() == int32(InTarget->SizeX * InTarget->SizeY);
	}

	/**
	 * The assembly statics against InTool's live maps in the runtime run. InTool holds the recipe on InBodyId; the offline request
	 * gets the same state, body and resolution and the GPU backend. Then an unsupported body is refused by both statics with a reason.
	 */
	void RunOfflineCase(FAutomationTestBase& InTest, TNotNull<UCharacterTattooBuilderConfig*> InConfig, TNotNull<UCharacterEditTattooBuilderTool*> InTool, FName InBodyId)
	{
		constexpr int32 Resolution = 1024;
		FText Error;
		TArray<FCharacterTattooBuilderSurfaceOutput> Live;
		if (!InTest.TestTrue(FString::Printf(TEXT("Offline: the live GenerateOutputs(%d) to compare with (%s)"), Resolution, *Error.ToString()),
			InTool->GenerateOutputs(Resolution, nullptr, Live, Error)))
		{
			return;
		}

		FCharacterTattooBuilderOfflineRequest Request;
		Request.Config = InConfig;
		Request.State = InTool->GetState();
		Request.BodyId = InBodyId;
		Request.Resolution = Resolution;
		Request.CompositorBackend = ECharacterTattooBuilderBackend::GPU;
		FText Reason;
		InTest.TestTrue(FString::Printf(TEXT("Offline: ValidateStateForAssembly accepts the recipe on %s (%s)"), *InBodyId.ToString(), *Reason.ToString()),
			UCharacterEditTattooBuilderTool::ValidateStateForAssembly(Request, Reason));
		TArray<FCharacterTattooBuilderSurfaceOutput> Offline;
		const double Start = FPlatformTime::Seconds();
		const bool bGenerated = UCharacterEditTattooBuilderTool::GenerateOutputsForState(Request, Offline, Error);
		const double Ms = 1000.0 * (FPlatformTime::Seconds() - Start);
		if (!InTest.TestTrue(FString::Printf(TEXT("Offline: GenerateOutputsForState(%d, GPU) succeeds without a live tool (%s)"), Resolution, *Error.ToString()), bGenerated))
		{
			return;
		}
		InTest.AddInfo(FString::Printf(TEXT("Offline: GenerateOutputsForState(%d, GPU) %.1f ms (transient tool, synchronous)."), Resolution, Ms));
		for (const FCharacterTattooBuilderSurfaceOutput& LiveOutput : Live)
		{
			const FCharacterTattooBuilderSurfaceOutput* OfflineOutput = FindOutput(Offline, LiveOutput.Surface);
			if (!InTest.TestNotNull(FString::Printf(TEXT("Offline: a %s output"), *LiveOutput.Surface.ToString()), OfflineOutput))
			{
				continue;
			}
			InTest.TestEqual(FString::Printf(TEXT("Offline: %s has content like the live map"), *LiveOutput.Surface.ToString()), OfflineOutput->bHasContent, LiveOutput.bHasContent);
			for (const TPair<UTextureRenderTarget2D*, UTextureRenderTarget2D*>& Targets : { TPair<UTextureRenderTarget2D*, UTextureRenderTarget2D*>(LiveOutput.Color, OfflineOutput->Color),
				TPair<UTextureRenderTarget2D*, UTextureRenderTarget2D*>(LiveOutput.Alpha, OfflineOutput->Alpha) })
			{
				TArray<FFloat16Color> A;
				TArray<FFloat16Color> B;
				if (!Targets.Key || !Targets.Value)
				{
					InTest.TestEqual(FString::Printf(TEXT("Offline: %s has the same targets as the live map"), *LiveOutput.Surface.ToString()), Targets.Key == nullptr, Targets.Value == nullptr);
					continue;
				}
				const FString What = FString::Printf(TEXT("Offline: %s %s"), *LiveOutput.Surface.ToString(), Targets.Key == LiveOutput.Color ? TEXT("colour") : TEXT("alpha"));
				if (!InTest.TestTrue(FString::Printf(TEXT("%s reads back at %d"), *What, Resolution), ReadRenderTargetPixels(Targets.Key, A) && ReadRenderTargetPixels(Targets.Value, B)
					&& A.Num() == B.Num()))
				{
					continue;
				}
				double Sum = 0.0;
				float Max = 0.f;
				int64 Covered = 0;
				for (int32 Index = 0; Index < A.Num(); ++Index)
				{
					const FLinearColor X = A[Index].GetFloats();
					const FLinearColor Y = B[Index].GetFloats();
					for (const float Delta : { X.R - Y.R, X.G - Y.G, X.B - Y.B, X.A - Y.A })
					{
						Sum += FMath::Abs(Delta);
						Max = FMath::Max(Max, FMath::Abs(Delta));
					}
					Covered += Y.A > 0.f ? 1 : 0;
				}
				const double Mean = Sum / (4.0 * FMath::Max(1, A.Num()));
				InTest.AddInfo(FString::Printf(TEXT("%s: mean %.5f, max %.5f vs the live map (%lld covered texels)."), *What, Mean, Max, Covered));
				InTest.TestTrue(FString::Printf(TEXT("%s equals the live map (mean %.5f <= 1/255)"), *What, Mean), Mean <= 1.0 / 255.0);
			}
		}

		// An unsupported body: as a Transfer surface, Body has surface data for the synthetic body only, so another body cannot carry
		// its UV layers. Both statics refuse with the tool's reason, nothing is generated.
		UCharacterTattooBuilderConfig* const SourceConfig = InConfig;
		const TStrongObjectPtr<UCharacterTattooBuilderConfig> TransferConfig(DuplicateObject<UCharacterTattooBuilderConfig>(SourceConfig, GetTransientPackage()));
		TransferConfig->Surfaces[0].UVMode = ECharacterTattooBuilderUVMode::Transfer;
		Request.Config = TransferConfig.Get();
		Request.BodyId = TEXT("NoSuchBody");
		FText BodyReason;
		InTest.TestFalse(TEXT("Offline: ValidateStateForAssembly refuses an unsupported body"), UCharacterEditTattooBuilderTool::ValidateStateForAssembly(Request, BodyReason));
		InTest.TestFalse(FString::Printf(TEXT("Offline: ... with a reason ('%s')"), *BodyReason.ToString()), BodyReason.IsEmpty());
		TArray<FCharacterTattooBuilderSurfaceOutput> Refused;
		FText RefusedError;
		InTest.TestFalse(TEXT("Offline: GenerateOutputsForState refuses it too"), UCharacterEditTattooBuilderTool::GenerateOutputsForState(Request, Refused, RefusedError));
		InTest.TestTrue(FString::Printf(TEXT("Offline: ... with a reason and no outputs ('%s')"), *RefusedError.ToString()), !RefusedError.IsEmpty() && Refused.IsEmpty());
	}

	/** The compositor factory's log line when it falls back from the GPU backend (CharacterTattooBuilderCompositorFactory.cpp). */
	const TCHAR* const CpuFallbackLog = TEXT("the GPU compositor is not available on this RHI; using the CPU compositor");

	/** The picker's one-time warning when a host component has no CPU skin data (CharacterTattooBuilderPosedPositions.cpp). */
	const TCHAR* const ReferencePoseWarning = TEXT("is picked on its reference pose (not posed)");

	/** A host-less tool on InConfig and its synthetic body (the cases below make their own). */
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> MakeRuntimeTool(FAutomationTestBase& InTest, TNotNull<UCharacterTattooBuilderConfig*> InConfig, const TCHAR* InToolName)
	{
		TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>(GetTransientPackage()));
		FCharacterTattooBuilderToolInitParams Params;
		Params.Config = InConfig;
		Params.ToolName = InToolName;
		Tool->Initialize(Params);
		FText Error;
		InTest.TestTrue(FString::Printf(TEXT("%s: SetBody(SyntheticBody) (%s)"), InToolName, *Error.ToString()), Tool->SetBody(SyntheticBodyId, Error));
		return Tool;
	}

	/**
	 * TraceSkin without a host, across the synthetic grid from both sides, on picker backend InBackend. Without skin components the hit
	 * is on the reference pose in reference space (bPosed false); a component without CPU skin data (no mesh: no render
	 * data, no mesh object) picks the reference pose through the component's transform, still bPosed false, with a one-time warning.
	 */
	void RunTraceSkinReferenceCase(FAutomationTestBase& InTest, TNotNull<UCharacterTattooBuilderConfig*> InConfig, TNotNull<const UCharacterTattooBuilderSurfaceData*> InBodyData, ECharacterTattooBuilderBackend InBackend)
	{
		const FString What = FString::Printf(TEXT("TraceSkin (%s picker)"), *UEnum::GetValueAsString(InBackend));
		FBox Bounds(ForceInit);
		for (const FVector3f& Position : InBodyData->Positions)
		{
			Bounds += FVector(Position);
		}
		if (!InTest.TestTrue(FString::Printf(TEXT("%s: the synthetic surface has reference positions"), *What), Bounds.IsValid != 0))
		{
			return;
		}
		// The synthetic grid lies in XY with +Z normals.
		const FVector Center = Bounds.GetCenter();
		const FVector FrontOrigin(Center.X, Center.Y, Bounds.Max.Z + 100.0);
		const FVector BackOrigin(Center.X, Center.Y, Bounds.Min.Z - 100.0);

		const TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = MakeRuntimeTool(InTest, InConfig, TEXT("TattooBuilderRuntimeTrace"));
		ON_SCOPE_EXIT
		{
			Tool->Shutdown();
		};
		FText Error;
		const bool bBackend = Tool->SetPickerBackend(InBackend, Error);
		if (!InTest.TestTrue(FString::Printf(TEXT("%s: SetPickerBackend"), *What), bBackend && Error.IsEmpty()))
		{
			InTest.AddError(FString::Printf(TEXT("%s: %s"), *What, *Error.ToString()));
			return;
		}

		const double FrontStart = FPlatformTime::Seconds();
		const FCharacterTattooBuilderSurfaceHit Front = Tool->TraceSkin(FrontOrigin, FVector(0.0, 0.0, -1.0));
		const double FrontMs = (FPlatformTime::Seconds() - FrontStart) * 1000.0;
		InTest.AddInfo(FString::Printf(TEXT("%s: front hit %d on '%s' triangle %d at %s, posed %d, UV %s, %.2f ms (first trace)."), *What, Front.bHit, *Front.Surface.ToString(),
			Front.Triangle, *Front.WorldPosition.ToCompactString(), Front.bPosed, *Front.UV.ToString(), FrontMs));
		if (!InTest.TestTrue(FString::Printf(TEXT("%s: the ray from the front hits the Body"), *What), Front.bHit && Front.Surface == BodySurface))
		{
			return;
		}
		InTest.TestFalse(FString::Printf(TEXT("%s: no skin components = the reference pose (bPosed false)"), *What), Front.bPosed);
		InTest.TestTrue(FString::Printf(TEXT("%s: reference space (inside the synthetic surface bounds)"), *What),
			Bounds.ExpandBy(0.01).IsInside(Front.WorldPosition));
		InTest.TestEqual(FString::Printf(TEXT("%s: distance along the ray"), *What), Front.Distance, FrontOrigin.Z - Front.WorldPosition.Z, 1.e-3);
		InTest.TestTrue(FString::Printf(TEXT("%s: the normal faces the ray"), *What), Front.WorldNormal.Z > 0.0);
		InTest.TestTrue(FString::Printf(TEXT("%s: the Body hit has an authoring UV"), *What), Front.UV.X >= 0.0 && Front.UV.X <= 1.0 && Front.UV.Y >= 0.0 && Front.UV.Y <= 1.0);

		const FCharacterTattooBuilderSurfaceHit Back = Tool->TraceSkin(BackOrigin, FVector(0.0, 0.0, 1.0));
		InTest.TestTrue(FString::Printf(TEXT("%s: the ray from the back hits the Body"), *What), Back.bHit && Back.Surface == BodySurface && !Back.bPosed);
		const FCharacterTattooBuilderSurfaceHit Away = Tool->TraceSkin(FrontOrigin, FVector(0.0, 0.0, 1.0));
		InTest.TestFalse(FString::Printf(TEXT("%s: a ray away from the body misses"), *What), Away.bHit);

		// A host component without CPU skin data: the reference pose through its transform (world), bPosed false, warned once.
		InTest.AddExpectedMessagePlain(ReferencePoseWarning, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, /*Occurrences: any*/ 0);
		FScopedLogCounter Warnings(ReferencePoseWarning);
		const TStrongObjectPtr<USkeletalMeshComponent> Component(NewObject<USkeletalMeshComponent>(GetTransientPackage()));
		const FVector Offset(31.0, -17.0, 9.0);
		Component->SetWorldLocation(Offset);
		Component->UpdateComponentToWorld();
		TMap<FName, TWeakObjectPtr<USkinnedMeshComponent>> Components;
		Components.Add(BodySurface, Component.Get());
		Tool->SetSkinComponents(Components);
		const FCharacterTattooBuilderSurfaceHit Moved = Tool->TraceSkin(FrontOrigin + Offset, FVector(0.0, 0.0, -1.0));
		const FCharacterTattooBuilderSurfaceHit MovedAgain = Tool->TraceSkin(FrontOrigin + Offset, FVector(0.0, 0.0, -1.0));
		InTest.AddInfo(FString::Printf(TEXT("%s: with a component without CPU skin data: hit %d at %s, posed %d; %d reference-pose warnings."), *What, Moved.bHit,
			*Moved.WorldPosition.ToCompactString(), Moved.bPosed, Warnings.Get()));
		InTest.TestTrue(FString::Printf(TEXT("%s: without CPU skin data the Body is still hit, on the reference pose (bPosed false)"), *What),
			Moved.bHit && Moved.Surface == BodySurface && !Moved.bPosed);
		InTest.TestTrue(FString::Printf(TEXT("%s: ... through the component's transform"), *What), Moved.bHit && Moved.WorldPosition.Equals(Front.WorldPosition + Offset, 0.01));
		InTest.TestTrue(FString::Printf(TEXT("%s: a second trace gives the same hit"), *What), MovedAgain.bHit && MovedAgain.WorldPosition.Equals(Moved.WorldPosition, 1.e-4));
		InTest.TestEqual(FString::Printf(TEXT("%s: the reference-pose warning is logged once"), *What), Warnings.Get(), 1);
		Tool->SetSkinComponents({});
	}
}

/** NonNullRHI: this test needs the GPU compositor (the CPU fallback reads editor-only texture data), so -nullrhi runs skip it explicitly. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderRuntimeGameTest, "CharacterCreationTools.TattooBuilder.Runtime.Game",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderRuntimeGameTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::RuntimeTests;

	const bool bGame = !GIsEditor;
	AddInfo(FString::Printf(TEXT("GIsEditor = %s (%s run)."), GIsEditor ? TEXT("true") : TEXT("false"), bGame ? TEXT("-game") : TEXT("editor")));
	if (bGame)
	{
#if WITH_EDITORONLY_DATA
		TestFalse(TEXT("-game: GIsTransacting is false"), GIsTransacting);
#endif
		TestNull(TEXT("-game: no transaction buffer (GUndo)"), GUndo);
#if WITH_EDITOR
		TestNull(TEXT("-game: no editor engine (GEditor)"), GEditor);
#endif
	}

	// The test is NonNullRHI: a renderer without the GPU compositor (no SM5 compute) or a forced CPU backend is a failure, never a pass.
	if (!TestTrue(TEXT("The GPU compositor is available on this RHI (B10 must not fall back to the CPU backend, which reads editor-only texture data)"),
		FCharacterTattooBuilderGPUCompositor::IsAvailable()))
	{
		return false;
	}

	// Config and geometry are transient test fixtures; only the fallback artwork texture comes from /Engine.
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> BodyData(MakeGridSurfaceData(24, 24, 1.0f, false, TEXT("runtime-body")));
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> FaceData(MakeGridSurfaceData(12, 12, 0.8f, false, TEXT("runtime-face")));
	// Away from the Body grid (both lie in the XY plane at the origin), so a ray at the Body hits only the Body.
	for (FVector3f& Position : FaceData->Positions)
	{
		Position.X += 1000.f;
	}
	TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeTestConfig());
	Config->Surfaces[0].UVMode = ECharacterTattooBuilderUVMode::Native;
	Config->Surfaces[0].SurfaceData.Add(SyntheticBodyId, BodyData.Get());
	Config->Surfaces[1].SurfaceData.Add(NAME_None, FaceData.Get());
	Config->Quality.CompositorBackend = ECharacterTattooBuilderBackend::GPU;
	TestTrue(TEXT("config has a Body surface"), Config->FindSurface(BodySurface) != nullptr);
	TestTrue(TEXT("config has a Face surface"), Config->FindSurface(FaceSurface) != nullptr);
	TestTrue(TEXT("Body is a Native synthetic surface"), Config->FindSurface(BodySurface)->UVMode == ECharacterTattooBuilderUVMode::Native);
	TestTrue(TEXT("Face is a Native synthetic surface"), Config->FindSurface(FaceSurface)->UVMode == ECharacterTattooBuilderUVMode::Native);
	TestTrue(TEXT("synthetic Body surface data resolves at runtime"), Config->FindSurface(BodySurface)->SurfaceData.Find(SyntheticBodyId) != nullptr);
	AddInfo(FString::Printf(TEXT("Synthetic Body surface data: revision %s, %d geometry triangles."), *BodyData->Revision, BodyData->GetNumTriangles()));

	// TraceSkin on the reference pose; each case makes its own tool.
	{
		TArray<ECharacterTattooBuilderBackend> Backends = { ECharacterTattooBuilderBackend::CPU };
		if (FCharacterTattooBuilderGPUPicker::IsAvailable())
		{
			Backends.Add(ECharacterTattooBuilderBackend::GPU);
		}
		else
		{
			AddWarning(TEXT("The GPU skin picker is not available on this RHI; TraceSkin is checked on the CPU picker only."));
		}
		for (const ECharacterTattooBuilderBackend Backend : Backends)
		{
			RunTraceSkinReferenceCase(*this, Config.Get(), BodyData.Get(), Backend);
		}
	}

	// No preset assets are needed; the fallback texture below is engine content.
	TArray<UTexture2D*> Artworks;
	for (const FCharacterTattooBuilderPreset& Preset : Config->Presets)
	{
		if (UTexture2D* Texture = Preset.Texture.LoadSynchronous(); Texture && !Texture->IsCurrentlyVirtualTextured())
		{
			Artworks.Add(Texture);
		}
		if (Artworks.Num() == 4)
		{
			break;
		}
	}
	if (Artworks.IsEmpty())
	{
		UTexture2D* Fallback = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture"));
		if (!TestNotNull(TEXT("an artwork texture loads"), Fallback))
		{
			return false;
		}
		Artworks.Add(Fallback);
	}
#if WITH_EDITOR
	// Uncooked runs build textures asynchronously (DDC); the GPU would sample the placeholder until they finish.
	{
		TArray<UTexture*> ToFinish;
		for (UTexture2D* Texture : Artworks)
		{
			ToFinish.Add(Texture);
		}
		FTextureCompilingManager::Get().FinishCompilation(ToFinish);
	}
#endif

	// The tool without a host: no asset, no materials, no editor services. Every compositor it makes must be the GPU one.
	FScopedLogCounter CpuFallback(CpuFallbackLog);
	const TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>(GetTransientPackage()));
	FCharacterTattooBuilderToolInitParams Params;
	Params.Config = Config.Get();
	Params.ToolName = TEXT("TattooBuilderRuntime");
	Params.BodyId = NAME_None;
	Tool->Initialize(Params);
	AddInfo(FString::Printf(TEXT("Synthetic config Quality.CompositorBackend = %s; the test forces GPU."), *UEnum::GetValueAsString(Config->Quality.CompositorBackend)));
	{
		FText BackendError;
		const bool bBackendSet = Tool->SetCompositorBackend(ECharacterTattooBuilderBackend::GPU, BackendError);
		if (!TestTrue(FString::Printf(TEXT("SetCompositorBackend(GPU) (%s)"), *BackendError.ToString()), bBackendSet))
		{
			Tool->Shutdown();
			return false;
		}
	}
	TestTrue(TEXT("Initialize keeps the synthetic config"), Tool->GetConfig() == Config.Get());
	ON_SCOPE_EXIT
	{
		Tool->Shutdown();
	};

	// State with Face + Body layers (built with the runtime CharacterEditState API, then set through the tool).
	FCharacterTattooBuilderState Recipe;
	const struct
	{
		FName Surface;
		FVector2D Center;
		FVector2D Size;
		float Rotation;
		float Opacity;
	} LayerSpecs[] = {
		{ FaceSurface, FVector2D(0.50, 0.55), FVector2D(0.25, 0.25), 0.f, 1.f },
		{ FaceSurface, FVector2D(0.35, 0.40), FVector2D(0.15, 0.20), 30.f, 0.6f },
		{ BodySurface, FVector2D(0.30, 0.35), FVector2D(0.20, 0.20), 0.f, 1.f },
		{ BodySurface, FVector2D(0.60, 0.50), FVector2D(0.25, 0.15), -45.f, 0.8f },
		{ BodySurface, FVector2D(0.45, 0.70), FVector2D(0.12, 0.12), 10.f, 0.5f },
	};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(LayerSpecs); ++Index)
	{
		const auto& Spec = LayerSpecs[Index];
		Recipe.Layers.Add(MakeLayer(Spec.Surface, Spec.Center, Spec.Size, Spec.Rotation, Artworks[Index % Artworks.Num()], Spec.Opacity, true,
			FString::Printf(TEXT("Runtime %d"), Index)));
	}
	FText Error;
	const bool bStateSet = Tool->SetState(Recipe, Error);
	if (!TestTrue(FString::Printf(TEXT("SetState (Face + Body) succeeds: %s"), *Error.ToString()), bStateSet))
	{
		return false;
	}
	TestEqual(TEXT("layer count"), Tool->GetLayers().Num(), Recipe.Layers.Num());
	const bool bBodySet = Tool->SetBody(SyntheticBodyId, Error);
	TestTrue(FString::Printf(TEXT("SetBody(SyntheticBody) supported: %s"), *Error.ToString()), bBodySet);
	TestTrue(TEXT("WaitForIdle after SetState (realtime maps)"), Tool->WaitForIdle(30.f));

	if (bGame)
	{
#if WITH_EDITORONLY_DATA
		TestFalse(TEXT("-game: GIsTransacting is false after the edits"), GIsTransacting);
#endif
		TestNull(TEXT("-game: no transaction was opened by the edits (GUndo)"), GUndo);
	}

	// Outputs at 2K and 4K on Native synthetic surfaces through the GPU compositor.
	for (const int32 Resolution : { 2048, 4096 })
	{
		TArray<FCharacterTattooBuilderSurfaceOutput> Outputs;
		const double Start = FPlatformTime::Seconds();
		const bool bGenerated = Tool->GenerateOutputs(Resolution, nullptr, Outputs, Error);
		const double Ms = 1000.0 * (FPlatformTime::Seconds() - Start);
		if (!TestTrue(FString::Printf(TEXT("GenerateOutputs(%d): %s"), Resolution, *Error.ToString()), bGenerated))
		{
			continue;
		}
		if (CpuFallback.Get() > 0)
		{
			AddError(FString::Printf(TEXT("GenerateOutputs(%d) ran on the CPU compositor: the factory logged the GPU fallback %d times."), Resolution, CpuFallback.Get()));
			return false;
		}
		AddInfo(FString::Printf(TEXT("GenerateOutputs(%d): %.1f ms (GPU, synchronous)."), Resolution, Ms));

		for (const FName Surface : { FaceSurface, BodySurface })
		{
			const FCharacterTattooBuilderSurfaceOutput* Output = FindOutput(Outputs, Surface);
			if (!TestNotNull(FString::Printf(TEXT("%d: %s output exists"), Resolution, *Surface.ToString()), Output))
			{
				continue;
			}
			TestTrue(FString::Printf(TEXT("%d: %s output has content"), Resolution, *Surface.ToString()), Output->bHasContent);
			TestTrue(FString::Printf(TEXT("%d: %s colour target is %dx%d"), Resolution, *Surface.ToString(), Resolution, Resolution),
				Output->Color && Output->Color->SizeX == Resolution && Output->Color->SizeY == Resolution);
			const int64 Covered = CountCoveredPixels(Output->Color);
			AddInfo(FString::Printf(TEXT("%d: %s covered pixels %lld."), Resolution, *Surface.ToString(), Covered));
			TestTrue(FString::Printf(TEXT("%d: %s reads back non-empty"), Resolution, *Surface.ToString()), Covered > 0);
		}
	}

	// The assembly statics in this run (-game: no editor service, no live tool behind them).
	RunOfflineCase(*this, Config.Get(), Tool.Get(), SyntheticBodyId);
	if (CpuFallback.Get() > 0)
	{
		AddError(FString::Printf(TEXT("The offline generation ran on the CPU compositor: the factory logged the GPU fallback %d times."), CpuFallback.Get()));
	}

	if (bGame)
	{
#if WITH_EDITORONLY_DATA
		TestFalse(TEXT("-game: GIsTransacting is false at the end"), GIsTransacting);
#endif
		TestNull(TEXT("-game: GUndo is still null at the end"), GUndo);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
