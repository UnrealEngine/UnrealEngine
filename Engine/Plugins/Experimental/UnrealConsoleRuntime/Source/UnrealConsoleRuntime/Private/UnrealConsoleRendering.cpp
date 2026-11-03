// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealConsoleRendering.h"
#include "UnrealConsoleCompat.h"

#include "AssetCompilingManager.h"
#include "ContentStreaming.h"
#include "CoreGlobals.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "DistanceFieldAtlas.h"
#include "DynamicRHI.h"
#include "EngineModule.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "RenderResource.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "MeshCardBuild.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigUtilities.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Paths.h"
#include "PipelineStateCache.h"
#include "PixelFormat.h"
#include "RHI.h"
#include "RHIStrings.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderUtils.h"
#include "Scalability.h"
#include "RendererInterface.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "Shader.h"
#include "ShaderCompiler.h"
#include "ShaderCore.h"
#include "ShaderParameterMetadata.h"
#include "StaticMeshResources.h"
#include "Stats/Stats.h"
#include "SystemSettings.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "OnDemandModules.h"
#include "UCMinimalEngine.h"
#include "UnrealConsole.h"

ENGINE_API void InitializeRenderingCVarsCaching();

namespace UE::UnrealConsole
{
	namespace Private
	{
		bool bRenderingAvailable = false;

		// Set once RHIInit has run, whether or not the bring-up then succeeded: what it created needs tearing down either way.
		bool bCreatedRHI = false;

		// Set when RHIInit ran but gave no RHI that can render. An RHI cannot be torn down and created again, so this is final.
		const TCHAR* FinalFailureReason = nullptr;

		const TCHAR* const MockDefaultMaterialPath = TEXT("/Engine/Transient.MockDefaultMaterial");

		// The configured values of the keys the mock replaced, raw (unexpanded).
		TArray<TPair<FString, FString>> ReplacedDefaultMaterialConfig;

		void SetDefaultMaterialConfig(bool bMock)
		{
			for (const TPair<FString, FString>& Entry : ReplacedDefaultMaterialConfig)
			{
				GConfig->SetString(TEXT("/Script/Engine.Engine"), *Entry.Key, bMock ? MockDefaultMaterialPath : *Entry.Value, GEngineIni);
			}
		}

		// The mock became every default material when it was created, since creating any material resolves them.
		void RestoreDefaultMaterials()
		{
			if (ReplacedDefaultMaterialConfig.IsEmpty())
			{
				return;
			}

			// The mock's default material loads may still be in flight; their completion resolves the default material
			// config, which must not find the restored names before ReinitializeDefaultMaterials loads them.
			FlushAsyncLoading();
			SetDefaultMaterialConfig(/*bMock*/ false);
			UMaterialInterface::ReinitializeDefaultMaterials();

			// UEngine reads some of the keys into config properties when it is created.
			for (const TPair<FString, FString>& Entry : ReplacedDefaultMaterialConfig)
			{
				FProperty* Property = GEngine->GetClass()->FindPropertyByName(FName(*Entry.Key));
				if (Property && Property->HasAnyPropertyFlags(CPF_Config))
				{
					GEngine->LoadConfig(nullptr, nullptr, UE::LCPF_None, Property);
				}
			}
			ReplacedDefaultMaterialConfig.Empty();
		}

		double LogStep(const TCHAR* Step, double StartSeconds)
		{
			const double Ms = (FPlatformTime::Seconds() - StartSeconds) * 1000.0;
			UE_LOGF(LogUnrealConsole, Display, "Rendering bring-up: %ls, %.1f ms", Step, Ms);
			return Ms;
		}

		// FEngineLoop::PreInit maps these early in boot (LaunchEngineLoop.cpp); Console maps none. Plugin directories
		// are mapped by their owning modules' StartupModule, which late registration starts as needed.
		void MapCoreShaderDirectories()
		{
			const TMap<FString, FString>& Mappings = AllShaderSourceDirectoryMappings();
			if (!Mappings.Contains(TEXT("/Engine")))
			{
				AddShaderSourceDirectoryMapping(TEXT("/Engine"), FPlatformProcess::ShaderDir());
			}
			const FString ProjectShaderDirectory = FPaths::Combine(FPaths::ProjectDir(), TEXT("Shaders"));
			if (!Mappings.Contains(TEXT("/Project")) && FPaths::DirectoryExists(ProjectShaderDirectory))
			{
				AddShaderSourceDirectoryMapping(TEXT("/Project"), ProjectShaderDirectory);
			}
			if (!Mappings.Contains(TEXT("/ShaderAutogen")))
			{
				const FString AutogenDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("ShaderAutogen"));
				FPlatformFileManager::Get().GetPlatformFile().CreateDirectoryTree(*AutogenDirectory);
				AddShaderSourceDirectoryMapping(TEXT("/ShaderAutogen"), AutogenDirectory);
			}
		}

		// What FEngineLoop::PreInit runs immediately before RHIInit (LaunchEngineLoop.cpp).
		void CommitShaderRegistrations()
		{
			FShaderParametersMetadataRegistration::CommitAll();
			FShaderTypeRegistration::CommitAll();
			FShaderParametersMetadata::InitializeAllUniformBufferStructs();
			FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::PreRHIInit);
		}

		// What FEngineLoop::PreInit runs between RHIInit and the engine, plus FEngineLoop::PostInitRHI.
		void InitializeAfterRHI()
		{
			PipelineStateCache::Init();
			RenderUtilsInit();

			// Each of these sites asserts the global is null first, hence the guards.
			if (!GDistanceFieldAsyncQueue)
			{
				GDistanceFieldAsyncQueue = new FDistanceFieldAsyncQueue();
			}
			if (!GCardRepresentationAsyncQueue)
			{
				GCardRepresentationAsyncQueue = new FCardRepresentationAsyncQueue();
			}
			if (AllowShaderCompiling() && !GShaderCompilerStats)
			{
				GShaderCompilerStats = new FShaderCompilerStats();
			}
			if (!GShaderCompilingManager)
			{
				GShaderCompilingManager = new FShaderCompilingManager();
			}

			EShaderPermutationFlags PermutationFlags = EShaderPermutationFlags::None;
			bool bSupportCookedEditor = false;
			GConfig->GetBool(TEXT("CookedEditorSettings"), TEXT("bSupportCookedEditor"), bSupportCookedEditor, GGameIni);
			PermutationFlags |= bSupportCookedEditor ? EShaderPermutationFlags::HasEditorOnlyData : EShaderPermutationFlags::None;
			PermutationFlags |= ShouldCompileODSCOnlyShaders() ? EShaderPermutationFlags::IsODSCOnly : EShaderPermutationFlags::None;
			SetAdditionalShaderPermutationFlags(PermutationFlags);

			GetRendererModule();
			FShaderCompileUtilities::GenerateBrdfHeaders(GMaxRHIShaderPlatform);

			InitializeShaderTypes();
			FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::ShaderTypesReady);
		}

		void FinishRHIInitialization()
		{
			TArray<uint32> PixelFormatByteWidth;
			PixelFormatByteWidth.AddUninitialized(PF_MAX);
			for (int32 Index = 0; Index < PF_MAX; ++Index)
			{
				PixelFormatByteWidth[Index] = GPixelFormats[Index].BlockBytes;
			}
			RHIPostInit(PixelFormatByteWidth);

			ENQUEUE_RENDER_COMMAND(UnrealConsoleInitializeSystemTextures)([](FRHICommandListImmediate& RHICmdList)
			{
				GetRendererModule().InitializeSystemTextures(RHICmdList);
			});
			FlushRenderingCommands();
		}

		// Engine state that boot or UEngine::Init would have set up, and that rendering reaches lazily otherwise.
		void InitializeRenderingState()
		{
			// UEngine::Init, which the minimal engine skips: the material quality level cache, and the special materials
			// and engine textures the renderer reads from the engine.
			// UE59 (R3 U15): InitializeRenderingCVarsCaching already ran in UUnrealConsoleMinimalEngine::Init (FN 59902683),
			// which this bring-up requires; a second call would register a second sink.

			// The project's asset manager pumps messages while it scans, and that asks FApp::HasFocus, which asserts on
			// desktop platforms until FPlatformApplicationMisc::PreInit sets a focus function; Console skips it.
			FApp::SetHasFocusFunction([]() { return true; });

			// Made when the device profile manager is created, only if the process could render then.
			InitializeSharedSamplerStates();
			CastChecked<UUnrealConsoleMinimalEngine>(GEngine)->InitializeObjectReferencesForRendering();

			// Created on first use otherwise. Its PostInitProperties marks render state dirty, which asserts inside
			// SendAllEndOfFrameUpdates.
			GetDefault<ULevelEditorViewportSettings>();
		}

		// Console boots without an RHI, so the streaming manager switched texture streaming off then (r.TextureStreaming set
		// to 0 by code, which project settings cannot override) and every texture would upload all its mips.
		void EnableTextureStreaming()
		{
			if (!GRHISupportsTextureStreaming)
			{
				return;
			}
			FString Configured = TEXT("1");
			GConfig->GetString(TEXT("/Script/Engine.RendererSettings"), TEXT("r.TextureStreaming"), Configured, GEngineIni);
			if (IConsoleVariable* TextureStreaming = IConsoleManager::Get().FindConsoleVariable(TEXT("r.TextureStreaming")))
			{
				TextureStreaming->Set(*Configured, ECVF_SetByCode);
			}
			// Tick is the public way to have the collection add the texture streaming manager now that streaming is on.
			IStreamingManager::Get().Tick(/*DeltaTime*/ 0.0f);
		}

		// Materials loaded before now cached their shaders for the placeholder platform, and textures initialized
		// neither their texture reference nor a resource, because the process could not render.
		void CreateResourcesForLoadedContent()
		{
			UMaterialInterface::InitDefaultMaterials();
			UMaterial::AllMaterialsCacheResourceShadersForRendering();
			UMaterialInstance::AllMaterialsCacheResourceShadersForRendering();

			// References first, for every texture: a texture whose build finishes while another's resource is created
			// creates its own resource then. A reference marked initialized before the RHI existed can have had its
			// initialization queued and never run; queueing it again does nothing for one that did run.
			for (TObjectIterator<UTexture> It; It; ++It)
			{
				if (It->IsTemplate())
				{
					continue;
				}
				if (!It->TextureReference.IsInitialized_GameThread())
				{
					It->TextureReference.BeginInit_GameThread();
				}
				else if (!It->TextureReference.IsInitialized())
				{
					BeginInitResource(&It->TextureReference);
				}
			}
			int32 NumTextures = 0;
			for (TObjectIterator<UTexture> It; It; ++It)
			{
				if (!It->IsTemplate() && !It->GetResource())
				{
					It->UpdateResource();
					++NumTextures;
				}
			}
			UE_LOGF(LogUnrealConsole, Display, "Rendering bring-up: created render resources for %d textures loaded before it", NumTextures);

			GShaderCompilingManager->FinishAllCompilation();
			FAssetCompilingManager::Get().FinishAllCompilation();
			// A mesh still loading initializes its resources at the end of its own PostLoad.
			FlushAsyncLoading();

			// Meshes create their render resources at the end of PostLoad or of a build, only when the process can render.
			// Builds that finished above already could.
			int32 NumMeshes = 0;
			for (TObjectIterator<UStaticMesh> It; It; ++It)
			{
				if (!It->IsTemplate() && It->GetRenderData() && !It->GetRenderData()->IsInitialized())
				{
					It->InitResources();
					++NumMeshes;
				}
			}
			for (TObjectIterator<USkeletalMesh> It; It; ++It)
			{
				if (!It->IsTemplate() && It->GetResourceForRendering() && !It->GetResourceForRendering()->IsInitialized())
				{
					It->InitResources();
					++NumMeshes;
				}
			}
			UE_LOGF(LogUnrealConsole, Display, "Rendering bring-up: created render resources for %d meshes loaded before it", NumMeshes);
		}
	}

	void InstallMockDefaultMaterial()
	{
		using namespace Private;
#if UE59_COMPAT_HAS_FOREACHVALUEINSECTION
		GConfig->ForEachValueInSection(TEXT("/Script/Engine.Engine"), GEngineIni,
			[](FName KeyName, const FString& Value)
			{
				FString Key = KeyName.ToString();
				if (Key.Contains(TEXT("Default")) && Key.Contains(TEXT("Material")) && !Key.Contains(TEXT("Color")))
				{
					ReplacedDefaultMaterialConfig.Emplace(MoveTemp(Key), Value);
				}
			},
			/*bUseExpandedValues=*/false);
#else
		// UE59_COMPAT: walk the section (no ForEachValueInSection in 5.8); unexpanded values, as FN asks for
		if (const FConfigSection* EngineSection = GConfig->GetSection(TEXT("/Script/Engine.Engine"), false, GEngineIni))
		{
			for (const TPair<FName, FConfigValue>& Pair : *EngineSection)
			{
				FString Key = Pair.Key.ToString();
				if (Key.Contains(TEXT("Default")) && Key.Contains(TEXT("Material")) && !Key.Contains(TEXT("Color")))
				{
					ReplacedDefaultMaterialConfig.Emplace(MoveTemp(Key), Pair.Value.GetSavedValue());
				}
			}
		}
#endif
		SetDefaultMaterialConfig(/*bMock*/ true);
		NewObject<UMaterial>(GetTransientPackage(), UMaterial::StaticClass(),
			FName(TEXT("MockDefaultMaterial")), RF_Transient | RF_MarkAsRootSet);
	}

	bool IsRenderingAvailable()
	{
		return Private::bRenderingAvailable;
	}

	void ShutdownRenderingBeforeModules()
	{
		if (!Private::bCreatedRHI)
		{
			return;
		}
		// What UEditorEngine::PreExit does, which the minimal engine doesn't reach: finishes the shader symbol exports,
		// whose events otherwise outlive the event pool
		if (ITargetPlatformManagerModule* TargetPlatformManager = GetTargetPlatformManager())
		{
			ShutdownShaderCompilers(TargetPlatformManager->GetActiveTargetPlatforms());
		}
		ShutdownGlobalShaderMap();

		// FEngineLoop::AppPreExit deletes these; left running, the compiling thread outlives the statics it uses
		delete GShaderCompilingManager;
		GShaderCompilingManager = nullptr;
		delete GShaderCompilerStats;
		GShaderCompilerStats = nullptr;
	}

	void ShutdownRHI()
	{
		if (Private::bCreatedRHI)
		{
			RHIExit();
			Private::bCreatedRHI = false;
			Private::bRenderingAvailable = false;
		}
	}

	void ApplyRenderingSettings()
	{
		// Same order as FEngineLoop::PreInit; its streaming, garbage collection and network settings are left to the boot.
		GSystemSettings.Initialize(/*bHasEditorToken*/ true);
		UE::ConfigUtilities::ApplyCVarSettingsFromIni(TEXT("/Script/Engine.RendererSettings"), *GEngineIni, ECVF_SetByProjectSetting);
		UE::ConfigUtilities::ApplyCVarSettingsFromIni(TEXT("/Script/Engine.RendererOverrideSettings"), *GEngineIni, ECVF_SetByProjectSetting);
		Scalability::InitScalabilitySystem();
		UDeviceProfileManager::InitializeCVarsForActiveDeviceProfile();
		Scalability::LoadState(!GEditorSettingsIni.IsEmpty() ? GEditorSettingsIni : GGameUserSettingsIni);
	}

	bool EnsureRendering(FString* OutError)
	{
		using namespace Private;
#if !UC_WITH_RENDERING
		// UE59_COMPAT: bringing an RHI up on demand needs late shader registration (FN 59298940, 59712838; RenderCore,
		// the render lane's files) - CON-11. Until then the host stays without rendering, as before FN 59712606.
		if (OutError)
		{
			*OutError = TEXT("rendering on demand is not available in this engine build (UE 5.9 CON-11)");
		}
		return false;
#else
		check(IsInGameThread());

		if (bRenderingAvailable)
		{
			return true;
		}
		if (FinalFailureReason)
		{
			if (OutError)
			{
				*OutError = FinalFailureReason;
			}
			return false;
		}
		if (GDynamicRHI || !Cast<UUnrealConsoleMinimalEngine>(GEngine))
		{
			const TCHAR* Reason = GDynamicRHI ? TEXT("an RHI already exists that this bring-up did not create")
				: TEXT("rendering needs the minimal engine (-minimalengine)");
			UE_LOGF(LogUnrealConsole, Error, "Rendering bring-up failed: %ls.", Reason);
			if (OutError)
			{
				*OutError = Reason;
			}
			return false;
		}
		const double StartSeconds = FPlatformTime::Seconds();
		double StepStart = StartSeconds;

		RestoreDefaultMaterials();
		LogStep(TEXT("default materials restored"), StepStart);
		StepStart = FPlatformTime::Seconds();

		// Both gate FApp::CanEverRender, which RHIInit reads. The engine only sets the commandlet one from
		// FEngineLoop::PreInit, which Console skips, and Console runs commands as commandlets.
		FApp::SetNullRHIRequested(false);
		PRIVATE_GAllowCommandletRendering = true;

#if STATS
		// Rendering records stats into the thread-stats TLS slot FEngineLoop::PreInit allocates; the curated boot skips it.
		if (!FThreadStats::IsThreadingReady())
		{
			FThreadStats::StartThread();
		}
#endif

		// Components registered before now queued render resources to initialize once an RHI exists, and some of those
		// (a physics field's buffers) need global shaders, which do not exist until after RHIInit. Unregister them now and
		// register them again once rendering is up.
		TArray<UWorld*> LoadedWorlds;
		for (TObjectIterator<UWorld> It; It; ++It)
		{
			if (!It->IsTemplate() && It->Scene && It->IsInitialized() && !It->bIsTearingDown)
			{
				It->ClearWorldComponents();
				LoadedWorlds.Add(*It);
			}
		}

		EnableLateShaderRegistration();
		MapCoreShaderDirectories();
		CommitShaderRegistrations();
		LogStep(TEXT("shader registrations committed"), StepStart);

		StepStart = FPlatformTime::Seconds();
		RHIInit(/*bHasEditorToken*/ false);
		bCreatedRHI = GDynamicRHI != nullptr;
		LogStep(*FString::Printf(TEXT("RHIInit (%ls)"), GDynamicRHI ? GDynamicRHI->GetName() : TEXT("none")), StepStart);
		if (!GDynamicRHI || GUsingNullRHI)
		{
			const TCHAR* Reason = TEXT("RHIInit did not create an RHI that can render");
			FinalFailureReason = Reason;
			UE_LOGF(LogUnrealConsole, Error, "Rendering bring-up failed: %ls.", Reason);
			if (OutError)
			{
				*OutError = Reason;
			}
			FApp::SetNullRHIRequested(true);
			PRIVATE_GAllowCommandletRendering = false;
			for (UWorld* World : LoadedWorlds)
			{
				World->UpdateWorldComponents(/*bRerunConstructionScripts*/ false, /*bCurrentLevelOnly*/ false);
			}
			return false;
		}

		StepStart = FPlatformTime::Seconds();
		InitializeAfterRHI();
		LogStep(TEXT("shader types initialized"), StepStart);

		StepStart = FPlatformTime::Seconds();
		CompileGlobalShaderMap(/*bRefreshShaderMap*/ false);
		// D3D12 compiles global shaders asynchronously, and boot only gets away with that because the engine blocks
		// before anything renders.
		GShaderCompilingManager->ProcessAsyncResults(/*bLimitExecutionTime*/ false, /*bBlockOnGlobalShaderCompletion*/ true);
		LogStep(TEXT("global shaders ready"), StepStart);

		StepStart = FPlatformTime::Seconds();
		FinishRHIInitialization();
		InitializeRenderingState();
		EnableTextureStreaming();
		LogStep(TEXT("system textures and rendering state"), StepStart);

		StepStart = FPlatformTime::Seconds();
		CreateResourcesForLoadedContent();
		for (UWorld* World : LoadedWorlds)
		{
			World->UpdateWorldComponents(/*bRerunConstructionScripts*/ false, /*bCurrentLevelOnly*/ false);
		}
		LogStep(TEXT("render resources for loaded content"), StepStart);

		bRenderingAvailable = true;
		UE_LOGF(LogUnrealConsole, Display, "Rendering bring-up: done in %.1f ms (%ls, %ls)",
			(FPlatformTime::Seconds() - StartSeconds) * 1000.0, GDynamicRHI->GetName(), *LexToString(GMaxRHIShaderPlatform));

		// The engine's object references exist now, which modules started after boot held their handlers back for.
		OnDemandModules::BroadcastDeferredPostEngineInit();
		return true;
#endif // UC_WITH_RENDERING
	}

	bool PrepareWorldForRendering(UWorld* World, FString* OutError)
	{
		check(IsInGameThread());

		if (!Private::bRenderingAvailable || !World || !World->Scene)
		{
			const TCHAR* Reason = !Private::bRenderingAvailable ? TEXT("rendering has not been brought up")
				: !World ? TEXT("no world") : TEXT("the world has no scene");
			UE_LOGF(LogUnrealConsole, Error, "Preparing a world for rendering failed: %ls.", Reason);
			if (OutError)
			{
				*OutError = Reason;
			}
			return false;
		}

#if UC_WITH_RENDERING
		// A world created before the RHI existed sits at the default feature level, whose global shader map does not exist.
		if (World->GetFeatureLevel() != GMaxRHIFeatureLevel)
		{
			// UE 5.9 has no UWorld::SetShaderPlatform (UE6 does); ShaderPlatformChanged replaces the deprecated ChangeFeatureLevel
			World->ShaderPlatformChanged(GMaxRHIShaderPlatform, /*bShowSlowProgressDialog*/ false);
		}

		// FRendererModule::AllocateScene gives a process that is not a client (Console, like a commandlet) a no-op scene:
		// components register but get no scene proxies, so nothing draws.
		if (!World->Scene->GetRenderScene() || World->Scene->GetFeatureLevel() != GMaxRHIFeatureLevel)
		{
			TGuardValue<bool> ClientGuard(GIsClient, true);
			// UE59_COMPAT: 5.8's RecreateScene takes the feature level
			World->RecreateScene(GMaxRHIFeatureLevel, /*bBroadcastChange*/ false);
		}
		return World->Scene->GetRenderScene() != nullptr;
#else
		// UE59_COMPAT: unreachable while EnsureRendering reports rendering unavailable (CON-11); 5.8's UWorld has no
		// SetShaderPlatform and its RecreateScene takes a feature level
		return false;
#endif
	}
}
