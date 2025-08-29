// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGFastGeoInteropModule.h"

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryFastGeoPISMC.h"

#include "Compute/DataInterfaces/Elements/PCGStaticMeshSpawnerDataInterface.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FPCGFastGeoInteropModule, PCGFastGeoInterop);

void FPCGFastGeoInteropModule::StartupModule()
{
	PCGStaticMeshSpawnerDataInterface::Private::SetupFastGeoPrimitiveFactory([]()
	{
		return MakeShared<FPCGPrimitiveFactoryFastGeoPISMC>();
	});
}

void FPCGFastGeoInteropModule::ShutdownModule()
{
	PCGStaticMeshSpawnerDataInterface::Private::ResetFastGeoPrimitiveFactory();
}
