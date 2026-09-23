// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "NiagaraRendererReadback.h"

#include "NiagaraBakerFunctionLibrary.generated.h"

class UNiagaraBakerOutput;
class UNiagaraBakerSettings;
class UNiagaraComponent;
class UNiagaraSystem;
class UStaticMesh;

UCLASS(MinimalAPI)
class UNiagaraBakerFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "Niagara Baker", meta = (Keywords = "Niagara Baker", WorldContext = "WorldContextObject", UnsafeDuringActorConstruction = "true"))
	static void CaptureNiagaraToStaticMesh(UNiagaraComponent* ComponentToCapture, UStaticMesh* StaticMeshOutput, FNiagaraRendererReadbackParameters ReadbackParameters = FNiagaraRendererReadbackParameters());

	/**
	Runs the baker over the system, generating every output in its baker settings.
	Returns false if anything failed, with the reason in OutErrors.
	*/
	UFUNCTION(BlueprintCallable, Category = "Niagara Baker", meta = (Keywords = "Niagara Baker Bake"))
	static bool BakeNiagaraSystem(UNiagaraSystem* NiagaraSystem, TArray<FString>& OutErrors, TArray<FString>& OutWarnings);

	/** Baker settings for the system, creating the default set if it has none.  Configure these before calling BakeNiagaraSystem. */
	UFUNCTION(BlueprintCallable, Category = "Niagara Baker", meta = (Keywords = "Niagara Baker Settings"))
	static UNiagaraBakerSettings* GetNiagaraBakerSettings(UNiagaraSystem* NiagaraSystem);

	/** Appends an output of the given class, i.e. NiagaraBakerOutputTexture2D, and returns it so the caller can configure it. */
	UFUNCTION(BlueprintCallable, Category = "Niagara Baker", meta = (Keywords = "Niagara Baker Output", DeterminesOutputType = "OutputClass"))
	static UNiagaraBakerOutput* AddNiagaraBakerOutput(UNiagaraSystem* NiagaraSystem, TSubclassOf<UNiagaraBakerOutput> OutputClass);
};
