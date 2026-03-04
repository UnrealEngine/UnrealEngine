// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGen.h"

#include "RigVMCore/RigVMRegistry.h"

#include "AnimGenController.h"
#include "AnimGenControl.h"
#include "RigVMFunction_AnimGen.h"

void FAnimGenModule::StartupModule()
{
	static UScriptStruct* const AllowedStructTypes[] =
	{
		FAnimGenControlObject::StaticStruct(),
		FAnimGenControlObjectElement::StaticStruct(),
		FAnimGenNamedControlElement::StaticStruct(),
	};

	static TPair<UClass*, FRigVMRegistry::ERegisterObjectOperation> const AllowedObjectTypes[] =
	{
		{ UAnimGenController::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
	};

	FRigVMRegistry& RigVMRegistry = FRigVMRegistry::Get();
	RigVMRegistry.RegisterStructTypes(AllowedStructTypes);
	RigVMRegistry.RegisterObjectTypes(AllowedObjectTypes);
}
	
IMPLEMENT_MODULE(FAnimGenModule, AnimGen)