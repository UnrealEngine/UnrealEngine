// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DataConsoleVariableDefinition.generated.h"

UENUM()
enum class EDataConsoleVariableType : uint8
{
	Bool,
	Int,
	Float,
	String
};

USTRUCT()
struct FDataConsoleVariableDefinition
{
	GENERATED_BODY()

	// Console variable name, e.g. "a.MyVariable". Must be unique and must not collide with an existing console object.
	UPROPERTY(EditAnywhere, Category = "Console Variable")
	FString Name;

	// Value type. Determines which default-value field below is used.
	UPROPERTY(EditAnywhere, Category = "Console Variable")
	EDataConsoleVariableType Type = EDataConsoleVariableType::Float;

	// Default value when Type is Bool.
	UPROPERTY(EditAnywhere, Category = "Console Variable", meta = (DisplayName = "Default Value", EditCondition = "Type == EDataConsoleVariableType::Bool", EditConditionHides))
	bool bDefaultValue = false;

	// Default value when Type is Int.
	UPROPERTY(EditAnywhere, Category = "Console Variable", meta = (DisplayName = "Default Value", EditCondition = "Type == EDataConsoleVariableType::Int", EditConditionHides))
	int32 DefaultValueInt = 0;

	// Default value when Type is Float.
	UPROPERTY(EditAnywhere, Category = "Console Variable", meta = (DisplayName = "Default Value", EditCondition = "Type == EDataConsoleVariableType::Float", EditConditionHides))
	float DefaultValueFloat = 0.0f;

	// Default value when Type is String.
	UPROPERTY(EditAnywhere, Category = "Console Variable", meta = (DisplayName = "Default Value", EditCondition = "Type == EDataConsoleVariableType::String", EditConditionHides))
	FString DefaultValueString;

	// Help text shown in the console for this variable.
	UPROPERTY(EditAnywhere, Category = "Console Variable", meta = (MultiLine = true))
	FString HelpText;

	// Returns the trimmed variable name, or an empty string if none was provided.
	FString GetSanitizedName() const
	{
		return Name.TrimStartAndEnd();
	}

	// Returns true when the definition has a usable, non-empty name.
	bool IsValid() const
	{
		return !GetSanitizedName().IsEmpty();
	}
};
