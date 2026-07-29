// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/VerseAssetsReflection.h"
#include "Assets/AssetTypes.h"
#include "Assets/VerseInputActionReflection.h"
#include "Assets/VerseMaterialReflection.h"
#include "Assets/SoundAssetReflection.h"
#include "Assets/VerseMeshReflection.h"
#include "Assets/VerseParticleSystemAssetReflection.h"
#include "Assets/VerseParticleDataChannelReflection.h"
#include "ISolarisModule.h"
#include "Assets/VerseAnimationReflection.h"
#include "Assets/VerseUAFSystemReflection.h"
#include "Assets/VerseSkeletalMeshReflection.h"
#include "PropertyInterface/PropertyInterfaceReflection.h"
#include "PropertyInterface/VerseParameterizedPropertyInterface.h"
#include "Assets/VerseControlRigReflection.h"
#include "Assets/VerseTextureReflection.h"

namespace verse
{

namespace VerseAssetsReflection
{
#if WITH_VERSE_COMPILER
	Verse::AssetReflection::FRegistrar Registrar;
#endif

	void RegisterTypes()
	{
#if WITH_VERSE_COMPILER
		//Add to these lists for new asset reflections
		Registrar
			.RegisterOverrides(
			{
				MakeShared<FPropertyInterfaceAssetReflection>(FPropertyInterfaceAssetReflection::GetVersePropertyInterfaceClassAssetPath(), FPropertyInterfaceAssetReflection::GetPropertyInterfaceBlueprintAssetPath()),
				MakeShared<ControlRigReflection::FControlRigBlueprintAssetReflectionOverride>(
					ControlRigReflection::FControlRigBlueprintAssetReflectionOverride::GetVerseControlRigClassAssetPath(),
					ControlRigReflection::FControlRigBlueprintAssetReflectionOverride::GetControlRigBlueprintAssetPath()),
			})
			.RegisterInstancedAssets(
			{
				MakeShared<InputActionReflection::InstancedReflection>(input_action::StaticClass()->GetName()),
				MakeShared<MaterialReflection::FMaterialInstancedReflection>(material::StaticClass()->GetName()),
				MakeShared<MeshReflection::MeshInstancedReflection>(mesh::StaticClass()->GetName()),
				MakeShared<MeshReflection::SkeletalMeshInstancedReflection>(skeletal_mesh::StaticClass()->GetName()),
				MakeShared<SoundReflection::InstancedReflection>(metasound::StaticClass()->GetName()),
				MakeShared<SoundReflection::InstancedReflection>(sound_wave::StaticClass()->GetName()),
				ParticleReflection::MakeParticleSystemAssetReflection(verse::particle_system::StaticClass()->GetName()),
				MakeShared<ParticleReflection::FParticleDataChannelReflection>(verse::particle_data_channel::StaticClass()->GetName()),
				MakeShared<AnimationReflection::FAnimationReflection>(animation_sequence::StaticClass()->GetName()),
				MakeShared<UAFSystemReflection::FUAFSystemReflection>(uaf_system::StaticClass()->GetName()),
				MakeShared<FInstancedPropertyInterfaceAssetReflection>(property_interface_UE5_definition::StaticClass()->GetName()),
				MakeShared<TextureReflection::FTextureReflection>(texture::StaticClass()->GetName()),
				MakeShared<ControlRigReflection::FControlRigReflection>(control_rig::StaticClass()->GetName()),
				MakeShared<ControlRigReflection::FControlRigReflection>(control_rig_blueprint::StaticClass()->GetName()),
			});
#endif
	}

	void UnregisterTypes()
	{
#if WITH_VERSE_COMPILER
		Registrar.Unregister();
#endif
	}
}
}
