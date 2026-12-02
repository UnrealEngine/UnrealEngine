// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/MeshDeformerHost.h"

namespace UE::MeshDeformer::Private
{
	// Deformer host for actor components: binding candidates are the components of the owning actor.
	class FActorComponentMeshDeformerHost : public IMeshDeformerHost
	{
	public:
		virtual void ForEachBindingCandidate(UObject* InHost, TFunctionRef<EIteration(UObject*)> InFunction) const override;

		// Stateless, so every actor component shares this instance.
		static FActorComponentMeshDeformerHost& Get();
	};
}
