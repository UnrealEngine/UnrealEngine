// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Animation/MirrorDataTable.h"
#include "Module/AnimNextModule.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "RigVMCore/RigVMRegistry.h"

namespace UE::UAF::Mirroring
{

class FModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		static TPair<UClass*, FRigVMRegistry::ERegisterObjectOperation> const AllowedObjectTypes[] =
		{
			{ UMirrorDataTable::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
		};

		FRigVMRegistry::Get().RegisterObjectTypes(AllowedObjectTypes);
	}

	virtual void ShutdownModule() override
	{
	}
};

}

IMPLEMENT_MODULE(UE::UAF::Mirroring::FModule, UAFMirroring)