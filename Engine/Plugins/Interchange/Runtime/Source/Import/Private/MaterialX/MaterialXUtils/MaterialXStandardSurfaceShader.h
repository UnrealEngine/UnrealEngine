// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR
#include "MaterialX/MaterialXUtils/MaterialXSurfaceShaderAbstract.h"

class FMaterialXStandardSurfaceShader :  public FMaterialXSurfaceShaderAbstract
{
protected:

	template<typename T, ESPMode>
	friend class SharedPointerInternals::TIntrusiveReferenceController;

	FMaterialXStandardSurfaceShader(UInterchangeBaseNodeContainer& BaseNodeContainer);

	virtual bool CanConnectSubsurfaceTransmissionToSurfaceShader() const override { return true; };

	virtual EInterchangeMaterialXShaders OpaqueShaderType() const override{return EInterchangeMaterialXShaders::StandardSurface; }

	virtual EInterchangeMaterialXShaders TranslucentShaderType() const override{return EInterchangeMaterialXShaders::StandardSurfaceTransmission; }

	virtual FSubsurfaceTransmissionInputs GetSubsurfaceTransmissionInputs() const override;

public:

	static TSharedRef<FMaterialXBase> MakeInstance(UInterchangeBaseNodeContainer& BaseNodeContainer);

	virtual UInterchangeBaseNode* Translate(MaterialX::NodePtr StandardSurfaceNode) override;

	virtual MaterialX::InputPtr GetInputNormal(MaterialX::NodePtr StandardSurfaceNode, const char*& InputNormal) const override;
};
#endif