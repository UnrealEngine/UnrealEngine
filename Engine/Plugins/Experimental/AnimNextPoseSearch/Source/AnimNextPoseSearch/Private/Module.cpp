// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Module/AnimNextModule.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "RigVMCore/RigVMRegistry.h"

#include "AlphaBlend.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchInteractionLibrary.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "PoseSearch/PoseSearchTrajectoryTypes.h"

namespace UE::AnimNext::PoseSearch
{

class FModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		static TPair<UClass*, FRigVMRegistry::ERegisterObjectOperation> const AllowedObjectTypes[] =
		{
			{ UPoseSearchDatabase::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
			{ UPoseSearchSchema::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class }
		};

		static UScriptStruct* const AllowedStructTypes[] =
		{
			FAlphaBlendArgs::StaticStruct(),
			FPoseSearchInteractionAvailability::StaticStruct(),
			FPoseSearchQueryTrajectory::StaticStruct(),
			FPoseSearchQueryTrajectorySample::StaticStruct(),
		};

		FRigVMRegistry& RigVMRegistry = FRigVMRegistry::Get();
		RigVMRegistry.RegisterObjectTypes(AllowedObjectTypes);
		RigVMRegistry.RegisterStructTypes(AllowedStructTypes);
	}

	virtual void ShutdownModule() override
	{
	}
};

}

IMPLEMENT_MODULE(UE::AnimNext::PoseSearch::FModule, AnimNextPoseSearch)
