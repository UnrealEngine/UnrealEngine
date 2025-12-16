// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"
#include "Dataflow/DataflowAnyTypeRegistry.h"

namespace UE::Dataflow
{
	void RegisterValueSamplerTypes()
	{
		UE_DATAFLOW_REGISTER_ANYTYPE(FDataflowValueSamplerTypes);
	}
}
