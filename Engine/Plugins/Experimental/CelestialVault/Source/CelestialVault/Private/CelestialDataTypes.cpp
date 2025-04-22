// Copyright Epic Games, Inc. All Rights Reserved.


#include "CelestialDataTypes.h"
#include "CelestialMaths.h"

// Earth Preset
FPlanetaryBodyInputData FPlanetaryBodyInputData::Earth(TEXT("Earth"), EOrbitType::Earth, 6378.0);
// Moon Preset
FPlanetaryBodyInputData FPlanetaryBodyInputData::Moon(TEXT("Moon"), EOrbitType::Moon, 1737.4);


FString FPlanetaryBodyInfo::ToString() const
{
	FString PlanetaryBodyOrbitTypeName = FString("Invalid");
	if (UEnum* EnumClass = StaticEnum<EOrbitType>())
	{
		PlanetaryBodyOrbitTypeName = EnumClass->GetNameStringByValue(static_cast<int64>(OrbitType));
	}

	return FString::Printf(TEXT(
			"Planetary Body: %s\n"
			"Orbit Type: %s\n"
			"RightAscensionHours: %s\n"
			"Declination: %s\n"
			"Distance: %.0f AU\n"
			"Radius: %.0f km\n"
			"Apparent Diameter: %s / %.8f°\n"
			"Apparent Magnitude: %.2f\n"
			"Phase: %.2f\n"
			"-------\n"
			"Scaled Apparent Diameter: %.8f°\n"
			),
			*Name,
			*PlanetaryBodyOrbitTypeName,
			*UCelestialMaths::Conv_RightAscensionToString(RA),
			*UCelestialMaths::Conv_DeclinationToString(DEC),
			DistanceInAU,
			Radius,
			*UCelestialMaths::Conv_DeclinationToString(ApparentDiameterDegrees),
			ApparentDiameterDegrees,
			ApparentMagnitude,
			Phase, 
			ScaledApparentDiameterDegrees
		); 
	
}

FString FSunInfo::ToString() const
{
	return FString::Printf(TEXT(
			"RightAscensionHours: %s\n"
			"Declination: %s\n"
			),
			*UCelestialMaths::Conv_RightAscensionToString(RA),
			*UCelestialMaths::Conv_DeclinationToString(DEC)
		);
}


FString FStarInfo::ToString() const
{
	return FString::Printf(TEXT(
			"Name: %s\n"
			"RightAscensionHours: %s\n"
			"Declination: %s\n"
			"Distance: %.0f PC\n"
			"Magnitude: %.2f\n"
			),
			*Name,
			*UCelestialMaths::Conv_RightAscensionToString(RA),
			*UCelestialMaths::Conv_DeclinationToString(DEC),
			DistanceInPC,
			Magnitude
		);
	
}
