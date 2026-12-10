// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Math/Color.h"
#include "SceneTypes.h"
#include "UObject/NameTypes.h"

#include "MaterialUMSLSubsystem.generated.h"

USTRUCT(BlueprintType)
struct FUMSLDiagnostic
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = MaterialUMSL)
	int32 Line = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = MaterialUMSL)
	int32 Column = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = MaterialUMSL)
	FString Message;
};

USTRUCT(BlueprintType)
struct FUMSLCompileResult
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = MaterialUMSL)
	TArray<FUMSLDiagnostic> Errors;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = MaterialUMSL)
	FString Mir;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = MaterialUMSL)
	FString PixelHlsl;
};

UCLASS()
class UMaterialUMSLSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	UFUNCTION(meta = (PythonCallable, Inputs = "()"))
	FUMSLCompileResult CompileUMSL(const FString& Code, const TMap<FName, FLinearColor>& Inputs, EMaterialProperty Output = MP_BaseColor);
};
