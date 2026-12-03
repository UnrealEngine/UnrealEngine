// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintHelpers.h"

#include "ComponentReregisterContext.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/Texture2D.h"
#include "IMeshPaintComponentAdapter.h"
#include "InteractiveTool.h"
#include "MeshPaintAdapterFactory.h"
#include "MeshPaintDataOps.h"
#include "MeshPaintSkeletalMeshPropagation.h"
#include "MeshPaintingToolsetTypes.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshComponentLODInfo.h"
#include "UObject/UObjectIterator.h"
#include "VT/MeshPaintVirtualTexture.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPaintHelpers)


UMeshPaintingSubsystem::UMeshPaintingSubsystem()
	: bNeedsRecache(true)
	, bSelectionSupportsVertexPaint(false)
	, bSelectionSupportsTextureColorPaint(false)
	, bSelectionSupportsTextureAssetPaint(false)
{

}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
bool UMeshPaintingSubsystem::HasPaintableMesh(UActorComponent* Component)
{
	return Cast<UMeshComponent>(Component) != nullptr;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

PRAGMA_DISABLE_DEPRECATION_WARNINGS
void UMeshPaintingSubsystem::RemoveInstanceVertexColors(UObject* Obj)
{
	// Currently only static mesh component supports per instance vertex colors so only need to retrieve those and remove colors
	AActor* Actor = Cast<AActor>(Obj);
	if (Actor != nullptr)
	{
		TArray<UStaticMeshComponent*> StaticMeshComponents;
		Actor->GetComponents(StaticMeshComponents);
		for (const auto& StaticMeshComponent : StaticMeshComponents)
		{
			if (StaticMeshComponent != nullptr)
			{
				UMeshPaintingSubsystem::RemoveComponentInstanceVertexColors(StaticMeshComponent);
			}
		}
	}
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void UMeshPaintingSubsystem::RemoveComponentInstanceVertexColors(UStaticMeshComponent* StaticMeshComponent)
{
	if (StaticMeshComponent != nullptr && StaticMeshComponent->GetStaticMesh() != nullptr)
	{
		// Mark the mesh component as modified
		StaticMeshComponent->Modify();

		// If this is called from the Remove button being clicked the SMC wont be in a Reregister context,
		// but when it gets called from a Paste or Copy to Source operation it's already inside a more specific
		// SMCRecreateScene context so we shouldn't put it inside another one.
		if (StaticMeshComponent->IsRenderStateCreated())
		{
			// Detach all instances of this static mesh from the scene.
			FComponentReregisterContext ComponentReregisterContext(StaticMeshComponent);

			StaticMeshComponent->RemoveInstanceVertexColors();
		}
		else
		{
			StaticMeshComponent->RemoveInstanceVertexColors();
		}
	}
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
UTexture* UMeshPaintingSubsystem::CreateMeshPaintTexture(UObject* Outer,  uint32 TextureSize)
{
	const uint32 AlignedTextureSize = MeshPaintVirtualTexture::GetAlignedTextureSize(TextureSize);
	const uint32 TextureNumMips = FMath::FloorLog2(AlignedTextureSize) + 1;

	UMeshPaintVirtualTexture* NewTexture = NewObject<UMeshPaintVirtualTexture>(Outer);
	NewTexture->GetPartial<FTextureBuildData>().Source.Init(AlignedTextureSize, AlignedTextureSize, 1, TextureNumMips, TSF_BGRA8);
	NewTexture->UpdateResource();

	return NewTexture;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void UMeshPaintingSubsystem::CreateComponentMeshPaintTexture(UStaticMeshComponent* StaticMeshComponent)
{
	UE::MeshPaintingCore::CreateComponentMeshPaintTexture(StaticMeshComponent);
}

void UMeshPaintingSubsystem::CreateComponentMeshPaintTexture(UStaticMeshComponent* StaticMeshComponent, FImageView const& InImage)
{
	if (StaticMeshComponent != nullptr)
	{
		StaticMeshComponent->Modify();

		UMeshPaintVirtualTexture* NewTexture = NewObject<UMeshPaintVirtualTexture>(StaticMeshComponent);
		NewTexture->GetPartial<FTextureBuildData>().Source.Init(InImage);
		NewTexture->UpdateResource();

		StaticMeshComponent->SetMeshPaintTexture(NewTexture);
	}
}

void UMeshPaintingSubsystem::RemoveComponentMeshPaintTexture(UStaticMeshComponent* StaticMeshComponent)
{
	if (StaticMeshComponent == nullptr)
	{
		return;
	}

	// Remove happens in two steps. First the component texture, then the asset reference.
	if (StaticMeshComponent->MeshPaintTexture != nullptr)
	{
		StaticMeshComponent->Modify();
		StaticMeshComponent->SetMeshPaintTexture(nullptr);
	}
	else if (StaticMeshComponent->MeshPaintTextureAsset != nullptr)
	{
		StaticMeshComponent->Modify();
		StaticMeshComponent->SetMeshPaintTextureAsset(nullptr);
	}
}

bool UMeshPaintingSubsystem::PropagateColorsToRawMesh(UStaticMesh* StaticMesh, int32 LODIndex, FStaticMeshComponentLODInfo& ComponentLODInfo)
{
	if (!ComponentLODInfo.OverrideVertexColors ||
		!StaticMesh ||
		!StaticMesh->IsSourceModelValid(LODIndex) ||
		!StaticMesh->GetRenderData() ||
		!StaticMesh->GetRenderData()->LODResources.IsValidIndex(LODIndex) ||
		StaticMesh->GetOutermost()->bIsCookedForEditor)
	{
		return false;
	}

	bool bPropagatedColors = false;
	FStaticMeshSourceModel& SrcModel = StaticMesh->GetSourceModel(LODIndex);
	FStaticMeshRenderData& RenderData = *StaticMesh->GetRenderData();
	FStaticMeshLODResources& RenderModel = RenderData.LODResources[LODIndex];
	FColorVertexBuffer& ColorVertexBuffer = *ComponentLODInfo.OverrideVertexColors;

	FMeshDescription* MeshDescription = StaticMesh->GetMeshDescription(LODIndex);

	if (MeshDescription == nullptr)
	{
		return false;
	}

	// Use the wedge map if it is available as it is lossless.
	if (RenderModel.WedgeMap.Num() > 0 && ColorVertexBuffer.GetNumVertices() == RenderModel.GetNumVertices() && RenderModel.WedgeMap.Num() == MeshDescription->VertexInstances().Num())
	{
		FStaticMeshAttributes Attributes(*MeshDescription);
		TVertexInstanceAttributesRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();

		int32 VertexInstanceIndex = 0;
		for (const FVertexInstanceID VertexInstanceID : MeshDescription->VertexInstances().GetElementIDs())
		{
			FLinearColor WedgeColor = FLinearColor::White;
			int32 Index = RenderModel.WedgeMap[VertexInstanceIndex];
			if (Index != INDEX_NONE)
			{
				WedgeColor = FLinearColor(ColorVertexBuffer.VertexColor(Index));
			}
			Colors[VertexInstanceID] = WedgeColor;
			VertexInstanceIndex++;
		}
		StaticMesh->CommitMeshDescription(LODIndex);
		bPropagatedColors = true;
	}
	else // Fall back to mapping based on position.
	{
		// If there's no raw mesh data, don't try to do any fixup here
		if (ComponentLODInfo.OverrideVertexColors == nullptr)
		{
			return false;
		}

		FStaticMeshAttributes Attributes(*MeshDescription);

		TVertexInstanceAttributesRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();
		TVertexAttributesConstRef<FVector3f> VertexPositions = Attributes.GetVertexPositions();
		TArray<FColor> NewVertexColors;
		FPositionVertexBuffer TempPositionVertexBuffer;
		int32 NumVertex = MeshDescription->Vertices().Num();
		TArray<FVector3f> VertexPositionsDup;
		VertexPositionsDup.AddZeroed(NumVertex);
		int32 VertexIndex = 0;
		for (const FVertexID VertexID : MeshDescription->Vertices().GetElementIDs())
		{
			VertexPositionsDup[VertexIndex++] = VertexPositions[VertexID];
		}
		TempPositionVertexBuffer.Init(VertexPositionsDup);
		RemapPaintedVertexColors(
			ComponentLODInfo.PaintedVertices,
			ComponentLODInfo.OverrideVertexColors,
			RenderModel.VertexBuffers.PositionVertexBuffer,
			RenderModel.VertexBuffers.StaticMeshVertexBuffer,
			TempPositionVertexBuffer,
			/*OptionalVertexBuffer=*/ nullptr,
			NewVertexColors
		);
		if (NewVertexColors.Num() == NumVertex)
		{
			for (const FVertexInstanceID VertexInstanceID : MeshDescription->VertexInstances().GetElementIDs())
			{
				const FVertexID VertexID = MeshDescription->GetVertexInstanceVertex(VertexInstanceID);
				Colors[VertexInstanceID] = FLinearColor(NewVertexColors[VertexID.GetValue()]);
			}
			StaticMesh->CommitMeshDescription(LODIndex);
			bPropagatedColors = true;
		}
	}
	return bPropagatedColors;
}

FLinearColor UMeshPaintingSubsystem::GenerateColorForTextureWeight(const int32 NumWeights, const int32 WeightIndex)
{
	const bool bUsingOneMinusTotal =
		NumWeights == 2 ||		// Two textures: Use a lerp() in pixel shader (single value)
		NumWeights == 5;			// Five texture: Requires 1.0-sum( R+G+B+A ) in shader
	check(bUsingOneMinusTotal || NumWeights <= MeshPaintDefs::MaxSupportedPhysicalWeights);

	// Prefer to use RG/RGB instead of AR/ARG when we're only using 2/3 physical weights
	const int32 TotalPhysicalWeights = bUsingOneMinusTotal ? NumWeights - 1 : NumWeights;
	const bool bUseColorAlpha =
		TotalPhysicalWeights != 2 &&			// Two physical weights: Use RG instead of AR
		TotalPhysicalWeights != 3;				// Three physical weights: Use RGB instead of ARG

												// Index of the blend weight that we're painting
	check(WeightIndex >= 0 && WeightIndex < MeshPaintDefs::MaxSupportedWeights);

	// Convert the color value to an array of weights
	float Weights[MeshPaintDefs::MaxSupportedWeights];
	{
		for (int32 CurWeightIndex = 0; CurWeightIndex < NumWeights; ++CurWeightIndex)
		{
			if (CurWeightIndex == TotalPhysicalWeights)
			{
				// This weight's value is one minus the sum of all previous weights
				float OtherWeightsTotal = 0.0f;
				for (int32 OtherWeightIndex = 0; OtherWeightIndex < CurWeightIndex; ++OtherWeightIndex)
				{
					OtherWeightsTotal += Weights[OtherWeightIndex];
				}
				Weights[CurWeightIndex] = 1.0f - OtherWeightsTotal;
			}
			else
			{
				if (CurWeightIndex == WeightIndex)
				{
					Weights[CurWeightIndex] = 1.0f;
				}
				else
				{
					Weights[CurWeightIndex] = 0.0f;
				}
			}
		}
	}

	FLinearColor NewColor(FLinearColor::Black);
	// Convert the weights back to a color value	
	for (int32 CurWeightIndex = 0; CurWeightIndex < NumWeights; ++CurWeightIndex)
	{
		// We can skip the non-physical weights as it's already baked into the others
		if (CurWeightIndex != TotalPhysicalWeights)
		{
			switch (CurWeightIndex)
			{
			case 0:
				if (bUseColorAlpha)
				{
					NewColor.A = Weights[CurWeightIndex];
				}
				else
				{
					NewColor.R = Weights[CurWeightIndex];
				}
				break;

			case 1:
				if (bUseColorAlpha)
				{
					NewColor.R = Weights[CurWeightIndex];
				}
				else
				{
					NewColor.G = Weights[CurWeightIndex];
				}
				break;

			case 2:
				if (bUseColorAlpha)
				{
					NewColor.G = Weights[CurWeightIndex];
				}
				else
				{
					NewColor.B = Weights[CurWeightIndex];
				}
				break;

			case 3:
				NewColor.B = Weights[CurWeightIndex];
				break;
			}
		}
	}

	return NewColor;
}

uint32 UMeshPaintingSubsystem::GetVertexColorBufferSize(UMeshComponent* MeshComponent, int32 LODIndex, bool bInstance)
{
	checkf(MeshComponent != nullptr, TEXT("Invalid static mesh component ptr"));
	
	uint32 SizeInBytes = 0;

	// Retrieve component instance vertex color buffer size
	if (bInstance)
	{
		if(UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(MeshComponent))
		{
			if (StaticMeshComponent->LODData.IsValidIndex(LODIndex))
			{
				const FStaticMeshComponentLODInfo& InstanceMeshLODInfo = StaticMeshComponent->LODData[LODIndex];
				if (InstanceMeshLODInfo.OverrideVertexColors)
				{
					SizeInBytes = InstanceMeshLODInfo.OverrideVertexColors->GetAllocatedSize();
				}
			}
		}
		else if (USkinnedMeshComponent* SkinnedMeshComponent = Cast<USkinnedMeshComponent>(MeshComponent))
		{
			if (SkinnedMeshComponent->LODInfo.IsValidIndex(LODIndex))
			{
				const FSkelMeshComponentLODInfo& LODInfo = SkinnedMeshComponent->LODInfo[LODIndex];
				if (LODInfo.OverrideVertexColors)
				{
					SizeInBytes = LODInfo.OverrideVertexColors->GetAllocatedSize();
				}
			}
		}
	}
	// Retrieve static mesh asset vertex color buffer size
	else
	{
		if (UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(MeshComponent))
		{
			UStaticMesh* StaticMesh = StaticMeshComponent->GetStaticMesh();
			checkf(StaticMesh != nullptr, TEXT("Invalid static mesh ptr"));
			if (StaticMesh->GetRenderData()->LODResources.IsValidIndex(LODIndex))
			{
				// count the base mesh color data
				FStaticMeshLODResources& LODModel = StaticMesh->GetRenderData()->LODResources[LODIndex];
				SizeInBytes = LODModel.VertexBuffers.ColorVertexBuffer.GetAllocatedSize();
			}
		}
		else if (USkinnedMeshComponent* SkinnedMeshComponent = Cast<USkinnedMeshComponent>(MeshComponent))
		{
			FSkeletalMeshRenderData* RenderData = SkinnedMeshComponent->GetSkeletalMeshRenderData();
			if (RenderData && RenderData->LODRenderData.IsValidIndex(LODIndex))
			{
				SizeInBytes = RenderData->LODRenderData[LODIndex].StaticVertexBuffers.ColorVertexBuffer.GetAllocatedSize();
			}
		}
	}
	
	return SizeInBytes;
}

uint32 UMeshPaintingSubsystem::GetMeshPaintTextureResourceSize(UMeshComponent* MeshComponent)
{
	if (UTexture* Texture = MeshComponent->GetMeshPaintTexture())
	{
		// Check that the texture has finished compilation before reading platform data.
		if (!Texture->IsDefaultTexture())
		{
			FTexturePlatformData** PlatformDataPtr = Texture->GetRunningPlatformData();
			if (PlatformDataPtr != nullptr && *PlatformDataPtr != nullptr)
			{
				return (*PlatformDataPtr)->GetPayloadSize(0);
			}
		}
	}
	return 0;
}

int32 UMeshPaintingSubsystem::GetMeshPaintTextureAssetUsageCount(UTexture const* InAsset)
{
	if (InAsset == nullptr)
	{
		return 0;
	}

	int32 UsageCount = 0;
	for (TObjectIterator<UMeshComponent> It; It; ++It)
	{
		if (It->GetMeshPaintTexture() == InAsset)
		{
			++UsageCount;
		}
	}
	return UsageCount;
}

TArray<FVector> UMeshPaintingSubsystem::GetVerticesForLOD( const UStaticMesh* StaticMesh, int32 LODIndex)
{
	checkf(StaticMesh != nullptr, TEXT("Invalid static mesh ptr"));

	// Retrieve mesh vertices from Static mesh render data 
	TArray<FVector> Vertices;
	if (StaticMesh->GetRenderData()->LODResources.IsValidIndex(LODIndex))
	{
		const FStaticMeshLODResources& LODModel = StaticMesh->GetRenderData()->LODResources[LODIndex];
		const FPositionVertexBuffer* VertexBuffer = &LODModel.VertexBuffers.PositionVertexBuffer;
		const uint32 NumVertices = VertexBuffer->GetNumVertices();
		for (uint32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
		{
			Vertices.Add((FVector)VertexBuffer->VertexPosition(VertexIndex));
		}		
	}
	return Vertices;
}

TArray<FColor> UMeshPaintingSubsystem::GetColorDataForLOD( const UStaticMesh* StaticMesh, int32 LODIndex)
{
	checkf(StaticMesh != nullptr, TEXT("Invalid static mesh ptr"));
	// Retrieve mesh vertex colors from Static mesh render data 
	TArray<FColor> Colors;
	if (StaticMesh->GetRenderData()->LODResources.IsValidIndex(LODIndex))
	{
		const FStaticMeshLODResources& LODModel = StaticMesh->GetRenderData()->LODResources[LODIndex];
		const FColorVertexBuffer& ColorBuffer = LODModel.VertexBuffers.ColorVertexBuffer;
		const uint32 NumColors = ColorBuffer.GetNumVertices();
		for (uint32 ColorIndex = 0; ColorIndex < NumColors; ++ColorIndex)
		{
			Colors.Add(ColorBuffer.VertexColor(ColorIndex));
		}
	}
	return Colors;
}

TArray<FColor> UMeshPaintingSubsystem::GetInstanceColorDataForLOD(const UStaticMeshComponent* MeshComponent, int32 LODIndex)
{
	checkf(MeshComponent != nullptr, TEXT("Invalid static mesh component ptr"));
	TArray<FColor> Colors;
	
	// Retrieve mesh vertex colors from Static Mesh component instance data
	if (MeshComponent->LODData.IsValidIndex(LODIndex))
	{
		const FStaticMeshComponentLODInfo& ComponentLODInfo = MeshComponent->LODData[LODIndex];
		const FColorVertexBuffer* ColorBuffer = ComponentLODInfo.OverrideVertexColors;
		if (ColorBuffer)
		{
			const uint32 NumColors = ColorBuffer->GetNumVertices();
			for (uint32 ColorIndex = 0; ColorIndex < NumColors; ++ColorIndex)
			{
				Colors.Add(ColorBuffer->VertexColor(ColorIndex));
			}
		}
	}

	return Colors;
}

void UMeshPaintingSubsystem::SetInstanceColorDataForLOD(UStaticMeshComponent* MeshComponent, int32 LODIndex, const TArray<FColor>& Colors)
{
	checkf(MeshComponent != nullptr, TEXT("Invalid static mesh component ptr"));

	const UStaticMesh* Mesh = MeshComponent->GetStaticMesh();
	if (Mesh)
	{
		const FStaticMeshLODResources& RenderData = Mesh->GetRenderData()->LODResources[LODIndex];
		FStaticMeshComponentLODInfo& ComponentLodInfo = MeshComponent->LODData[LODIndex];		

		// First release existing buffer
		if (ComponentLodInfo.OverrideVertexColors)
		{
			ComponentLodInfo.ReleaseOverrideVertexColorsAndBlock();
		}

		// If we are adding colors to LOD > 0 we flag the component to have per-lod painted mesh colors
		if (LODIndex > 0)
		{
			MeshComponent->bCustomOverrideVertexColorPerLOD = true;			
		}

		// Initialize vertex buffer from given colors
		ComponentLodInfo.OverrideVertexColors = new FColorVertexBuffer;
		ComponentLodInfo.OverrideVertexColors->InitFromColorArray(Colors);
		
		//Update the cache painted vertices
		ComponentLodInfo.PaintedVertices.Empty();
		MeshComponent->CachePaintedDataIfNecessary();

		BeginInitResource(ComponentLodInfo.OverrideVertexColors);
	}
}

void UMeshPaintingSubsystem::SetInstanceColorDataForLOD(UStaticMeshComponent* MeshComponent, int32 LODIndex, const FColor FillColor, const FColor MaskColor )
{
	checkf(MeshComponent != nullptr, TEXT("Invalid static mesh component ptr"));

	const UStaticMesh* Mesh = MeshComponent->GetStaticMesh();
	if (Mesh)
	{
		const FStaticMeshLODResources& RenderData = Mesh->GetRenderData()->LODResources[LODIndex];
		// Ensure we have enough LOD data structs
		MeshComponent->SetLODDataCount(LODIndex + 1, MeshComponent->LODData.Num());
		FStaticMeshComponentLODInfo& ComponentLodInfo = MeshComponent->LODData[LODIndex];

		if (MaskColor == FColor::White)
		{
			// First release existing buffer
			if (ComponentLodInfo.OverrideVertexColors)
			{
				ComponentLodInfo.ReleaseOverrideVertexColorsAndBlock();
			}

			// If we are adding colors to LOD > 0 we flag the component to have per-lod painted mesh colors
			if (LODIndex > 0)
			{
				MeshComponent->bCustomOverrideVertexColorPerLOD = true;
			}

			// Initialize vertex buffer from given color
			ComponentLodInfo.OverrideVertexColors = new FColorVertexBuffer;
			ComponentLodInfo.OverrideVertexColors->InitFromSingleColor(FillColor, RenderData.GetNumVertices());			
		}
		else
		{
			const FStaticMeshLODResources& LODModel = MeshComponent->GetStaticMesh()->GetRenderData()->LODResources[LODIndex];
			/** If there is an actual mask apply it to Fill Color when changing the per-vertex color */
			if (ComponentLodInfo.OverrideVertexColors)
			{
				const uint32 NumVertices = ComponentLodInfo.OverrideVertexColors->GetNumVertices();
				for (uint32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
				{					
					ApplyFillWithMask(ComponentLodInfo.OverrideVertexColors->VertexColor(VertexIndex), MaskColor, FillColor);
				}
			}
			else
			{
				// Initialize vertex buffer from given color
				ComponentLodInfo.OverrideVertexColors = new FColorVertexBuffer;
				FColor NewFillColor(EForceInit::ForceInitToZero);
				ApplyFillWithMask(NewFillColor, MaskColor, FillColor);
				ComponentLodInfo.OverrideVertexColors->InitFromSingleColor(NewFillColor, RenderData.GetNumVertices());
			}
		}

		//Update the cache painted vertices
		ComponentLodInfo.PaintedVertices.Empty();
		MeshComponent->CachePaintedDataIfNecessary();

		BeginInitResource(ComponentLodInfo.OverrideVertexColors);
	}
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
void UMeshPaintingSubsystem::FillStaticMeshVertexColors(UStaticMeshComponent* MeshComponent, int32 LODIndex, const FColor FillColor, const FColor MaskColor)
{
	UStaticMesh* Mesh = MeshComponent->GetStaticMesh();
	if (Mesh)
	{
		const int32 NumLODs = Mesh->GetNumLODs();
		if (LODIndex < NumLODs)
		{
			if (LODIndex == -1)
			{
				for (LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
				{
					UMeshPaintingSubsystem::SetInstanceColorDataForLOD(MeshComponent, LODIndex, FillColor, MaskColor);
				}
			}
			else
			{
				UMeshPaintingSubsystem::SetInstanceColorDataForLOD(MeshComponent, LODIndex, FillColor, MaskColor);
			}
		}
	}
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

PRAGMA_DISABLE_DEPRECATION_WARNINGS
void UMeshPaintingSubsystem::FillSkeletalMeshVertexColors(USkeletalMeshComponent* MeshComponent, int32 LODIndex, const FColor FillColor, const FColor MaskColor)
{
	TUniquePtr< FSkinnedMeshComponentRecreateRenderStateContext > RecreateRenderStateContext;
	USkeletalMesh* Mesh = MeshComponent->GetSkeletalMeshAsset();
	if (Mesh)
	{
		// Dirty the mesh
		Mesh->SetFlags(RF_Transactional);
		Mesh->Modify();
		Mesh->SetHasVertexColors(true);
		Mesh->SetVertexColorGuid(FGuid::NewGuid());

		// Release the static mesh's resources.
		Mesh->ReleaseResources();

		// Flush the resource release commands to the rendering thread to ensure that the build doesn't occur while a resource is still
		// allocated, and potentially accessing the UStaticMesh.
		Mesh->ReleaseResourcesFence.Wait();

		const int32 NumLODs = Mesh->GetLODNum();
		if (NumLODs > 0)
		{
			RecreateRenderStateContext = MakeUnique<FSkinnedMeshComponentRecreateRenderStateContext>(Mesh);
			// TODO: Apply to LODIndex only (or all if set to -1). This requires some extra refactoring
			// because currently all LOD data is being released above.
			for (LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
			{
				UMeshPaintingSubsystem::SetColorDataForLOD(Mesh, LODIndex, FillColor, MaskColor);
				UE::MeshPaintingCore::PropagateVertexPaintToSkeletalMesh(Mesh, LODIndex);
			}
			Mesh->InitResources();
		}
	}
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

PRAGMA_DISABLE_DEPRECATION_WARNINGS
void UMeshPaintingSubsystem::SetColorDataForLOD(USkeletalMesh* SkeletalMesh, int32 LODIndex, const FColor FillColor, const FColor MaskColor )
{
	checkf(SkeletalMesh != nullptr, TEXT("Invalid Skeletal Mesh Ptr"));
	FSkeletalMeshRenderData* Resource = SkeletalMesh->GetResourceForRendering();
	if (Resource && Resource->LODRenderData.IsValidIndex(LODIndex))
	{
		FSkeletalMeshLODRenderData& LODData = Resource->LODRenderData[LODIndex];

		if (MaskColor == FColor::White)
		{
			LODData.StaticVertexBuffers.ColorVertexBuffer.InitFromSingleColor(FillColor, LODData.GetNumVertices());
		}
		else
		{
			/** If there is an actual mask apply it to Fill Color when changing the per-vertex color */
			const uint32 NumVertices = LODData.StaticVertexBuffers.ColorVertexBuffer.GetNumVertices();
			for (uint32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
			{
				ApplyFillWithMask(LODData.StaticVertexBuffers.ColorVertexBuffer.VertexColor(VertexIndex), MaskColor, FillColor);
			}
		}

		BeginInitResource(&LODData.StaticVertexBuffers.ColorVertexBuffer);
	}	

	checkf(SkeletalMesh->GetImportedModel()->LODModels.IsValidIndex(LODIndex), TEXT("Invalid Imported Model index for vertex painting"));
	FSkeletalMeshLODModel& LODModel = SkeletalMesh->GetImportedModel()->LODModels[LODIndex];
	const uint32 NumVertices = LODModel.NumVertices;
	for (uint32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
	{
		int32 SectionIndex = INDEX_NONE;
		int32 SectionVertexIndex = INDEX_NONE;
		LODModel.GetSectionFromVertexIndex(VertexIndex, SectionIndex, SectionVertexIndex);
		/** If there is an actual mask apply it to Fill Color when changing the per-vertex color */
		ApplyFillWithMask(LODModel.Sections[SectionIndex].SoftVertices[SectionVertexIndex].Color, MaskColor, FillColor);
	}

	if (!SkeletalMesh->GetLODInfo(LODIndex)->bHasPerLODVertexColors)
	{
		SkeletalMesh->GetLODInfo(LODIndex)->bHasPerLODVertexColors = true;
	}
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void UMeshPaintingSubsystem::ApplyFillWithMask(FColor& InOutColor, const FColor& MaskColor, const FColor& FillColor)
{
	InOutColor.R = ((InOutColor.R & (~MaskColor.R)) | (FillColor.R & MaskColor.R));
	InOutColor.G = ((InOutColor.G & (~MaskColor.G)) | (FillColor.G & MaskColor.G));
	InOutColor.B = ((InOutColor.B & (~MaskColor.B)) | (FillColor.B & MaskColor.B));
	InOutColor.A = ((InOutColor.A & (~MaskColor.A)) | (FillColor.A & MaskColor.A));
}


/** The forced LOD of a component as its own setting has it: 0 for none, else the LOD index plus one. */
static int32 GetComponentForcedLODSetting(UMeshComponent const* InComponent)
{
	if (UStaticMeshComponent const* StaticMeshComponent = Cast<UStaticMeshComponent>(InComponent))
	{
		return StaticMeshComponent->ForcedLodModel;
	}
	if (USkeletalMeshComponent const* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(InComponent))
	{
		return SkeletalMeshComponent->GetForcedLOD();
	}
	return 0;
}

static void SetComponentForcedLODSetting(UMeshComponent* InComponent, const int32 InForcedLOD)
{
	if (UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(InComponent))
	{
		StaticMeshComponent->SetForcedLodModel(InForcedLOD);
	}
	else if (USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(InComponent))
	{
		SkeletalMeshComponent->SetForcedLOD(InForcedLOD);
	}
}

void UMeshPaintingSubsystem::ForceRenderMeshLOD(UMeshComponent* Component, int32 LODIndex)
{
	if (Component == nullptr)
	{
		return;
	}

	// The setting is saved with the component, so what it was is kept and given back: when a caller stops forcing, and
	// in RestoreForcedLODs when the component is no longer painted. Still dangerous if the actor is saved while it is forced.
	const TWeakObjectPtr<UMeshComponent> WeakComponent(Component);
	if (LODIndex < 0)
	{
		if (int32 const* PreviousSetting = ForcedLODSettings.Find(WeakComponent))
		{
			SetComponentForcedLODSetting(Component, *PreviousSetting);
			ForcedLODSettings.Remove(WeakComponent);
		}
		return;
	}

	if (!ForcedLODSettings.Contains(WeakComponent))
	{
		ForcedLODSettings.Add(WeakComponent, GetComponentForcedLODSetting(Component));
	}
	SetComponentForcedLODSetting(Component, LODIndex + 1);
}

void UMeshPaintingSubsystem::RestoreForcedLODs()
{
	for (TPair<TWeakObjectPtr<UMeshComponent>, int32> const& ForcedLODSetting : ForcedLODSettings)
	{
		UMeshComponent* Component = ForcedLODSetting.Key.Get();
		if (Component != nullptr && GetComponentForcedLODSetting(Component) != ForcedLODSetting.Value)
		{
			SetComponentForcedLODSetting(Component, ForcedLODSetting.Value);
		}
	}
	ForcedLODSettings.Reset();
}

void UMeshPaintingSubsystem::ApplyVertexColorsToAllLODs(IMeshPaintComponentAdapter& GeometryInfo, UMeshComponent* InMeshComponent)
{
	UE::MeshPaintingCore::ApplyVertexColorsToAllLODs(GeometryInfo, InMeshComponent);
}

void UMeshPaintingSubsystem::ApplyVertexColorsToAllLODs(IMeshPaintComponentAdapter& GeometryInfo, UStaticMeshComponent* StaticMeshComponent)
{
	UE::MeshPaintingCore::ApplyVertexColorsToAllLODs(GeometryInfo, StaticMeshComponent);
}

bool UMeshPaintingSubsystem::TryGetNumberOfLODs(const UMeshComponent* MeshComponent, int32& OutNumLODs)
{
	if (const UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(MeshComponent))
	{
		const UStaticMesh* StaticMesh = StaticMeshComponent->GetStaticMesh();
		if (StaticMesh != nullptr)
		{
			OutNumLODs = StaticMesh->GetNumLODs();
			return true;
		}
	}
	else if (const USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(MeshComponent))
	{
		const USkeletalMesh* SkeletalMesh = SkeletalMeshComponent->GetSkeletalMeshAsset();
		if (SkeletalMesh != nullptr)
		{
			OutNumLODs = SkeletalMesh->GetLODNum();
			return true;
		}
	}

	return false;
}

int32 UMeshPaintingSubsystem::GetNumberOfLODs(const UMeshComponent* MeshComponent)
{
	int32 NumLODs = 1;
	TryGetNumberOfLODs(MeshComponent, NumLODs);
	return NumLODs;
}

int32 UMeshPaintingSubsystem::GetNumberOfUVs(const UMeshComponent* MeshComponent, int32 LODIndex) const
{
	int32 NumUVs = 0;

	if (const UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(MeshComponent))
	{
		const UStaticMesh* StaticMesh = StaticMeshComponent->GetStaticMesh();
		if (StaticMesh != nullptr && StaticMesh->GetRenderData()->LODResources.IsValidIndex(LODIndex))
		{
			NumUVs = StaticMesh->GetRenderData()->LODResources[LODIndex].GetNumTexCoords();
		}
	}
	else if (const USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(MeshComponent))
	{
		const USkeletalMesh* SkeletalMesh = SkeletalMeshComponent->GetSkeletalMeshAsset();
		if (SkeletalMesh != nullptr && SkeletalMesh->GetResourceForRendering() && SkeletalMesh->GetResourceForRendering()->LODRenderData.IsValidIndex(LODIndex))
		{
			NumUVs = SkeletalMesh->GetResourceForRendering()->LODRenderData[LODIndex].GetNumTexCoords();
		}
	}

	return NumUVs;
}

bool UMeshPaintingSubsystem::DoesMeshComponentContainPerLODColors(const UMeshComponent* MeshComponent)
{
	bool bPerLODColors = false;

	if (const UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(MeshComponent))
	{
		bPerLODColors = StaticMeshComponent->bCustomOverrideVertexColorPerLOD;

		bool bInstancedLODColors = false;
		if (bPerLODColors)
		{

			const int32 NumLODs = StaticMeshComponent->LODData.Num();

			for (int32 LODIndex = 1; LODIndex < NumLODs; ++LODIndex)
			{
				if (StaticMeshComponent->LODData[LODIndex].PaintedVertices.Num() > 0)
				{
					bInstancedLODColors = true;
					break;
				}
			}
		}

		bPerLODColors = bPerLODColors && bInstancedLODColors;
	}
	else if (const USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(MeshComponent))
	{
		if (const USkeletalMesh* SkeletalMesh = SkeletalMeshComponent->GetSkeletalMeshAsset())
		{
			// Only check LOD level 1 and above
			for (int32 LODIndex = 1, NumLODs = SkeletalMesh->GetLODNum(); LODIndex < NumLODs; ++LODIndex)
			{
				const FSkeletalMeshLODInfo* Info = SkeletalMesh->GetLODInfo(LODIndex);
				if (Info->bHasPerLODVertexColors)
				{
					bPerLODColors = true;
					break;
				}
			}
		}
	}

	return bPerLODColors;
}

void UMeshPaintingSubsystem::GetInstanceColorDataInfo(const UStaticMeshComponent* StaticMeshComponent, int32 LODIndex, int32& OutTotalInstanceVertexColorBytes)
{
	checkf(StaticMeshComponent, TEXT("Invalid StaticMeshComponent"));
	OutTotalInstanceVertexColorBytes = 0;
	
	const UStaticMesh* StaticMesh = StaticMeshComponent->GetStaticMesh();
	if (StaticMesh != nullptr && StaticMesh->GetNumLODs() > (int32)LODIndex && StaticMeshComponent->LODData.IsValidIndex(LODIndex))
	{
		// count the instance color data		
		const FStaticMeshComponentLODInfo& InstanceMeshLODInfo = StaticMeshComponent->LODData[LODIndex];
		if (InstanceMeshLODInfo.OverrideVertexColors)
		{
			OutTotalInstanceVertexColorBytes += InstanceMeshLODInfo.OverrideVertexColors->GetAllocatedSize();
		}
	}
}

FColor UMeshPaintingSubsystem::PickVertexColorFromTextureData(const uint8* MipData, const FVector2D& UVCoordinate, const UTexture2D* Texture, const FColor ColorMask)
{
	checkf(MipData, TEXT("Invalid texture MIP data"));
	FColor VertexColor = FColor::Black;

	if ((UVCoordinate.X >= 0.0f) && (UVCoordinate.X < 1.0f) && (UVCoordinate.Y >= 0.0f) && (UVCoordinate.Y < 1.0f))
	{
		const int32 X = Texture->GetSizeX()*UVCoordinate.X;
		const int32 Y = Texture->GetSizeY()*UVCoordinate.Y;

		const int32 Index = ((Y * Texture->GetSizeX()) + X) * 4;
		VertexColor.B = MipData[Index + 0];
		VertexColor.G = MipData[Index + 1];
		VertexColor.R = MipData[Index + 2];
		VertexColor.A = MipData[Index + 3];

		VertexColor.DWColor() &= ColorMask.DWColor();
	}

	// Vertex color is linear
 	if (Texture->SRGB)
 	{
 		VertexColor = FLinearColor(VertexColor).ToFColor(false);
 	}

	return VertexColor;
}


PRAGMA_DISABLE_DEPRECATION_WARNINGS
void UMeshPaintingSubsystem::ApplyVertexColorsToAllLODs(IMeshPaintComponentAdapter& GeometryInfo, USkeletalMeshComponent* SkeletalMeshComponent)
{
	UE::MeshPaintingCore::ApplyVertexColorsToAllLODs(GeometryInfo, SkeletalMeshComponent);
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

TSharedPtr<IMeshPaintComponentAdapter> UMeshPaintingSubsystem::GetAdapterForComponent(const UMeshComponent* InComponent) const
{
	return InComponent ? ComponentToAdapterMap.FindRef(InComponent->GetPathName()) : TSharedPtr<IMeshPaintComponentAdapter>{};
}

void UMeshPaintingSubsystem::AddToComponentToAdapterMap(const UMeshComponent* InComponent, const TSharedPtr<IMeshPaintComponentAdapter> InAdapter) 
{
	if (!InAdapter || !InComponent)
	{
		return;
	}

	ComponentToAdapterMap.Add(InComponent->GetPathName(), InAdapter);
}

TArray<UMeshComponent*> UMeshPaintingSubsystem::GetSelectedMeshComponents() const
{
	TArray<UMeshComponent*> Result;
	Result.Reserve(SelectedMeshComponents.Num());

	for (TWeakObjectPtr<UMeshComponent> SelectedMeshComponent : SelectedMeshComponents)
	{
		if (SelectedMeshComponent.IsValid())
		{
			Result.Add(SelectedMeshComponent.Get());
		}
	}

	return Result;
}

void UMeshPaintingSubsystem::ClearSelectedMeshComponents()
{
	SelectedMeshComponents.Empty();
}


void UMeshPaintingSubsystem::AddSelectedMeshComponents(const TArray<UMeshComponent*>& InComponents)
{
	SelectedMeshComponents.Reserve(SelectedMeshComponents.Num() + InComponents.Num());
	Algo::Copy(InComponents, SelectedMeshComponents);
}


TArray<UMeshComponent*> UMeshPaintingSubsystem::GetPaintableMeshComponents() const
{
	TArray<UMeshComponent*> Result;
	Result.Reserve(PaintableComponents.Num());

	for (TWeakObjectPtr<UMeshComponent> PaintableComponent : PaintableComponents)
	{
		if (PaintableComponent.IsValid())
		{
			Result.Add(PaintableComponent.Get());
		}
	}

	return Result;
}

void UMeshPaintingSubsystem::AddPaintableMeshComponent(UMeshComponent* InComponent)
{
	PaintableComponents.Add(InComponent);
}

void UMeshPaintingSubsystem::ClearPaintableMeshComponents()
{
	// CacheSelectionData forces the LOD of the components it finds paintable again.
	RestoreForcedLODs();
	PaintableComponents.Empty();
}

void UMeshPaintingSubsystem::ResetState()
{
	RestoreForcedLODs();
	PaintableComponents.Empty();
	SelectedMeshComponents.Empty();
}

void UMeshPaintingSubsystem::Refresh()
{
	RestoreForcedLODs();
	// Ensure that we call OnRemoved while adapter/components are still valid
	PaintableComponents.Empty();
	CleanUp();

	bNeedsRecache = true;
}

void UMeshPaintingSubsystem::CleanUp()
{
	LastPaintedComponent = nullptr;

	for (auto& MeshAdapterPair : ComponentToAdapterMap)
	{
		MeshAdapterPair.Value->OnRemoved();
	}
	ComponentToAdapterMap.Empty();
	FMeshPaintComponentAdapterFactory::CleanupGlobals();
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
bool UMeshPaintingSubsystem::FindHitResult(const FRay Ray, FHitResult& BestTraceResult)
{
	const FVector& Origin = Ray.Origin;
	const FVector& Direction = Ray.Direction;
	BestTraceResult.Distance = FLT_MAX;
	// Fire out a ray to see if there is a *selected* component under the mouse cursor that can be painted.
	{
		const FVector TraceStart(Origin);
		const FVector TraceEnd(Origin + Direction * HALF_WORLD_MAX);

		for (UMeshComponent* MeshComponent : GetPaintableMeshComponents())
		{
			TSharedPtr<IMeshPaintComponentAdapter> MeshAdapter = GetAdapterForComponent(MeshComponent);
			if (!MeshAdapter.IsValid())
			{
				continue;
			}

			// Ray trace
			FHitResult TraceHitResult(1.0f);

			if (MeshAdapter->LineTraceComponent(TraceHitResult, TraceStart, TraceEnd, FCollisionQueryParams(SCENE_QUERY_STAT(Paint), true)))
			{
				// Find the closest impact
				if ((BestTraceResult.GetComponent() == nullptr) || (TraceHitResult.Distance < BestTraceResult.Distance))
				{
					BestTraceResult = TraceHitResult;
				}
			}
		}
	}
	return BestTraceResult.Distance != FLT_MAX;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

namespace UE::MeshPaintingToolset::Private
{
	/** The paintable textures of every material of the component. */
	static void RetrieveTexturesForComponent(UMeshComponent const& InComponent, IMeshPaintComponentAdapter& InAdapter, int32& OutDefaultIndex, TArray<FPaintableTexture>& OutTextures)
	{
		OutDefaultIndex = INDEX_NONE;
		TArray<UMaterialInterface*> UsedMaterials;
		InComponent.GetUsedMaterials(UsedMaterials);
		for (int32 MaterialIndex = 0; MaterialIndex < UsedMaterials.Num(); ++MaterialIndex)
		{
			int32 DefaultIndexForMaterial = INDEX_NONE;
			InAdapter.QueryPaintableTextures(MaterialIndex, DefaultIndexForMaterial, OutTextures);
			// Only one default texture across the materials.
			if (OutDefaultIndex == INDEX_NONE && DefaultIndexForMaterial != INDEX_NONE)
			{
				OutDefaultIndex = DefaultIndexForMaterial;
			}
		}
	}
}

void UMeshPaintingSubsystem::UpdatePaintSupportState()
{
	bSelectionSupportsVertexPaint = false;
	bSelectionSupportsTextureColorPaint = false;
	bSelectionSupportsTextureAssetPaint = false;

	TArray<FPaintableTexture> CommonPaintableTextures;
	bool bCommonPaintableTexturesInitialized = false;

	for (TWeakObjectPtr<UMeshComponent> MeshComponentWeak : SelectedMeshComponents)
	{
		if (UMeshComponent* MeshComponent = MeshComponentWeak.Get())
		{
			TSharedPtr<IMeshPaintComponentAdapter> MeshAdapter = GetAdapterForComponent(MeshComponent);
			if (!MeshAdapter.IsValid() || !MeshAdapter->IsValid())
			{
				MeshAdapter = FMeshPaintComponentAdapterFactory::CreateAdapterForMesh(MeshComponent, 0);
				if (MeshAdapter)
				{
					AddToComponentToAdapterMap(MeshComponent, MeshAdapter);
				}
			}

			if (MeshAdapter)
			{
				bSelectionSupportsVertexPaint |= MeshAdapter->SupportsVertexPaint();

				const bool bSupportsTextureColorPaint = MeshAdapter->SupportsTextureColorPaint();
				const bool bSupportsTextureAssetPaint = MeshAdapter->SupportsTexturePaint();

				if (bSupportsTextureColorPaint || bSupportsTextureAssetPaint)
				{
					// Collect PaintableTextures. This if for both TextureColor painting (MeshPaintTextures on components) and TextureAsset painting (Textures ref'd in materials).
					int32 DummyDefaultIndex = INDEX_NONE;
					TArray<FPaintableTexture> PaintableTextures;
					UE::MeshPaintingToolset::Private::RetrieveTexturesForComponent(*MeshComponent, *MeshAdapter, DummyDefaultIndex, PaintableTextures);

					for (FPaintableTexture const& PaintableTexture : PaintableTextures)
					{
						// The bIsMeshTexture tells us which mode the paintable texture works with.
						bSelectionSupportsTextureColorPaint |= bSupportsTextureColorPaint && PaintableTexture.bIsMeshTexture;
						bSelectionSupportsTextureAssetPaint |= bSupportsTextureAssetPaint && !PaintableTexture.bIsMeshTexture;
					}

					if (bSupportsTextureAssetPaint)
					{
						// Fill CommonPaintableTextures array with textures that are in present in ALL components.
						if (!bCommonPaintableTexturesInitialized)
						{
							CommonPaintableTextures = MoveTemp(PaintableTextures);
							bCommonPaintableTexturesInitialized = true;
						}
						else
						{
							TArray<FPaintableTexture> NewCommonPaintableTextures;
							for (FPaintableTexture const& PaintableTexture : PaintableTextures)
							{
								if (CommonPaintableTextures.Contains(PaintableTexture))
								{
									NewCommonPaintableTextures.Add(PaintableTexture);
								}
							}
							CommonPaintableTextures = MoveTemp(NewCommonPaintableTextures);
						}
					}
				}
			}
		}
	}

	// Texture Asset painting requires some texture that is common to all selected components.
	CommonPaintableTextures.RemoveAll([](FPaintableTexture const& PaintableTexture) { return PaintableTexture.bIsMeshTexture; });
	bSelectionSupportsTextureAssetPaint &= CommonPaintableTextures.Num() > 0;
}

TArray<FPerComponentVertexColorData> UMeshPaintingSubsystem::GetCopiedColorsByComponent() const
{
	return CopiedColorsByComponent;
}

void UMeshPaintingSubsystem::SetCopiedColorsByComponent(TArray<FPerComponentVertexColorData>& InCopiedColors)
{
	CopiedColorsByComponent = InCopiedColors;
}

FImage const& UMeshPaintingSubsystem::GetCopiedTexture() const
{
	return CopiedTextureData;
}

void UMeshPaintingSubsystem::SetCopiedTexture(UTexture* InTexture)
{
	if (InTexture != nullptr)
	{
		InTexture->GetPartial<FTextureBuildData>().Source.GetMipImage(CopiedTextureData, 0);
	}
}

void UMeshPaintingSubsystem::CacheSelectionData(const int32 PaintLODIndex, const int32 UVChannel)
{
	bSelectionContainsPerLODColors = false;
	for (UMeshComponent* MeshComponent : GetSelectedMeshComponents())
	{
		// Don't create an adapter for transient components, as it doesn't make sense to edit them if they will not be saved.
		// (An example is the procedurally generated foliage meshes)
		if (!MeshComponent->HasAnyFlags(RF_Transient))
		{
			TSharedPtr<IMeshPaintComponentAdapter> MeshAdapter = FMeshPaintComponentAdapterFactory::CreateAdapterForMesh(MeshComponent, PaintLODIndex);
			if (MeshComponent->IsVisible() && MeshAdapter.IsValid() && MeshAdapter->IsValid())
			{
				TUniquePtr< FComponentReregisterContext > ComponentReregisterContext;
				AddPaintableMeshComponent(MeshComponent);
				AddToComponentToAdapterMap(MeshComponent, MeshAdapter);
				MeshAdapter->OnAdded();
				GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>()->ForceRenderMeshLOD(MeshComponent, PaintLODIndex);
				ComponentReregisterContext.Reset(new FComponentReregisterContext(MeshComponent));
				bSelectionContainsPerLODColors |= GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>()->DoesMeshComponentContainPerLODColors(MeshComponent);
			}
		}
	}
	bNeedsRecache = false;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FIntPoint UMeshPaintingSubsystem::GetMinMaxUVChannelsToPaint() const
{
	// For multiple selection take the value from the component with fewest UV channels.
	int32 MinNumUVs = INDEX_NONE;
	int32 MaxNumUVs = INDEX_NONE;
	for (TWeakObjectPtr<UMeshComponent> PaintableComponent : PaintableComponents)
	{
		if (UMeshComponent* MeshComponent = PaintableComponent.Get())
		{
			const int32 NumUVs = GetNumberOfUVs(MeshComponent, 0);
			MinNumUVs = MinNumUVs == INDEX_NONE ? NumUVs : FMath::Min(MinNumUVs, NumUVs);
			MaxNumUVs = MaxNumUVs == INDEX_NONE ? NumUVs : FMath::Max(MaxNumUVs, NumUVs);
		}
	}

	MinNumUVs = MinNumUVs == INDEX_NONE ? 0 : MinNumUVs;
	MaxNumUVs = MaxNumUVs == INDEX_NONE ? 0 : MaxNumUVs;
	return FIntPoint(MinNumUVs, MaxNumUVs);
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

TCHAR const* FMeshPaintToolSettingHelpers::GetCacheIdentifier()
{
	return TEXT("MeshPaint");
}

void FMeshPaintToolSettingHelpers::SavePropertiesForClassHierarchy(UInteractiveTool* InTool, UInteractiveToolPropertySet* InProperties)
{
	// Properties are saved in a cache on the class CDO. 
	// So we need to iterate the class structure and save for each class in the hierarchy.
	// That way classes that share a base class will both use the same cache for their shared properties.
	// Specifically we keep the same base class brush settings when switching between the different painting tools.
	const FString CacheIdentifier(GetCacheIdentifier());
	InProperties->SaveProperties(InTool, CacheIdentifier);

	UEngine::FCopyPropertiesForUnrelatedObjectsParams Params;
	Params.bOnlyHandleDirectSubObjects = true;

	UClass* Class = InProperties->GetClass();
	if (Class != UInteractiveToolPropertySet::StaticClass())
	{
		Class = Class->GetSuperClass();
		while (Class != UInteractiveToolPropertySet::StaticClass())
		{
			UInteractiveToolPropertySet* Properties = NewObject<UInteractiveToolPropertySet>(GetTransientPackage(), Class);
			UEngine::CopyPropertiesForUnrelatedObjects(InProperties, Properties, Params);
			Properties->SaveProperties(InTool, CacheIdentifier);
			Class = Class->GetSuperClass();
		}
	}
}

void FMeshPaintToolSettingHelpers::RestorePropertiesForClassHierarchy(UInteractiveTool* InTool, UInteractiveToolPropertySet* InProperties)
{
	// Restore from leaf class down the hierarchy, with each base class overriding what was written before.
	const FString CacheIdentifier(GetCacheIdentifier());
	InProperties->RestoreProperties(InTool, CacheIdentifier);

	UEngine::FCopyPropertiesForUnrelatedObjectsParams Params;
	Params.bOnlyHandleDirectSubObjects = true;

	UClass* Class = InProperties->GetClass();
	if (Class != UInteractiveToolPropertySet::StaticClass())
	{
		Class = Class->GetSuperClass();
		while (Class != UInteractiveToolPropertySet::StaticClass())
		{
			UInteractiveToolPropertySet* Properties = NewObject<UInteractiveToolPropertySet>(GetTransientPackage(), Class);
			Properties->RestoreProperties(InTool, CacheIdentifier);
			UEngine::CopyPropertiesForUnrelatedObjects(Properties, InProperties, Params);
			Class = Class->GetSuperClass();
		}
	}
}
