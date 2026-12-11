// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR
#include "MaterialXPointLightShader.h"

class FMaterialXSpotLightShader : public FMaterialXPointLightShader
{
private:
	struct FPrivateToken { explicit FPrivateToken() = default; };

public:

	explicit FMaterialXSpotLightShader(FPrivateToken, UInterchangeBaseNodeContainer & BaseNodeContainer);

	static TSharedRef<FMaterialXBase> MakeInstance(UInterchangeBaseNodeContainer& BaseNodeContainer);

	virtual UInterchangeBaseNode* Translate(MaterialX::NodePtr SpotLightShaderNode) override;

	void SetInnerAngle();

	void SetOuterAngle();
};

#endif