// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NiagaraDataInterfaceArray.h"
#include "NiagaraDataInterfaceArrayImpl.h"
#include "NiagaraRenderableMeshArrayInterface.h"
#include "NiagaraDataInterfaceArrayMesh.generated.h"

class FNiagaraSystemInstance;

UCLASS(EditInlineNew, Category = "Array", meta = (DisplayName = "Mesh Array", Experimental), Blueprintable, BlueprintType, MinimalAPI)
class UNiagaraDataInterfaceArrayMesh : public UNiagaraDataInterfaceArray, public INiagaraRenderableMeshArrayInterface
{
public:
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Array")
	TArray<FNiagaraMeshRendererMeshPropertiesBase> MeshData;

	NDIARRAY_GENERATE_BODY(UNiagaraDataInterfaceArrayMesh, FNiagaraMeshRendererMeshPropertiesBase, MeshData)

	//INiagaraRenderableMeshArrayInterface Interface Begin
	virtual void ForEachMesh(FNiagaraSystemInstance* SystemInstance, TFunction<void(int32)> NumMeshesDelegate, TFunction<void(const FNiagaraMeshRendererMeshProperties&)> IterateDelegate) const override;
	//INiagaraRenderableMeshArrayInterface Interface End

	UFUNCTION(BlueprintCallable, Category = Niagara, meta = (DisplayName = "Niagara Set Mesh Array", UnsafeDuringActorConstruction = "true"))
	static NIAGARA_API void SetNiagaraArrayMesh(UNiagaraComponent* NiagaraComponent, FName OverrideName, const TArray<FNiagaraMeshRendererMeshPropertiesBase>& ArrayData);

	UFUNCTION(BlueprintCallable, Category = Niagara, meta = (DisplayName = "Niagara Set Mesh Array (Static Mesh)", UnsafeDuringActorConstruction = "true"))
	static NIAGARA_API void SetNiagaraArrayMeshSM(UNiagaraComponent* NiagaraComponent, FName OverrideName, const TArray<UStaticMesh*>& ArrayData);
};
