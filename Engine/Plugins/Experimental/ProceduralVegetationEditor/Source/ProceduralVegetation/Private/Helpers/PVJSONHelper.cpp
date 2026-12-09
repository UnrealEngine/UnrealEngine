// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
 
#include "PVJSONHelper.h"

#include "ProceduralVegetationModule.h"
#include "PVAttributesHelper.h"
#include "DataAssets/ProceduralVegetationPlantProfileDataAsset.h"
#include "DataTypes/PVFoliageInfo.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Facades/PVAttributesNames.h"
#include "GeometryCollection/ManagedArray.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "Facades/PVMetaInfoFacade.h"

namespace PV::JSON
{
	bool LoadJSON(const FString& InPath, TSharedPtr<FJsonObject>& OutData, FString& OutErrorMessage)
	{
		FString JsonString;
		if (!FFileHelper::LoadFileToString(JsonString, *InPath))
		{
			OutErrorMessage = TEXT("Failed to open file");
			return false;
		}

		OutData = MakeShareable(new FJsonObject);
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonString), OutData))
		{
			OutErrorMessage = TEXT("Failed to deserialize JSON file");
			return false;
		}

		return true;
	}
	
	void FillAttributes(FManagedArrayCollection& Collection, const FName Group, const TSharedPtr<FJsonObject>& AttributesObject)
	{
		for (const auto& [Key, Attribute] : AttributesObject->Values)
		{
			const TSharedPtr<FJsonObject>& AttributeObject = Attribute->AsObject();

			const FString Type = AttributeObject->GetStringField(TEXT("type"));
			const int32 ElementCount = AttributeObject->GetNumberField(TEXT("size"));
			const bool IsArray = AttributeObject->GetBoolField(TEXT("isArray"));
			const TArray<TSharedPtr<FJsonValue>>& Values = AttributeObject->GetArrayField(TEXT("values"));

			if (IsArray)
			{
				if (ElementCount == 1)
				{
					if (Type == "int")
					{
						TManagedArray<TArray<int32>>& Attr = Collection.AddAttribute<TArray<int32>>(*Key, Group);
						for (int32 Index = 0; Index < Values.Num(); ++Index)
						{
							TArray<int32>& CurrentAttrib = Attr[Index];
							const TArray<TSharedPtr<FJsonValue>>& AttribValues = Values[Index]->AsArray();
							for (const TSharedPtr<FJsonValue>& AttribValue : AttribValues)
							{
								CurrentAttrib.Add(AttribValue->AsNumber());
							}
						}
					}
					else if (Type == "float")
					{
						TManagedArray<TArray<float>>& Attr = Collection.AddAttribute<TArray<float>>(*Key, Group);
						for (int32 Index = 0; Index < Values.Num(); ++Index)
						{
							TArray<float>& CurrentAttrib = Attr[Index];
							const TArray<TSharedPtr<FJsonValue>>& AttribValues = Values[Index]->AsArray();
							for (const TSharedPtr<FJsonValue>& AttribValue : AttribValues)
							{
								CurrentAttrib.Add(AttribValue->AsNumber());
							}
						}
					}
					else if (Type == "string")
					{
						// TODO: Figure out how to manage string arrays
					}
				}
				else if (ElementCount == 3)
				{
					if (Type == "int")
					{
						TManagedArray<TArray<FIntVector>>& Attr = Collection.AddAttribute<TArray<FIntVector>>(*Key, Group);
						for (int32 Index = 0; Index < Values.Num(); ++Index)
						{
							TArray<FIntVector>& CurrentAttrib = Attr[Index];
							const TArray<TSharedPtr<FJsonValue>>& AttribValues = Values[Index]->AsArray();
							for (int ElemIndex = 0; ElemIndex < AttribValues.Num(); ElemIndex += ElementCount)
							{
								CurrentAttrib.Emplace(AttribValues[ElemIndex]->AsNumber(), AttribValues[ElemIndex + 2]->AsNumber(),
									AttribValues[ElemIndex + 1]->AsNumber());
							}
						}
					}
					else if (Type == "float")
					{
						TManagedArray<TArray<FVector3f>>& Attr = Collection.AddAttribute<TArray<FVector3f>>(*Key, Group);
						for (int32 Index = 0; Index < Values.Num(); ++Index)
						{
							TArray<FVector3f>& CurrentAttrib = Attr[Index];
							const TArray<TSharedPtr<FJsonValue>>& AttribValues = Values[Index]->AsArray();
							for (int ElemIndex = 0; ElemIndex < AttribValues.Num(); ElemIndex += ElementCount)
							{
								CurrentAttrib.Emplace(AttribValues[ElemIndex]->AsNumber(), AttribValues[ElemIndex + 2]->AsNumber(),
									AttribValues[ElemIndex + 1]->AsNumber());
							}
						}
					}
				}
			}
			else
			{
				if (ElementCount == 1)
				{
					if (Type == "int")
					{
						TManagedArray<int32>& Attr = Collection.AddAttribute<int32>(*Key, Group);
						for (int32 Index = 0; Index < Values.Num(); ++Index)
						{
							Attr[Index] = Values[Index]->AsNumber();
						}
					}
					else if (Type == "float")
					{
						TManagedArray<float>& Attr = Collection.AddAttribute<float>(*Key, Group);
						for (int32 Index = 0; Index < Values.Num(); ++Index)
						{
							Attr[Index] = Values[Index]->AsNumber();
						}
					}
					else if (Type == "string")
					{
						TManagedArray<FString>& Attr = Collection.AddAttribute<FString>(*Key, Group);
						for (int32 Index = 0; Index < Values.Num(); ++Index)
						{
							Attr[Index] = Values[Index]->AsString();
						}
					}
				}
				else if (ElementCount == 3)
				{
					if (Type == "int")
					{
						TManagedArray<FIntVector>& Attr = Collection.AddAttribute<FIntVector>(*Key, Group);
						for (int32 Index = 0; Index < Values.Num(); ++Index)
						{
							const TArray<TSharedPtr<FJsonValue>>& VectorAttribute = Values[Index]->AsArray();
							Attr[Index] = FIntVector(VectorAttribute[0]->AsNumber(), VectorAttribute[2]->AsNumber(), VectorAttribute[1]->AsNumber());
						}
					}
					else if (Type == "float")
					{
						TManagedArray<FVector3f>& Attr = Collection.AddAttribute<FVector3f>(*Key, Group);
						for (int32 Index = 0; Index < Values.Num(); ++Index)
						{
							const TArray<TSharedPtr<FJsonValue>>& VectorAttribute = Values[Index]->AsArray();
							Attr[Index] = FVector3f(VectorAttribute[0]->AsNumber(), VectorAttribute[2]->AsNumber(), VectorAttribute[1]->AsNumber());
						}
					}
				}
			}
		}
	}

	bool HasJsonFieldPath(const TSharedPtr<FJsonObject>& JsonObject, const FString& Path)
	{
		if (!JsonObject.IsValid())
		{
			return false;
		}

		TArray<FString> Keys;
		Path.ParseIntoArray(Keys, TEXT("."), true);

		TSharedPtr<FJsonObject> CurrentObject = JsonObject;

		for (int32 i = 0; i < Keys.Num(); ++i)
		{
			const FString& CurrentKey = Keys[i];
			if (i == Keys.Num() - 1)
			{
				if (!CurrentObject->HasField(CurrentKey))
				{
					return false;
				}
			}
			else
			{
				const TSharedPtr<FJsonObject>* NextObject;
				if (CurrentObject->TryGetObjectField(CurrentKey, NextObject))
				{
					CurrentObject = *NextObject;
				}
				else
				{
					return false;
				}
			}
		}

		return true;
	}

	void AddGrowthMissingData(FManagedArrayCollection& Collection)
	{
		if (!PV::FPointScaleAttribute::HasAttribute(Collection))
		{
			auto PointScaleAttributes = PV::FPointScaleAttribute::AddAttribute(Collection, 0);
			auto BudLateralMeristemAttribute = PV::FBudLateralMeristemAttribute::FindAttribute(Collection);
			if (BudLateralMeristemAttribute)
			{
				for (int32 i = 0; i < BudLateralMeristemAttribute.Num(); ++i)
				{
					PointScaleAttributes[i] = BudLateralMeristemAttribute[i].LateralMeristem * 100.f;
				}
			}
		}

		if (!PV::FPointLengthFromRootAttribute::HasAttribute(Collection)
			|| !PV::FPointLengthFromSeedAttribute::HasAttribute(Collection))
		{
			auto PointLengthFromRootAttribute = PV::FPointLengthFromRootAttribute::AddAttribute(Collection);
			auto PointLengthFromSeedAttribute = PV::FPointLengthFromSeedAttribute::AddAttribute(Collection);

			auto BudLateralMeristemAttribute = PV::FBudLateralMeristemAttribute::FindAttribute(Collection);
			if (BudLateralMeristemAttribute)
			{
				for (int32 i = 0; i < BudLateralMeristemAttribute.Num(); ++i)
				{
					PointLengthFromRootAttribute[i] = BudLateralMeristemAttribute[i].RootDistance;
					PointLengthFromSeedAttribute[i] = BudLateralMeristemAttribute[i].RootDistance;
				}
			}
			else
			{
				PV::AttributesHelper::ComputeLengthFromRoot(Collection);
			}
		}

		if (!PV::FBranchHierarchyNumberAttribute::HasAttribute(Collection))
		{
			PV::FBranchHierarchyNumberAttribute::AddAttribute(Collection);
			PV::AttributesHelper::ComputeBranchHierarchyNumbers(Collection);
		}

		if (!PV::FPointSeedPScaleAttribute::HasAttribute(Collection))
		{
			PV::FPointSeedPScaleAttribute::AddAttribute(Collection, 1.f);
		}

		if (!PV::FPointSeedPScaleRatioAttribute::HasAttribute(Collection))
		{
			PV::FPointSeedPScaleRatioAttribute::AddAttribute(Collection, 1.f);
		}
	}

	bool LoadGrowthDataJsonToCollection(FManagedArrayCollection& Collection, const FString& FilePath, FString& OutErrorMessage)
	{
		FString MegaPlantsData;
		if (!FFileHelper::LoadFileToString(MegaPlantsData, *FilePath))
		{
			OutErrorMessage = TEXT("Failed to open skeleton file");
			return false;
		}

		TSharedPtr<FJsonObject> LoadedData = MakeShareable(new FJsonObject);
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(MegaPlantsData), LoadedData))
		{
			OutErrorMessage = TEXT("Failed to deserialize JSON file for skeleton");
			return false;
		}

		TArray<FString> RequiredJSONPaths = {
			TEXT("points.positions"),
			TEXT("points.attributes.budDirection.values"),
			TEXT("primitives.points"),
			TEXT("primitives.attributes.parents.values"),
			TEXT("primitives.attributes.children.values"),
			TEXT("primitives.attributes.branchNumber.values"),
		};

		for (const FString& Path : RequiredJSONPaths)
		{
			if (!HasJsonFieldPath(LoadedData, Path))
			{
				OutErrorMessage = FString::Printf(TEXT("Failed to find required path in JSON file: %s"), *Path);
				return false;
			}
		}

		const TSharedPtr<FJsonObject>& Points = LoadedData->GetObjectField(TEXT("points"));
		const TSharedPtr<FJsonObject>& PointAttributes = Points->GetObjectField(TEXT("attributes"));
		const TArray<TSharedPtr<FJsonValue>>& PointPositions = Points->GetArrayField(TEXT("positions"));

		Collection.AddGroup(GroupNames::PointGroup);
		Collection.AddElements(PointPositions.Num(), GroupNames::PointGroup);

		TManagedArray<FVector3f>& PositionArray = Collection.AddAttribute<FVector3f>(AttributeNames::PointPosition, GroupNames::PointGroup);

		for (int32 PointIndex = 0; PointIndex < PointPositions.Num(); ++PointIndex)
		{
			const TArray<TSharedPtr<FJsonValue>>& PointPosition = PointPositions[PointIndex]->AsArray();
			const FVector3f Position = FVector3f(PointPosition[0]->AsNumber(), PointPosition[2]->AsNumber(), PointPosition[1]->AsNumber()) * 100.0f;
			PositionArray[PointIndex] = Position;
		}

		const TSharedPtr<FJsonObject>& Primitives = LoadedData->GetObjectField(TEXT("primitives"));
		const TSharedPtr<FJsonObject>& PrimitiveAttributes = Primitives->GetObjectField(TEXT("attributes"));
		const TArray<TSharedPtr<FJsonValue>>& PrimitivesPoints = Primitives->GetArrayField(TEXT("points"));

		Collection.AddGroup(GroupNames::BranchGroup);
		Collection.AddElements(PrimitivesPoints.Num(), GroupNames::BranchGroup);

		TManagedArray<TArray<int32>>& PointsArray = Collection.AddAttribute<TArray<int32>>(
			PV::AttributeNames::BranchPoints, PV::GroupNames::BranchGroup);

		for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitivesPoints.Num(); ++PrimitiveIndex)
		{
			const TArray<TSharedPtr<FJsonValue>>& PrimitivePoints = PrimitivesPoints[PrimitiveIndex]->AsArray();
			for (const TSharedPtr<FJsonValue>& PrimitivePoint : PrimitivePoints)
			{
				PointsArray[PrimitiveIndex].Add(PrimitivePoint->AsNumber());
			}
		}

		Collection.AddGroup(GroupNames::DetailsGroup);
		Collection.AddElements(1, GroupNames::DetailsGroup);

		FillAttributes(Collection, GroupNames::PointGroup, PointAttributes);
		FillAttributes(Collection, GroupNames::BranchGroup, PrimitiveAttributes);

		TManagedArray<float>& ScaleArray = Collection.AddAttribute<float>("Scale", GroupNames::PointGroup);
		FBudLateralMeristemAttributeConstView BudLateralMeristem = FBudLateralMeristemAttribute::GetAttribute(Collection);

		for (int32 PointIndex = 0; PointIndex < PointPositions.Num(); ++PointIndex)
		{
			float Scale = BudLateralMeristem[PointIndex].LateralMeristem;
			
			Scale *= 100.0f;

			ScaleArray[PointIndex] = Scale;
		}

		// We have had issues with incorrectly generated budNumbers and branchSourceBudNumbers in the imported json, 
		// so always re-compute the bud numbers as it's a relatively cheap operation.
		PV::AttributesHelper::ComputeBudNumbers(Collection);
		
		AddGrowthMissingData(Collection);
		
		Facades::FMetaInfoFacade MetaInfoFacade(Collection);
		MetaInfoFacade.CreateGuid(FilePath);

		OutErrorMessage = "";
		
		return true;
	}

	bool LoadProfileData(FString InPath, TArray<FPVPlantProfile>& OutProfileData, FString& OutErrorMessage)
	{
		TSharedPtr<FJsonObject> OutData = MakeShareable(new FJsonObject);
		
		OutProfileData.Empty();

		if (LoadJSON(InPath, OutData, OutErrorMessage))
		{
			if (OutData->HasTypedField(TEXT("PlantProfiles"), EJson::Array))
			{
				TArray<FPVPlantProfile> Profiles;
				
				const TArray<TSharedPtr<FJsonValue>>& ProfilesArray = OutData->GetArrayField(TEXT("PlantProfiles"));

				int Index = 0;

				for (TSharedPtr<FJsonValue> ProfileJSONValue : ProfilesArray)
				{
					if (ProfileJSONValue->Type == EJson::Object)
					{
						FPVPlantProfile Profile;
						
						const TSharedPtr<FJsonObject> ProfilesObject = ProfileJSONValue->AsObject();

						if (!ProfilesObject->TryGetStringField(TEXT("Name"), Profile.Name))
						{
							OutErrorMessage = FString::Printf(TEXT("ProfileInfo Doesnt contain valid name for Profile[%i]"), Index);
							return false;
						}

						if (ProfilesObject->HasTypedField<EJson::Array>(TEXT("Points")))
						{
							const TArray<TSharedPtr<FJsonValue>>& Values = ProfilesObject->GetArrayField(TEXT("Points"));
						
							Profile.Points.Reserve(Values.Num());

							for (const TSharedPtr<FJsonValue>& AttribValue : Values)
							{
								if (double Point; AttribValue->TryGetNumber(Point))
								{
									Profile.Points.Add(static_cast<float>(AttribValue->AsNumber()));
								}
							}	
						}
						else
						{
							OutErrorMessage = FString::Printf(TEXT("ProfileInfo doesnt contain valid points for Profile[%i]"), Index);
							return false;
						}

						Profiles.Add(Profile);
					}

					Index++;
				}

				if (Profiles.Num())
				{
					OutProfileData = Profiles;
				}
			}
			else
			{
				OutErrorMessage = FString::Printf(TEXT("Unable to load profile data"));
				
				return false;	
			}
		}
		else
		{
			return false;
		}

		return true;
	}
}
