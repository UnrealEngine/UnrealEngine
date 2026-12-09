// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InterfaceInstance.h"
#include "EntityProxySkeletonModifier.h"
#include "UAF/UAFAssetData.h"
#include "IEntitySkeletonModifierImplInterface.h"
#include "EntitySkeletonProxyModifierImpl.generated.h"

struct FMeshEntityComponentImpl_Skinned;

namespace verse
{
	class modifier;
}

struct FEntitySkeletonModifierSystemFragment;

// Implementation for proxy_skeleton_modifier
UCLASS()
class UEntitySkeletonProxyModifierImpl : public UObject, public IEntitySkeletonModifierImplInterface
{
	GENERATED_BODY()

	// IEntitySkeletonModifierImplInterface interface
	virtual TNotNull<UClass*> GetModifierType() const override;
	virtual TNotNull<UStruct*> GetValueType() const override;
	virtual void OnModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void OnModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const override;
	virtual void EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, TNotNull<FMeshEntityComponentImpl_Skinned*> InMeshImpl) const override;
	virtual void OnAttachInput(TInterfaceInstance<verse::modifier> InModifier, FUAFWeakSystemReference InPrerequisiteSystem) const override;
	virtual void OnDetachInput(TInterfaceInstance<verse::modifier> InModifier) const override;

	// SourceEntity -> mesh_component -> has_skeletal_animation stack -> render-output system. Returns invalid if
	// SourceEntity is unset, isn't a skeleton stack, or that stack has no entries yet.
	static FUAFWeakSystemReference ResolveSourceRenderSystem(TNonNullPtr<verse::proxy_skeleton_modifier> InProxySkeleton);

	// Resolves the source and (re)publishes it to InputPose, updating the tick prerequisite to match.
	// Called from EnsureUAFDataPresent every reconcile. That is the only hook that runs regardless of stack position.
	static void RefreshInputPose(TInterfaceInstance<verse::modifier> InModifier, FEntitySkeletonModifierSystemFragment& SystemFragment);
};
