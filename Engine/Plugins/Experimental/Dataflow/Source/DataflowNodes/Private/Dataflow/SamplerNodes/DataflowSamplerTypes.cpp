// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"
#include "Dataflow/DataflowAnyTypeRegistry.h"
#include "Dataflow/SamplerNodes/DataflowGradientSamplerNode.h"
#include "Dataflow/SamplerNodes/DataflowTransformSamplerNode.h"
#include "Dataflow/SamplerNodes/DataflowUniformSamplerNode.h"
#include "Dataflow/SamplerNodes/DataflowRandomSamplerNode.h"
#include "Dataflow/SamplerNodes/DataflowPerlinNoiseSamplerNode.h"
#include "Dataflow/SamplerNodes/DataflowfBmSamplerNode.h"
#include "Dataflow/SamplerNodes/DataflowTurbulenceSamplerNode.h"
#include "Dataflow/SamplerNodes/DataflowAbsSamplerNode.h"
#include "Dataflow/SamplerNodes/DataflowSignSamplerNode.h"

#include "Dataflow/SamplerNodes/DataflowAddSamplerNode.h"
#include "Dataflow/SamplerNodes/DataflowMultiplySamplerNode.h"
#include "Dataflow/SamplerNodes/DataflowMinSamplerNode.h"
#include "Dataflow/SamplerNodes/DataflowMaxSamplerNode.h"

#include "Dataflow/DataflowNodeFactory.h"
#include "Dataflow/DataflowCategoryRegistry.h"
#include "Dataflow/DataflowNodeColorsRegistry.h"

namespace UE::Dataflow
{
	void RegisterSamplerTypes()
	{
		UE_DATAFLOW_REGISTER_ANYTYPE(FDataflowSamplerTypes);
	}
};

namespace UE::Dataflow
{
	void RegisterSamplerNodes()
	{
		static const FLinearColor CDefaultNodeBodyTintColor = FLinearColor(0.f, 0.f, 0.f, 0.5f);
		static const float CDefaultWireThickness = 2.f;

		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowLinearGradientFloatSamplerNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowLinearGradientFromBoxFloatSamplerNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowRadialGradientFloatSamplerNode);

		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowTransformFloatSamplerNode);

		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowUniformFloatSamplerNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowUniformVectorSamplerNode);

		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowRandomFloatSamplerNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowRandomVectorSamplerNode);

		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowPerlinNoiseFloatSamplerNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowPerlinNoiseVectorSamplerNode);

		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowfBmFloatSamplerNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowfBmVectorSamplerNode);

		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowTurbulenceFloatSamplerNode);

		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowAbsSamplerNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowSignSamplerNode);

		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowAddSamplerNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowMultiplySamplerNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowMinSamplerNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowMaxSamplerNode);

		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Samplers", FLinearColor(1.f, 0.f, 0.93f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_SETTINGS_BY_TYPE("FDataflowFloatSampler", FLinearColor(1.f, 0.3f, 0.95f), CDefaultWireThickness);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_SETTINGS_BY_TYPE("FDataflowVectorSampler", FLinearColor(0.4f, 0.f, 0.35f), CDefaultWireThickness);
	}
}

FDataflowFloatSampler::FDataflowFloatSampler(const TSharedPtr<const FDataflowFloatSamplerBase>& InImpl)
	: Impl(InImpl)
{
}

void FDataflowFloatSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const
{
	if (Impl)
	{
		Impl->Sample(Positions, OutValues);
	}
}
FBox FDataflowFloatSampler::GetRenderBounds() const
{
	if (Impl)
	{
		return Impl->GetRenderBounds();
	}
	return FDataflowFloatSamplerBase::GetRenderBounds();
}

/////////////////////////////////////////////////////////////////////////////////////////

FDataflowVectorSampler::FDataflowVectorSampler(const TSharedPtr<const FDataflowVectorSamplerBase>& InImpl)
	: Impl(InImpl)
{
}

void FDataflowVectorSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<FVector3f> OutValues) const
{
	if (Impl)
	{
		Impl->Sample(Positions, OutValues);
	}
}

FBox FDataflowVectorSampler::GetRenderBounds() const
{
	if (Impl)
	{
		return Impl->GetRenderBounds();
	}
	return FDataflowVectorSamplerBase::GetRenderBounds();
}





