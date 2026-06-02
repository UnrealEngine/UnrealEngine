// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IShaderRuntimeGroupCompression.h"

class FShaderRuntimeGroupCompressionDXIL final : public IShaderRuntimeGroupCompression
{
public:
	/** IShaderRuntimeGroupCompression */
	virtual bool CompressInPlace(FShaderRuntimeGroup& Group, const FShaderRuntimeGroupCompressionInfo& Info) override;
};
