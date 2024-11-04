// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Json/GLTFJsonCore.h"
#include "Converters/GLTFConverter.h"
#include "Converters/GLTFBuilderContext.h"

class ULightComponent;

typedef TGLTFConverter<FGLTFJsonLight*, const ULightComponent*> IGLTFLightConverter;
typedef TGLTFConverter<FGLTFJsonLightIES*, const ULightComponent*> IGLTFLightIESConverter;
typedef TGLTFConverter<FGLTFJsonLightIESInstance*, const ULightComponent*> IGLTFLightIESInstanceConverter;


class GLTFEXPORTER_API FGLTFLightConverter : public FGLTFBuilderContext, public IGLTFLightConverter
{
public:

	using FGLTFBuilderContext::FGLTFBuilderContext;

protected:

	virtual FGLTFJsonLight* Convert(const ULightComponent* LightComponent) override;
};

//IES export is not supported runtime, as we don't have access to the AssetImportData (which stores the SourceFileContent for the IES file).
class GLTFEXPORTER_API FGLTFLightIESConverter : public FGLTFBuilderContext, public IGLTFLightIESConverter
{
public:

	using FGLTFBuilderContext::FGLTFBuilderContext;

protected:

	virtual FGLTFJsonLightIES* Convert(const ULightComponent* LightComponent) override;
};

//IES export is not supported runtime, as we don't have access to the AssetImportData (which stores the SourceFileContent for the IES file).
class GLTFEXPORTER_API FGLTFLightIESInstanceConverter : public FGLTFBuilderContext, public IGLTFLightIESInstanceConverter
{
public:

	using FGLTFBuilderContext::FGLTFBuilderContext;

protected:

	virtual FGLTFJsonLightIESInstance* Convert(const ULightComponent* LightComponent) override;
};
