// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "CompositeCorePassProxy.h"

namespace UE
{
	namespace CompositeCore
	{
		class COMPOSITECORE_API FFXAAPassProxy : public FCompositeCorePassProxy
		{
		public:
			using FCompositeCorePassProxy::FCompositeCorePassProxy;

			FPassOutput Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const override;

			/** Optional r.FXAA.Quality setting override.  */
			TOptional<int32> QualityOverride = {};
		};
	}
}
