// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Module/AnimNextModule.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "RigVMCore/RigVMRegistry.h"
#include "Animation/AnimSequence.h"

#include "AnimNextWarpingLog.h"
#include "EvaluationVM/EvaluationVM.h"

DEFINE_LOG_CATEGORY(LogAnimNextWarping);

namespace UE::AnimNext::Warping
{

class FModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// @TODO: Register any pin types needed for warping here for RigVM, currently we have none
		//static TPair<UClass*, FRigVMRegistry::ERegisterObjectOperation> const AllowedObjectTypes[] =
		//{
		//	// { UMyRigVMParamClass::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
		//};

		//FRigVMRegistry::Get().RegisterObjectTypes(AllowedObjectTypes);
	}

	virtual void ShutdownModule() override
	{
	}

};

}

IMPLEMENT_MODULE(UE::AnimNext::Warping::FModule, AnimNextWarping)
