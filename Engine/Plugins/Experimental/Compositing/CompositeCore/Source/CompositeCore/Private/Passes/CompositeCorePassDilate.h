// Copyright Epic Games, Inc. All Rights Reserved.

#include "RenderGraphFwd.h"
#include "RHIFwd.h"

namespace UE
{
	namespace CompositeCore
	{
		namespace Private
		{
			void AddDilatePass(FRDGBuilder& GraphBuilder, FRDGTextureRef Input, FRDGTextureRef Output, ERHIFeatureLevel::Type FeatureLevel);
		}
	}
}
