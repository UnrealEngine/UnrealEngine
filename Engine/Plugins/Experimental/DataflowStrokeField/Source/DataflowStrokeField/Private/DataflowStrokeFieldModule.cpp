// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
