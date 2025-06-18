// Copyright Epic Games, Inc. All Rights Reserved.

#include "GrpcClientModule.h"
#include "GrpcClient.h"

DEFINE_LOG_CATEGORY(LogGrpcClient);

IMPLEMENT_MODULE(FGrpcClientModule, GrpcClient);

FGrpcClientModule* FGrpcClientModule::Singleton = nullptr;

FGrpcClientModule& FGrpcClientModule::Get()
{
	if (Singleton == nullptr)
	{
		check(IsInGameThread());
		FModuleManager::LoadModuleChecked<FGrpcClientModule>("GrpcClient");
	}

	check(Singleton != nullptr);
	return *Singleton;
}

FGrpcClientModule::FGrpcClientModule()
	: GrpcManager(MakeShared<FGrpcAsyncManager>())
{
}

void FGrpcClientModule::StartupModule()
{
	Singleton = this;
	GrpcManager->Start();
}

void FGrpcClientModule::ShutdownModule()
{
	GrpcManager->Exit();
}

TSharedRef<FGrpcAsyncManager> FGrpcClientModule::GetGrpcManager() const
{
	return GrpcManager.ToSharedRef();
}
