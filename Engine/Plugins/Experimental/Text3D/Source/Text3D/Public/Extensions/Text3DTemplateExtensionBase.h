// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Text3DExtensionBase.h"
#include "Text3DTypes.h"
#include "Text3DTemplateExtensionBase.generated.h"

/** Extension that handles text transformation */
UCLASS(MinimalAPI, Abstract)
class UText3DTemplateExtensionBase : public UText3DExtensionBase
{
	GENERATED_BODY()

public:
	UText3DTemplateExtensionBase()
		: UText3DExtensionBase(UE::Text3D::Priority::Template)
	{}

	/** Get the transformed text */
	virtual const FText& GetFormattedText() const
	{
		return FText::GetEmpty();
	}
};
