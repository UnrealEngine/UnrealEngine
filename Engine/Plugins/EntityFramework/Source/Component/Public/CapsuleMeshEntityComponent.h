// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Math/Vector.h"
#include "MeshEntityComponent.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#include "SceneGraph.capsule_mesh_component.gen.h"

#define UE_API COMPONENT_API

class UStaticMesh;

namespace verse {

	/**
	 * A procedural capsule mesh_component
	 */
	class capsule_mesh_component : public mesh_component
	{
		CAPSULE_MESH_COMPONENT_DEF();

	public:

		//~Begin component interface
		UE_API virtual void OnInitializedInternal() override;
		//~End component interface

		//~Begin mesh_component interface
		UE_API virtual UObject* GetUEAsset() const override;
		//~End mesh_component interface

		UE_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

		// Verse API
		UE_API double GetRadius(Eaccessor);
		UE_API void SetRadius(Eaccessor, double InRadius);
		UE_API double GetHeight(Eaccessor);
		UE_API void SetHeight(Eaccessor, double InHeight);
		UE_API void SetSize(double InRadius, double InHeight);

	private:

		UE_API void OnRep__Radius();
		UE_API void OnRep__Height();

		void GenerateCapsuleMesh();
		void ApplyCapsuleDimensions();

		verse::TPtr<double> _Radius;
		verse::TPtr<double> _Height;

		// Transient generated geometry
		TObjectPtr<UStaticMesh> GeneratedMesh;
		FName GeneratedMaterialSlotName;
		TSharedPtr<const TArray<FVector4f>> VertexBases;
		float AppliedRadius = -1.0f;
		float AppliedHalfHeight = -1.0f;
	};

} // verse

#undef UE_API
