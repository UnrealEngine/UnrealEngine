// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/ManagedPointer.h"
#include "MuR/ResourceID.h"
#include "HAL/PlatformMath.h"
#include "MuR/ExtensionData.h"
#include "MuR/Ptr.h"
#include "MuR/RefCounted.h"
#include "MuR/Types.h"
#include "MuR/Material.h"

#define UE_API MUTABLERUNTIME_API


namespace UE::Mutable::Private
{
	struct FInstanceSurface
	{
		FName Name;
		uint32 InternalId = 0;
		uint32 ExternalId = 0;
		uint32 SharedId = 0;

		FMaterialId MaterialId;

		struct FInstanceString
		{
			FString Value;
			FName Name;
		};

		TArray<FInstanceString> Strings;
	};


	struct FInstanceLOD
	{
		FMeshId MeshId;
		FName MeshName;

		// The order must match the meshes surfaces
		TArray<FInstanceSurface, TInlineAllocator<1>> Surfaces;
	};

	
	struct FOverrideMaterial
	{
		FName SlotName;
		FMaterialId MaterialId;
	};
	
	struct FOverlayMaterial
	{
		FName SlotName;
		FMaterialId MaterialId;
	};

	struct FInstanceComponent
	{
		FComponentId Id = INDEX_NONE;

		FMaterialId OverlayMaterialId;

		TArray<FOverrideMaterial> OverrideMaterials;

		TArray<FOverlayMaterial> OverlayMaterials;
		
		FSkeletalMeshId SkeletalMeshId;

		TArray<FInstanceLOD, TInlineAllocator<1>> LODs;
	};

	
	struct NamedExtensionData
	{
		UE::Mutable::Private::TManagedPtr<const FExtensionData> Data;
		FName Name;
	};

	
    /** A customised object created from a model and a set of parameter values.
    * It corresponds to an "engine object" but the contents of its data depends on the Model, and
    * it may contain any number of LODs, components, surfaces, meshes and images, even none.
	*/
	class FInstance : public FResource
	{
	public:

		//-----------------------------------------------------------------------------------------
		// Life cycle
		//-----------------------------------------------------------------------------------------
		
        //! Clone this instance
		UE_API UE::Mutable::Private::TManagedPtr<FInstance> Clone() const;

		// Resource interface
		UE_API int32 GetDataSize() const override;

		//-----------------------------------------------------------------------------------------
		// Own interface
		//-----------------------------------------------------------------------------------------
		
		//! Get the number of components of this instance.
		UE_API int32 GetComponentCount() const;

		//! Get the Id of a component
		//! \param ComponentIndex Index of the component, from 0 to GetComponentCount()-1
		UE_API FComponentId GetComponentId(int32 ComponentIndex) const;

        //! Get the number of LODs in a component
        //! \param ComponentIndex Index of the component, from 0 to GetComponentCount()-1
        UE_API int32 GetLODCount( int32 ComponentIndex ) const;

        //! Get the number of surfaces in a component
        //! \param ComponentIndex Index of the component, from 0 to GetComponentCount()-1
		//! \param LODIndex Index of the level of detail, from 0 to GetLODCount()-1
		UE_API int32 GetSurfaceCount( int32 ComponentIndex, int32 LODIndex) const;

        //! Get an id that can be used to match the surface data with the mesh surface data.
        //! \param ComponentIndex Index of the component, from 0 to GetComponentCount()-1
		//! \param LODIndex Index of the level of detail, from 0 to GetLODCount()-1
		//! \param SurfaceIndex Index of the surface, from 0 to GetSurfaceCount()-1
        UE_API uint32 GetSurfaceId( int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex) const;

        //! Find a surface index from the internal id (as returned by GetSurfaceId).
        //! \param ComponentIndex Index of the component, from 0 to GetComponentCount()-1
		//! \param LODIndex Index of the level of detail, from 0 to GetLODCount()-1
		//! \param id ID of the surface to look for.
        UE_API int32 FindSurfaceById( int32 ComponentIndex, int32 LODIndex, uint32 id ) const;

        //! Get an optional, opaque application-defined identifier for this surface. The meaning of
        //! this ID depends on each application, and it is specified when creating the source data
        //! that generates this surface.
        //! See NodeSurfaceNew::SetCustomID.
		//! \param ComponentIndex Index of the component, from 0 to GetComponentCount()-1
		//! \param LODIndex Index of the level of detail, from 0 to GetLODCount()-1
		//! \param SurfaceIndex Index of the surface, from 0 to GetSurfaceCount()-1
        UE_API uint32 GetSurfaceCustomId( int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex) const;

        //! Get the mesh resource id from a component
        //! \param ComponentIndex Index of the component, from 0 to GetComponentCount()-1
		//! \param LODIndex Index of the level of detail, from 0 to GetLODCount()-1
  		UE_API FMeshId GetMeshId( int32 ComponentIndex, int32 LODIndex ) const;

        //! Get the number of string values in a component
        //! \param ComponentIndex Index of the component, from 0 to GetComponentCount()-1
		//! \param LODIndex Index of the level of detail, from 0 to GetLODCount()-1
		//! \param SurfaceIndex Index of the surface, from 0 to GetSurfaceCount()-1
        UE_API int32 GetStringCount( int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex) const;

        //! Get a string value from a component
        //! \param ComponentIndex Index of the component, from 0 to GetComponentCount()-1
		//! \param LODIndex Index of the level of detail, from 0 to GetLODCount()-1
		//! \param SurfaceIndex Index of the surface, from 0 to GetSurfaceCount()-1
        //! \param StringIndex Index of the string, from 0 to GetStringCount()-1
        UE_API FString GetString( int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex, int32 StringIndex) const;

        //! Get the name of a string from a component
        //! \param ComponentIndex Index of the component, from 0 to GetComponentCount()-1
		//! \param LODIndex Index of the level of detail, from 0 to GetLODCount()-1
		//! \param SurfaceIndex Index of the surface, from 0 to GetSurfaceCount()-1
        //! \param StringIndex Index of the string, from 0 to GetStringCount()-1
        UE_API FName GetStringName( int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex, int32 StringIndex ) const;

		UE_API FSkeletalMeshId GetSkeletalMeshId(int32 ComponentIndex) const;
		
		//! Get the index of the overlay material.
		//! \param ComponentIndex Index of the component, from 0 to GetComponentCount()-1
		UE_API FMaterialId GetOverlayMaterialId(int32 ComponentIndex) const;

		UE_API int32 GetOverrideMaterialCount(int32 ComponentIndex) const;

		UE_API FName GetOverrideMaterialSlotSlotName(int32 ComponentIndex, int32 MaterialIndex) const;

		UE_API FMaterialId GetOverrideMaterialId(int32 ComponentIndex, int32 MaterialIndex) const;
		
		
		UE_API int32 GetOverlayMaterialCount(int32 ComponentIndex) const;

		UE_API FName GetOverlayMaterialSlotSlotName(int32 ComponentIndex, int32 MaterialIndex) const;

		UE_API FMaterialId GetOverlayMaterialId(int32 ComponentIndex, int32 MaterialIndex) const;
		
		UE_API FMaterialId GetMaterialId(int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex) const;

		//! Get the number of ExtensionData values in a component
		UE_API int32 GetExtensionDataCount() const;

		//! Get an ExtensionData value from a component
		//! \param Index Index of the ExtensionData to fetch
		//! \param OutExtensionData Receives the ExtensionData
		//! \param OutName Receives the name associated with the ExtensionData. Guaranteed to be a valid string of non-zero length.
		UE_API void GetExtensionData(int32 Index, TManagedPtr<const FExtensionData>& OutExtensionData, FName& OutName) const;
		
		int32 AddComponent();
		
		int32 AddLOD(int32 ComponentIndex);

		void SetMesh(int32 ComponentIndex, int32 LODIndex, const FMeshId& MeshId, FName Name);

		int32 AddSurface(int32 ComponentIndex, int32 LODIndex);

		void SetSurfaceName(int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex, FName Name);

		int32 AddString(int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex, const FString& Value, FName Name);

		void SetMaterialId(int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex, const FMaterialId& MaterialId);

		void SetSkeletalMeshId(int32 ComponentIndex, const FSkeletalMeshId& SkeletalMeshId);

		void SetOverlayMaterialId(int32 ComponentIndex, const FMaterialId& MaterialId);
		
		void AddOverrideMaterial(int32 ComponentIndex, const FName& SlotName, const FMaterialId& MaterialId);

		void AddOverlayMaterial(int32 ComponentIndex, const FName& SlotName, const FMaterialId& MaterialId);
		
		void SetExtensionData(const TManagedRef<const FExtensionData>& Data, FName Name);
		
		TArray<FInstanceComponent, TInlineAllocator<1>> Components;

		// Every entry must have a valid ExtensionData and name
		TArray<NamedExtensionData> ExtensionData;
	};


}

#undef UE_API
