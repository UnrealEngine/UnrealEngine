// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigUnit_UAFControlRigGetScaledDeltaTime.h"

#include "UAFScaledDeltaTimeDataSource.h"
#include "Units/RigUnitContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_UAFControlRigGetScaledDeltaTime)

FRigUnit_UAFControlRigGetScaledDeltaTime_Execute()
{
	const UUAFScaledDeltaTimeDataSource* DataSource =
		ExecuteContext.UnitContext.RequestDataSource<UUAFScaledDeltaTimeDataSource>(UUAFScaledDeltaTimeDataSource::Key);
	if (DataSource == nullptr)
	{
		ScaledDeltaTime = 0.0f;
		bValid = false;
		return;
	}

	ScaledDeltaTime = DataSource->GetScaledDeltaTime();
	bValid = true;
}
