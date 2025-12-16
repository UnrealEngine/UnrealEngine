// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGTestsCommon.h"

#include "PCGModule.h"

namespace PCGTests
{
	FPCGBaseTest::FPCGBaseTest()
	{
		PCGModule = MakeUnique<FPCGModule>();
		PCGModule->StartupModule();
	}

	FPCGBaseTest::~FPCGBaseTest()
	{
		PCGModule->ShutdownModule();
	}

	UPCGBasePointData* FPCGBaseTestWithContext::CreatePointData()
	{
		return FPCGContext::NewPointData_AnyThread(&Context);
	}
}