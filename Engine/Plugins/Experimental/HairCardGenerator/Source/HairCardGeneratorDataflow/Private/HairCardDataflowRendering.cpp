// Copyright Epic Games, Inc. All Rights Reserved.

#include "HairCardDataflowRendering.h"
#include "GenerateCardsGeometryNode.h"
#include "GenerateCardsClumpsNode.h"
#include "GenerateCardsTexturesNode.h"
#include "GroomCollectionFacades.h"
#include "GeometryCollection/Facades/CollectionRenderingFacade.h"

namespace UE::CardGen::Private
{
	int32 GGroomDataflowCardsLod = 0;
	static FAutoConsoleVariableRef CVarGroomDataflowCardsLod(
		 TEXT("p.Groom.Dataflow.CardsLod"),
		 GGroomDataflowCardsLod,
		 TEXT("Cards Lod we want to display")
	 );

	float GGroomDataflowCardsAlpha = 0.1;
	static FAutoConsoleVariableRef CVarGroomDataflowCardsAlpha(
		 TEXT("p.Groom.Dataflow.CardsAlpha"),
		 GGroomDataflowCardsAlpha,
		 TEXT("Cards Alpha for the rendering")
	 );
	
	Dataflow::FRenderKey FCardsGeometryRenderingCallbacks::RenderKey = { "GeometryRender", FName("FCardsCollection") };
	
	void FCardsGeometryRenderingCallbacks::Render(GeometryCollection::Facades::FRenderingFacade& RenderCollection, const Dataflow::FGraphRenderingState& State)
	{
		if (State.GetRenderOutputs().Num())
		{
			const FManagedArrayCollection Default;
			checkf(State.GetRenderOutputs().Num() == 1, TEXT("Expected FGraphRenderingState object to have one render output"));
			const FName PrimaryOutput = State.GetRenderOutputs()[0];
			FManagedArrayCollection Collection = State.GetValue<FManagedArrayCollection>(PrimaryOutput, Default);
			
			const TSharedRef<const FManagedArrayCollection> GroomCollection = MakeShared<FManagedArrayCollection>(MoveTemp(Collection));

			FString CardsVerticesLODGroup = FGenerateCardsGeometryNode::CardsVerticesGroup.ToString();
			CardsVerticesLODGroup.AppendInt(GGroomDataflowCardsLod);
							
			FString CardsFacesLODGroup = FGenerateCardsGeometryNode::CardsFacesGroup.ToString();
			CardsFacesLODGroup.AppendInt(GGroomDataflowCardsLod);

			if (GroomCollection->HasAttribute(FGenerateCardsGeometryNode::VertexClumpPositionsAttribute, FName(CardsVerticesLODGroup)) &&
				GroomCollection->HasAttribute(FGenerateCardsGeometryNode::FaceVertexIndicesAttribute, FName(CardsFacesLODGroup)))
			{
				TArray<FVector3f> VertexPositions;
				TArray<FVector3f> VertexNormals;
				TArray<FIntVector> FaceIndices;
			
				if (State.GetViewMode().GetName() == Dataflow::FDataflowConstruction3DViewMode::Name)
				{
					const TManagedArray<FVector3f>& VertexPositionsArray = GroomCollection->GetAttribute<FVector3f>(
						FGenerateCardsGeometryNode::VertexClumpPositionsAttribute, FName(CardsVerticesLODGroup));
						
					const TManagedArray<FIntVector3>& FaceIndicesArray = GroomCollection->GetAttribute<FIntVector3>(
						FGenerateCardsGeometryNode::FaceVertexIndicesAttribute, FName(CardsFacesLODGroup));

					VertexPositions = VertexPositionsArray.GetConstArray();
					FaceIndices = FaceIndicesArray.GetConstArray();

					TArray<int32> NumFaces;
					
					VertexNormals.Init(FVector3f::Zero(), VertexPositions.Num());
					NumFaces.Init(0, VertexPositions.Num());
					
					for(int32 FaceIndex = 0; FaceIndex < FaceIndices.Num(); ++FaceIndex)
					{
						const FVector3f FaceNormal =  (VertexPositions[FaceIndices[FaceIndex][2]] - VertexPositions[FaceIndices[FaceIndex][0]]).Cross(
							VertexPositions[FaceIndices[FaceIndex][1]] - VertexPositions[FaceIndices[FaceIndex][0]]).GetSafeNormal();
						
						VertexNormals[FaceIndices[FaceIndex][0]] += FaceNormal;
						VertexNormals[FaceIndices[FaceIndex][1]] += FaceNormal;
						VertexNormals[FaceIndices[FaceIndex][2]] += FaceNormal;

						NumFaces[FaceIndices[FaceIndex][0]]++;
						NumFaces[FaceIndices[FaceIndex][1]]++;
						NumFaces[FaceIndices[FaceIndex][2]]++;
					}

					for(int32 VertexIndex = 0; VertexIndex < VertexPositions.Num(); ++VertexIndex)
					{
						if(NumFaces[VertexIndex] > 0)
						{
							VertexNormals[VertexIndex] /= NumFaces[VertexIndex];
						}
					}
				}
				else
				{
					checkf(false, TEXT("Invalid View Mode for FClothCollection rendering"));
				}
			
				TArray<FLinearColor> Colors;
				Colors.Init(FLinearColor::Gray, VertexPositions.Num());	// TODO: Choose a vertex color

				ComputeVertexColors(GroomCollection, Colors);
			
				const int32 GeometryIndex = RenderCollection.StartGeometryGroup(State.GetGuid().ToString());
				RenderCollection.AddSurface(MoveTemp(VertexPositions), MoveTemp(FaceIndices), MoveTemp(VertexNormals), MoveTemp(Colors));
				RenderCollection.EndGeometryGroup(GeometryIndex);
			}
		}
	}

	Dataflow::FRenderKey FCardsTextureRenderingCallbacks::RenderKey = { "TextureRender", FName("FCardsCollection") };

	void FCardsTextureRenderingCallbacks::Render(GeometryCollection::Facades::FRenderingFacade& RenderCollection, const Dataflow::FGraphRenderingState& State)
	{
		if (State.GetViewMode().GetName() == Dataflow::FDataflowConstruction3DViewMode::Name)
		{
			FCardsGeometryRenderingCallbacks::Render(RenderCollection, State);
		}
		else if (State.GetViewMode().GetName() == Dataflow::FDataflowConstructionUVViewMode::Name)
		{
			if (State.GetRenderOutputs().Num())
			{
				const FManagedArrayCollection Default;
				checkf(State.GetRenderOutputs().Num() == 1, TEXT("Expected FGraphRenderingState object to have one render output"));
				const FName PrimaryOutput = State.GetRenderOutputs()[0];
				FManagedArrayCollection Collection = State.GetValue<FManagedArrayCollection>(PrimaryOutput, Default);
			
				const TSharedRef<const FManagedArrayCollection> GroomCollection = MakeShared<FManagedArrayCollection>(MoveTemp(Collection));

				FString CardsVerticesLODGroup = FGenerateCardsGeometryNode::CardsVerticesGroup.ToString();
				CardsVerticesLODGroup.AppendInt(GGroomDataflowCardsLod);
							
				FString CardsFacesLODGroup = FGenerateCardsGeometryNode::CardsFacesGroup.ToString();
				CardsFacesLODGroup.AppendInt(GGroomDataflowCardsLod);

				if (GroomCollection->HasAttribute(FGenerateCardsTexturesNode::VertexTextureUVsAttribute, FName(CardsVerticesLODGroup)) &&
					GroomCollection->HasAttribute(FGenerateCardsGeometryNode::FaceVertexIndicesAttribute, FName(CardsFacesLODGroup)))
				{
					const TManagedArray<FVector2f>& VertexUVsArray = GroomCollection->GetAttribute<FVector2f>(
							FGenerateCardsTexturesNode::VertexTextureUVsAttribute, FName(CardsVerticesLODGroup));
						
					const TManagedArray<FIntVector3>& FaceIndicesArray = GroomCollection->GetAttribute<FIntVector3>(
						FGenerateCardsGeometryNode::FaceVertexIndicesAttribute, FName(CardsFacesLODGroup));
					
					TArray<FIntVector> FaceIndices = FaceIndicesArray.GetConstArray();
					
					TArray<FVector3f> VertexUVs;
					VertexUVs.Init(FVector3f(0.0, 0.0, 1.0), VertexUVsArray.Num());

					for (int32 VertexIndex = 0; VertexIndex < VertexUVsArray.Num(); ++VertexIndex)
					{
						VertexUVs[VertexIndex] = FVector3f(VertexUVsArray[VertexIndex][0], VertexUVsArray[VertexIndex][1], 0.0f);
					}

					TArray<FVector3f> VertexNormals;
					VertexNormals.Init(FVector3f(0.0, 0.0, 1.0), VertexUVs.Num());

					TArray<FLinearColor> VertexColors;
					VertexColors.Init(FLinearColor(0,0,0,0), VertexUVs.Num());

					const int32 GeometryIndex = RenderCollection.StartGeometryGroup(State.GetGuid().ToString());
					RenderCollection.AddSurface(MoveTemp(VertexUVs), MoveTemp(FaceIndices), MoveTemp(VertexNormals), MoveTemp(VertexColors));
					RenderCollection.EndGeometryGroup(GeometryIndex);
				}	
			}
		}
	}
	
	void FCardsTextureRenderingCallbacks::ComputeVertexColors(const TSharedRef<const FManagedArrayCollection> GroomCollection, TArray<FLinearColor>& VertexColors) const
	{
		FString CardsObjectsLODGroup = FGenerateCardsTexturesNode::CardsObjectsGroup.ToString();
		CardsObjectsLODGroup.AppendInt(GGroomDataflowCardsLod);

		FString CardsVerticesLODGroup = FGenerateCardsGeometryNode::CardsVerticesGroup.ToString();
		CardsVerticesLODGroup.AppendInt(GGroomDataflowCardsLod);

		if (GroomCollection->HasAttribute(FGenerateCardsTexturesNode::ObjectTextureIndicesAttribute, FName(CardsObjectsLODGroup)) &&
			GroomCollection->HasAttribute(FGenerateCardsGeometryNode::VertexCardIndicesAttribute,FName(CardsVerticesLODGroup)))
		{
			const TManagedArray<int32>& VertexCardsArray = GroomCollection->GetAttribute<int32>(
					FGenerateCardsGeometryNode::VertexCardIndicesAttribute, FName(CardsVerticesLODGroup));
						
			const TManagedArray<int32>& CardsTextureArray = GroomCollection->GetAttribute<int32>(
					FGenerateCardsTexturesNode::ObjectTextureIndicesAttribute, FName(CardsObjectsLODGroup));

			int32 NumTextures = 0;
			for(int32 CardTexture = 0; CardTexture < CardsTextureArray.Num(); ++CardTexture)
			{
				NumTextures = FMath::Max(NumTextures, CardsTextureArray[CardTexture]);
			}
			NumTextures += 1;

			TArray<FLinearColor> TextureColors;
			TextureColors.Init(FLinearColor::Black, NumTextures);

			for(int32 TextureIndex = 0; TextureIndex < NumTextures; ++TextureIndex)
			{
				TextureColors[TextureIndex] = FLinearColor::IntToDistinctColor(TextureIndex, 0.75f, 1.0f, 90.0f);
			}

			const int32 NumVertices = VertexCardsArray.Num();
			VertexColors.Init(FLinearColor::Black, NumVertices);
			
			for(int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
			{
				const int32 TextureIndex = (VertexCardsArray[VertexIndex] < CardsTextureArray.Num()) ?
					CardsTextureArray[VertexCardsArray[VertexIndex]] : INDEX_NONE;
				VertexColors[VertexIndex] = (TextureIndex != INDEX_NONE) ? TextureColors[TextureIndex] : FLinearColor::Black;
				VertexColors[VertexIndex] *= (TextureIndex == VertexCardsArray[VertexIndex]) ? 1.0 : GGroomDataflowCardsAlpha;
			}
		}
	}

	Dataflow::FRenderKey FCardsClumpsRenderingCallbacks::RenderKey = { "ClumpsRender", FName("FCardsCollection") };
	
	int32 FCardsClumpsRenderingCallbacks::GetGroupAttribute(const UE::Groom::FGroomStrandsFacade& StrandsFacade, FString& GroupAttribute, FString& GroupName) const
	{
		GroupAttribute = FGenerateCardsClumpsNode::CurveClumpIndicesAttribute.ToString();
		GroupAttribute.AppendInt(GGroomDataflowCardsLod);

		FString NumClumpsLOD = FGenerateCardsClumpsNode::ObjectNumClumpsAttribute.ToString();
		NumClumpsLOD.AppendInt(GGroomDataflowCardsLod);

		GroupName = FString("Clump");

		const FManagedArrayCollection& GroomCollection = StrandsFacade.GetManagedArrayCollection();
		if(GroomCollection.HasAttribute(FName(NumClumpsLOD), UE::Groom::FGroomStrandsFacade::ObjectsGroup))
		{
			const TManagedArray<int32>& NumClumps = GroomCollection.GetAttribute<int32>(FName(NumClumpsLOD), UE::Groom::FGroomStrandsFacade::ObjectsGroup);
			return (NumClumps.Num() > 0) ? NumClumps[0] : 0;
		}
		return 0;
	}
	
	void FCardsClumpsRenderingCallbacks::ComputeVertexColors(const UE::Groom::FGroomStrandsFacade& StrandsFacade, TArray<FLinearColor>& VertexColors) const
	{
		const FManagedArrayCollection& GroomCollection = StrandsFacade.GetManagedArrayCollection();

		FString ClumpIndicesLOD = FGenerateCardsClumpsNode::CurveClumpIndicesAttribute.ToString();
		ClumpIndicesLOD.AppendInt(GGroomDataflowCardsLod);

		FString NumClumpsLOD = FGenerateCardsClumpsNode::ObjectNumClumpsAttribute.ToString();
		NumClumpsLOD.AppendInt(GGroomDataflowCardsLod);
		
		if(GroomCollection.HasAttribute(FName(ClumpIndicesLOD), UE::Groom::FGroomStrandsFacade::CurvesGroup) &&
		   GroomCollection.HasAttribute(FName(NumClumpsLOD), UE::Groom::FGroomStrandsFacade::ObjectsGroup))
		{
			const TManagedArray<int32>& ClumpIndices = GroomCollection.GetAttribute<int32>(FName(ClumpIndicesLOD), UE::Groom::FGroomStrandsFacade::CurvesGroup);
			const TManagedArray<int32>& NumClumps = GroomCollection.GetAttribute<int32>(FName(NumClumpsLOD), UE::Groom::FGroomStrandsFacade::ObjectsGroup);

			TArray<FLinearColor> ClumpsColors;
			ClumpsColors.Init(FLinearColor::Black, NumClumps[0]);

			for(int32 ClumpIndex = 0; ClumpIndex < NumClumps[0]; ++ClumpIndex)
			{
				ClumpsColors[ClumpIndex] = FLinearColor::IntToDistinctColor(ClumpIndex, 0.75f, 1.0f, 90.0f);
			}

			TArray<FLinearColor> StrandsColors;
			StrandsColors.Init(FLinearColor::Black, StrandsFacade.GetNumCurves());
			for(int32 CurveIndex = 0, CurveEnd = StrandsFacade.GetNumCurves(); CurveIndex < CurveEnd; ++CurveIndex)
			{
				if(ClumpIndices[CurveIndex] < ClumpsColors.Num())
				{
					StrandsColors[CurveIndex] = ClumpsColors[ClumpIndices[CurveIndex]];
				}
			}
			
			for(int32 PointIndex = 0, PointEnd = StrandsFacade.GetNumPoints(); PointIndex < PointEnd; ++PointIndex)
			{
				const int32 CurveIndex = StrandsFacade.GetPointCurveIndices()[PointIndex];

				VertexColors[2*PointIndex] = StrandsColors[CurveIndex];
				VertexColors[2*PointIndex+1] = StrandsColors[CurveIndex];
			}
		}
	}
}
