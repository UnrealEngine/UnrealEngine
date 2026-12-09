// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MuCOP/CustomizableObjectPopulationClass.h"

#include "MuCOP/CustomizableObjectPopulationConstraint.h"
#include "MuCOP/CustomizableObjectPopulationCustomVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CustomizableObjectPopulationClass)

#define LOCTEXT_NAMESPACE "CustomizableObjectPopulationClass"

using namespace CustomizableObjectPopulation;

void UCustomizableObjectPopulationClass::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	Ar.UsingCustomVersion(FCustomizableObjectPopulationCustomVersion::GUID);
}

#undef LOCTEXT_NAMESPACE
