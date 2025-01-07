// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataInterface/NiagaraDataInterfaceArrayMesh.h"
#include "NiagaraEmitterInstanceImpl.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystemInstance.h"

#include "Engine/StaticMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraDataInterfaceArrayMesh)

template<>
struct FNDIArrayImplHelper<FNiagaraMeshRendererMeshPropertiesBase> : public FNDIArrayImplHelperBase<FNiagaraMeshRendererMeshPropertiesBase>
{
	typedef FNiagaraMeshRendererMeshPropertiesBase TVMArrayType;

	static constexpr bool bSupportsCPU = false;
	static constexpr bool bSupportsGPU = false;

	static const FNiagaraTypeDefinition GetTypeDefinition() { return FNiagaraTypeDefinition(FNiagaraMeshRendererMeshPropertiesBase::StaticStruct()); }
	static const FNiagaraMeshRendererMeshPropertiesBase GetDefaultValue() { return FNiagaraMeshRendererMeshPropertiesBase(); }

	static void CopyCpuToCpuMemory(FNiagaraMeshRendererMeshPropertiesBase* Dest, const FNiagaraMeshRendererMeshPropertiesBase* Src, int32 NumElements)
	{
		FMemory::Memcpy(Dest, Src, NumElements * sizeof(FNiagaraMeshRendererMeshPropertiesBase));
	}

	static void CopyCpuToCpuMemory(FNiagaraMeshRendererMeshPropertiesBase* Dest, UStaticMesh*const* Src, int32 NumElements)
	{
		for (int32 i = 0; i < NumElements; ++i)
		{
			Dest[i] = FNiagaraMeshRendererMeshPropertiesBase();
			Dest[i].Mesh = Src[i];
		}
	}

	static void AppendValueToString(const FNiagaraMeshRendererMeshPropertiesBase& Value, FString& OutString)
	{
		GetFNameSafe(Value.Mesh).AppendString(OutString);
	}

	static bool IsNearlyEqual(const FNiagaraMeshRendererMeshPropertiesBase& Lhs, const FNiagaraMeshRendererMeshPropertiesBase& Rhs, float Tolerance)
	{
		return Lhs.IsNearlyEqual(Rhs, Tolerance);
	}
};

NDIARRAY_GENERATE_IMPL(UNiagaraDataInterfaceArrayMesh, FNiagaraMeshRendererMeshPropertiesBase, MeshData)

void UNiagaraDataInterfaceArrayMesh::ForEachMesh(FNiagaraSystemInstance* SystemInstance, TFunction<void(int32)> NumMeshesDelegate, TFunction<void(const FNiagaraMeshRendererMeshProperties&)> IterateDelegate) const
{
	const FNDIArrayInstanceData_GameThread<FNiagaraMeshRendererMeshPropertiesBase>* PerInstanceData = nullptr;
	if (SystemInstance)
	{
		PerInstanceData = GetProxyAs<FProxyType>()->GetPerInstanceData_GameThread(SystemInstance->GetId());
	}

	FProxyType::FReadArrayRef ArrayRef(this, PerInstanceData);

	NumMeshesDelegate(ArrayRef.GetArray().Num());

	FNiagaraMeshRendererMeshProperties MeshProperties;
	for (const FNiagaraMeshRendererMeshPropertiesBase& MeshEntry : ArrayRef.GetArray())
	{
		MeshProperties.Mesh				= MeshEntry.Mesh;
		MeshProperties.Scale			= MeshEntry.Scale;
		MeshProperties.Rotation			= MeshEntry.Rotation;
		MeshProperties.PivotOffset		= MeshEntry.PivotOffset;
		MeshProperties.PivotOffsetSpace	= MeshEntry.PivotOffsetSpace;
		IterateDelegate(MeshProperties);
	}
}

void UNiagaraDataInterfaceArrayMesh::SetNiagaraArrayMesh(UNiagaraComponent* NiagaraComponent, FName OverrideName, const TArray<FNiagaraMeshRendererMeshPropertiesBase>& ArrayData)
{
	if (UNiagaraDataInterfaceArrayMesh* ArrayDI = UNiagaraFunctionLibrary::GetDataInterface<UNiagaraDataInterfaceArrayMesh>(NiagaraComponent, OverrideName))
	{
		auto* ArrayProxy = static_cast<typename UNiagaraDataInterfaceArrayMesh::FProxyType*>(ArrayDI->GetProxy());
		ArrayProxy->SetArrayDataAndRecreateRenderState(MakeArrayView(ArrayData));
	}
}

void UNiagaraDataInterfaceArrayMesh::SetNiagaraArrayMeshSM(UNiagaraComponent* NiagaraComponent, FName OverrideName, const TArray<UStaticMesh*>& ArrayData)
{
	if (UNiagaraDataInterfaceArrayMesh* ArrayDI = UNiagaraFunctionLibrary::GetDataInterface<UNiagaraDataInterfaceArrayMesh>(NiagaraComponent, OverrideName))
	{
		auto* ArrayProxy = static_cast<typename UNiagaraDataInterfaceArrayMesh::FProxyType*>(ArrayDI->GetProxy());
		ArrayProxy->SetArrayDataAndRecreateRenderState(MakeArrayView(ArrayData));
	}
}
