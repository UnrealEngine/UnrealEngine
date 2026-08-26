// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/PrimitiveExpr.h"

namespace UE::Mutable::Private
{
	struct FPrimitiveExpr;

	void OpSkeletalMeshClipWithPrimitive(FPrimitiveExpr::EOpType OpType, TConstArrayView<TNotNull<const FPrimitiveExpr*>> Operants, FPrimitiveExpr& OutResult);
}
