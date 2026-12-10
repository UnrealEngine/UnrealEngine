// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_COREUOBJECT

#include "TestCommon/CoreUObjectUtilities.h"

#include "HAL/PlatformFileManager.h"
#include "Internationalization/PackageLocalizationManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"
#include "UObject/GCObject.h"
#include "UObject/Package.h"
#include "UObject/PackageResourceManager.h"
#include "UObject/ReferencerFinder.h"
#include "UObject/UObjectBase.h"
#include "UObject/UObjectGlobals.h"

#if WITH_EDITOR
#include "Serialization/BulkDataRegistry.h"
#endif // WITH_EDITOR

#if WITH_ENGINE
#if UE_LLT_USE_PLATFORM_FILE_STUB
#include "UObject/LinkerLoad.h"
#endif // UE_LLT_USE_PLATFORM_FILE_STUB
#if UE_LLT_WITH_MOCK_ENGINE_DEFAULTS
#include "Materials/Material.h"
#endif // UE_LLT_WITH_MOCK_ENGINE_DEFAULTS
#include "Internationalization/EnginePackageLocalizationCache.h"
#include "Styling/UMGCoreStyle.h"
#endif //WITH_ENGINE


#if WITH_ENGINE && UE_LLT_USE_PLATFORM_FILE_STUB
namespace
{
	const TCHAR* const KnownEngineMissingPackages[] = {
		// The mock engine defaults live in the transient package, so config-driven fallback loads
		// (e.g. UMaterial default materials) target /Engine/Transient, which can never exist on disk.
		TEXT("/Engine/Transient"),
		TEXT("/Engine/EngineResources/DefaultTexture"),
		TEXT("/Engine/EngineResources/DefaultTextureCube"),
		TEXT("/Engine/EngineResources/DefaultVolumeTexture"),
		TEXT("/Engine/EngineFonts/RobotoDistanceField"),
		TEXT("/Engine/EngineMaterials/DefaultTextMaterialOpaque"),
		TEXT("/Engine/EngineDamageTypes/DmgTypeBP_Environmental"),
		TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst"),
		TEXT("/Engine/EngineMeshes/Sphere"),
		TEXT("/Engine/EngineResources/WhiteSquareTexture"),
		TEXT("/Engine/EngineResources/GradientTexture0"),
		TEXT("/Engine/EngineResources/Black"),
		TEXT("/Engine/EngineDebugMaterials/VolumeToRender"),
		TEXT("/Engine/EngineDebugMaterials/M_VolumeRenderSphereTracePP"),
		TEXT("/Engine/EngineFonts/Roboto"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent_OneSided"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent_OutputDepthAndVelocity"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent_OutputDepthAndVelocity_OneSided"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Opaque"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Opaque_OneSided"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Masked"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Masked_OneSided")
	};
}
#endif // WITH_ENGINE && UE_LLT_USE_PLATFORM_FILE_STUB

#if WITH_ENGINE && UE_LLT_WITH_MOCK_ENGINE_DEFAULTS
namespace
{
	// PreCDO fires once per processed module batch, so this runs more than once.
	void CreateMockDefaultMaterialIfMissing()
	{
		const FName MockDefaultMaterialName("MockDefaultMaterial");
		if (!StaticFindObjectFast(UMaterial::StaticClass(), GetTransientPackage(), MockDefaultMaterialName))
		{
			NewObject<UMaterial>(GetTransientPackage(), UMaterial::StaticClass(), MockDefaultMaterialName, RF_Transient | RF_MarkAsRootSet);
		}
	}
}
#endif // WITH_ENGINE && UE_LLT_WITH_MOCK_ENGINE_DEFAULTS

void LoadUObjectModule()
{
	RegisterModularObjectsProcessing();

#if WITH_ENGINE && UE_LLT_WITH_MOCK_ENGINE_DEFAULTS
	GConfig->SetString(TEXT("/Script/Engine.Engine"), TEXT("AIControllerClassName"), TEXT("/Script/AIModule.AIController"), GEngineIni);
	GConfig->SetString(TEXT("/Script/Engine.Engine"), TEXT("DefaultMaterialName"), TEXT("/Engine/Transient.MockDefaultMaterial"), GEngineIni);
	GConfig->SetString(TEXT("/Script/Engine.Engine"), TEXT("DefaultLightFunctionMaterialName"), TEXT("/Engine/Transient.MockDefaultMaterial"), GEngineIni);
	GConfig->SetString(TEXT("/Script/Engine.Engine"), TEXT("DefaultDeferredDecalMaterialName"), TEXT("/Engine/Transient.MockDefaultMaterial"), GEngineIni);
	GConfig->SetString(TEXT("/Script/Engine.Engine"), TEXT("DefaultPostProcessMaterialName"), TEXT("/Engine/Transient.MockDefaultMaterial"), GEngineIni);
#endif // WITH_ENGINE && UE_LLT_WITH_MOCK_ENGINE_DEFAULTS

	FModuleManager::Get().LoadModule(TEXT("CoreUObject"));
	FCoreDelegates::OnInit.Broadcast();
}

void InitializeUObjectSystem()
{
	FPackageName::RegisterShortPackageNamesForUObjectModules();
	IPackageResourceManager::Initialize();

#if WITH_EDITOR
	IBulkDataRegistry::Initialize();
#endif

#if WITH_ENGINE
	FUMGCoreStyle::ResetToDefault();

#if UE_LLT_USE_PLATFORM_FILE_STUB
	for (const TCHAR* MissingPackage : KnownEngineMissingPackages)
	{
		FLinkerLoad::AddKnownMissingPackage(FName(MissingPackage));
	}

	// The mock engine config keeps AIControllerClassName pointing at the AIModule class so that the
	// object-path check in the APawn constructor holds, but test targets that don't link AIModule
	// can't resolve the class; register the script package as known missing so the load fails quietly.
	if (!FModuleManager::Get().ModuleExists(TEXT("AIModule")))
	{
		FLinkerLoad::AddKnownMissingPackage(FName("/Script/AIModule"));
	}
#endif // UE_LLT_USE_PLATFORM_FILE_STUB
#endif // WITH_ENGINE

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::PreObjectSystemReady);

#if WITH_ENGINE && UE_LLT_WITH_MOCK_ENGINE_DEFAULTS
	// On PreCDO the partials modules add to the material classes are linked, so the mock gets them constructed (made
	// earlier, it would have none, yet have them destructed when objects are purged), and no CDO has been built yet, so
	// CDO constructors that resolve the default materials (e.g. ADynamicMeshActor) find the mock.
	const FDelegateHandle MockDefaultMaterialHandle = FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate.AddLambda(
		[](FName /*Package*/, ECompiledInUObjectsRegisteredStatus Status)
		{
			if (Status == ECompiledInUObjectsRegisteredStatus::PreCDO)
			{
				CreateMockDefaultMaterialIfMissing();
			}
		});
#endif // WITH_ENGINE && UE_LLT_WITH_MOCK_ENGINE_DEFAULTS

	ProcessNewlyLoadedUObjects();

#if WITH_ENGINE && UE_LLT_WITH_MOCK_ENGINE_DEFAULTS
	FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate.Remove(MockDefaultMaterialHandle);
	// Still before ObjectSystemReady, whose registrants could otherwise be first to make a material and resolve the
	// default materials.
	CreateMockDefaultMaterialIfMissing();
#endif // WITH_ENGINE && UE_LLT_WITH_MOCK_ENGINE_DEFAULTS

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::ObjectSystemReady);

	FModuleManager::Get().StartProcessingNewlyLoadedObjects();

	FGCObject::StaticInit();
	if (GUObjectArray.IsOpenForDisregardForGC())
	{
		GUObjectArray.CloseDisregardForGC();
	}
	FReferencerFinder::NotifyRegistrationComplete();
}

void InitializeNewAsyncIO()
{
	FPlatformFileManager::Get().InitializeNewAsyncIO();
}

void InitPackageLocalizationManager()
{
#if WITH_ENGINE
	FPackageLocalizationManager::Get().InitializeFromLazyCallback([](FPackageLocalizationManager& InPackageLocalizationManager)
		{
			InPackageLocalizationManager.InitializeFromCache(MakeShareable(new FEnginePackageLocalizationCache()));
		});
#endif // WITH_ENGINE
}

void CleanupCoreUObject()
{
	FCoreDelegates::OnPreExit.Broadcast();
	FCoreDelegates::OnExit.Broadcast();

#if WITH_EDITOR
	IBulkDataRegistry::Shutdown();
#endif

	IPackageResourceManager::Shutdown();
	FModuleManager::Get().UnloadModule("AssetRegistry", true);
}

#endif // WITH_COREUOBJECT