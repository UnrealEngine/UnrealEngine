// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR
#include "MaterialX/MaterialXUtils/MaterialXSurfaceShaderAbstract.h"

class FMaterialXOpenPBRSurfaceShader : public FMaterialXSurfaceShaderAbstract
{
private:
	struct FPrivateToken { explicit FPrivateToken() = default; };

public:

	explicit FMaterialXOpenPBRSurfaceShader(FPrivateToken, UInterchangeBaseNodeContainer& BaseNodeContainer);

protected:

	virtual bool CanConnectSubsurfaceTransmissionToSurfaceShader() const override { return true; };
	
	virtual EInterchangeMaterialXShaders OpaqueShaderType() const override { return EInterchangeMaterialXShaders::OpenPBRSurface; }

	virtual EInterchangeMaterialXShaders TranslucentShaderType() const override { return EInterchangeMaterialXShaders::OpenPBRSurfaceTransmission; }

	virtual FSubsurfaceTransmissionInputs GetSubsurfaceTransmissionInputs() const override;

public:

	static TSharedRef<FMaterialXBase> MakeInstance(UInterchangeBaseNodeContainer& BaseNodeContainer);

	virtual UInterchangeBaseNode* Translate(MaterialX::NodePtr OpenPBRSurfaceNode) override;

	virtual MaterialX::InputPtr GetInputNormal(MaterialX::NodePtr OpenPbrSurfaceShaderNode, const char*& InputNormal) const override;
};

#endif //WITH_EDITOR
