// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/Set.h"

#define UE_API UAF_API

class UAnimNextModule;

namespace UE::UAF
{
	struct FSystemFactory;
}

namespace UE::UAF
{

struct FSystemBuilderContext
{
private:
	friend FSystemFactory;

	// Builds a system using the populated ComponentStructs & VariableStructs
	UE_API const UAnimNextModule* Build();

public:
	// Component structs used to run the system
	TSet<const UScriptStruct*> ComponentStructs;

	// Variable structs used to communicate with the system
	TSet<const UScriptStruct*> VariableStructs;
};

}

#undef UE_API