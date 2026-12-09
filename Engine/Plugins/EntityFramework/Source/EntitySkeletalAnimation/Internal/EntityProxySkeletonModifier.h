// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SceneGraph.proxy_skeleton_modifier.gen.h"
#include "VerseModifier.h"
#include "IVerseModifierImplInterface.h"
#include "Mass/EntityHandle.h"
#include "Net/Iris/ReplicationSystem/NetRootObjectAdapter.h"
#include "Cancelable.h"
#include "EntityModifierBase.h"
#include "EntityProxySkeletonModifier.generated.h"

namespace verse
{
	class entity;
	class skeletal_animation_retarget_method;
}

#define UE_API ENTITYSKELETALANIMATION_API

// @import_as target for verse::proxy_skeleton_modifier.
UCLASS(Abstract)
class UEntityProxySkeletonModifierBase : public UEntityModifierBase
{
	GENERATED_BODY()
};

namespace verse
{

// Follows the skeletal animation of SourceEntity's mesh, so this mesh follows another mesh.
// The runtime work of republishing the source stack output lives in UEntitySkeletonProxyModifierImpl.
class proxy_skeleton_modifier : public UEntityProxySkeletonModifierBase
{
	PROXY_SKELETON_MODIFIER_DEF()

public:
	// Verse functions
	UE_API FVerseValue Evaluate(FVerseValue const& InValue) const;
	UE_API void OnRep_SourceEntity();
	UE_API void NativeConstructInternal();

	// Verse fields
	TPtr<TOptional<TNonNullPtr<verse::entity>>> SourceEntity;
	TPtr<TOptional<TNonNullPtr<verse::skeletal_animation_retarget_method>>> RetargetMethod;

protected:
	// UEntityModifierBase interface
	UE_API virtual bool TryCreateModifier() override;
	UE_API virtual void OnDestroyModifier() override;
};

}

#undef UE_API
