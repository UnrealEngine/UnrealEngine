// Copyright Epic Games, Inc. All Rights Reserved.

#include "NNERuntimeCoreMLModule.h"
#include "NNE.h"
#include "NNERuntimeCoreML.h"

DEFINE_LOG_CATEGORY(LogNNERuntimeCoreML);

void FNNERuntimeCoreMLModule::StartupModule()
{
#ifdef WITH_NNE_RUNTIME_COREML
	NNERuntimeCoreML = NewObject<UNNERuntimeCoreML>();
	if (NNERuntimeCoreML.IsValid())
	{
		TWeakInterfacePtr<INNERuntime> RuntimeInterface(NNERuntimeCoreML.Get());

		NNERuntimeCoreML->AddToRoot();
		UE::NNE::RegisterRuntime(RuntimeInterface);
	}
#endif // WITH_NNE_RUNTIME_COREML
}

void FNNERuntimeCoreMLModule::ShutdownModule()
{
#ifdef WITH_NNE_RUNTIME_COREML
	if (NNERuntimeCoreML.IsValid())
	{
		TWeakInterfacePtr<INNERuntime> RuntimeInterface(NNERuntimeCoreML.Get());

		UE::NNE::UnregisterRuntime(RuntimeInterface);
		NNERuntimeCoreML->RemoveFromRoot();
		NNERuntimeCoreML.Reset();
	}
#endif // WITH_NNE_RUNTIME_COREML
}

IMPLEMENT_MODULE(FNNERuntimeCoreMLModule, NNERuntimeCoreML);
