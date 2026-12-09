// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HasUAFSharedVariables.h"

#include "Assets/AssetTypes.h"
#include "Component.h"
#include "Entity.h"
#include "EntitySkeletalAnimation.h"
#include "IEntitySkeletonModifierImplInterface.h"
#include "InterfaceInstance.h"
#include "MeshEntityComponent.h"
#include "SceneGraph.has_skeletal_animation.gen.h"
#include "VerseModifierStack.h"
#include "VerseValue.h"
#include "Variables/AnimNextSharedVariables.h"

#include "SceneGraph.has_uaf_shared_variables.gen.ipp"

namespace verse::SceneGraph
{

// Native behaviour behind has_uaf_shared_variables.SetProperty's interface default (it can't be an inherited base-class
// method - that would collide on entity component-uniqueness), so every implementer's defaulted SetProperty calls this.
void RouteUAFSharedVariableSet(TInterfaceInstance<verse::has_uaf_shared_variables> Component, TInterfaceInstance<verse::animation_asset> Asset, verse::string const& PropertyName, FVerseValue const& NewValue)
{
	// Resolve the shared-variables asset (the namespace the variable name resolves against) from InternalAsset.
	verse::asset* VerseAsset = static_cast<verse::asset*>(Asset.GetObject().Get());
	UUAFSharedVariables* SharedVariablesAsset = VerseAsset ? Cast<UUAFSharedVariables>(VerseAsset->GetSoftObjectPtr().Get()) : nullptr;
	if (SharedVariablesAsset == nullptr)
	{
		return;
	}

	// Hand the set to a running UAF system's modifier impl (inlined from the former skeletal_animation::SetObjectProperty).
	const auto RouteToSystem = [&PropertyName, &NewValue, SharedVariablesAsset](skeletal_animation* System)
	{
		if (const IEntitySkeletonModifierImplInterface* Impl = skeletal_animation::GetImplForModifier(System))
		{
			Impl->HandleSetPropertyFromVerse(System, PropertyName, NewValue, SharedVariablesAsset);
		}
	};

	// Forward the SetProperty to every UAF system on the component's entity's mesh skeletal stack, so one shared-variables instance can feed multiple same-asset systems.
	verse::component* OwnerComponent = Cast<verse::component>(Component.GetObject().Get());
	if (OwnerComponent == nullptr)
	{
		return;
	}
	entity* OwnerEntity = OwnerComponent->GetEntity();
	if (OwnerEntity == nullptr)
	{
		return;
	}

	// The shared-variables component and the system it feeds are expected to be siblings on the same entity.
	mesh_component* MeshComponent = OwnerEntity->GetComponentByType<mesh_component>();
	if (MeshComponent == nullptr)
	{
		return;
	}

	// Only Scene Graph animation meshes implement has_skeletal_animation, and TInterfaceInstance check()s it
	if (!MeshComponent->GetClass()->ImplementsInterface(has_skeletal_animation::StaticClass()))
	{
		return;
	}
	TInterfaceInstance<has_skeletal_animation> HasSkeletalAnimation(MeshComponent);
	TIfNoRuntimeError<TNonNullPtr<modifier_stack>> ModifierStack = HasSkeletalAnimation->GetSkeletalAnimation(FExecutionContext::GetActiveContext());
	if (ModifierStack.GetNativeCallResult() != EVerseNativeCallResult::Valid)
	{
		return;
	}

	// A UAF system manifests as a skeletal_animation modifier on the stack. This routes to every skeletal_animation on the
	// stack; each modifier's impl handles it (the UAF-system impl writes its variable store, others no-op or use their own asset).
	for (int32 EntryIndex = 0, NumEntries = (*ModifierStack)->GetNumStackEntries(); EntryIndex < NumEntries; ++EntryIndex)
	{
		const TOptional<FVerseModifierStackEntry> Entry = (*ModifierStack)->GetStackEntry(EntryIndex);
		if (!Entry.IsSet())
		{
			continue;
		}

		if (skeletal_animation* SkeletalAnimation = Cast<skeletal_animation>(Entry->GetModifier().GetObject().Get()))
		{
			RouteToSystem(SkeletalAnimation);
		}
	}
}

}
