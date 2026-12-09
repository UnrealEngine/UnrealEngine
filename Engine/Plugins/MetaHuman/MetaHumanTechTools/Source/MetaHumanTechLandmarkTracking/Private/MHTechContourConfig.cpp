// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MHTechContourConfig.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

bool FMHTechContourConfig::Load()
{
	Defaults.TrackingContours.Reset();
	Version.Reset();
	EndpointDefaults.Reset();
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("MetaHumanTrackingContent"));
	FString Json;
	TSharedPtr<FJsonObject> Root;
	if (!Plugin || !FFileHelper::LoadFileToString(Json, *(Plugin->GetContentDir() / TEXT("MeshFitting/Template/curves_config.json")))
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root)
	{
		return false;
	}
	return Parse(*Root);
}

bool FMHTechContourConfig::Parse(const FJsonObject& Root)
{
	const TSharedPtr<FJsonObject>* Data = nullptr;
	const TSharedPtr<FJsonObject>* VersionObject = nullptr;
	int32 Major = 0;
	int32 Minor = 0;
	if (!Root.TryGetObjectField(TEXT("data"), Data) || !Root.TryGetObjectField(TEXT("version"), VersionObject)
		|| !(*VersionObject)->TryGetNumberField(TEXT("major"), Major) || !(*VersionObject)->TryGetNumberField(TEXT("minor"), Minor))
	{
		return false;
	}
	FFrameTrackingContourData Parsed;
	TMap<FString, FVector2D> Endpoints;
	for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Pair : (*Data)->Values)
	{
		const TSharedPtr<FJsonObject>* Entry = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Positions = nullptr;
		FString Type;
		if (!Pair.Value->TryGetObject(Entry) || !(*Entry)->TryGetStringField(TEXT("type"), Type)
			|| !(*Entry)->TryGetArrayField(TEXT("screen_default"), Positions) || Positions->IsEmpty() || Positions->Num() % 2)
		{
			return false;
		}
		FTrackingContour Contour;
		for (int32 Index = 0; Index < Positions->Num(); Index += 2)
		{
			double X;
			double Y;
			if (!(*Positions)[Index]->TryGetNumber(X) || !(*Positions)[Index + 1]->TryGetNumber(Y) || !FMath::IsFinite(X) || !FMath::IsFinite(Y))
			{
				return false;
			}
			Contour.DensePoints.Emplace(X, Y);
		}
		if (Type == TEXT("curve"))
		{
			if (!(*Entry)->TryGetStringField(TEXT("start"), Contour.StartPointName) || Contour.StartPointName.IsEmpty()
				|| !(*Entry)->TryGetStringField(TEXT("end"), Contour.EndPointName) || Contour.EndPointName.IsEmpty())
			{
				return false;
			}
			Parsed.TrackingContours.Add(FString(Pair.Key), MoveTemp(Contour));
		}
		else if (Type == TEXT("landmark"))
		{
			if ((*Entry)->HasField(TEXT("point_curve")))
			{
				Parsed.TrackingContours.Add(FString(Pair.Key), MoveTemp(Contour));
			}
			else
			{
				Endpoints.Add(FString(Pair.Key), Contour.DensePoints[0]);
			}
		}
	}
	for (const TPair<FString, FTrackingContour>& Pair : Parsed.TrackingContours)
	{
		for (const FString& Name : { Pair.Value.StartPointName, Pair.Value.EndPointName })
		{
			if (!Name.IsEmpty() && !Endpoints.Contains(Name))
			{
				return false;
			}
		}
	}
	Defaults = MoveTemp(Parsed);
	EndpointDefaults = MoveTemp(Endpoints);
	Version = FString::Printf(TEXT("%d.%d.0"), Major, Minor);
	return !Defaults.TrackingContours.IsEmpty();
}

FFrameTrackingContourData FMHTechContourConfig::GetDefaultContours(FVector2D ImageSize, EMHTechContourPreset Preset) const
{
	static const TSet<FString> NeutralExcluded = { TEXT("pt_tooth_lower"), TEXT("pt_tooth_upper"), TEXT("pt_tooth_lower_2"), TEXT("pt_tooth_upper_2"),
		TEXT("pt_frankfurt_fl"), TEXT("pt_frankfurt_fr"), TEXT("pt_frankfurt_rl"), TEXT("pt_frankfurt_rr") };
	static const TSet<FString> TrackingExcluded = { TEXT("crv_brow_upper_l"), TEXT("crv_brow_lower_l"), TEXT("crv_brow_intermediate_l"),
		TEXT("crv_brow_upper_r"), TEXT("crv_brow_lower_r"), TEXT("crv_brow_intermediate_r"), TEXT("crv_iris_l"), TEXT("crv_iris_r") };
	FFrameTrackingContourData Result = Defaults;
	// Endpoints are included only when referenced by a retained curve. A standalone point_curve remains a curve.
	for (const FString& Name : NeutralExcluded)
	{
		Result.TrackingContours.Remove(Name);
	}
	if (Preset == EMHTechContourPreset::Tracking)
	{
		for (const FString& Name : TrackingExcluded)
		{
			Result.TrackingContours.Remove(Name);
		}
	}
	TSet<FString> RequiredEndpoints;
	for (const TPair<FString, FTrackingContour>& Pair : Result.TrackingContours)
	{
		RequiredEndpoints.Add(Pair.Value.StartPointName);
		RequiredEndpoints.Add(Pair.Value.EndPointName);
	}
	for (const FString& Name : RequiredEndpoints)
	{
		if (const FVector2D* Point = EndpointDefaults.Find(Name))
		{
			Result.TrackingContours.Add(Name).DensePoints.Add(*Point);
		}
	}
	for (TPair<FString, FTrackingContour>& Pair : Result.TrackingContours)
	{
		for (FVector2D& Point : Pair.Value.DensePoints)
		{
			Point *= ImageSize;
		}
	}
	return Result;
}
