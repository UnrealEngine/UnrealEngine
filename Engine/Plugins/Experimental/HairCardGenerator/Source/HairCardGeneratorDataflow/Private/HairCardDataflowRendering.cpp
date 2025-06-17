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
			const FManagedArrayCollection& Collection = State.GetValue<FManagedArrayCollection>(PrimaryOutput, Default);

			FString CardsVerticesLODGroup = FGenerateCardsGeometryNode::CardsVerticesGroup.ToString();
			CardsVerticesLODGroup.AppendInt(GGroomDataflowCardsLod);
							
			FString CardsFacesLODGroup = FGenerateCardsGeometryNode::CardsFacesGroup.ToString();
			CardsFacesLODGroup.AppendInt(GGroomDataflowCardsLod);

			if (Collection.HasAttribute(FGenerateCardsGeometryNode::VertexClumpPositionsAttribute, FName(CardsVerticesLODGroup)) &&
				Collection.HasAttribute(FGenerateCardsGeometryNode::FaceVertexIndicesAttribute, FName(CardsFacesLODGroup)) && 
				Collection.HasAttribute(FGenerateCardsGeometryNode::VertexCardIndicesAttribute, FName(CardsVerticesLODGroup)))
			{
				if (State.GetViewMode().GetName() == Dataflow::FDataflowConstruction3DViewMode::Name)
				{
					const TManagedArray<FVector3f>& VertexGlobalPositions = Collection.GetAttribute<FVector3f>(
						FGenerateCardsGeometryNode::VertexClumpPositionsAttribute, FName(CardsVerticesLODGroup));
						
					const TManagedArray<FIntVector3>& FaceGlobalVertices = Collection.GetAttribute<FIntVector3>(
						FGenerateCardsGeometryNode::FaceVertexIndicesAttribute, FName(CardsFacesLODGroup));

					const TManagedArray<int32>& VertexCardIndices = Collection.GetAttribute<int32>(
						FGenerateCardsGeometryNode::VertexCardIndicesAttribute, FName(CardsVerticesLODGroup));

					int32 NumCards = 0;
					for(const int32& CardIndex : VertexCardIndices.GetConstArray())
					{
						NumCards = FMath::Max(NumCards, CardIndex);
					}
					++NumCards;

					TArray<TArray<int32>> CardVertexIndices;
					TArray<TArray<int32>> CardFaceIndices;
					TArray<int32> VertexLocalIndices;

					CardVertexIndices.SetNum(NumCards);
					CardFaceIndices.SetNum(NumCards);
					VertexLocalIndices.SetNum(VertexCardIndices.Num());
					
					for (int32 VertexIndex = 0, NumVertices = VertexCardIndices.Num(); VertexIndex < NumVertices; ++VertexIndex)
					{
						VertexLocalIndices[VertexIndex] = CardVertexIndices[VertexCardIndices[VertexIndex]].Num();
						CardVertexIndices[VertexCardIndices[VertexIndex]].Add(VertexIndex);
					}

					for (int32 FaceIndex = 0, NumFaces = FaceGlobalVertices.Num(); FaceIndex < NumFaces; ++FaceIndex)
					{
						CardFaceIndices[VertexCardIndices[FaceGlobalVertices[FaceIndex][0]]].Add(FaceIndex);
					}

					for(int32 CardIndex = 0; CardIndex < NumCards; ++CardIndex)
					{	
						TArray<FVector3f> VertexLocalPositions;
						TArray<FVector3f> VertexLocalNormals;
						TArray<FIntVector> FaceLocalVertices;
						TArray<int32> VertexNumFaces;

						VertexLocalPositions.Init(FVector3f::Zero(), CardVertexIndices[CardIndex].Num());
						VertexLocalNormals.Init(FVector3f::Zero(), CardVertexIndices[CardIndex].Num());
						VertexNumFaces.Init(0, CardVertexIndices[CardIndex].Num());
						FaceLocalVertices.Init(FIntVector::ZeroValue, CardFaceIndices.Num());

						for (int32 FaceIndex = 0, NumFaces = CardFaceIndices[CardIndex].Num(); FaceIndex < NumFaces; ++FaceIndex)
						{
							const FIntVector3 GlobalVertices = FaceGlobalVertices[CardFaceIndices[CardIndex][FaceIndex]];
							FaceLocalVertices[FaceIndex] = FIntVector(VertexLocalIndices[GlobalVertices[0]], VertexLocalIndices[GlobalVertices[1]], VertexLocalIndices[GlobalVertices[2]]);

							const FVector3f FaceNormal = (VertexGlobalPositions[GlobalVertices[2]] - VertexGlobalPositions[GlobalVertices[0]]).Cross(
								VertexGlobalPositions[GlobalVertices[1]] - VertexGlobalPositions[GlobalVertices[0]]).GetSafeNormal();

							VertexLocalNormals[FaceLocalVertices[FaceIndex][0]] += FaceNormal;
							VertexLocalNormals[FaceLocalVertices[FaceIndex][1]] += FaceNormal;
							VertexLocalNormals[FaceLocalVertices[FaceIndex][2]] += FaceNormal;

							VertexNumFaces[FaceLocalVertices[FaceIndex][0]]++;
							VertexNumFaces[FaceLocalVertices[FaceIndex][1]]++;
							VertexNumFaces[FaceLocalVertices[FaceIndex][2]]++;
						}

						for (int32 VertexIndex = 0, NumVertices = CardVertexIndices[CardIndex].Num(); VertexIndex < NumVertices; ++VertexIndex)
						{
							if (VertexNumFaces[VertexIndex] > 0)
							{
								VertexLocalNormals[VertexIndex] /= VertexNumFaces[VertexIndex];
							}
							VertexLocalPositions[VertexIndex] = VertexGlobalPositions[CardVertexIndices[CardIndex][VertexIndex]];
						}

						const FLinearColor GroupColor = FLinearColor::IntToDistinctColor(CardIndex, 0.75f, 1.0f, 90.0f);

						TArray<FLinearColor> VertexLocalColors;
						VertexLocalColors.Init(GroupColor, VertexLocalPositions.Num());

						ComputeVertexColors(Collection, CardIndex, VertexLocalColors);

						const FString GeometryName = TEXT("Groom_Card_") + FString::FromInt(CardIndex);
						const int32 GeometryIndex = RenderCollection.StartGeometryGroup(GeometryName);
						RenderCollection.AddSurface(MoveTemp(VertexLocalPositions), MoveTemp(FaceLocalVertices), MoveTemp(VertexLocalNormals), MoveTemp(VertexLocalColors));
						RenderCollection.EndGeometryGroup(GeometryIndex);
					}
				}
				else
				{
					checkf(false, TEXT("Invalid View Mode for groom cards geometry rendering"));
				}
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
				const FManagedArrayCollection& Collection = State.GetValue<FManagedArrayCollection>(PrimaryOutput, Default);

				FString CardsVerticesLODGroup = FGenerateCardsGeometryNode::CardsVerticesGroup.ToString();
				CardsVerticesLODGroup.AppendInt(GGroomDataflowCardsLod);
							
				FString CardsFacesLODGroup = FGenerateCardsGeometryNode::CardsFacesGroup.ToString();
				CardsFacesLODGroup.AppendInt(GGroomDataflowCardsLod);

				if (Collection.HasAttribute(FGenerateCardsTexturesNode::VertexTextureUVsAttribute, FName(CardsVerticesLODGroup)) &&
					Collection.HasAttribute(FGenerateCardsGeometryNode::FaceVertexIndicesAttribute, FName(CardsFacesLODGroup)))
				{
					const TManagedArray<FVector2f>& VertexUVsArray = Collection.GetAttribute<FVector2f>(
							FGenerateCardsTexturesNode::VertexTextureUVsAttribute, FName(CardsVerticesLODGroup));
						
					const TManagedArray<FIntVector3>& FaceIndicesArray = Collection.GetAttribute<FIntVector3>(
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

	void FCardsTextureRenderingCallbacks::ComputeVertexColors(const FManagedArrayCollection& Collection, const int32 CardIndex, TArray<FLinearColor>& VertexColors) const
	{
		FString CardsObjectsLODGroup = FGenerateCardsTexturesNode::CardsObjectsGroup.ToString();
		CardsObjectsLODGroup.AppendInt(GGroomDataflowCardsLod);

		if (Collection.HasAttribute(FGenerateCardsTexturesNode::ObjectTextureIndicesAttribute, FName(CardsObjectsLODGroup)))
		{
			const TManagedArray<int32>& CardsTextureArray = Collection.GetAttribute<int32>(
				FGenerateCardsTexturesNode::ObjectTextureIndicesAttribute, FName(CardsObjectsLODGroup));

			const int32 TextureIndex = (CardIndex < CardsTextureArray.Num()) ? CardsTextureArray[CardIndex] : INDEX_NONE;
			FLinearColor CardColor = (TextureIndex != INDEX_NONE) ? FLinearColor::IntToDistinctColor(TextureIndex, 0.75f, 1.0f, 90.0f) : FLinearColor::Black;
			CardColor *= (TextureIndex == CardIndex) ? 1.0 : GGroomDataflowCardsAlpha;

			const int32 NumVertices = VertexColors.Num();
			VertexColors.Init(CardColor, NumVertices);
		}
	}

	Dataflow::FRenderKey FCardsClumpsRenderingCallbacks::RenderKey = { "ClumpsRender", FName("FCardsCollection") };
	
	void FCardsClumpsRenderingCallbacks::Render(GeometryCollection::Facades::FRenderingFacade& RenderCollection, const Dataflow::FGraphRenderingState& State)
	{
		if (State.GetRenderOutputs().Num())
		{
			const FManagedArrayCollection Default;
			checkf(State.GetRenderOutputs().Num() == 1, TEXT("Expected FGraphRenderingState object to have one render output"));
			const FName PrimaryOutput = State.GetRenderOutputs()[0];
			const FManagedArrayCollection& Collection = State.GetValue<FManagedArrayCollection>(PrimaryOutput, Default);

			FString ClumpIndicesLOD = FGenerateCardsClumpsNode::CurveClumpIndicesAttribute.ToString();
			ClumpIndicesLOD.AppendInt(GGroomDataflowCardsLod);
			
			FString NumClumpsLOD = FGenerateCardsClumpsNode::ObjectNumClumpsAttribute.ToString();
			NumClumpsLOD.AppendInt(GGroomDataflowCardsLod);

			if (Collection.HasAttribute(FName(ClumpIndicesLOD), UE::Groom::FGroomStrandsFacade::CurvesGroup) &&
				Collection.HasAttribute(FName(NumClumpsLOD), UE::Groom::FGroomStrandsFacade::ObjectsGroup))
			{
				if (State.GetViewMode().GetName() == Dataflow::FDataflowConstruction3DViewMode::Name)
				{
					const UE::Groom::FGroomStrandsFacade StrandsFacade(Collection);
					if (StrandsFacade.IsValid())
					{
						const TManagedArray<int32>& CurveClumpIndices = Collection.GetAttribute<int32>(FName(ClumpIndicesLOD), UE::Groom::FGroomStrandsFacade::CurvesGroup);

						int32 NumClumps = 0;
						for(int32 CurveIndex = 0, NumCurves = CurveClumpIndices.Num(); CurveIndex < NumCurves; ++CurveIndex)
						{
							NumClumps = FMath::Max(NumClumps, CurveClumpIndices[CurveIndex]);
						}
						++NumClumps;

						TArray<TArray<int32>> ClumpCurveIndices;
						TArray<TArray<TArray<FVector>>> ClumpMeshPoints;
						TArray<TArray<FVector>> ClumpMeshOrigins;
						TArray<TArray<FQuat>> ClumpMeshRotations;
						TArray<TArray<FVector>> ClumpMeshExtentsX;
						TArray<TArray<FVector>> ClumpMeshExtentsY;

						ClumpCurveIndices.SetNum(NumClumps);
						ClumpMeshPoints.SetNum(NumClumps);
						ClumpMeshOrigins.SetNum(NumClumps);
						ClumpMeshRotations.SetNum(NumClumps);
						ClumpMeshExtentsX.SetNum(NumClumps);
						ClumpMeshExtentsY.SetNum(NumClumps);

						// Fill the clump curve indices
						for(int32 CurveIndex = 0, NumCurves = CurveClumpIndices.Num(); CurveIndex < NumCurves; ++CurveIndex)
						{
							if ((CurveClumpIndices[CurveIndex] >= 0) && ClumpCurveIndices.IsValidIndex(CurveClumpIndices[CurveIndex]))
							{
								ClumpCurveIndices[CurveClumpIndices[CurveIndex]].Add(CurveIndex);
							}
						}

						static constexpr const int32 NumMeshes = 10;
						static constexpr const int32 NumCorners = 8;
						static constexpr const int32 NumTriangles = 12;
						static constexpr const float MinExtent = 0.5f;

						for(int32 ClumpIndex = 0; ClumpIndex < NumClumps; ++ClumpIndex)
						{
							// Fill the clump points for eaqch meshes
							ClumpMeshPoints[ClumpIndex].SetNum(NumMeshes+1);
							for (const int32& CurveIndex : ClumpCurveIndices[ClumpIndex])
							{
								if(StrandsFacade.GetCurvePointOffsets().IsValidIndex(CurveIndex) && StrandsFacade.GetCurvePointOffsets().IsValidIndex(CurveIndex - 1))
								{
									const float PointStart = (CurveIndex > 0) ? StrandsFacade.GetCurvePointOffsets()[CurveIndex - 1] : 0;
									const float PointEnd = StrandsFacade.GetCurvePointOffsets()[CurveIndex]-1;

									if(StrandsFacade.GetPointRestPositions().IsValidIndex(PointStart) && StrandsFacade.GetPointRestPositions().IsValidIndex(PointEnd))
									{
										ClumpMeshPoints[ClumpIndex][0].Add(FVector(StrandsFacade.GetPointRestPositions()[PointStart]));
										ClumpMeshPoints[ClumpIndex][NumMeshes].Add(FVector(StrandsFacade.GetPointRestPositions()[PointEnd]));

										for(int32 MeshIndex = 1; MeshIndex < NumMeshes; ++MeshIndex)
										{
											const float PointParam = PointStart + (PointEnd - PointStart) * MeshIndex / NumMeshes;
											const int32 ParamIndex = FMath::FloorToInt(PointParam);
											const float ParamAlpha = PointParam - ParamIndex;

											if(StrandsFacade.GetPointRestPositions().IsValidIndex(ParamIndex) && StrandsFacade.GetPointRestPositions().IsValidIndex(ParamIndex+1))
											{
												ClumpMeshPoints[ClumpIndex][MeshIndex].Add(FVector(StrandsFacade.GetPointRestPositions()[ParamIndex] * (1.0 - ParamAlpha) + StrandsFacade.GetPointRestPositions()[ParamIndex+1] * ParamAlpha));
											}
										}
									}
								}
							}

							// Compute the clump mesh origins
							ClumpMeshOrigins[ClumpIndex].Init(FVector::ZeroVector, NumMeshes + 1);
							for (int32 MeshIndex = 0; MeshIndex < NumMeshes+1; ++MeshIndex)
							{
								if(!ClumpMeshPoints[ClumpIndex][MeshIndex].IsEmpty())
								{ 
									for (const FVector& MeshPoint : ClumpMeshPoints[ClumpIndex][MeshIndex])
									{
										ClumpMeshOrigins[ClumpIndex][MeshIndex] += MeshPoint;
									}
									ClumpMeshOrigins[ClumpIndex][MeshIndex] /= ClumpMeshPoints[ClumpIndex][MeshIndex].Num();
								}
							}

							FVector NextTangent = FVector(0,0,1), PrevTangent = FVector(0, 0, 1);
							FQuat MeshOrientation = FQuat::Identity;

							// Compute the clump mesh rotations
							ClumpMeshRotations[ClumpIndex].Init(FQuat::Identity, NumMeshes);
							for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
							{
								PrevTangent = NextTangent;
								NextTangent = (ClumpMeshOrigins[ClumpIndex][MeshIndex+1]-ClumpMeshOrigins[ClumpIndex][MeshIndex]).GetSafeNormal();

								MeshOrientation = (FQuat::FindBetweenNormals(PrevTangent, NextTangent) * MeshOrientation).GetNormalized();
								ClumpMeshRotations[ClumpIndex][MeshIndex] = MeshOrientation;
							}

							// Compute the clump mesh extents
							ClumpMeshExtentsX[ClumpIndex].Init(FVector::ZeroVector, NumMeshes + 1);
							ClumpMeshExtentsY[ClumpIndex].Init(FVector::ZeroVector, NumMeshes + 1);

							float MeshExtent = MinExtent;
							for (int32 MeshIndex = 0; MeshIndex < NumMeshes+1; ++MeshIndex)
							{
								MeshOrientation = (MeshIndex == NumMeshes) ? ClumpMeshRotations[ClumpIndex][MeshIndex-1] : ClumpMeshRotations[ClumpIndex][MeshIndex];

								const FVector MeshNormalX = MeshOrientation.GetAxisX();
								const FVector MeshNormalY = MeshOrientation.GetAxisY();

								if(MeshIndex == 0)
								{ 
									FVector2d MeshExtents(MinExtent, MinExtent);
									for (const FVector& MeshPoint : ClumpMeshPoints[ClumpIndex][MeshIndex])
									{
										const FVector LocalPoint = MeshPoint - ClumpMeshOrigins[ClumpIndex][MeshIndex];

										MeshExtents[0] = FMath::Max(MeshExtents[0], FMath::Abs(LocalPoint.Dot(MeshNormalX)));
										MeshExtents[1] = FMath::Max(MeshExtents[1], FMath::Abs(LocalPoint.Dot(MeshNormalY)));
									}
									MeshExtent = FMath::Min(MeshExtents[0], MeshExtents[1]);
								}
								ClumpMeshExtentsX[ClumpIndex][MeshIndex] = MeshNormalX * MeshExtent;
								ClumpMeshExtentsY[ClumpIndex][MeshIndex] = MeshNormalY * MeshExtent;
							}

							TArray<FVector3f> VertexLocalPositions;
							TArray<FVector3f> VertexLocalNormals;
							TArray<FIntVector> FaceLocalVertices;

							VertexLocalNormals.Init(FVector3f::ZeroVector, NumMeshes * NumCorners);
							VertexLocalPositions.Reserve(NumMeshes * NumCorners);
							FaceLocalVertices.Reserve(NumMeshes * NumTriangles);

							int32 VertexOffset = 0;

							auto AddMeshFace = [&VertexOffset, &FaceLocalVertices, &VertexLocalNormals, &VertexLocalPositions](const int32 VertexIndexA, const int32 VertexIndexB, const int32 VertexIndexC)
							{
								FIntVector& FaceIndices = FaceLocalVertices.Add_GetRef(FIntVector(VertexOffset + VertexIndexA, VertexOffset + VertexIndexB, VertexOffset + VertexIndexC));
								const FVector3f FaceNormal = ((VertexLocalPositions[FaceIndices[2]] - VertexLocalPositions[FaceIndices[0]]).Cross(VertexLocalPositions[FaceIndices[1]] - VertexLocalPositions[FaceIndices[0]])).GetSafeNormal();

								VertexLocalNormals[FaceIndices[0]] += FaceNormal;
								VertexLocalNormals[FaceIndices[1]] += FaceNormal;
								VertexLocalNormals[FaceIndices[2]] += FaceNormal;
							};
							for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
							{
								// Add vertex positions
								FVector3f MeshOrigin = FVector3f(ClumpMeshOrigins[ClumpIndex][MeshIndex]);
								FVector3f MeshExtentX = FVector3f(ClumpMeshExtentsX[ClumpIndex][MeshIndex]);
								FVector3f MeshExtentY = FVector3f(ClumpMeshExtentsY[ClumpIndex][MeshIndex]);

								VertexLocalPositions.Add(MeshOrigin - MeshExtentX - MeshExtentY);
								VertexLocalPositions.Add(MeshOrigin + MeshExtentX - MeshExtentY);
								VertexLocalPositions.Add(MeshOrigin + MeshExtentX + MeshExtentY);
								VertexLocalPositions.Add(MeshOrigin - MeshExtentX + MeshExtentY);

								MeshOrigin = FVector3f(ClumpMeshOrigins[ClumpIndex][MeshIndex+1]);
								MeshExtentX = FVector3f(ClumpMeshExtentsX[ClumpIndex][MeshIndex+1]);
								MeshExtentY = FVector3f(ClumpMeshExtentsY[ClumpIndex][MeshIndex+1]);

								VertexLocalPositions.Add(MeshOrigin - MeshExtentX - MeshExtentY);
								VertexLocalPositions.Add(MeshOrigin + MeshExtentX - MeshExtentY);
								VertexLocalPositions.Add(MeshOrigin + MeshExtentX + MeshExtentY);
								VertexLocalPositions.Add(MeshOrigin - MeshExtentX + MeshExtentY);

								// Add box faces and update normals
								AddMeshFace(0, 1, 2);
								AddMeshFace(2, 3, 0);
								AddMeshFace(7, 6, 5);
								AddMeshFace(5, 4, 7);
								AddMeshFace(3, 2, 6);
								AddMeshFace(6, 7, 3);
								AddMeshFace(0, 3, 7);
								AddMeshFace(7, 4, 0);
								AddMeshFace(2, 1, 5);
								AddMeshFace(5, 6, 2);
								AddMeshFace(1, 0, 4);
								AddMeshFace(4, 5, 1);

								for(int32 VertexIndex = 0; VertexIndex < NumCorners; ++VertexIndex)
								{
									VertexLocalNormals[VertexIndex + VertexOffset].Normalize();
								}
								VertexOffset += NumCorners;
							}

							const FLinearColor GroupColor = FLinearColor::IntToDistinctColor(ClumpIndex, 0.75f, 1.0f, 90.0f);

							TArray<FLinearColor> VertexLocalColors;
							VertexLocalColors.Init(GroupColor, VertexLocalPositions.Num());

							const FString GeometryName = TEXT("Groom_Clump_") + FString::FromInt(ClumpIndex);
							const int32 GeometryIndex = RenderCollection.StartGeometryGroup(GeometryName);
							RenderCollection.AddSurface(MoveTemp(VertexLocalPositions), MoveTemp(FaceLocalVertices), MoveTemp(VertexLocalNormals), MoveTemp(VertexLocalColors));
							RenderCollection.EndGeometryGroup(GeometryIndex);
						}
					}
				}
			}
		}
	}
}
