// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CustomizableObjectPopulationCharacteristic.generated.h"

struct FCustomizableObjectPopulationConstraint;

USTRUCT()
struct FCustomizableObjectPopulationCharacteristic
{
public:

	GENERATED_USTRUCT_BODY()
	
	/** Name of the parameter to add contraints to */
	UPROPERTY(Category = "CustomizablePopulationClass", EditAnywhere, meta = (ToolTip = "Name of the Customizable Object Parameter that will be specified by this characteristic"))
	FString ParameterName;
	
	/** List of constraints */
	UPROPERTY(Category = "CustomizablePopulationClass", EditAnywhere, meta = (ToolTip = "Constraints applied to this characteristic"))
	TArray<FCustomizableObjectPopulationConstraint> Constraints;

};
