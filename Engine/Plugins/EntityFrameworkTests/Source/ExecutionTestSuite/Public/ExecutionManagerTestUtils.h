// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/AutomationTest.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "ExecutionManager.h"

#include "ExecutionManagerTestUtils.generated.h"

UCLASS()
class UExecTestObject: public UObject
{
	GENERATED_BODY()

public:
	
	bool				bHasRun = false;
	uint32				Order = 0;	
	TFunction<void()>	Lambda;

	void Update(float DeltaTime)
	{
		if (Lambda)
			Lambda();
		bHasRun = true;			
	}

};

struct FExecutionTestUtils
{
	static FUpdateNodeBase* GetNodeFromConnector(FUpdateConnector& Connector) { return Connector.UpdateNode; }
};