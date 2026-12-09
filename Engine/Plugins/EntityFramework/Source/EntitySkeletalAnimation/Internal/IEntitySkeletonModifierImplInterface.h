// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IEntityModifierImplInterface.h"
#include "UObject/Interface.h"
#include "InterfaceInstance.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/UAFAssetData.h"
#include "Graph/WeakAnimGraphReference.h"
#include "Module/UAFWeakSystemReference.h"
#include "VerseString.h"
#include "VerseValue.h"
#include "IEntitySkeletonModifierImplInterface.generated.h"

namespace verse
{
class modifier_stack;
class modifier;
class listenable;
}

class UEntitySkeletonModifierStackImpl;
struct FUAFWeakSystemReference;
struct FMeshEntityComponentImpl_Skinned;

UINTERFACE()
class UEntitySkeletonModifierImplInterface : public UEntityModifierImplInterface
{
	GENERATED_BODY()
};

// Interface for native modifier(skeleton)s that have private implementations.
// Implementations are meant to themselves be stateless (hence the const functions). 
// Functions will be called on the CDO. 
// Any required state can be supported by Mass.
class IEntitySkeletonModifierImplInterface : public IEntityModifierImplInterface
{
	GENERATED_BODY()

public:
	// Lazily create the modifier(skeleton)'s UAF graph against the evaluating target's UAF system, if it does not already exist. 
	// NOTE: InMeshImpl is provided temporarily here as UAF systems currently require it. In the end we need to allow UAF systems to 
	// run standalone (or be able to transitively output to multiple meshes)
	virtual void EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, TNotNull<FMeshEntityComponentImpl_Skinned*> InMeshImpl) const {}

	// Chaining lifecycle. OnAttachInput wires this modifier's system(s) to read the incoming pose from the entry below
	// (PrerequisiteSystem; invalid = ref pose for the base entry) and tick after it; OnDetachInput removes that wiring. The
	// stack detaches every entry, then attaches them in order, each reconcile -- so a reorder cannot leave a stale
	// dependency. The easing modifier overrides to also feed/unfeed its eased target sub-entry.
	virtual void OnAttachInput(TInterfaceInstance<verse::modifier> InModifier, FUAFWeakSystemReference InPrerequisiteSystem) const;
	virtual void OnDetachInput(TInterfaceInstance<verse::modifier> InModifier) const;

	// Called when a property has been set in verse on a property contained in a modifier
	virtual void HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& PropertyName, FVerseValue const& NewValue, TNotNull<UObject*> InAsset) const {}

	// Called to handle play
	virtual void HandlePlay(TInterfaceInstance<verse::modifier> InModifier) const {}

	// Called to handle pause
	virtual void HandlePause(TInterfaceInstance<verse::modifier> InModifier) const {}

	// Called to handle setting the current time
	virtual void HandleSetCurrentTime(TInterfaceInstance<verse::modifier> InModifier, double InCurrentTime) const {}
};
