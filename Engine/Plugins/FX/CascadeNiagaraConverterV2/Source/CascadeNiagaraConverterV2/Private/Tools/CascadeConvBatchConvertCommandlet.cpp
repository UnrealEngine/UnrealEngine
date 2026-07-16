// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/CascadeConvBatchConvertCommandlet.h"

#include "CascadeNiagaraConverterV2Module.h"
#include "CascadeToNiagaraConverterV2.h"
#include "Tools/CascadeConvConversionReport.h"

#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/ARFilter.h"
#include "Framework/Application/SlateApplication.h"
#include "StandaloneRenderer.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "FXSystem.h"
#include "GameFramework/Actor.h"
#include "ImageUtils.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "PreviewScene.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/SavePackage.h"

#include "NiagaraComponent.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemImpl.h"
#include "Particles/ParticleEmitter.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModule.h"
#include "Particles/ParticleSystem.h"
#include "Particles/ParticleSystemComponent.h"
#include "Particles/TypeData/ParticleModuleTypeDataBase.h"

namespace
{
	// ---------------------------------------------------------------------------------------------------------------
	// Lightweight (stateless) emitter eligibility classifier.
	// A Cascade emitter can become a stateless (LWE) emitter only if its renderer/typedata and every enabled module map
	// to the fixed stateless module palette (UNiagaraStatelessModule_*), whose values are distributions (const/range/
	// curve) with no per-particle state, dynamic-input chains, events or inter-emitter reads. This is a static, coarse
	// classification from the Cascade side (it does not attempt the conversion). Unmapped module classes are reported as
	// "NeedsReview" rather than silently passed, so the verdict is honest.
	enum class ELWEVerdict : uint8 { Eligible = 0, Partial = 1, NeedsReview = 2, Blocked = 3 };

	const TCHAR* LWEVerdictToString(ELWEVerdict V)
	{
		switch (V)
		{
		case ELWEVerdict::Eligible:    return TEXT("ELIGIBLE");
		case ELWEVerdict::Partial:     return TEXT("PARTIAL");
		case ELWEVerdict::NeedsReview: return TEXT("NEEDS-REVIEW");
		default:                       return TEXT("BLOCKED");
		}
	}

	ELWEVerdict WorseLWE(ELWEVerdict A, ELWEVerdict B) { return static_cast<ELWEVerdict>(FMath::Max(static_cast<uint8>(A), static_cast<uint8>(B))); }

	struct FLWEModuleResult { FString ModuleName; ELWEVerdict Verdict; FString Reason; };
	struct FLWEEmitterResult { FString EmitterName; FString TypeData; ELWEVerdict Verdict = ELWEVerdict::Eligible; TArray<FLWEModuleResult> Modules; };

	ELWEVerdict ClassifyCascadeModule(const FString& InClassName, FString& OutReason)
	{
		// Normalize away the "_Seeded" variants so both map to the same base behaviour.
		FString Name = InClassName;
		Name.RemoveFromEnd(TEXT("_Seeded"));

		// Modules with a direct stateless-palette equivalent.
		static const TSet<FString> Eligible = {
			TEXT("ParticleModuleRequired"), TEXT("ParticleModuleSpawn"), TEXT("ParticleModuleLifetime"),
			TEXT("ParticleModuleColor"), TEXT("ParticleModuleColorOverLife"), TEXT("ParticleModuleColorScaleOverLife"),
			TEXT("ParticleModuleSize"), TEXT("ParticleModuleSizeMultiplyLife"), TEXT("ParticleModuleSizeScale"), TEXT("ParticleModuleSizeScaleBySpeed"),
			TEXT("ParticleModuleVelocity"), TEXT("ParticleModuleVelocityOverLifetime"), TEXT("ParticleModuleVelocityCone"),
			TEXT("ParticleModuleAcceleration"), TEXT("ParticleModuleAccelerationConstant"), TEXT("ParticleModuleAccelerationOverLifetime"), TEXT("ParticleModuleAccelerationDrag"),
			TEXT("ParticleModuleRotation"), TEXT("ParticleModuleRotationRate"), TEXT("ParticleModuleRotationOverLifetime"), TEXT("ParticleModuleRotationRateMultiplyLife"),
			TEXT("ParticleModuleMeshRotation"), TEXT("ParticleModuleMeshRotationRate"), TEXT("ParticleModuleMeshRotationRateOverLife"), TEXT("ParticleModuleMeshRotationRateMultiplyLife"),
			TEXT("ParticleModuleLocation"), TEXT("ParticleModuleLocationWorldOffset"), TEXT("ParticleModuleLocationPrimitiveSphere"), TEXT("ParticleModuleLocationPrimitiveCylinder"),
			TEXT("ParticleModuleSubUV"), TEXT("ParticleModuleSubUVMovie"), TEXT("ParticleModuleOrientationAxisLock"),
			TEXT("ParticleModuleCameraOffset"), TEXT("ParticleModuleKillBox"), TEXT("ParticleModuleParameterDynamic"),
			TEXT("ParticleModuleLight"), TEXT("ParticleModuleMeshMaterial")
		};
		// Maps, but with a semantic caveat (approximation or reduced fidelity in the stateless pipeline).
		static const TMap<FString, FString> Partial = {
			{ TEXT("ParticleModuleOrbit"),                TEXT("RotateAroundPoint approximates orbit; chained orbit semantics differ") },
			{ TEXT("ParticleModuleKillHeight"),           TEXT("no stateless plane-kill; KillBox only approximates an infinite half-space") },
			{ TEXT("ParticleModulePivotOffset"),          TEXT("pivot handled via InitializeParticle; verify") },
			{ TEXT("ParticleModuleCollision"),            TEXT("SolveVelocitiesAndForcesWithCollision; collision modes are reduced") },
			{ TEXT("ParticleModuleCollisionGPU"),         TEXT("SolveVelocitiesAndForcesWithCollision; collision modes are reduced") },
			{ TEXT("ParticleModuleVelocityInheritParent"),TEXT("limited parent-velocity support in stateless") },
		};
		// No stateless equivalent -> forces a stateful emitter.
		static const TMap<FString, FString> Blocked = {
			{ TEXT("ParticleModuleEventGenerator"),        TEXT("stateless has no event system") },
			{ TEXT("ParticleModuleEventReceiverSpawn"),    TEXT("stateless has no event system") },
			{ TEXT("ParticleModuleEventReceiverKillParticles"), TEXT("stateless has no event system") },
			{ TEXT("ParticleModuleLocationBoneSocket"),    TEXT("no per-particle skeletal-mesh sampling in stateless") },
			{ TEXT("ParticleModuleLocationSkelVertSurface"),TEXT("no per-particle skeletal-mesh sampling in stateless") },
			{ TEXT("ParticleModuleLocationEmitter"),       TEXT("no inter-emitter reads in stateless") },
			{ TEXT("ParticleModuleLocationEmitterDirect"), TEXT("no inter-emitter reads in stateless") },
			{ TEXT("ParticleModuleSourceMovement"),        TEXT("no inter-emitter reads in stateless") },
			{ TEXT("ParticleModuleLocationPrimitiveTriangle"), TEXT("ShapeLocation has no triangle primitive") },
			{ TEXT("ParticleModuleVectorFieldGlobal"),     TEXT("no arbitrary vector fields (only CurlNoiseForce)") },
			{ TEXT("ParticleModuleVectorFieldLocal"),      TEXT("no arbitrary vector fields (only CurlNoiseForce)") },
			{ TEXT("ParticleModuleAttractorPoint"),        TEXT("no attractor module in stateless") },
			{ TEXT("ParticleModuleAttractorLine"),         TEXT("no attractor module in stateless") },
			{ TEXT("ParticleModuleAttractorParticle"),     TEXT("no attractor module in stateless") },
			{ TEXT("ParticleModuleSpawnPerUnit"),          TEXT("stateless spawning is time-based, not distance-based") },
			{ TEXT("ParticleModuleTrailSource"),           TEXT("trails are not stateless") },
		};

		if (Eligible.Contains(Name)) { return ELWEVerdict::Eligible; }
		if (const FString* R = Partial.Find(Name)) { OutReason = *R; return ELWEVerdict::Partial; }
		if (const FString* R = Blocked.Find(Name)) { OutReason = *R; return ELWEVerdict::Blocked; }
		if (Name.Contains(TEXT("VectorField"))) { OutReason = TEXT("no arbitrary vector fields (only CurlNoiseForce)"); return ELWEVerdict::Blocked; }
		if (Name.Contains(TEXT("Attractor")))   { OutReason = TEXT("no attractor module in stateless"); return ELWEVerdict::Blocked; }
		OutReason = TEXT("unmapped module class - manual review");
		return ELWEVerdict::NeedsReview;
	}

	ELWEVerdict ClassifyTypeData(const FString& TypeDataName, FString& OutReason)
	{
		if (TypeDataName == TEXT("Sprite") || TypeDataName == TEXT("ParticleModuleTypeDataMesh") || TypeDataName == TEXT("ParticleModuleTypeDataGpu"))
		{
			return ELWEVerdict::Eligible;
		}
		if (TypeDataName == TEXT("ParticleModuleTypeDataRibbon"))
		{
			OutReason = TEXT("ribbon stateless support is limited; verify");
			return ELWEVerdict::Partial;
		}
		OutReason = FString::Printf(TEXT("%s renderer is not supported by stateless (sprite/mesh only)"), *TypeDataName);
		return ELWEVerdict::Blocked;
	}

	FLWEEmitterResult ClassifyEmitterForLWE(UParticleEmitter* Emitter)
	{
		FLWEEmitterResult Result;
		Result.EmitterName = Emitter->GetEmitterName().ToString();

		UParticleLODLevel* Lod = Emitter->GetLODLevel(0);
		if (Lod == nullptr)
		{
			Result.TypeData = TEXT("<no LOD0>");
			Result.Verdict = ELWEVerdict::Blocked;
			return Result;
		}

		UParticleModuleTypeDataBase* TypeData = Lod->TypeDataModule;
		Result.TypeData = TypeData ? TypeData->GetClass()->GetName() : TEXT("Sprite");
		FString TypeDataReason;
		Result.Verdict = ClassifyTypeData(Result.TypeData, TypeDataReason);
		if (!TypeDataReason.IsEmpty())
		{
			Result.Modules.Add({ FString::Printf(TEXT("[TypeData] %s"), *Result.TypeData), Result.Verdict, TypeDataReason });
		}

		// Lod->Modules covers the stack (incl. SpawnPerUnit, the spawn-related blocker). The standard rate/burst
		// SpawnModule is always LWE-eligible (maps to stateless spawn info), so it's not scanned here.
		TArray<UParticleModule*> Modules = Lod->Modules;
		for (UParticleModule* Module : Modules)
		{
			if (Module == nullptr || !Module->bEnabled) { continue; }
			FLWEModuleResult MR;
			MR.ModuleName = Module->GetClass()->GetName();
			MR.Verdict = ClassifyCascadeModule(MR.ModuleName, MR.Reason);
			Result.Verdict = WorseLWE(Result.Verdict, MR.Verdict);
			Result.Modules.Add(MoveTemp(MR));
		}
		return Result;
	}

	struct FBatchArgs
	{
		TArray<FString> AssetPaths;
		FString AssetDir;
		bool bSave = false;
		bool bCapture = false;
		int32 CaptureInterval = 5;
		int32 CaptureFrames = 120;
		int32 WarmupFrames = 10;
		float FrameRate = 30.0f;
		FString OutDir;
		FString SoloEmitter; // -SoloEmitter=<substr>: isolate emitters whose name contains this (both Cascade + Niagara sides)
		bool bLWEOnly = false; // -LWEOnly: classify each emitter's lightweight (stateless) eligibility; skip conversion/rendering
	};

	FBatchArgs ParseArgs(const FString& Params)
	{
		FBatchArgs Args;

		FString AssetsValue;
		if (FParse::Value(*Params, TEXT("Assets="), AssetsValue, false))
		{
			AssetsValue.ParseIntoArray(Args.AssetPaths, TEXT(","), true);
			if (Args.AssetPaths.Num() <= 1)
			{
				Args.AssetPaths.Reset();
				AssetsValue.ParseIntoArray(Args.AssetPaths, TEXT("+"), true);
			}
		}

		FParse::Value(*Params, TEXT("AssetDir="), Args.AssetDir);
		Args.bSave = FParse::Param(*Params, TEXT("Save"));
		Args.bCapture = FParse::Param(*Params, TEXT("Capture"));
		FParse::Value(*Params, TEXT("CaptureInterval="), Args.CaptureInterval);
		FParse::Value(*Params, TEXT("FrameRate="), Args.FrameRate);

		float CaptureSeconds = 0.0f;
		if (FParse::Value(*Params, TEXT("CaptureSeconds="), CaptureSeconds) && Args.FrameRate > 0.0f)
		{
			Args.CaptureFrames = FMath::Max(1, FMath::RoundToInt(CaptureSeconds * Args.FrameRate));
		}
		else
		{
			FParse::Value(*Params, TEXT("CaptureFrames="), Args.CaptureFrames);
		}

		if (!FParse::Value(*Params, TEXT("OutDir="), Args.OutDir))
		{
			Args.OutDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("CascadeConvReports"));
		}

		FParse::Value(*Params, TEXT("SoloEmitter="), Args.SoloEmitter);
		Args.bLWEOnly = FParse::Param(*Params, TEXT("LWEOnly"));
		FParse::Value(*Params, TEXT("WarmupFrames="), Args.WarmupFrames);
		Args.WarmupFrames = FMath::Max(0, Args.WarmupFrames);

		Args.CaptureInterval = FMath::Max(1, Args.CaptureInterval);
		Args.CaptureFrames = FMath::Max(1, Args.CaptureFrames);
		return Args;
	}

	// Resolve the list of UParticleSystem package paths to convert (explicit list or an asset-registry directory scan).
	TArray<FString> ResolveAssetPaths(const FBatchArgs& Args)
	{
		TArray<FString> Paths = Args.AssetPaths;

		if (!Args.AssetDir.IsEmpty())
		{
			FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
			AssetRegistryModule.Get().SearchAllAssets(true);

			FARFilter Filter;
			Filter.ClassPaths.Add(UParticleSystem::StaticClass()->GetClassPathName());
			Filter.PackagePaths.Add(FName(*Args.AssetDir));
			Filter.bRecursivePaths = true;

			TArray<FAssetData> Assets;
			AssetRegistryModule.Get().GetAssets(Filter, Assets);
			for (const FAssetData& Asset : Assets)
			{
				Paths.Add(Asset.GetSoftObjectPath().ToString());
			}
		}

		return Paths;
	}

	const TCHAR* SeverityToString(ENiagaraMessageSeverity Severity)
	{
		if (const UEnum* EnumPtr = StaticEnum<ENiagaraMessageSeverity>())
		{
			static FString Name;
			Name = EnumPtr->GetNameStringByValue(static_cast<int64>(Severity));
			if (!Name.IsEmpty())
			{
				return *Name;
			}
		}
		return TEXT("Message");
	}

	void WriteJsonReport(const TArray<FCascadeConvConversionReport>& Reports, const FString& FilePath)
	{
		FString Out;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
		Writer->WriteArrayStart();
		for (const FCascadeConvConversionReport& Report : Reports)
		{
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("source"), Report.SourceAssetPath);
			Writer->WriteValue(TEXT("converted"), Report.ConvertedAssetPath);
			Writer->WriteValue(TEXT("success"), Report.bSuccess);
			Writer->WriteArrayStart(TEXT("compileErrors"));
			for (const FString& CompileError : Report.CompileErrors)
			{
				Writer->WriteValue(CompileError);
			}
			Writer->WriteArrayEnd();
			Writer->WriteArrayStart(TEXT("emitters"));
			for (const FCascadeConvEmitterReport& Emitter : Report.Emitters)
			{
				Writer->WriteObjectStart();
				Writer->WriteValue(TEXT("name"), Emitter.EmitterName);
				Writer->WriteValue(TEXT("cascadeLocalSpace"), Emitter.bCascadeLocalSpace);
				Writer->WriteValue(TEXT("niagaraLocalSpace"), Emitter.bNiagaraLocalSpace);
				Writer->WriteArrayStart(TEXT("messages"));
				for (const FCascadeConvMessage& Message : Emitter.Messages)
				{
					Writer->WriteObjectStart();
					Writer->WriteValue(TEXT("severity"), SeverityToString(Message.MessageSeverity));
					Writer->WriteValue(TEXT("verbose"), Message.bIsVerbose);
					Writer->WriteValue(TEXT("text"), Message.Message);
					Writer->WriteObjectEnd();
				}
				Writer->WriteArrayEnd();
				Writer->WriteObjectEnd();
			}
			Writer->WriteArrayEnd();
			Writer->WriteObjectEnd();
		}
		Writer->WriteArrayEnd();
		Writer->Close();

		FFileHelper::SaveStringToFile(Out, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8);
	}

	void WriteMarkdownReport(const TArray<FCascadeConvConversionReport>& Reports, const FString& FilePath)
	{
		FString Out;
		Out += TEXT("# Cascade -> Niagara conversion report\n\n");
		for (const FCascadeConvConversionReport& Report : Reports)
		{
			Out += FString::Printf(TEXT("## %s\n"), *Report.SourceAssetPath);
			Out += FString::Printf(TEXT("- Converted: `%s`\n- Success: %s\n"), *Report.ConvertedAssetPath, Report.bSuccess ? TEXT("yes") : TEXT("no"));
			if (Report.CompileErrors.Num() > 0)
			{
				Out += FString::Printf(TEXT("- **Compile errors (%d):**\n"), Report.CompileErrors.Num());
				for (const FString& CompileError : Report.CompileErrors)
				{
					Out += FString::Printf(TEXT("    - ❌ %s\n"), *CompileError);
				}
			}
			for (const FCascadeConvEmitterReport& Emitter : Report.Emitters)
			{
				Out += FString::Printf(TEXT("- **%s** — local space: Cascade=%s, Niagara=%s%s\n"),
					*Emitter.EmitterName,
					Emitter.bCascadeLocalSpace ? TEXT("local") : TEXT("world"),
					Emitter.bNiagaraLocalSpace ? TEXT("local") : TEXT("world"),
					(Emitter.bCascadeLocalSpace != Emitter.bNiagaraLocalSpace) ? TEXT("  ⚠ MISMATCH") : TEXT(""));
				for (const FCascadeConvMessage& Message : Emitter.Messages)
				{
					Out += FString::Printf(TEXT("    - [%s] %s\n"), SeverityToString(Message.MessageSeverity), *Message.Message);
				}
			}
			Out += TEXT("\n");
		}

		FFileHelper::SaveStringToFile(Out, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8);
	}

	// Collect Niagara compile errors from the converted system (call after WaitForCompilationComplete).
	void CollectCompileErrors(UNiagaraSystem* NiagaraSystem, FCascadeConvConversionReport& Report)
	{
		if (NiagaraSystem == nullptr)
		{
			return;
		}

		NiagaraSystem->ForEachScriptWithOwningContext(
			[&Report](const UNiagaraSystem* /*OwningSystem*/, const FNiagaraEmitterHandle* EmitterHandle, UNiagaraScript* Script)
			{
				if (Script == nullptr)
				{
					return;
				}
				const FNiagaraVMExecutableData& ExeData = Script->GetVMExecutableData();
				if (ExeData.LastCompileStatus != ENiagaraScriptCompileStatus::NCS_Error)
				{
					return;
				}
				const FString Owner = EmitterHandle ? EmitterHandle->GetName().ToString() : TEXT("System");
				for (const FNiagaraCompileEvent& Event : ExeData.LastCompileEvents)
				{
					if (Event.Severity == FNiagaraCompileEventSeverity::Error)
					{
						Report.CompileErrors.Add(FString::Printf(TEXT("%s [%s]: %s"), *Owner, *Script->GetName(), *Event.Message));
					}
				}
			});
	}

	void SaveConvertedAsset(UNiagaraSystem* NiagaraSystem)
	{
		if (NiagaraSystem == nullptr)
		{
			return;
		}

		UPackage* Package = NiagaraSystem->GetOutermost();
		Package->MarkPackageDirty();

		const FString FileName = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		if (!UPackage::SavePackage(Package, NiagaraSystem, *FileName, SaveArgs))
		{
			UE_LOGF(LogFXConverterV2, Error, "Failed to save converted asset package \"%ls\".", *Package->GetName());
		}
	}

	// Create a scene capture (+ its render target) registered in the preview scene.
	USceneCaptureComponent2D* CreateCapture(FPreviewScene& PreviewScene, UTextureRenderTarget2D*& OutRenderTarget)
	{
		OutRenderTarget = NewObject<UTextureRenderTarget2D>();
		OutRenderTarget->RenderTargetFormat = RTF_RGBA8_SRGB;
		OutRenderTarget->ClearColor = FLinearColor(0.04f, 0.04f, 0.05f, 1.0f);
		OutRenderTarget->InitAutoFormat(512, 512);
		OutRenderTarget->UpdateResourceImmediate(true);

		USceneCaptureComponent2D* Capture = NewObject<USceneCaptureComponent2D>();
		Capture->TextureTarget = OutRenderTarget;
		Capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
		Capture->bCaptureEveryFrame = false;
		Capture->bCaptureOnMovement = false;
		// Without this, on-demand captures in a non-realtime (commandlet) context render black.
		Capture->bAlwaysPersistRenderingState = true;
		// Render unlit: the preview scene's sky light captures an empty (black) scene, so lit surfaces would be
		// near-black. Unlit shows base/emissive color, which is what we want for verifying geometry and motion.
		FEngineShowFlagsSetting UnlitSetting;
		UnlitSetting.ShowFlagName = TEXT("Lighting");
		UnlitSetting.Enabled = false;
		Capture->SetShowFlagSettings({ UnlitSetting });
		PreviewScene.AddComponent(Capture, FTransform::Identity);
		return Capture;
	}

	// Render to a PNG using an explicit shared framing (both systems use one camera so the pair is comparable).
	void CaptureComponentToPng(FPreviewScene& PreviewScene, USceneCaptureComponent2D* Capture, UTextureRenderTarget2D* RenderTarget, const FVector& FocusOrigin, float FramingRadius, const FString& OutFilePath)
	{
		if (Capture == nullptr)
		{
			return;
		}

		const float Radius = FMath::Max(FramingRadius, 25.0f);
		const float FOV = 50.0f;
		const float Distance = Radius / FMath::Tan(FMath::DegreesToRadians(FOV * 0.5f)) * 1.6f;
		const FVector CameraLocation = FocusOrigin + FVector(-Distance, 0.0, Radius * 0.35);
		Capture->FOVAngle = FOV;
		Capture->SetWorldLocationAndRotation(CameraLocation, (FocusOrigin - CameraLocation).Rotation());

		PreviewScene.UpdateCaptureContents();
		Capture->CaptureScene();

		if (OutFilePath.IsEmpty()) // priming render only (trip material usage flags); nothing to save
		{
			return;
		}

		FImage Image;
		if (FImageUtils::GetRenderTargetImage(RenderTarget, Image))
		{
			FImageUtils::SaveImageByExtension(*OutFilePath, Image);
		}
	}

	// Add the Cascade + Niagara systems to the lit preview scene, simulate, and capture screenshot pairs.
	void CaptureComparison(FPreviewScene& PreviewScene, UParticleSystem* CascadeSystem, UNiagaraSystem* NiagaraSystem, const FBatchArgs& Args, const FString& AssetOutDir)
	{
		// (The system was already compiled via WaitForCompilationComplete before this call.)
		// A commandlet world has no FX system (UWorld::CreateFXSystem bails under IsRunningCommandlet), so GPU
		// emitters — Cascade GPU sprites and Niagara compute sims — never dispatch. Create one on the scene and
		// tick it manually, mirroring FParticleSystemThumbnailScene.
		FSceneInterface* Scene = PreviewScene.GetScene();
		TSharedPtr<FFXSystemInterface> FXSystem = FFXSystemInterface::Create(Scene->GetFeatureLevel(), Scene);
		Scene->SetFXSystem(FXSystem.Get());

		// Both systems sit at the origin; each capture restricts itself to its own component (ShowOnlyComponent).
		UParticleSystemComponent* CascadeComp = NewObject<UParticleSystemComponent>();
		CascadeComp->SetTemplate(CascadeSystem);
		PreviewScene.AddComponent(CascadeComp, FTransform::Identity);
		CascadeComp->ActivateSystem(true);
		CascadeComp->ResetBurstLists(); // fire bursts deterministically from t=0
		CascadeComp->SetComponentTickEnabled(false); // preview-world ticks don't dispatch components; driven manually

		// -SoloEmitter isolates one emitter on the Cascade side too (the Niagara side is filtered at conversion).
		if (!Args.SoloEmitter.IsEmpty())
		{
			for (UParticleEmitter* Em : CascadeSystem->Emitters)
			{
				if (Em != nullptr)
				{
					CascadeComp->SetEmitterEnable(Em->GetEmitterName(), Em->GetEmitterName().ToString().Contains(Args.SoloEmitter));
				}
			}
		}

		// Mirror the sim-cache preview setup so AdvanceSimulation has a valid instance controller in a headless world.
		UNiagaraComponent* NiagaraComp = NewObject<UNiagaraComponent>();
		NiagaraComp->SetAllowScalability(false);
		NiagaraComp->SetAsset(NiagaraSystem);
		NiagaraComp->SetForceSolo(true);
		PreviewScene.AddComponent(NiagaraComp, FTransform::Identity);
		NiagaraComp->Activate(true);
		NiagaraComp->SetComponentTickEnabled(false); // driven manually via AdvanceSimulation

		UTextureRenderTarget2D* CascadeRT = nullptr;
		USceneCaptureComponent2D* CascadeCap = CreateCapture(PreviewScene, CascadeRT);
		CascadeCap->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
		CascadeCap->ShowOnlyComponent(CascadeComp);
		UTextureRenderTarget2D* NiagaraRT = nullptr;
		USceneCaptureComponent2D* NiagaraCap = CreateCapture(PreviewScene, NiagaraRT);
		NiagaraCap->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
		NiagaraCap->ShowOnlyComponent(NiagaraComp);

		UWorld* World = PreviewScene.GetWorld();
		const float DeltaSeconds = (Args.FrameRate > 0.0f) ? (1.0f / Args.FrameRate) : (1.0f / 30.0f);

		// Particle components gate ticking on being rendered, which never happens in a headless preview. Advance
		// the sims manually each frame (Niagara via AdvanceSimulation, Cascade via direct TickComponent), then
		// flush deferred render-state updates so the scene captures see the latest particle data.
		auto AdvanceOneFrame = [&]()
		{
			World->Tick(LEVELTICK_All, DeltaSeconds);      // advance world time (preview world won't dispatch component ticks)
			CascadeComp->TickComponent(DeltaSeconds, LEVELTICK_All, nullptr); // drive Cascade sim explicitly
			NiagaraComp->AdvanceSimulation(1, DeltaSeconds); // Niagara is tick-disabled; advance it explicitly
			FXSystem->Tick(World, DeltaSeconds);           // dispatch GPU sims queued by the ticks above
			World->SendAllEndOfFrameUpdates();
		};

		// Shared camera framed to the tighter system's bounds (a fixed-bounds emitter otherwise zooms out to specks).
		auto ComputeSharedFraming = [&](FVector& OutOrigin, float& OutRadius)
		{
			const FBoxSphereBounds& TightBounds = (CascadeComp->Bounds.SphereRadius <= NiagaraComp->Bounds.SphereRadius) ? CascadeComp->Bounds : NiagaraComp->Bounds;
			OutOrigin = FVector(TightBounds.Origin);
			OutRadius = static_cast<float>(TightBounds.SphereRadius);
		};

		for (int32 WarmupFrame = 0; WarmupFrame < Args.WarmupFrames; ++WarmupFrame)
		{
			AdvanceOneFrame();
		}

		// Materials render as the default checker until their shadermaps exist, and Niagara mesh materials only request
		// the mesh-particle shader variant the first time they are rendered. Prime a render to trip those usage flags,
		// submit pending jobs, and block until compilation finishes — mirroring the automation-screenshot path. Pass 1
		// sets the flags; pass 2's wait covers the variants those flags newly requested.
		for (int32 PrimePass = 0; PrimePass < 2; ++PrimePass)
		{
			FVector FocusOrigin;
			float FramingRadius;
			ComputeSharedFraming(FocusOrigin, FramingRadius);
			CaptureComponentToPng(PreviewScene, CascadeCap, CascadeRT, FocusOrigin, FramingRadius, FString());
			CaptureComponentToPng(PreviewScene, NiagaraCap, NiagaraRT, FocusOrigin, FramingRadius, FString());

			UMaterialInterface::SubmitRemainingJobsForWorld(World);
			FAssetCompilingManager::Get().FinishAllCompilation();
			FlushRenderingCommands();
		}

		for (int32 Frame = 0; Frame < Args.CaptureFrames; ++Frame)
		{
			AdvanceOneFrame();

			if ((Frame % Args.CaptureInterval) == 0)
			{
				UE_LOGF(LogFXConverterV2, Display, "Capture frame %d (t=%.2fs): Cascade active=%d emitters=%d particles=%d bounds r=%.1f | Niagara active=%d bounds r=%.1f.",
					Frame, World->GetTimeSeconds(), CascadeComp->IsActive(), CascadeComp->EmitterInstances.Num(), CascadeComp->GetNumActiveParticles(),
					CascadeComp->Bounds.SphereRadius, NiagaraComp->IsActive(), NiagaraComp->Bounds.SphereRadius);

				FVector FocusOrigin;
				float FramingRadius;
				ComputeSharedFraming(FocusOrigin, FramingRadius);

				const FString Suffix = FString::Printf(TEXT("%04d.png"), Frame);
				CaptureComponentToPng(PreviewScene, CascadeCap, CascadeRT, FocusOrigin, FramingRadius, FPaths::Combine(AssetOutDir, TEXT("cascade_") + Suffix));
				CaptureComponentToPng(PreviewScene, NiagaraCap, NiagaraRT, FocusOrigin, FramingRadius, FPaths::Combine(AssetOutDir, TEXT("niagara_") + Suffix));
			}
		}

		PreviewScene.RemoveComponent(CascadeComp);
		PreviewScene.RemoveComponent(NiagaraComp);
		PreviewScene.RemoveComponent(CascadeCap);
		PreviewScene.RemoveComponent(NiagaraCap);

		Scene->SetFXSystem(nullptr);
		FFXSystemInterface::MarkPendingKill(FXSystem.Get());
	}
}

int32 UCascadeConvBatchConvertCommandlet::Main(const FString& Params)
{
	const FBatchArgs Args = ParseArgs(Params);

	// -LWEOnly: classify each emitter's lightweight (stateless) eligibility and exit. This only loads + inspects the
	// Cascade module set, so it needs neither rendering nor a Slate application (skip both).
	if (Args.bLWEOnly)
	{
		const TArray<FString> LWEPaths = ResolveAssetPaths(Args);
		if (LWEPaths.Num() == 0)
		{
			UE_LOGF(LogFXConverterV2, Error, "No assets to classify. Pass -Assets=<paths> or -AssetDir=<path>.");
			return 1;
		}

		IFileManager::Get().MakeDirectory(*Args.OutDir, true);
		FString Report = TEXT("# Lightweight (stateless) emitter eligibility\n");
		int32 TotalEmitters = 0;
		int32 Counts[4] = { 0, 0, 0, 0 };

		for (const FString& AssetPath : LWEPaths)
		{
			const FString TrimmedPath = AssetPath.TrimStartAndEnd();
			UParticleSystem* CascadeSystem = LoadObject<UParticleSystem>(nullptr, *TrimmedPath);
			if (CascadeSystem == nullptr)
			{
				UE_LOGF(LogFXConverterV2, Error, "Failed to load Cascade particle system \"%ls\".", *TrimmedPath);
				Report += FString::Printf(TEXT("\n## %ls\n  (failed to load)\n"), *TrimmedPath);
				continue;
			}

			Report += FString::Printf(TEXT("\n## %ls\n"), *CascadeSystem->GetName());
			for (UParticleEmitter* Emitter : CascadeSystem->Emitters)
			{
				if (Emitter == nullptr) { continue; }
				const FLWEEmitterResult R = ClassifyEmitterForLWE(Emitter);
				++TotalEmitters;
				Counts[static_cast<uint8>(R.Verdict)]++;

				UE_LOGF(LogFXConverterV2, Display, "[LWE] %ls :: %ls [%ls] -> %ls", *CascadeSystem->GetName(), *R.EmitterName, *R.TypeData, LWEVerdictToString(R.Verdict));
				Report += FString::Printf(TEXT("- **%ls** (%ls): `%ls`\n"), *R.EmitterName, *R.TypeData, LWEVerdictToString(R.Verdict));
				for (const FLWEModuleResult& M : R.Modules)
				{
					if (M.Verdict == ELWEVerdict::Eligible) { continue; } // only surface the modules that gate eligibility
					const FString Suffix = M.Reason.IsEmpty() ? FString() : FString::Printf(TEXT(" - %ls"), *M.Reason);
					Report += FString::Printf(TEXT("    - %ls: `%ls`%ls\n"), *M.ModuleName, LWEVerdictToString(M.Verdict), *Suffix);
				}
			}
		}

		Report += FString::Printf(TEXT("\n---\nSummary: %d emitters - Eligible %d, Partial %d, NeedsReview %d, Blocked %d\n"),
			TotalEmitters, Counts[0], Counts[1], Counts[2], Counts[3]);
		const FString ReportPath = FPaths::Combine(Args.OutDir, TEXT("lwe_report.md"));
		FFileHelper::SaveStringToFile(Report, *ReportPath);
		UE_LOGF(LogFXConverterV2, Display, "LWE classification: %d emitters (Eligible %d, Partial %d, NeedsReview %d, Blocked %d). Report: \"%ls\".",
			TotalEmitters, Counts[0], Counts[1], Counts[2], Counts[3], *ReportPath);
		return 0;
	}

	// The conversion drives Niagara's editor stack, which builds Slate property widgets, so a Slate application
	// must exist. That requires a real renderer (no -nullrhi). Run with -AllowCommandletRendering.
	if (!FApp::CanEverRender())
	{
		UE_LOGF(LogFXConverterV2, Error, "CascadeConvBatchConvert requires rendering (the conversion uses Niagara's editor UI). Re-run with -AllowCommandletRendering and without -nullrhi.");
		return 1;
	}
	if (!FSlateApplication::IsInitialized())
	{
		FSlateApplication::InitializeAsStandaloneApplication(GetStandardStandaloneRenderer());
	}

	const TArray<FString> AssetPaths = ResolveAssetPaths(Args);
	if (AssetPaths.Num() == 0)
	{
		UE_LOGF(LogFXConverterV2, Error, "No assets to convert. Pass -Assets=<paths> or -AssetDir=<path>.");
		return 1;
	}

	const bool bCanCapture = Args.bCapture;

	IFileManager::Get().MakeDirectory(*Args.OutDir, true);

	// A preview scene gives us the same lit world (directional + sky light) the editor's preview viewports use.
	TUniquePtr<FPreviewScene> PreviewScene;
	if (bCanCapture)
	{
		PreviewScene = MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues().SetCreateDefaultLighting(true).ForceUseMovementComponentInNonGameWorld(true));
	}

	TArray<FCascadeConvConversionReport> Reports;
	for (const FString& AssetPath : AssetPaths)
	{
		const FString TrimmedPath = AssetPath.TrimStartAndEnd();
		UParticleSystem* CascadeSystem = LoadObject<UParticleSystem>(nullptr, *TrimmedPath);
		if (CascadeSystem == nullptr)
		{
			UE_LOGF(LogFXConverterV2, Error, "Failed to load Cascade particle system \"%ls\".", *TrimmedPath);
			FCascadeConvConversionReport& FailedReport = Reports.AddDefaulted_GetRef();
			FailedReport.SourceAssetPath = TrimmedPath;
			continue;
		}

		FCascadeConvConversionReport& Report = Reports.AddDefaulted_GetRef();
		UNiagaraSystem* NiagaraSystem = FCascadeToNiagaraConverterV2::ConvertSystem(CascadeSystem, TEXT("_ConvertedV2"), &Report);

		if (NiagaraSystem != nullptr)
		{
			// Block on compilation, then record any compile errors (the key "didn't compile" diagnostic).
			NiagaraSystem->WaitForCompilationComplete(false, false);
			CollectCompileErrors(NiagaraSystem, Report);
		}

		if (NiagaraSystem != nullptr && Args.bSave)
		{
			SaveConvertedAsset(NiagaraSystem);
		}

		if (PreviewScene.IsValid() && NiagaraSystem != nullptr)
		{
			const FString AssetOutDir = FPaths::Combine(Args.OutDir, CascadeSystem->GetName());
			IFileManager::Get().MakeDirectory(*AssetOutDir, true);
			CaptureComparison(*PreviewScene, CascadeSystem, NiagaraSystem, Args, AssetOutDir);
		}
	}

	PreviewScene.Reset();

	WriteJsonReport(Reports, FPaths::Combine(Args.OutDir, TEXT("report.json")));
	WriteMarkdownReport(Reports, FPaths::Combine(Args.OutDir, TEXT("report.md")));

	UE_LOGF(LogFXConverterV2, Display, "Converted %d asset(s); report written to \"%ls\".", Reports.Num(), *Args.OutDir);
	return 0;
}
