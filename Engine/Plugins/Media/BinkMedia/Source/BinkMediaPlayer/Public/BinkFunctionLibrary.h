// (C)2026 Epic Games, Inc. All rights reserved
//   Licenced under the Unreal Engine EULA 

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "BinkFunctionLibrary.generated.h"

#define UE_API BINKMEDIAPLAYER_API

UCLASS(MinimalAPI)
class UBinkFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	
	UFUNCTION(BlueprintCallable, Category = "Bink")
	static UE_API void Bink_DrawOverlays();

	UFUNCTION(BlueprintCallable, Category = "Bink")
	static UE_API FTimespan BinkLoadingMovie_GetDuration();

	UFUNCTION(BlueprintCallable, Category = "Bink")
	static UE_API FTimespan BinkLoadingMovie_GetTime();
}; 

#undef UE_API
