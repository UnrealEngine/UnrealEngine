// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Text3DExtensionBase.h"
#include "Text3DTypes.h"
#include "Text3DGeometryExtensionBase.generated.h"

class FFreeTypeFace;
class UStaticMesh;

/** Extension that handles geometry data for Text3D */
UCLASS(MinimalAPI, Abstract)
class UText3DGeometryExtensionBase : public UText3DExtensionBase
{
	GENERATED_BODY()

public:
	virtual UStaticMesh* GetGlyphMesh(uint32 InGlyphIndex, const FFreeTypeFace* InFontFace) const
	{
		return nullptr;
	}
};
