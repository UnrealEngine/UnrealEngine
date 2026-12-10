// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/ComponentInterfaces.h"
#include "Misc/Iteration.h"
#include "Templates/Function.h"

/**
 * Describes an object that can host a mesh deformer,
 * beyond what IPrimitiveComponent and ISkinnedMeshComponent already answer (scene, transform, mesh object, LOD).
 * A host is any UObject that the component interface registry resolves, so hosts do not have to be actor components.
 * Resolve it with TComponentInterfaceProvider<IMeshDeformerHost>::Provides(HostObject).
 */
class IMeshDeformerHost : public TComponentInterfaceBase<IMeshDeformerHost>
{
public:
	/**
	 * Calls InFunction for each object that may satisfy a non-primary deformer binding of InHost, until it returns Break.
	 * One implementation can serve every host of a class, which is why the host is passed in.
	 */
	virtual void ForEachBindingCandidate(UObject* InHost, TFunctionRef<EIteration(UObject*)> InFunction) const = 0;
};
