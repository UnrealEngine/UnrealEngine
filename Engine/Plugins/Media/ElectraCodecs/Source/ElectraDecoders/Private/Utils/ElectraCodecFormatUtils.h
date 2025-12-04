// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "IElectraCodecFormatUtils.h"

class FElectraCodecFormatUtilsModularFeature : public IElectraCodecFormatUtilsModularFeature
{
public:
	static void Startup();
	static void Shutdown();

	virtual ~FElectraCodecFormatUtilsModularFeature() = default;
	bool PrepareCodecTypeFormat(Electra::FCodecTypeFormat& InOutCodecTypeFormat, const FCodecTypeFormatParams& InCodecTypeFormatParams) override;
private:
	static FElectraCodecFormatUtilsModularFeature* Self;
};
