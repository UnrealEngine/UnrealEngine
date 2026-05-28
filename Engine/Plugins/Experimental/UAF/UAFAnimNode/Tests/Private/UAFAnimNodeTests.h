// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOpCore/UAFAnimOp.h"

namespace UE::UAF::Tests
{
	struct FUAFDummyPreAnimOp : public FUAFAnimOp
	{
		UAF_DECLARE_ANIMOP(FUAFDummyPreAnimOp)

			FUAFDummyPreAnimOp()
			: FUAFAnimOp(0, 0)
		{
			InitializeAs<FUAFDummyPreAnimOp>();
		}
	};

	struct FUAFDummyPostAnimOp : public FUAFAnimOp
	{
		UAF_DECLARE_ANIMOP(FUAFDummyPostAnimOp)

			FUAFDummyPostAnimOp(uint8 InNumInputs = 0)
			: FUAFAnimOp(InNumInputs, 1)
		{
			InitializeAs<FUAFDummyPostAnimOp>();
		}
	};
}
