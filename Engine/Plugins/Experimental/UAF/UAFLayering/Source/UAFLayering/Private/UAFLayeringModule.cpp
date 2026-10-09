// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFLayeringModule.h"

#include "AnimNodes/UAFLayerStackAnimNode.h"
#include "Factory/AnimNextFactoryParams.h"
#include "RigVMCore/RigVMRegistry.h"
#include "Traits/LayerDataProviderTraitData.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescContainer.h"
#include "UAF/AnimNodeCore/UAFAnimNodeFactory.h"
#include "UAFLayerStack.h"

#define LOCTEXT_NAMESPACE "FUAFLayeringModule"

void FUAFLayeringModule::StartupModule()
{
	static UScriptStruct* const AllowedStructTypes[] =
	{
		FUAFLayerProperties::StaticStruct(),
		FAnimNextFactoryParams::StaticStruct(),
	};
	
	FRigVMRegistry::Get().RegisterStructTypes(AllowedStructTypes);

	LayerStackClassPath = UE::UAF::FUAFAnimNodeFactory::RegisterAsset(UUAFLayerStack::StaticClass(),
		[](UObject* Object, UE::UAF::FUAFAnimGraphUpdateContext& Context)
			{
				UE::UAF::Layering::FUAFLayerStackNodeDesc Desc;
				Desc.LayerStack = CastChecked<UUAFLayerStack>(Object);
				return UE::UAF::MakeAnimNodeWithDesc<UE::UAF::Layering::FUAFLayerStackNode>(Context, Desc);
			});
}

void FUAFLayeringModule::ShutdownModule()
{
	UE::UAF::FUAFAnimNodeFactory::UnregisterAsset(LayerStackClassPath);
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FUAFLayeringModule, UAFLayering)
