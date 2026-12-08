// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RHIFeatureLevel.h"

class FMaterialParameterCollectionBufferStore;

/** The part of a scene that render code below Engine reads. Engine's FSceneInterface derives from it. */
class FRenderSceneInterface
{
public:
	ERHIFeatureLevel::Type GetFeatureLevel() const { return FeatureLevel; }

	/** Store of shared uniform buffers for material parameter collections instanced in this scene. */
	virtual FMaterialParameterCollectionBufferStore* GetParameterCollectionBufferStore() const { return nullptr; }

protected:
	explicit FRenderSceneInterface(ERHIFeatureLevel::Type InFeatureLevel)
		: FeatureLevel(InFeatureLevel)
	{
	}

	~FRenderSceneInterface() = default;

	/** This scene's feature level */
	ERHIFeatureLevel::Type FeatureLevel;
};
