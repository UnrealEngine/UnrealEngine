// Copyright Epic Games, Inc. All Rights Reserved.


#include "MuR/Instance.h"

#include "HAL/LowLevelMemTracker.h"
#include "Misc/AssertionMacros.h"
#include "MuR/MutableMath.h"

namespace UE::Mutable::Private
{
    TManagedPtr<FInstance> FInstance::Clone() const
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));
		TManagedPtr<FInstance> Result = MakeManaged<FInstance>();

        *Result = *this;

        return Result;
    }
	
	
	int32 FInstance::GetDataSize() const
	{
		return 16 + sizeof(*this) + Components.GetAllocatedSize() + ExtensionData.GetAllocatedSize();
	}
	
    
    int32 FInstance::GetComponentCount() const
    {
		return Components.Num();
    }
	
	
	int32 FInstance::GetLODCount( int32 ComponentIndex ) const
	{
		if (Components.IsValidIndex(ComponentIndex))
		{
			return Components[ComponentIndex].LODs.Num();
		}
		check(false);
		return 0;
	}
	
	
	FComponentId FInstance::GetComponentId( int32 ComponentIndex ) const
	{
		if (Components.IsValidIndex(ComponentIndex))
		{
			return Components[ComponentIndex].Id;
		}
		else
		{
			check(false);
		}

		return INDEX_NONE;
	}

	
    int32 FInstance::GetSurfaceCount( int32 ComponentIndex, int32 LODIndex ) const
    {
		if (Components.IsValidIndex(ComponentIndex) &&
			Components[ComponentIndex].LODs.IsValidIndex(LODIndex))
		{
			return Components[ComponentIndex].LODs[LODIndex].Surfaces.Num();
		}
		else
		{
			check(false);
		}

		return 0;
	}
	
    
    uint32 FInstance::GetSurfaceId(int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex ) const
    {
        if (Components.IsValidIndex(ComponentIndex) &&
			Components[ComponentIndex].LODs.IsValidIndex(LODIndex) &&
			Components[ComponentIndex].LODs[LODIndex].Surfaces.IsValidIndex(SurfaceIndex) )
        {
            return Components[ComponentIndex].LODs[LODIndex].Surfaces[SurfaceIndex].InternalId;
        }
		else
		{
			check(false);
		}

        return 0;
    }

    
    int32 FInstance::FindSurfaceById(int32 ComponentIndex, int32 LODIndex, uint32 id ) const
    {
		if (Components.IsValidIndex(ComponentIndex) &&
			Components[ComponentIndex].LODs.IsValidIndex(LODIndex))
		{
			for (int32 i = 0; i < Components[ComponentIndex].LODs[LODIndex].Surfaces.Num(); ++i)
			{
				if (Components[ComponentIndex].LODs[LODIndex].Surfaces[i].InternalId == id)
				{
					return i;
				}
			}
		}
		else
		{
			check(false);
		}

        return -1;
    }
	
	
    uint32 FInstance::GetSurfaceCustomId(int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex ) const
    {
        if (Components.IsValidIndex(ComponentIndex) &&
			Components[ComponentIndex].LODs.IsValidIndex(LODIndex) &&
			Components[ComponentIndex].LODs[LODIndex].Surfaces.IsValidIndex(SurfaceIndex))
        {
            return Components[ComponentIndex].LODs[LODIndex].Surfaces[SurfaceIndex].ExternalId;
        }
		else
		{
			check(false);
		}

        return 0;
    }

int32 FInstance::GetStringCount(int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex ) const
    {
		return Components[ComponentIndex].LODs[LODIndex].Surfaces[SurfaceIndex].Strings.Num();
	}
	
    
	FMeshId FInstance::GetMeshId(int32 ComponentIndex, int32 LODIndex) const
    {
		return Components[ComponentIndex].LODs[LODIndex].MeshId;
    }


    FString FInstance::GetString(int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex, int32 StringIndex ) const
    {
		bool bValid = Components[ComponentIndex].LODs[LODIndex].Surfaces[SurfaceIndex].Strings.IsValidIndex(StringIndex);
		if (bValid)
        {
            return Components[ComponentIndex].LODs[LODIndex].Surfaces[SurfaceIndex].Strings[StringIndex].Value;
        }

        return "";
    }
	
    
	FName FInstance::GetStringName(int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex, int32 StringIndex) const
    {
		bool bValid = Components[ComponentIndex].LODs[LODIndex].Surfaces[SurfaceIndex].Strings.IsValidIndex(StringIndex);
		if (bValid)
		{
            return Components[ComponentIndex].LODs[LODIndex].Surfaces[SurfaceIndex].Strings[StringIndex].Name;
        }

        return NAME_None;
    }

	
	FSkeletalMeshId FInstance::GetSkeletalMeshId(int32 ComponentIndex) const
	{
    	return Components[ComponentIndex].SkeletalMeshId;
	}

	
	FMaterialId FInstance::GetOverlayMaterialId(int32 ComponentIndex) const
	{
		return Components[ComponentIndex].OverlayMaterialId;
	}


	int32 FInstance::GetOverrideMaterialCount(int32 ComponentIndex) const
	{
    	return Components[ComponentIndex].OverrideMaterials.Num();
	}


	FName FInstance::GetOverrideMaterialSlotSlotName(int32 ComponentIndex, int32 MaterialIndex) const
	{
    	return Components[ComponentIndex].OverrideMaterials[MaterialIndex].SlotName;
	}
	
	
	FMaterialId FInstance::GetOverrideMaterialId(int32 ComponentIndex, int32 MaterialIndex) const
	{
    	return Components[ComponentIndex].OverrideMaterials[MaterialIndex].MaterialId;
	}

	
	int32 FInstance::GetOverlayMaterialCount(int32 ComponentIndex) const
	{
    	return Components[ComponentIndex].OverlayMaterials.Num();
	}

	FName FInstance::GetOverlayMaterialSlotSlotName(int32 ComponentIndex, int32 MaterialIndex) const
	{
    	return Components[ComponentIndex].OverlayMaterials[MaterialIndex].SlotName;
	}

	FMaterialId FInstance::GetOverlayMaterialId(int32 ComponentIndex, int32 MaterialIndex) const
	{
    	return Components[ComponentIndex].OverlayMaterials[MaterialIndex].MaterialId;
	}

	FMaterialId FInstance::GetMaterialId(int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex) const
	{
		return Components[ComponentIndex].LODs[LODIndex].Surfaces[SurfaceIndex].MaterialId;
	}

    
	int32 FInstance::GetExtensionDataCount() const
	{
		return ExtensionData.Num();
	}

	
	void FInstance::GetExtensionData(int32 Index, TManagedPtr<const FExtensionData>& OutExtensionData, FName& OutName) const
	{
		check(ExtensionData.IsValidIndex(Index));

		OutExtensionData = ExtensionData[Index].Data;
		OutName = ExtensionData[Index].Name;
	}

    
	int32 FInstance::AddComponent()
	{
		int32 result = Components.Emplace();
		return result;
	}
	
    
    int32 FInstance::AddLOD( int32 ComponentIndex )
    {
        // Automatically create the necessary lods and components
        while (ComponentIndex >= Components.Num())
        {
            AddComponent();
        }

        return Components[ComponentIndex].LODs.Emplace();
    }

	
    int32 FInstance::AddSurface( int32 ComponentIndex, int32 LODIndex )
    {
        // Automatically create the necessary lods and components
        while (ComponentIndex >= Components.Num())
        {
            AddComponent();
        }
        while (LODIndex >= Components[ComponentIndex].LODs.Num())
        {
            AddLOD(ComponentIndex);
        }

        return Components[ComponentIndex].LODs[LODIndex].Surfaces.Emplace();
    }

    
    void FInstance::SetSurfaceName( int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex, FName Name)
    {
        // Automatically create the necessary lods and components
		while (ComponentIndex >= Components.Num())
		{
			AddComponent();
		}
		while (LODIndex >= Components[ComponentIndex].LODs.Num())
		{
			AddLOD(ComponentIndex);
		}
		while ( SurfaceIndex>=Components[ComponentIndex].LODs[LODIndex].Surfaces.Num() )
        {
            AddSurface( LODIndex, ComponentIndex );
        }

        FInstanceSurface& surface = Components[ComponentIndex].LODs[LODIndex].Surfaces[SurfaceIndex];
        surface.Name = Name;
    }


	//---------------------------------------------------------------------------------------------
	void FInstance::SetMesh(int32 ComponentIndex, int32 LODIndex, const FMeshId& MeshId, FName Name)
	{
		// Automatically create the necessary lods and components
		while (ComponentIndex >= Components.Num())
		{
			AddComponent();
		}
		while (LODIndex >= Components[ComponentIndex].LODs.Num())
		{
			AddLOD(ComponentIndex);
		}

		FInstanceLOD& LOD = Components[ComponentIndex].LODs[LODIndex];
		LOD.MeshId = MeshId;
		LOD.MeshName = Name;
	}


    int32 FInstance::AddString( int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex, const FString& Value, FName Name)
    {
        // Automatically create the necessary lods and components
		while (ComponentIndex >= Components.Num())
		{
			AddComponent();
		}
		while (LODIndex >= Components[ComponentIndex].LODs.Num())
		{
			AddLOD(ComponentIndex);
		}
		while (SurfaceIndex >= Components[ComponentIndex].LODs[LODIndex].Surfaces.Num())
		{
			AddSurface(LODIndex, ComponentIndex);
		}

		FInstanceSurface& Surface = Components[ComponentIndex].LODs[LODIndex].Surfaces[SurfaceIndex];
		return Surface.Strings.Add({ Value, Name });
    }
	

	void FInstance::SetMaterialId(int32 ComponentIndex, int32 LODIndex, int32 SurfaceIndex, const FMaterialId& MaterialId)
	{
		// Automatically create the necessary lods and components
		while (ComponentIndex >= Components.Num())
		{
			AddComponent();
		}
		while (LODIndex >= Components[ComponentIndex].LODs.Num())
		{
			AddLOD(ComponentIndex);
		}
		while (SurfaceIndex >= Components[ComponentIndex].LODs[LODIndex].Surfaces.Num())
		{
			AddSurface(LODIndex, ComponentIndex);
		}
		
		Components[ComponentIndex].LODs[LODIndex].Surfaces[SurfaceIndex].MaterialId = MaterialId;
	}

	
	void FInstance::SetSkeletalMeshId(int32 ComponentIndex, const FSkeletalMeshId& SkeletalMeshId)
    {
    	while (ComponentIndex >= Components.Num())
    	{
    		AddComponent();
    	}

    	Components[ComponentIndex].SkeletalMeshId = SkeletalMeshId;
    }


	void FInstance::SetOverlayMaterialId(int32 ComponentIndex, const FMaterialId& MaterialId)
	{
		while (ComponentIndex >= Components.Num())
		{
			AddComponent();
		}

		Components[ComponentIndex].OverlayMaterialId = MaterialId;
	}


	void FInstance::AddOverrideMaterial(int32 ComponentIndex, const FName& SlotName, const FMaterialId& MaterialId)
	{
    	while (ComponentIndex >= Components.Num())
    	{
    		AddComponent();
    	}

    	Components[ComponentIndex].OverrideMaterials.Add({ SlotName, MaterialId });
	}

	void FInstance::AddOverlayMaterial(int32 ComponentIndex, const FName& SlotName, const FMaterialId& MaterialId)
	{
    	while (ComponentIndex >= Components.Num())
    	{
    		AddComponent();
    	}

    	Components[ComponentIndex].OverlayMaterials.Add({ SlotName, MaterialId });
	}


	void FInstance::SetExtensionData(const TManagedRef<const FExtensionData>& Data, FName Name)
	{
		NamedExtensionData& Entry = ExtensionData.AddDefaulted_GetRef();
		Entry.Data = Data;
		Entry.Name = Name;
	}
}

