// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComponentEditorModule.h"

#include "AssetComponentEditorUtilities/DecalAssetComponentEditorUtilities.h"
#include "AssetComponentEditorUtilities/MeshAssetComponentEditorUtilities.h"
#include "AssetComponentEditorUtilities/ParticleSystemAssetComponentEditorUtilities.h"
#include "AssetComponentEditorUtilities/SoundAssetComponentEditorUtilities.h"
#include "Components/AssetComponentDetails.h"
#include "Components/AssetComponentHelpers.h"
#include "Engine/StaticMesh.h"
#include "EntityEditorModule.h"
#include "Materials/MaterialInterface.h"
#include "MeshEntityComponent.h"
#include "MetasoundSource.h"
#include "NiagaraSystem.h"
#include "ParticleSystemEntityComponent.h"
#include "DecalEntityComponent.h"
#include "PropertyEditorModule.h"
#include "SoundComponent.h"
#include "Engine/SkeletalMesh.h"
#include "RenderSettings/PostFxSettingsComponent.h"
#include "RenderSettings/PostFxComponentCustomization.h"
#include "RenderSettings/RenderSettingsVolumeComponent.h"
#include "RenderSettings/RenderSettingsVolumeComponentCustomization.h"

void FComponentEditorModule::StartupModule()
{
	FEntityEditorModule& EntityEditorModule = FModuleManager::Get().LoadModuleChecked<FEntityEditorModule>(TEXT("EntityEditor"));
	FAssetComponentHelpers& AssetComponentHelpers = EntityEditorModule.GetAssetComponentHelpers();
	auto RegisterEditorUtilities = [this, &AssetComponentHelpers](const TSubclassOf<verse::component> InComponentClass, TNotNull<const UClass*> InAssetClass, TSharedRef<IAssetComponentEditorUtilities> InEditorUtilities)
	{
		AssetComponentHelpers.RegisterEditorUtilities(InComponentClass, InAssetClass, InEditorUtilities);
		RegisteredCustomEditorClassPathNames.Add(InComponentClass->GetClassPathName());
	};
	RegisterEditorUtilities(verse::mesh_component::StaticClass(), UStaticMesh::StaticClass(), MakeShared<FMeshAssetComponentEditorUtilities>());
	RegisterEditorUtilities(verse::mesh_component::StaticClass(), USkeletalMesh::StaticClass(), MakeShared<FMeshAssetComponentEditorUtilities>());
	RegisterEditorUtilities(verse::particle_system_component::StaticClass(), UNiagaraSystem::StaticClass(), MakeShared<FParticleSystemAssetComponentEditorUtilities>());
	RegisterEditorUtilities(verse::sound_component::StaticClass(), UMetaSoundSource::StaticClass(), MakeShared<FSoundAssetComponentEditorUtilities>());
	RegisterEditorUtilities(verse::decal_component::StaticClass(), UMaterialInterface::StaticClass(), MakeShared<FDecalAssetComponentEditorUtilities>());

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	auto RegisterCustomClassLayout = [this, &PropertyEditorModule](FName ClassName, FOnGetDetailCustomizationInstance DetailLayoutDelegate, FRegisterCustomClassLayoutParams Params = FRegisterCustomClassLayoutParams())
	{
		PropertyEditorModule.RegisterCustomClassLayout(ClassName, DetailLayoutDelegate, Params);
		RegisteredCustomLayoutClassNames.Add(ClassName);
	};
	RegisterCustomClassLayout(verse::mesh_component::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FAssetComponentDetails::MakeInstance));
	RegisterCustomClassLayout(verse::particle_system_component::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FAssetComponentDetails::MakeInstance));
	RegisterCustomClassLayout(verse::sound_component::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FAssetComponentDetails::MakeInstance));
	RegisterCustomClassLayout(verse::post_fx_settings_component::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FPostFxComponentCustomization::MakeInstance));
	RegisterCustomClassLayout(verse::render_settings_volume_component::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FRenderSettingsVolumeComponentCustomization::MakeInstance));
}

void FComponentEditorModule::ShutdownModule()
{
	FEntityEditorModule* EntityEditorModule = FModuleManager::Get().GetModulePtr<FEntityEditorModule>(TEXT("EntityEditor"));
	if (EntityEditorModule != nullptr)
	{
		FAssetComponentHelpers& AssetComponentHelpers = EntityEditorModule->GetAssetComponentHelpers();
		for (const FTopLevelAssetPath& RegisteredType : RegisteredCustomEditorClassPathNames)
		{
			AssetComponentHelpers.UnregisterEditorUtilities(RegisteredType);
		}
		RegisteredCustomEditorClassPathNames.Empty();
	}

	FPropertyEditorModule* PropertyEditorModule = FModuleManager::Get().GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor"));
	if (PropertyEditorModule != nullptr)
	{
		for (const FName& RegisteredType : RegisteredCustomLayoutClassNames)
		{
			PropertyEditorModule->UnregisterCustomClassLayout(RegisteredType);
		}
		RegisteredCustomLayoutClassNames.Empty();
	}
}

FComponentEditorModule::~FComponentEditorModule() = default;

IMPLEMENT_MODULE(FComponentEditorModule, ComponentEditor)
