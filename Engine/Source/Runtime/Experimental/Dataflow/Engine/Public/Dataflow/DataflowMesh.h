// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DataflowMesh.generated.h"

class UMaterialInterface;

/** 
* Containter for storing mesh and material information in Dataflow graph
*/
UCLASS()
class DATAFLOWENGINE_API UDataflowMesh : public UObject
{
	GENERATED_UCLASS_BODY()

public:

	const UE::Geometry::FDynamicMesh3* GetDynamicMesh() const;
	const UE::Geometry::FDynamicMesh3& GetDynamicMeshRef() const;

	const TArray<TObjectPtr<UMaterialInterface>>& GetMaterials() const;

	template<typename MeshType>
	void SetDynamicMesh(MeshType&& InMesh)
	{
		if (!DynamicMesh)
		{
			DynamicMesh = MakeUnique<UE::Geometry::FDynamicMesh3>(Forward<MeshType>(InMesh));
		}
		else
		{
			*DynamicMesh = Forward<MeshType>(InMesh);
		}
	}

	template<typename MaterialArrayType>
	void SetMaterials(MaterialArrayType&& InMaterials)
	{
		Materials = Forward<MaterialArrayType>(InMaterials);
	}

	template<typename MaterialArrayType>
	void AddMaterials(MaterialArrayType&& InMaterials)
	{
		Materials.Append(Forward<MaterialArrayType>(InMaterials));
	}

protected:

	TUniquePtr<UE::Geometry::FDynamicMesh3> DynamicMesh;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInterface>> Materials;

	virtual void Serialize(FArchive& Archive) override;
};
