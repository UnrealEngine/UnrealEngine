// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "Variables/AnimNextSharedVariables.h"

#include "UAFAnimTree.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{

UCLASS()
class UUAFAnimTree : public UUAFSharedVariables
{
	GENERATED_BODY()
public:
	UPROPERTY(VisibleAnywhere, Category="Data")
	FUAFAnimNodeDescEx NodeDesc;

#if WITH_EDITORONLY_DATA
	UE_API void SetEditorData(UObject* EditorData);
#endif
	
#if WITH_EDITOR
public:
	void IncrementCompileCounter()
	{
		CompileCounter++;	
	}
	
	int32 GetCompileCounter() const
	{
		return CompileCounter;		
	}
private:
	int32 CompileCounter = 0;
#endif
};
	
}

#undef UE_API
