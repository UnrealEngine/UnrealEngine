// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Math/Vector.h"
#include "MeshEntityComponent.h"
#include "SpatialMath/Vector3.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#include "SceneGraph.capsule_mesh_component.gen.h"

#define UE_API COMPONENT_API

class UStaticMesh;
namespace UE::RenderCore { struct FOnRenderingAvailableRegistration; }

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

#if WITH_EDITORONLY_DATA
		/** The capsule draws the mesh it generates at initialize (GenerateCapsuleMesh), not the asset of its Mesh wrapper. */
		virtual bool DrawsMeshAsset() const override
		{
			return false;
		}
#endif // WITH_EDITORONLY_DATA
		//~End mesh_component interface

		UE_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

		// Verse API
		UE_API double GetRadius(Eaccessor);
		UE_API void SetRadius(Eaccessor, double InRadius);
		UE_API double GetHeight(Eaccessor);
		UE_API void SetHeight(Eaccessor, double InHeight);
		UE_API void SetSize(double InRadius, double InHeight);
		UE_API void OnOffsetModified();

	private:

		UE_API void OnRep__Radius();
		UE_API void OnRep__Height();
		UE_API void OnRep__Offset();

		void GenerateCapsuleMesh();
		void RebuildCapsuleGeometry();
		void ApplyCapsuleDimensions();

		/** Builds the render data GenerateCapsuleMesh skipped while the process could not render. */
#if WITH_EDITOR
		static void HandleRenderingAvailable();
		static UE::RenderCore::FOnRenderingAvailableRegistration RenderingAvailableRegistration;
#endif // WITH_EDITOR

		verse::TPtr<double> _Radius;
		verse::TPtr<double> _Height;
		verse::TPtr<FVVector3> _Offset;

		// Transient generated geometry
		TObjectPtr<UStaticMesh> GeneratedMesh;
		FName GeneratedMaterialSlotName;
		TSharedPtr<const TArray<FVector4f>> VertexBases;
		float AppliedRadius = -1.0f;
		float AppliedHalfHeight = -1.0f;
		FVector3f AppliedOffset = FVector3f::ZeroVector;
	};

} // verse

#undef UE_API
