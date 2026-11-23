// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/PrimitiveExpr.h"
#include "StructUtils/InstancedStruct.h"

struct FCustomizableObjectPrimitive;

namespace PrimitiveUtils
{
	/**
	 * Convert one authored primitive into the single node op tree for runtime evaluation.
	 *
	 * @param  - Primitive The authored primitive.
	 * @return - The runtime primitive.
	 **/
	CUSTOMIZABLEOBJECT_API
	UE::Mutable::Private::FPrimitiveExpr MakePrimitiveExpr(const TInstancedStruct<FCustomizableObjectPrimitive>& Primitive);
}
