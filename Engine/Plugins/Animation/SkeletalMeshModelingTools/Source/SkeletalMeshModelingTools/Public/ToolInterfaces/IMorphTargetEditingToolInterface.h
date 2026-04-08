// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InteractiveTool.h"
#include "UObject/Interface.h"

#include "IMorphTargetEditingToolInterface.generated.h"

#define UE_API SKELETALMESHMODELINGTOOLS_API

class UMorphTargetEditingToolProperties;

UINTERFACE(MinimalAPI)
class UMorphTargetEditingToolInterface : public UInterface
{
	GENERATED_BODY()
};

class IMorphTargetEditingToolInterface : public IInterface
{
	GENERATED_BODY()
public:
	UE_API virtual void SetupMorphEditingToolCommon();
	UE_API virtual void ShutdownMorphEditingToolCommon();
	virtual void SetupCommonProperties(const TFunction<void(UMorphTargetEditingToolProperties*)>& InSetupFunction) = 0;
};

UCLASS()
class UMorphTargetEditingToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()
public:
	UPROPERTY(VisibleAnywhere, Category = "MorphTarget", meta = (NoResetToDefault, DisplayName = "Name"))
	FName EditMorphTargetName;
};

#undef UE_API
