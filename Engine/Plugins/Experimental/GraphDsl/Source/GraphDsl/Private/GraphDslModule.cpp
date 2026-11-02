// Copyright Epic Games, Inc. All Rights Reserved.

#include "GraphDsl/GraphDslService.h"
#include "Modules/ModuleManager.h"
#include "Templates/UniquePtr.h"

namespace UE::GraphDsl
{
	// The module owns the one service instance. FGraphDslService::Get() forwards here.
	static TUniquePtr<FGraphDslService> GGraphDslService;

	FGraphDslService& GetGraphDslServiceInstance()
	{
		check(GGraphDslService.IsValid());
		return *GGraphDslService;
	}
}

class FGraphDslModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE::GraphDsl::GGraphDslService = MakeUnique<UE::GraphDsl::FGraphDslService>();
	}

	virtual void ShutdownModule() override
	{
		UE::GraphDsl::GGraphDslService.Reset();
	}
};

IMPLEMENT_MODULE(FGraphDslModule, GraphDsl)
