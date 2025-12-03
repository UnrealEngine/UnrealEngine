// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Module/AnimNextModule.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "RigVMCore/RigVMRegistry.h"
#include "Chooser.h"
#include "Factory/AnimGraphFactory.h"
#include "Factory/AnimNextFactoryParams.h"
#include "UAFAnimChooser.h"
#include "ChooserPlayerTraitData.h"
#include "Traits/BlendSmoother.h"
#include "Traits/BlendStackTrait.h"

namespace UE::UAF::Chooser
{

class FModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		static TPair<UClass*, FRigVMRegistry::ERegisterObjectOperation> const AllowedObjectTypes[] =
		{
			{ UChooserTable::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
		};

		FRigVMRegistry::Get().RegisterObjectTypes(AllowedObjectTypes);

		{
			// Register Chooser Player factory
			FAnimNextFactoryParams Params;
			Params.PushPublicTraitStruct<FAnimNextBlendStackCoreTraitSharedData>();
			Params.PushPublicTraitStruct<FAnimNextBlendSmootherCoreTraitSharedData>();
			Params.PushPublicTraitStruct<FChooserPlayerData>();
		
			FAnimGraphFactory::RegisterDefaultParamsForClass(
				UUAFAnimChooserTable::StaticClass(),
				MoveTemp(Params),
				[](const FFactoryParamsInitializerContext& InContext)
				{
					ensure(InContext.AccessStruct<FChooserPlayerData>([&InContext](FChooserPlayerData& InStruct)
					{
						InStruct.SetChooser(CastChecked<UUAFAnimChooserTable>(InContext.GetObject()));
					}));
				});
		}
	}

	virtual void ShutdownModule() override
	{
	}

};

}

IMPLEMENT_MODULE(UE::UAF::Chooser::FModule, UAFChooser)
