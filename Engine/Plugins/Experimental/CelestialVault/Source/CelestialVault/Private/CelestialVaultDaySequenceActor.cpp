// Copyright Epic Games, Inc. All Rights Reserved.

#include "CelestialVaultDaySequenceActor.h"

// Components
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Components/StaticMeshComponent.h"

// UE Objects
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"
#include "DaySequenceSubsystem.h"
#include "DaySequenceCollectionAsset.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Curves/CurveFloat.h"

// Celestial Objects
#include "CelestialMaths.h"
#include "CelestialDataTypes.h"
#include "CelestialVault.h"

#if CELESTIAL_VAULT_ENABLE_DRAW_DEBUG

#include "Engine/Engine.h"
#include "Debug/DebugDrawService.h"
#include "SceneView.h"
#include "Engine/Canvas.h"

// Celestial Vault Global ShowFlag
TCustomShowFlag<EShowFlagShippingValue::Dynamic> CelestialVaultCustomShowFlag(
	TEXT("CelestialVault"),
	false,
	EShowFlagGroup::SFG_Visualize,
	NSLOCTEXT("ShowFlagDisplayName", "CelestialVault", "Celestial Vault")
);
#endif

#define UE_ONE_KILOMETER 100000.0

// Sets default values
ACelestialVaultDaySequenceActor::ACelestialVaultDaySequenceActor(const FObjectInitializer& Init)
: Super(Init)
{
	ExponentialHeightFogComponent = CreateOptionalDefaultSubobject<UExponentialHeightFogComponent>(TEXT("ExponentialHeightFog"));
	ExponentialHeightFogComponent->SetupAttachment(RootComponent);
	ExponentialHeightFogComponent->bEnableVolumetricFog = true;

	static ConstructorHelpers::FObjectFinder<UCurveFloat> HighlightContrastCurve(TEXT("/CelestialVault/Data/CF_CelestialHighlightContrastCurve.CF_CelestialHighlightContrastCurve"));
	GlobalPostProcessVolume = CreateOptionalDefaultSubobject<UPostProcessComponent>(TEXT("GlobalPostProcessVolume"));
	GlobalPostProcessVolume->SetupAttachment(RootComponent);
	GlobalPostProcessVolume->Settings.bOverride_AutoExposureMinBrightness = true;
	GlobalPostProcessVolume->Settings.AutoExposureMinBrightness = -0.5f;
	GlobalPostProcessVolume->Settings.bOverride_LocalExposureHighlightContrastCurve = true;
	GlobalPostProcessVolume->Settings.LocalExposureHighlightContrastCurve = HighlightContrastCurve.Object;
	GlobalPostProcessVolume->Settings.bOverride_LocalExposureDetailStrength = true;
	GlobalPostProcessVolume->Settings.LocalExposureDetailStrength = 1.2f;
	GlobalPostProcessVolume->Settings.bOverride_LocalExposureBlurredLuminanceBlend = true;
	GlobalPostProcessVolume->Settings.LocalExposureBlurredLuminanceBlend = 0.4f;
	
	// Components Attached to Root
	SkyLightComponent = CreateDefaultSubobject<USkyLightComponent>(TEXT("Sky Light"));
	SkyLightComponent->SetupAttachment(RootComponent);
	SkyLightComponent->bRealTimeCapture = true;
	SkyLightComponent->bLowerHemisphereIsBlack = false;

	VolumetricCloudComponent = CreateOptionalDefaultSubobject<UVolumetricCloudComponent>(TEXT("Volumetric Cloud"));
	VolumetricCloudComponent->SetupAttachment(RootComponent);
	if (!IsTemplate())
	{
		// We don't want to load this material for the CDO as it will hold on to it forever and it is quite a large asset.
		static ConstructorHelpers::FObjectFinder<UMaterialInterface> VolumetricCloudDefaultMaterialRef(TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst.m_SimpleVolumetricCloud_Inst"));
		VolumetricCloudComponent->SetMaterial(VolumetricCloudDefaultMaterialRef.Object);
	}

	NorthOffsetComponent = CreateDefaultSubobject<USceneComponent>(TEXT("North Offset Transform"));
	NorthOffsetComponent->SetupAttachment(RootComponent);

	// Add an editor-only compass to visualize the North Offset
	CompassComponent = CreateOptionalDefaultSubobject<UStaticMeshComponent>(TEXT("Compass"));
	CompassComponent->SetupAttachment(NorthOffsetComponent);
	CompassComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	CompassComponent->SetGenerateOverlapEvents(false);
	CompassComponent->SetCastShadow(false);
	CompassComponent->SetAffectDynamicIndirectLighting(false);
	CompassComponent->SetCanEverAffectNavigation(false);
	CompassComponent->bIsEditorOnly = true;
	CompassComponent->SetHiddenInGame(true);
	if (!IsTemplate())
	{
		static ConstructorHelpers::FObjectFinder<UStaticMesh> CompassDefaultMesh(TEXT("/CelestialVault/Editor/SM_Compass.SM_Compass"));
		CompassComponent->SetStaticMesh(CompassDefaultMesh.Object);
	}
	
	PlanetCenterComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Planet Center Transform"));
	PlanetCenterComponent->SetupAttachment(NorthOffsetComponent);
	
	// Components Attached to Planet Center
	SkyAtmosphereComponent = CreateDefaultSubobject<USkyAtmosphereComponent>(TEXT("Sky Atmosphere"));
	SkyAtmosphereComponent->SetupAttachment(PlanetCenterComponent);
	SkyAtmosphereComponent->TransformMode = ESkyAtmosphereTransformMode::PlanetCenterAtComponentTransform;


	// Rotating Celestial Vault 
	CelestialVaultComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Rotating Celestial Vault"));
	CelestialVaultComponent->SetupAttachment(PlanetCenterComponent);

	// Components attached to the Celestial Vaul
	
	// Deep Sky background
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SkySphereDefaultMesh(TEXT("/CelestialVault/Meshes/SM_CelestialVault.SM_CelestialVault"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> SkySphereDefaultMaterial(TEXT("/CelestialVault/Materials/MI_CelestialVault.MI_CelestialVault"));
	DeepSkyComponent = CreateOptionalDefaultSubobject<UStaticMeshComponent>(TEXT("Deep Sky"));
	DeepSkyComponent->SetupAttachment(CelestialVaultComponent);
	DeepSkyComponent->SetStaticMesh(SkySphereDefaultMesh.Object);
	DeepSkyComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	DeepSkyComponent->SetGenerateOverlapEvents(false);
	DeepSkyComponent->SetCastShadow(false);
	DeepSkyComponent->SetAffectDynamicIndirectLighting(false);
	DeepSkyComponent->SetCanEverAffectNavigation(false);
	DeepSkyComponent->SetMaterial(0, SkySphereDefaultMaterial.Object.Get());
	DeepSkyComponent->SetRelativeScale3D(FVector(CelestialVaultDistance*1000.0));

	// Stars ISM
	static ConstructorHelpers::FObjectFinder<UStaticMesh> PlaneXMesh(TEXT("/CelestialVault/Meshes/SM_Plane_FacingX.SM_Plane_FacingX"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> StarsDefaultMaterial(TEXT("/CelestialVault/Materials/MI_Stars.MI_Stars"));
	StarsComponent = CreateOptionalDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Stars"));
	StarsComponent->SetupAttachment(CelestialVaultComponent);
	StarsComponent->SetStaticMesh(PlaneXMesh.Object);
	StarsComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	StarsComponent->SetGenerateOverlapEvents(false);
	StarsComponent->SetCastShadow(false);
	StarsComponent->SetAffectDynamicIndirectLighting(false);
	StarsComponent->SetCanEverAffectNavigation(false);
	StarsComponent->SetMaterial(0, StarsDefaultMaterial.Object);

	// Planets ISM
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> PlanetsDefaultMaterial(TEXT("/CelestialVault/Materials/MI_SolarSystemPlanets.MI_SolarSystemPlanets"));
	PlanetsComponent = CreateOptionalDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Planets"));
	PlanetsComponent->SetupAttachment(CelestialVaultComponent);
	PlanetsComponent->SetStaticMesh(PlaneXMesh.Object);
	PlanetsComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PlanetsComponent->SetGenerateOverlapEvents(false);
	PlanetsComponent->SetCastShadow(false);
	PlanetsComponent->SetAffectDynamicIndirectLighting(false);
	PlanetsComponent->SetCanEverAffectNavigation(false);
	PlanetsComponent->SetMaterial(0, PlanetsDefaultMaterial.Object);

	// Moon - Disc
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> MoonDiscDefaultMaterial(TEXT("/CelestialVault/Materials/MI_Moon.MI_Moon"));
	MoonDiscComponent = CreateOptionalDefaultSubobject<UStaticMeshComponent>(TEXT("Moon Disk"));
	MoonDiscComponent->SetupAttachment(CelestialVaultComponent);
	MoonDiscComponent->SetStaticMesh(PlaneXMesh.Object);
	MoonDiscComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	MoonDiscComponent->SetGenerateOverlapEvents(false);
	MoonDiscComponent->SetCastShadow(true); // Eclipses?
	MoonDiscComponent->SetAffectDynamicIndirectLighting(false);
	MoonDiscComponent->SetCanEverAffectNavigation(false);
	MoonDiscComponent->SetMaterial(0, MoonDiscDefaultMaterial.Object.Get());
	

	// Moon - Light
	MoonLightComponent = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("Moon Light"));
	MoonLightComponent->SetupAttachment(CelestialVaultComponent);
	MoonLightComponent->SetAtmosphereSunLightIndex(1);	// Make Moon the secondary directional light that contributes to the sky atmosphere.
	MoonLightComponent->SetForwardShadingPriority(0); // Give Moon forward shading priority.
	MoonLightComponent->SetIntensity(MoonLightIntensity);
	MoonLightComponent->SetUseTemperature(true);
	MoonLightComponent->SetTemperature(9000.f);
	MoonLightComponent->SetWorldRotation(FRotator(-45.f, 0.0f, 0.0f));
	MoonLightComponent->bCastCloudShadows = true; // Otherwise we still have hard shadows with an overcast sky 
	
	// Attach the sunlight relative to the rotating Vault
	SunLightComponent = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("Sun Light"));
	SunLightComponent->SetupAttachment(CelestialVaultComponent);
	SunLightComponent->SetAtmosphereSunLightIndex(0);	// Make Sun the first directional light that contributes to the sky atmosphere.
	SunLightComponent->SetForwardShadingPriority(1);   // Give Sun forward shading priority.
	SunLightComponent->SetIntensity(SunLightIntensity);
	SunLightComponent->bCastCloudShadows = true; // Otherwise we still have hard shadows with an overcast sky
	
	// Sequence and Data Assets
	if (!IsTemplate())
	{
		// Override the default collection (which animates the moon and sky material)
		static ConstructorHelpers::FObjectFinder<UDaySequenceCollectionAsset> DefaultCollection(TEXT("/CelestialVault/DSCA_CelestialVault.DSCA_CelestialVault"));
		DaySequenceCollections.Add(DefaultCollection.Object.Get());

		static ConstructorHelpers::FObjectFinder<UDataTable> DefaultStarsCatalog(TEXT("/CelestialVault/Data/DT_HYGCatalog_10K.DT_HYGCatalog_10K"));
		CelestialStarCatalog = DefaultStarsCatalog.Object.Get();

		static ConstructorHelpers::FObjectFinder<UDataTable> DefaultPlanetaryBodiesCatalog(TEXT("/CelestialVault/Data/DT_SolarSystemPlanets.DT_SolarSystemPlanets"));
		PlanetsCatalog = DefaultPlanetaryBodiesCatalog.Object.Get();
	}
}

bool ACelestialVaultDaySequenceActor::IsDaylightSavingsNow() const
{
	return UDaylightSavings::IsDaylightSavings(GetDateAndTime(), DaylightSavingsMode, Latitude, DaylightSavingsStart, DaylightSavingsEnd, DaylightSavingsSwitchHour);
}

bool ACelestialVaultDaySequenceActor::IsDaylightSavingsAtTimeOfDay(double TimeOfDay) const
{
	FDateTime Date = GetDate();
	FTimespan ElapsedTimeOfDay = FTimespan::FromHours(TimeOfDay);
	return UDaylightSavings::IsDaylightSavings(Date + ElapsedTimeOfDay, DaylightSavingsMode, Latitude, DaylightSavingsStart, DaylightSavingsEnd, DaylightSavingsSwitchHour);
}

//////// Protected Functions

void ACelestialVaultDaySequenceActor::BeginPlay()
{
	Super::BeginPlay();

	// We don't inherit from a BaseDaySequenceActor (not the same components), so we need to register ourselves
	if (const UWorld* World = GetWorld())
	{
		if (UDaySequenceSubsystem* DaySequenceSubsystem = World->GetSubsystem<UDaySequenceSubsystem>())
		{
			DaySequenceSubsystem->SetDaySequenceActor(this);
		}

		//RebuildAll(); // TODO - is it needed? 
	}
}

void ACelestialVaultDaySequenceActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	// We don't inherit from a BaseDaySequenceActor (not the same components), so we need to register ourselves
	if (const UWorld* World = GetWorld())
	{
		if (UDaySequenceSubsystem* DaySequenceSubsystem = World->GetSubsystem<UDaySequenceSubsystem>())
		{
			if (DaySequenceSubsystem->GetDaySequenceActor(/* bFindFallbackOnNull */ false) != this)
			{
				DaySequenceSubsystem->SetDaySequenceActor(this);
			}
		}

		// Replace the Moon Material with a MID
		if (MoonDiscComponent)
		{
			UMaterialInstanceDynamic * MoonDiscMaterial = Cast<UMaterialInstanceDynamic>(MoonDiscComponent->GetMaterial(0));
			if (!MoonDiscMaterial)
			{
				MoonDiscMaterial = MoonDiscComponent->CreateAndSetMaterialInstanceDynamic(0); // Make the material Dynamic to control the Phase
			}
			MoonDiscMaterial->SetScalarParameterValue(FName("MoonAge"), MoonAge);	
		}
		
		RebuildAll();  
	}
}

void ACelestialVaultDaySequenceActor::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();

#if CELESTIAL_VAULT_ENABLE_DRAW_DEBUG
	if (!DrawDebugDelegateHandle.IsValid())
	{
		DrawDebugDelegateHandle = UDebugDrawService::Register(*CelestialVaultSF, FDebugDrawDelegate::CreateUObject(this, &ACelestialVaultDaySequenceActor::DebugDrawCallback));
	}
#endif 
}

void ACelestialVaultDaySequenceActor::UnregisterAllComponents(bool bForReregister)
{
#if CELESTIAL_VAULT_ENABLE_DRAW_DEBUG
	if (DrawDebugDelegateHandle.IsValid())
	{
		UDebugDrawService::Unregister(DrawDebugDelegateHandle);
		DrawDebugDelegateHandle.Reset();
	}
#endif 	
	Super::UnregisterAllComponents(bForReregister);
}

#if CELESTIAL_VAULT_ENABLE_DRAW_DEBUG

void ACelestialVaultDaySequenceActor::DebugDrawCallback(UCanvas* Canvas, APlayerController* PC) const
{
	// Get the current editor view’s flags (pseudo; adapt to your context)
	const FEngineShowFlags& Flags = Canvas->SceneView->Family->EngineShowFlags;
	if (CelestialVaultCustomShowFlag.IsEnabled(Flags))
	{
		// Draw in Green
		Canvas->SetDrawColor(FColor::Green);

		// Build message string before displaying it at once
		FString DebugMessage;
		DebugMessage += FString("------ Celestial Vault ------\n");
		DebugMessage += FString("    -- Time -- \n");

		FDateTime LocalTime = GetDateAndTime();
		FDateTime UTCTime = UCelestialMaths::LocalTimeToUTCTime(LocalTime, GMT_TimeZone, IsDaylightSavingsNow());
		double JulianDate = UCelestialMaths::UTCDateTimeToJulianDate(UTCTime);
		double JulianCenturies = UCelestialMaths::JulianDateToJulianCenturies(JulianDate); 
		double GMST = UCelestialMaths::DateTimeToGreenwichMeanSiderealTime(UTCTime);
		double LMST = UCelestialMaths::LocalSideralTime(Longitude, GMST); // TODO /!\ ECEF

		 
		DebugMessage += FString::Printf(TEXT("    Local Time: %s"), *LocalTime.ToFormattedString(TEXT("%d %b %Y, %H:%M:%S"))) + LINE_TERMINATOR;
		DebugMessage += FString::Printf(TEXT("    UTC Time: %s"), *UTCTime.ToFormattedString(TEXT("%d %b %Y, %H:%M:%S"))) + LINE_TERMINATOR;
		DebugMessage += FString::Printf(TEXT("    Julian Date: %.5f"), JulianDate) + LINE_TERMINATOR;
		DebugMessage += FString::Printf(TEXT("    Julian Centuries: %.5f"), JulianCenturies) + LINE_TERMINATOR;
		DebugMessage += FString::Printf(TEXT("    Daylight Savings: %s"), IsDaylightSavingsNow() ? TEXT("Yes") : TEXT("No") ) + LINE_TERMINATOR;
		
	DebugMessage += FString::Printf(TEXT("    GMST at 0:00: %s (%.5f)°"), *UCelestialMaths::Conv_DegreesToHMSString(UCelestialMaths::ModPositive(GMST0_Unwrapped,360)), UCelestialMaths::ModPositive(GMST0_Unwrapped,360)) + LINE_TERMINATOR;
		DebugMessage += FString::Printf(TEXT("    GMST: %s (%.5f)°"), *UCelestialMaths::Conv_DegreesToHMSString(GMST), GMST) + LINE_TERMINATOR;
		DebugMessage += FString::Printf(TEXT("    LMST: %s (%.5f)°"), *UCelestialMaths::Conv_DegreesToHMSString(LMST), LMST) + LINE_TERMINATOR;

		// Sun and Moon Info
		DebugMessage += LINE_TERMINATOR;
		DebugMessage += FString("    -- Sun -- \n");
		FStellarBody SunAtTime = GetSun(JulianDate);
		DebugMessage += SunAtTime.ToString() + LINE_TERMINATOR;

		DebugMessage += FString("    -- Moon -- \n");
		FPlanetaryBody MoonAtTime = GetMoon(JulianDate);
		DebugMessage += Moon.ToString() + LINE_TERMINATOR;
		
		// Draw
		Canvas->DrawText(GetDefault<UEngine>()->GetMediumFont(), DebugMessage, 10, 10);
	}
}

#endif

//////// Public Functions
FDateTime ACelestialVaultDaySequenceActor::GetDate() const
{
	if (bUseCurrentDate)
	{
		return FDateTime::Now().GetDate();
	}

	int32 ClampedMonth = FMath::Clamp(static_cast<int>(Month), 1, 12);
	if ( Day > FDateTime::DaysInMonth(Year, ClampedMonth))
	{
		int32 ClampedDay = FDateTime::DaysInMonth(Year, ClampedMonth);
		UE_LOG(LogCelestialVault, Warning, TEXT("Day value (%d) over the number of days in month - Using %d instead"), Day, ClampedDay);
		return FDateTime(Year, ClampedMonth, ClampedDay, 0,0,0);
	}
		
	return FDateTime(Year, static_cast<int>(Month), Day, 0,0,0);
}

FDateTime ACelestialVaultDaySequenceActor::GetDateAndTime() const
{
	FDateTime Date = GetDate();
	FTimespan ElapsedTimeOfDay = FTimespan::FromHours(GetTimeOfDay());
	return Date + ElapsedTimeOfDay;
}

FStellarBody ACelestialVaultDaySequenceActor::GetSun(double JulianDate) const
{
	FStellarBody ResultSunInfo = UCelestialMaths::GetSunInformation(JulianDate, Latitude, Longitude);

	// Location
	FVector SunLocation = UCelestialMaths::RADECToXYZ_RH(ResultSunInfo.RA * 15.0, ResultSunInfo.DEC, UCelestialMaths::AstronomicalUnitsToMeters(ResultSunInfo.DistanceInAU) * 100); 
	SunLocation.Y *= -1.0; // Convert to UE Frame by inverting Y
	ResultSunInfo.UELocalTransform.SetLocation(SunLocation);
	ResultSunInfo.DirectionTowardEarth = (FVector::ZeroVector - SunLocation).GetSafeNormal();
	return ResultSunInfo;
}

FPlanetaryBody ACelestialVaultDaySequenceActor::GetMoon(double JulianDate) const
{
	double UEDistance = CelestialVaultDistance * UE_ONE_KILOMETER * MoonVaultPercentage / 100.0; 
	FPlanetaryBody ResultMoonInfo = GetPlanetaryBodyInfo(FPlanetaryBodyInputData::Moon, JulianDate);

	// Set the Moon specifics, and compute the Transform
	ResultMoonInfo.Age = UCelestialMaths::GetMoonNormalizedAgeSimple(JulianDate);;
	ResultMoonInfo.IlluminationPercentage = UCelestialMaths::GetIlluminationPercentage(ResultMoonInfo.Age);
	ResultMoonInfo.ComputeUELocalTransform();
	
	if (bManualControl) // Override 
	{
		// Phase/Age
		ResultMoonInfo.Age = MoonAge;
		ResultMoonInfo.IlluminationPercentage = UCelestialMaths::GetIlluminationPercentage(MoonAge);

		// Location
		FStellarBody SunInfoTemp = GetSun(JulianDate);
		ResultMoonInfo.RA = UCelestialMaths::ModPositive(SunInfoTemp.RA + MoonOffset_RA, 24.0);
		ResultMoonInfo.DEC = UCelestialMaths::ModPositive(SunInfoTemp.DEC + MoonOffset_DEC + 180.0, 360.0) - 180.0;
		// We changed the RA, so we need to update the transform
		ResultMoonInfo.ComputeUELocalTransform(MoonScale, UEDistance);
	}
	return ResultMoonInfo;
}

void ACelestialVaultDaySequenceActor::SetMoonDiscAge(float InMoonAge)
{
	if (MoonDiscComponent)
	{
		UMaterialInstanceDynamic * MoonDiscMaterial = Cast<UMaterialInstanceDynamic>(MoonDiscComponent->GetMaterial(0));
		if (MoonDiscMaterial)
		{
			MoonDiscMaterial->SetScalarParameterValue(FName("MoonAge"), InMoonAge);
		}
	}

	if (MoonLightComponent)
	{
		MoonLightComponent->SetIntensity(MoonLightIntensity * UCelestialMaths::GetIlluminationPercentage(InMoonAge));
	}
}

bool ACelestialVaultDaySequenceActor::GetClosestStar(FVector ObserverLocation, FVector LookupDirection, double ThresholdAngleDegrees, FStellarBody& FoundStarInfo, FTransform& StarTransform)
{
	StarTransform = FTransform::Identity;
	
	// We query only if we generated the StarInfo  
	if (!bKeepStarsInfo || !StarsComponent)
	{
		return false;
	}
	
	double CosThresholdAngle = FMath::Cos(FMath::DegreesToRadians(ThresholdAngleDegrees));
	LookupDirection.Normalize();
	double MinCos = -1.0;
	bool StarFound = false;
	
	FTransform StarsComponentTransform = StarsComponent->GetComponentTransform();
	for (FStellarBody StarInfo : Stars)
	{
		// We need to compute the world Transform for the body, because the celestial vault has rotated and the Body UE Transform is local to the Sky. 
		FTransform WorldTransform =  StarInfo.UELocalTransform * StarsComponentTransform;
			
		FVector DirectionToInstance = WorldTransform.GetLocation() - ObserverLocation;

		double CosDeltaAngle = FVector::DotProduct(LookupDirection, DirectionToInstance);
		if (CosDeltaAngle > CosThresholdAngle && CosDeltaAngle > MinCos)
		{
			// Inside the cone angle, and closer to latest
			MinCos = CosDeltaAngle;
			FoundStarInfo = StarInfo;
			StarTransform = WorldTransform;
			StarFound = true;
		}
	}

	return StarFound;
}

bool ACelestialVaultDaySequenceActor::GetClosestPlanetaryBody(FVector ObserverLocation, FVector LookupDirection, double ThresholdAngleDegrees, FPlanetaryBody& FoundPlanetaryBodyInfo, FTransform& BodyTransform)
{
	BodyTransform = FTransform::Identity;
	
	// We query only if we generated the Planet Info  
	if (!bKeepPlanetsInfos)
	{
		return false;
	}
	
	double CosThresholdAngle = FMath::Cos(FMath::DegreesToRadians(ThresholdAngleDegrees));
	LookupDirection.Normalize();
	double MinCos = -1.0;
	bool BodyFound = false;
	
	// Check for the moon first
	if (MoonDiscComponent)
	{
		// We need to use the ISM component and query the world transform because the celestial vault has rotated
		FVector MoonLocation = MoonDiscComponent->GetComponentLocation();
		FVector DirectionToMoon = MoonLocation - ObserverLocation;
		DirectionToMoon.Normalize();

		double CosDeltaAngle = FVector::DotProduct(LookupDirection, DirectionToMoon);
		if (CosDeltaAngle > CosThresholdAngle && CosDeltaAngle > MinCos)
		{
			// Inside the cone angle. At least we have found the moon. 
			MinCos = CosDeltaAngle;
			BodyTransform = MoonDiscComponent->GetComponentTransform();
			FoundPlanetaryBodyInfo = Moon;
			BodyFound = true;
		}
	}

	// Check for planets now
	if (PlanetsComponent)
	{
		FTransform PlanetComponentTransform = PlanetsComponent->GetComponentTransform();
		for (FPlanetaryBody BodyInfo : Planets)
		{
			// We need to compute the world Transform for the body, because the celestial vault has rotated and the Body UE Transform is local to the Sky. 
			FTransform WorldTransform = BodyInfo.UELocalTransform * PlanetComponentTransform;

			FVector DirectionToInstance = WorldTransform.GetLocation() - ObserverLocation;
			DirectionToInstance.Normalize();

			double CosDeltaAngle = FVector::DotProduct(LookupDirection, DirectionToInstance);
			if (CosDeltaAngle > CosThresholdAngle && CosDeltaAngle > MinCos)
			{
				// Inside the cone angle, and closer to latest found body
				MinCos = CosDeltaAngle;
				FoundPlanetaryBodyInfo = BodyInfo;
				BodyTransform = WorldTransform;
				BodyFound = true;
			}
		}
	}

	return BodyFound;
}

bool ACelestialVaultDaySequenceActor::GetPlanetaryBodyByVSOP87Type(EVSOP87BodyType VSOP87Type, FPlanetaryBody& FoundPlanetaryBodyInfo, FTransform& BodyTransform)
{
	BodyTransform = FTransform::Identity;
	
	// We query only if we generated the Planets Info  
	if (!bKeepPlanetsInfos)
	{
		return false;
	}
	
	if (VSOP87Type == EVSOP87BodyType::Moon && MoonDiscComponent) 
	{
		BodyTransform = MoonDiscComponent->GetComponentTransform();
		FoundPlanetaryBodyInfo = Moon;
		return true;
	}
	else
	{
		for (FPlanetaryBody PlanetaryBodyInfo : Planets)
		{
			if (PlanetaryBodyInfo.VSOP87BodyType == VSOP87Type)
			{
				FoundPlanetaryBodyInfo = PlanetaryBodyInfo;
				return true;
			}
		}	
	}
	return false;
}

double ACelestialVaultDaySequenceActor::GetCelestialVaultAngle(double TimeOfDay) const
{
	// In order to animate the Celestial vault rotation, we'll use the GMST. But if we modulate the GMST angle, we'll have the 360->0 problem.
	// We want a value without that problem, but we can't trick using a monotonically increasing value, because when DST changes, it's like if the GMST was going backwards at the DST switch hour. 
	// Therefore, we keep trace of and "absolute/unwrapped" GMST0, and substract it from the GMST "absolute/unwrapped".
	// In order to still have the proper GMST rotation at the beginning, we modulate it as a start reference.  
	FDateTime LocalTime = GetDate() + FTimespan::FromHours(TimeOfDay);
	FDateTime UTCTime = UCelestialMaths::LocalTimeToUTCTime(LocalTime, GMT_TimeZone, IsDaylightSavingsAtTimeOfDay(TimeOfDay));
	return UCelestialMaths::ModPositive(GMST0_Unwrapped, 360) + UCelestialMaths::DateTimeToGreenwichMeanSiderealTimeUnwrapped(UTCTime) - GMST0_Unwrapped;
}

#if WITH_EDITOR

void ACelestialVaultDaySequenceActor::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	//Get the name of the property that was changed  
	FName PropertyName = (PropertyChangedEvent.Property != nullptr) ? PropertyChangedEvent.Property->GetFName() : NAME_None;

	bool bBuildAll = false;
	bool bBuildStars = false;
	bool bBuildPlanetaryBodies = false;
	bool bRebuildSequence = false;

	// Geometry properties
	if (PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, CelestialVaultDistance) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, StarsVaultPercentage) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, PlanetsVaultPercentage) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, MoonVaultPercentage))
	{
		if (DeepSkyComponent)
		{
			DeepSkyComponent->SetRelativeScale3D(FVector(CelestialVaultDistance*1000.0));	
		}
		
		// TODO UpdateGeoReferencing();

		bBuildAll |= true;
		bRebuildSequence = true;
	}

	// North Offset
	if (PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, NorthOffset))
	{
		if (NorthOffsetComponent)
		{
			NorthOffsetComponent->SetRelativeRotation(FRotator(0, NorthOffset, 0));
		}
	}
		
	
	// Time properties
	if (PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, bUseCurrentDate) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, Year) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, Month) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, Day) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, GMT_TimeZone) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, Latitude) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, Longitude))
	{
		// DateTime has changed, we need to update the Reference CelestialVault Angle.
		FDateTime LocalTime0 = GetDate();
		FDateTime UTCTime0 = UCelestialMaths::LocalTimeToUTCTime(LocalTime0, GMT_TimeZone, IsDaylightSavingsAtTimeOfDay(0));
		GMST0_Unwrapped = UCelestialMaths::DateTimeToGreenwichMeanSiderealTimeUnwrapped(UTCTime0);
		
		CelestialVaultComponent->SetRelativeRotation( FRotator(0.0, UCelestialMaths::ModPositive(GMST0_Unwrapped, 360), 0.0) );

		UpdatePlanetCenter();
		
		bBuildAll = true;
		bRebuildSequence = true;
	}

	// Properties impacting the Stars
	if (PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, CelestialStarCatalog) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, FictionalStarCatalog) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, MaxVisibleMagnitude) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, bKeepStarsInfo))
	{
		bBuildStars |= true;
		bRebuildSequence = true;
	}

	// Properties impacting the Planetary Bodies
	if (PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, PlanetsCatalog) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, PlanetsScale) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, bKeepPlanetsInfos) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, MoonScale)||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, bManualControl)||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, MoonAge) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, MoonLightIntensity) || 
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, SunLightIntensity) || 
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, MoonOffset_RA) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(ACelestialVaultDaySequenceActor, MoonOffset_DEC))
	{
		bBuildPlanetaryBodies |= true;
		bRebuildSequence = true;
	}
	
	if (bBuildAll || bBuildStars)
	{
		InitStars();
	}

	if (bBuildAll || bBuildPlanetaryBodies)
	{
		InitPlanetaryBodies();
	}

	if (bRebuildSequence)
	{
		RootSequence = nullptr;
		UpdateRootSequence();
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);
}


void ACelestialVaultDaySequenceActor::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	Super::PostEditChangeChainProperty(PropertyChangedEvent);

	// Check the Validity of Daylight Savings Dates
	if (FProperty* MemberProperty = PropertyChangedEvent.PropertyChain.GetHead()->GetValue()) // The Struct property that has changed is the Head of the Chain
	{
		// Is it a FDaylightSavingsRule property that changed? 
		FStructProperty* StructProperty = CastField<FStructProperty>(MemberProperty);
		if (StructProperty && StructProperty->Struct == FDaylightSavingsRule::StaticStruct())
		{
			// Now, check which property of this DaylightSavingsRule has changed
			if (FProperty* InnerProperty = PropertyChangedEvent.PropertyChain.GetTail()->GetValue())
			{
				const FName PropName = InnerProperty->GetFName();

				// Validate only if Fixed-Day related properties changed
				if (PropName == GET_MEMBER_NAME_CHECKED(FDaylightSavingsRule, DayOfMonth) ||
					PropName == GET_MEMBER_NAME_CHECKED(FDaylightSavingsRule, Month))
				{
					if (FDaylightSavingsRule* DaylightSavingsRule = StructProperty->ContainerPtrToValuePtr<FDaylightSavingsRule>(this))
					{
						DaylightSavingsRule->ClampToValidDate(Year);
					}
				}
			}
		}
	}
}
#endif

//////// Private  Functions

void ACelestialVaultDaySequenceActor::InitStars() 
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ACelestialVaultDaySequenceActor::InitStars);
	
	if (StarsComponent)
	{
		StarsComponent->ClearInstances();
		StarsComponent->SetNumCustomDataFloats(4);
		Stars.Empty();
		
		// Check for the Catalog
		if (!CelestialStarCatalog && !FictionalStarCatalog)
		{
			UE_LOG(LogCelestialVault, Warning, TEXT("Please define at least a Celestial or Fictional StarCatalog"));
			return;
		}

		if (CelestialStarCatalog)
		{
			// Check for the Catalog Data types
			const UScriptStruct* CelestialStarCatalogRowStruct = CelestialStarCatalog->GetRowStruct();
			if (CelestialStarCatalogRowStruct != FCelestialStarInputData::StaticStruct())
			{
				UE_LOG(LogCelestialVault, Warning, TEXT("Invalid DataTable row structure for CelestialStarCatalog! It should be of type %s"), *FCelestialStarInputData::StaticStruct()->GetName() );
			}
			else
			{
				// Generate Celestial Stars
				CelestialStarCatalog->ForeachRow<FCelestialStarInputData>("AEarthDaySequenceActor::InitStars", [&](const FName& Key, const FCelestialStarInputData& CelestialStarInputData)
					{
						if (CelestialStarInputData.Magnitude <= MaxVisibleMagnitude)
						{
							// Location - Convert to UE Left-handed Frame (Invert the Y coordinate)
							FVector StarLocation = UCelestialMaths::RADECToXYZ_RH(CelestialStarInputData.RA * 15.0, CelestialStarInputData.DEC, CelestialVaultDistance * 1000.0 * StarsVaultPercentage / 100.0) *  FVector(100.0, -100.0, 100.0);

							// Color
							FLinearColor StarColor = UCelestialMaths::BVtoLinearColor(CelestialStarInputData.ColorIndex);

							// Create ISM instance
							int32 NewIndex = StarsComponent->AddInstance(FTransform(StarLocation), false);
							TArray<float> NewCustomData;
							NewCustomData.Add(StarColor.R);
							NewCustomData.Add(StarColor.G);
							NewCustomData.Add(StarColor.B);
							NewCustomData.Add(CelestialStarInputData.Magnitude);
							StarsComponent->SetCustomData(NewIndex, NewCustomData);

							// Keep trace of the Star Information for further runtime queries					
							if (bKeepStarsInfo)
							{
								FStellarBody StarInfo;
								StarInfo.RA = CelestialStarInputData.RA;
								StarInfo.DEC = CelestialStarInputData.DEC;
								StarInfo.DistanceInAU = UCelestialMaths::ParsecsToAstronomicalUnits(CelestialStarInputData.DistanceInPC);
								StarInfo.Name = CelestialStarInputData.Name;
								StarInfo.Magnitude = CelestialStarInputData.Magnitude;
								StarInfo.Color = StarColor;
								StarInfo.HipparcosID = CelestialStarInputData.HipparcosID;
								StarInfo.HenryDraperID = CelestialStarInputData.HenryDraperID;
								StarInfo.YaleBrightStarID = CelestialStarInputData.YaleBrightStarID;
								StarInfo.ColorIndex = CelestialStarInputData.ColorIndex;

								double UEBodyDistance = CelestialVaultDistance * UE_ONE_KILOMETER * StarsVaultPercentage / 100.0;
								StarInfo.ComputeUELocalTransform(1.0f, UEBodyDistance);
								// Maybe add other computed values here... 
								Stars.Add(StarInfo);
							}
						}
					}
				);
			}
		}

		if (FictionalStarCatalog)
		{
			const UScriptStruct* FictionalStarCatalogRowStruct = FictionalStarCatalog->GetRowStruct();
			if (FictionalStarCatalogRowStruct != FStarInputData::StaticStruct())
			{
				UE_LOG(LogCelestialVault, Warning, TEXT("Invalid DataTable row structure for FictionalStarCatalog! It should be of type %s"), *FStarInputData::StaticStruct()->GetName() );
			}
			else
			{
				// Generate Fictional Stars
				FictionalStarCatalog->ForeachRow<FStarInputData>("AEarthDaySequenceActor::InitStars / Fictional", [&](const FName& Key, const FStarInputData& StarInputData)
					{
						if (StarInputData.Magnitude <= MaxVisibleMagnitude)
						{
							// Location - Convert to UE Left-handed Frame (Invert the Y coordinate)
							FVector StarLocation = UCelestialMaths::RADECToXYZ_RH(StarInputData.RA * 15.0, StarInputData.DEC, CelestialVaultDistance * 1000.0 * StarsVaultPercentage / 100.0) * FVector(100.0, -100.0, 100.0);

							// Color
							FLinearColor StarColor = StarInputData.Color;

							// Create ISM instance
							int32 NewIndex = StarsComponent->AddInstance(FTransform(StarLocation), false);
							TArray<float> NewCustomData;
							NewCustomData.Add(StarColor.R);
							NewCustomData.Add(StarColor.G);
							NewCustomData.Add(StarColor.B);
							NewCustomData.Add(StarInputData.Magnitude);
							StarsComponent->SetCustomData(NewIndex, NewCustomData);

							// Keep trace of the Star Information for further runtime queries					
							if (bKeepStarsInfo)
							{
								FStellarBody StarInfo;
								StarInfo.RA = StarInputData.RA;
								StarInfo.DEC = StarInputData.DEC;
								StarInfo.DistanceInAU = UCelestialMaths::ParsecsToAstronomicalUnits(StarInputData.DistanceInPC);
								StarInfo.Name = StarInputData.Name;
								StarInfo.Magnitude = StarInputData.Magnitude;
								StarInfo.Color = StarColor;
								StarInfo.ComputeUELocalTransform();
								Stars.Add(StarInfo);
							}
						}
					}
				);
			}
		}
		
		UE_LOG(LogCelestialVault, Verbose, TEXT("%d Stars added "), StarsComponent->GetInstanceCount());
		StarsComponent->MarkRenderInstancesDirty();
	}		
}

void ACelestialVaultDaySequenceActor::InitPlanetaryBodies()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ACelestialVaultDaySequenceActor::InitPlanetaryBodies);
	
	// Get the proper Julian day, at Midnight... The Daysequence will rotate the sky vault later 
	FDateTime LocalTime0 = GetDate();
	FDateTime UTCTime0 = UCelestialMaths::LocalTimeToUTCTime(LocalTime0, GMT_TimeZone, IsDaylightSavingsNow());
	double JulianDay = UCelestialMaths::UTCDateTimeToJulianDate(UTCTime0);

	// Init the sun
	Sun = GetSun(JulianDay);
	
	// Init the Moon
	if (MoonDiscComponent)
	{
		// We don't want to use the GetMoonTransform function here because we also want to keep the Moon information for the day.
		// It has a pitfall because the Moon information will not be adjusted to the current TOD, but that doesn't prevent anyone for doing a manuel query at some point
		Moon = GetMoon(JulianDay);
		SetMoonDiscAge(Moon.Age);
		MoonDiscComponent->SetRelativeTransform(Moon.UELocalTransform);
	}
	
	// Init the Planets from the catalog
	if (PlanetsComponent)
	{
		PlanetsComponent->ClearInstances();
		PlanetsComponent->SetNumCustomDataFloats(2);
		Planets.Empty();

		// Safety check on Catalog Data
		if (!PlanetsCatalog)
		{
			UE_LOG(LogCelestialVault, Warning, TEXT("PlanetaryBodiesCatalog is null!"));
			return;
		}

		const UScriptStruct* RowStruct = PlanetsCatalog->GetRowStruct();
		if (RowStruct != FPlanetaryBodyInputData::StaticStruct() )
		{
			UE_LOG(LogCelestialVault, Warning, TEXT("Invalid DataTable row structure for the Planetary Bodies Catalog! It should be of type %s"), *FPlanetaryBodyInputData::StaticStruct()->GetName() );
			return;
		}

		// Init from the DataTable
		PlanetsCatalog->ForeachRow<FPlanetaryBodyInputData>("AEarthDaySequenceActor::InitPlanetaryBodies", [&](const FName& Key, const FPlanetaryBodyInputData& InputPlanetaryBody)
			{
				double UEBodyDistance = CelestialVaultDistance * UE_ONE_KILOMETER * PlanetsVaultPercentage / 100.0;
				FPlanetaryBody BodyInfo = GetPlanetaryBodyInfo(InputPlanetaryBody, JulianDay);
				// Compute the Transform
				BodyInfo.ComputeUELocalTransform(PlanetsScale, UEBodyDistance);
			
				// Add the new ISM Instance
				int32 NewIndex = PlanetsComponent->AddInstance(BodyInfo.UELocalTransform);
			
				// Add the Custom data (column index to sample the planets atlas texture)
				TArray<float> NewCustomData;
				NewCustomData.Add(InputPlanetaryBody.TextureColumnIndex);
				NewCustomData.Add(BodyInfo.Magnitude);
				PlanetsComponent->SetCustomData(NewIndex, NewCustomData);

				// Keep trace of the PlanetaryBody for further queries (the Datatable is readonly, so store in another object)
				if (bKeepPlanetsInfos)
				{
					Planets.Add(BodyInfo);	
				}
			}
		);
		PlanetsComponent->MarkRenderInstancesDirty();
	}
}

FPlanetaryBody ACelestialVaultDaySequenceActor::GetPlanetaryBodyInfo(const FPlanetaryBodyInputData& InputPlanetaryBody, double JulianDay) const
{
	FPlanetaryBody BodyInfo;
	BodyInfo.OrbitType = InputPlanetaryBody.OrbitType;
	BodyInfo.Name = InputPlanetaryBody.Name;
	BodyInfo.Radius = InputPlanetaryBody.Radius;

	// Compute location	
	double RAJ2000Hours, DECJ2000Degrees, RAHours, DECDegrees, DistanceToEarthAU, DistanceToSunAU, DistanceEarthToSunAU;
	
	UCelestialMaths::GetBodyCelestialCoordinatesAU(JulianDay, InputPlanetaryBody.VSOP87BodyType, Latitude, Longitude, RAJ2000Hours, DECJ2000Degrees,RAHours, DECDegrees, DistanceToEarthAU, DistanceToSunAU, DistanceEarthToSunAU);
	BodyInfo.RAJ2000 = RAJ2000Hours;
	BodyInfo.DECJ2000 = DECJ2000Degrees;
	BodyInfo.RA = RAHours;
	BodyInfo.DEC = DECDegrees;
	BodyInfo.DistanceInAU = DistanceToEarthAU;

	// Compute Magnitude
	double Phase; // TODO - Check the PhaseAngle Computations. 
	BodyInfo.Magnitude = UCelestialMaths::GetPlanetaryBodyMagnitude(InputPlanetaryBody.VSOP87BodyType, DistanceToEarthAU, DistanceToSunAU, DistanceEarthToSunAU, Phase);
	BodyInfo.Age = Phase;
	
	// Compute the True and the Scaled apparent Diameters
	BodyInfo.ApparentDiameterDegrees = FMath::RadiansToDegrees(FMath::Atan2(InputPlanetaryBody.Radius * 1000.0, UCelestialMaths::AstronomicalUnitsToMeters(DistanceToEarthAU)) * 2.0);
	return BodyInfo;
}

void ACelestialVaultDaySequenceActor::UpdatePlanetCenter()
{
	// Get the transformation in proper UE Frame units, and set it to the Component 
	PlanetCenterTransform = UCelestialMaths::GetEarthCenterTransformUEFrame(Latitude, Longitude, 0);
	PlanetCenterComponent->SetWorldTransform(PlanetCenterTransform);

	// Adjust the SkyAtmosphere to the new radius
	double Radius = PlanetCenterTransform.GetLocation().Length();
	SkyAtmosphereComponent->SetBottomRadius(Radius / UE_ONE_KILOMETER);
}

void ACelestialVaultDaySequenceActor::RebuildAll()
{
	if (const UWorld* World = GetWorld())
	{
		// Make sure the actor is properly located at the Origin
		SetActorTransform(FTransform::Identity);
		
		// DateTime has changed, we need to update the Reference CelestialVault Angle.
		FDateTime LocalTime0 = GetDate();
		FDateTime UTCTime0 = UCelestialMaths::LocalTimeToUTCTime(LocalTime0, GMT_TimeZone, IsDaylightSavingsAtTimeOfDay(0));
		GMST0_Unwrapped = UCelestialMaths::DateTimeToGreenwichMeanSiderealTimeUnwrapped(UTCTime0);
		
		CelestialVaultComponent->SetRelativeRotation( FRotator(0.0, UCelestialMaths::ModPositive(GMST0_Unwrapped, 360.0), 0.0) );

		UpdatePlanetCenter();

		// Rebuild Sky and Sequence
		InitStars();
		InitPlanetaryBodies();
	}
}
