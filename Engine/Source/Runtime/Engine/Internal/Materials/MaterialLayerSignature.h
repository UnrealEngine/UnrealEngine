// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

class UMaterialAggregate;
class UMaterialFunctionInterface;
struct FFunctionExpressionInput;

namespace UE::MaterialLayers
{
	/** The data a Material Attribute Layers node passes to its layer and blend functions. */
	struct FLayerSignature
	{
		/** Null means MaterialAttributes. Callers store null for MaterialAttributes, not the MaterialAttributes aggregate. */
		TObjectPtr<UMaterialAggregate const> Payload;
		/** Null means the node passes no read-only data. */
		TObjectPtr<UMaterialAggregate const> ReadOnly;
	};

	/** The input tagged ReadOnly, or null. With several tagged inputs returns the first in FunctionInputs order. */
	ENGINE_API FFunctionExpressionInput* FindReadOnlyInput(TArrayView<FFunctionExpressionInput> InOutFunctionInputs);

	/** The first input that is not tagged ReadOnly, or null. This is FunctionInputs[0] for every function without a read-only input. */
	ENGINE_API FFunctionExpressionInput* FindLayerPayloadInput(TArrayView<FFunctionExpressionInput> InOutFunctionInputs);

	/** True when InFunction can be used as a layer (or a blend) under a node with InSignature. A null function matches. OutError names the mismatch. */
	ENGINE_API bool MatchesSignature(UMaterialFunctionInterface* InFunction, FLayerSignature const& InSignature, bool bInIsBlend, FText& OutError);

	/** Necessary condition from asset registry package dependencies of a candidate's root function. False only when the candidate cannot match. */
	ENGINE_API bool CanPackageMatchSignature(TConstArrayView<FName> InRootFunctionDependencies, FLayerSignature const& InSignature);
}

#endif // WITH_EDITOR
