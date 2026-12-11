// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "MaterialX/MaterialXUtils/MaterialXLightShaderAbstract.h"

class FMaterialXDirectionalLightShader : public FMaterialXLightShaderAbstract
{
private:
	struct FPrivateToken { explicit FPrivateToken() = default; };

public:

	explicit FMaterialXDirectionalLightShader(FPrivateToken, UInterchangeBaseNodeContainer& BaseNodeContainer);

	static TSharedRef<FMaterialXBase> MakeInstance(UInterchangeBaseNodeContainer& BaseNodeContainer);

	virtual UInterchangeBaseNode* Translate(MaterialX::NodePtr PointLightShaderNode) override;

	static void GetDirection(MaterialX::InputPtr DirectionInput, FTransform& Transform);
};
#endif
