// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "MaterialX/MaterialXUtils/MaterialXSurfaceShaderAbstract.h"

/** Handles <displacement> node from the pbrlib, we derive the class from FMaterialXSurfaceShaderAbstract to avoid issue when we StaticCast in the SurfaceMaterial, and because we also need a shader graph */
class FMaterialXDisplacementShader : public FMaterialXSurfaceShaderAbstract
{
private:
	struct FPrivateToken { explicit FPrivateToken() = default; };

public:

	explicit FMaterialXDisplacementShader(FPrivateToken, UInterchangeBaseNodeContainer& BaseNodeContainer);

	static TSharedRef<FMaterialXBase> MakeInstance(UInterchangeBaseNodeContainer& BaseNodeContainer);

	virtual UInterchangeBaseNode* Translate(MaterialX::NodePtr DisplacementNode) override;
};
#endif