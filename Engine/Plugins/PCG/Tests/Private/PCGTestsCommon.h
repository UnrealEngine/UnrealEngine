// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGContext.h"

#include "CoreMinimal.h"
#include "TestHarness.h"

class FPCGModule;
class UPCGBasePointData;

namespace PCGTests
{
class FPCGBaseTest
{
public:
	FPCGBaseTest();
	virtual ~FPCGBaseTest();
	
protected:
	TUniquePtr<FPCGModule> PCGModule;
};

/** Simple fixture that provide a FPCGContext, and helper functions to create new objects. */
class FPCGBaseTestWithContext : public FPCGBaseTest
{
public:
	using FPCGBaseTest::FPCGBaseTest;
	
protected:
	UPCGBasePointData* CreatePointData();

	template <typename T> requires std::is_base_of_v<UPCGData, T>
	T* CreateData()
	{
		return FPCGContext::NewObject_AnyThread<T>(&Context);
	}

	template <typename T, typename ...Args> requires std::is_base_of_v<UObject, T>
	T* CreateObject(Args&& ...InArgs)
	{
		return FPCGContext::NewObject_AnyThread<T>(&Context, std::forward<Args>(InArgs)...);
	}
	
	FPCGContext Context;
};
}
