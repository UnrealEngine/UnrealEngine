// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/StrokeField/DataflowStrokeCurvesNode.h"
#include "Dataflow/StrokeField/DataflowStrokeViewNode.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

class FDataflowStrokeFieldModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE::Dataflow::RegisterStrokeFieldNodes();
		UE::Dataflow::RegisterStrokeCurveNodes();
	}
};

IMPLEMENT_MODULE(FDataflowStrokeFieldModule, DataflowStrokeField)
