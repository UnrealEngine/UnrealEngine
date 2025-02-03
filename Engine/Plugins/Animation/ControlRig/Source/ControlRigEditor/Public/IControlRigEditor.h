// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_RIGVMLEGACYEDITOR
#include "Editor/RigVMLegacyEditor.h"
#else
#include "Editor/RigVMNewEditor.h"
#endif

class UControlRigBlueprint;
class FBlueprintActionDatabaseRegistrar;

#if WITH_RIGVMLEGACYEDITOR
class IControlRigEditor : public FRigVMLegacyEditor
{
};

#else
class IControlRigEditor : public FRigVMNewEditor
{
};
#endif