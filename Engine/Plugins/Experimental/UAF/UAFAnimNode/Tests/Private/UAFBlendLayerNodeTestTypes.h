// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"

#include "UAFBlendLayerNodeTestTypes.generated.h"

// A leaf that gives one empty pose, so a test can set a blend layer input of its own.
USTRUCT(meta = (Hidden))
struct FUAFBlendLayerTestLeafDesc : public UE::UAF::FUAFAnimNodeDesc
{
	GENERATED_BODY()

	// FUAFAnimNodeDesc impl
	virtual UE::UAF::FUAFAnimNodePtr CreateInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context) const override;
};
