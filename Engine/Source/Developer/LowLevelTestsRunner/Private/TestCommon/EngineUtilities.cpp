// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_ENGINE

#include "TestCommon/EngineUtilities.h"
#include "TestCommon/NullEngineLoop.h"

#include "CoreMinimal.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DistanceFieldVolumeData.h"
#include "EngineFontServices.h"
#include "Engine/GameEngine.h"
#include "Modules/ModuleManager.h"
#include "RenderUtils.h"
#include "RHIGlobals.h"
#include "ShaderCompiler.h"
#include "ShaderParameterMetadata.h"

#if WITH_COREUOBJECT
	#include "Internationalization/EnginePackageLocalizationCache.h"
	#include "Internationalization/PackageLocalizationManager.h"
	#include "Misc/ConfigCacheIni.h"
	#include "Misc/PackageName.h"
	#include "Templates/SharedPointer.h"
	#include "UObject/Linker.h"
	#include "UObject/LinkerLoad.h"
	#include "UObject/Package.h"
	#include "UObject/PackageResourceManager.h"
	#include "UObject/ReferencerFinder.h"
	#include "UObject/UObjectHash.h"
#endif

struct GlobalEngineInitialization
{
	GlobalEngineInitialization()
	{
		// Any initialization to be triggered before other global objects
	}
} GEngineInitializationLowLevelTests;

void InitRendering()
{
	FGenericDataDrivenShaderPlatformInfo::Initialize();

	FShaderParametersMetadataRegistration::CommitAll();
	FShaderTypeRegistration::CommitAll();
	FShaderParametersMetadata::InitializeAllUniformBufferStructs();

	GShaderCompilerStats = new FShaderCompilerStats();

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::PreRHIInit);

	const bool bHasEditorToken = WITH_EDITOR;
	RHIInit(bHasEditorToken);

	RenderUtilsInit();
}

void InitEngine()
{
#if WITH_COREUOBJECT
	FString GameEngineClassName;
	GConfig->GetString(TEXT("/Script/Engine.Engine"), TEXT("GameEngine"), GameEngineClassName, GEngineIni);
	UClass* EngineClass = StaticLoadClass(UEngine::StaticClass(), nullptr, *GameEngineClassName);

	GEngine = NewObject<UEngine>(GetTransientPackage(), EngineClass);

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::EndOfEngineInit);

	FPackageLocalizationManager::Get().InitializeFromLazyCallback([](FPackageLocalizationManager& InPackageLocalizationManager)
	{
		InPackageLocalizationManager.InitializeFromCache(MakeShareable(new FEnginePackageLocalizationCache()));
	});
#endif
}

void LoadEngineModules()
{
	FModuleManager::Get().LoadModule(TEXT("Engine"));
}

void CleanupEngine()
{
	if (FEngineFontServices::IsInitialized())
	{
		FEngineFontServices::Destroy();
	}
}

void CleanRendering()
{
	FRenderResource::ReleaseRHIForAllResources();
	RHIExit();
	GRHIGlobals.IsRHIInitialized = false;
}

#endif // WITH_ENGINE
