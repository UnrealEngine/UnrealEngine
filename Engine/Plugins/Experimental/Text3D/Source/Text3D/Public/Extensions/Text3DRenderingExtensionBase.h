// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Text3DExtensionBase.h"
#include "Text3DTypes.h"
#include "Text3DRenderingExtensionBase.generated.h"

/** Extension that handles rendering data for Text3D */
UCLASS(MinimalAPI, Abstract)
class UText3DRenderingExtensionBase : public UText3DExtensionBase
{
	GENERATED_BODY()

public:
	UText3DRenderingExtensionBase()
		: UText3DExtensionBase(/** Priority */4)
	{}

	virtual void SetTextCastShadow(bool bInValue)
	{
	}

	virtual bool GetTextCastShadow() const
	{
		return true;
	}

	virtual void SetTextCastHiddenShadow(bool bInValue)
	{
	}

	virtual bool GetTextCastHiddenShadow() const
	{
		return false;
	}
};
