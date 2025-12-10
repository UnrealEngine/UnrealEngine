// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"


class FPCGBaseTest
{
public:
	FPCGBaseTest()
	{
		PCGModule = MakeUnique<FPCGModule>();
		PCGModule->StartupModule();
	}
	
	virtual ~FPCGBaseTest()
	{
		PCGModule->ShutdownModule();
	}
	
protected:
	TUniquePtr<FPCGModule> PCGModule;
};