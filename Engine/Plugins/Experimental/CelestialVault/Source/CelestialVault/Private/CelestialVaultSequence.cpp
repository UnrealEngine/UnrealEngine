// Copyright Epic Games, Inc. All Rights Reserved.


#include "CelestialVaultSequence.h"

#include "CelestialMaths.h"
#include "CelestialVault.h"
#include "CelestialVaultDaySequenceActor.h"

#include "Components/StaticMeshComponent.h"
#include "Components/DirectionalLightComponent.h"


void FCelestialVaultSequence::BuildSequence(UProceduralDaySequenceBuilder* InBuilder)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FCelestialVaultSequence::BuildSequence);
	
	ACelestialVaultDaySequenceActor* EarthDaySequenceActor = Cast<ACelestialVaultDaySequenceActor>(WeakTargetActor.Get());
	if (!EarthDaySequenceActor)
	{
		UE_LOG(LogCelestialVault, Warning, TEXT("This ProceduralDaySequence applies only on ACelestialVaultDaySequenceActor"));
		return;
	}

	// Use the reference time for Midnight, and build the keys from here
	FDateTime LocalTimeMidnight = EarthDaySequenceActor->GetDate();

	
	// Create the Celestial Vault Animation
	if (USceneComponent* CelestialVaultComponent = EarthDaySequenceActor->CelestialVaultComponent)
	{
		InBuilder->SetActiveBoundObject(CelestialVaultComponent);

		const double NormalizedTimeIncrement = 1.0 / FMath::Max(static_cast<signed>(KeyCount) - 1 , 1);
		
		
		// Check for DaylightSavingsEnd year. 
		int32 EndTimeYear = EarthDaySequenceActor->Year;
		if ( EarthDaySequenceActor->DaylightSavingsMode == EDaylightSavingsMode::Southern ||
			(EarthDaySequenceActor->DaylightSavingsMode == EDaylightSavingsMode::Latitude && EarthDaySequenceActor->Latitude < 0))
		{
			EndTimeYear++;
		}

		double DSTKeyStart = -1.0;
		double DSTKeyEnd = -1.0;
		// If we changed DST this day, add additional keys around the DST Switch hour.
		if (EarthDaySequenceActor->GetDate() == UDaylightSavings::ToDate(EarthDaySequenceActor->DaylightSavingsStart, EarthDaySequenceActor->Year) ||
			EarthDaySequenceActor->GetDate() == UDaylightSavings::ToDate(EarthDaySequenceActor->DaylightSavingsEnd, EndTimeYear))
		{
			double KeySpanSeconds = 30;
			double KeySpanNormalized = KeySpanSeconds / (24.0*3600.0); 
			double SwitchHourNormalized = EarthDaySequenceActor->DaylightSavingsSwitchHour / 24.0; 
			
			DSTKeyStart = FMath::Clamp(SwitchHourNormalized - 0.5 * KeySpanNormalized, 0.0, 1.0);
			DSTKeyEnd = FMath::Clamp(SwitchHourNormalized + 0.5 * KeySpanNormalized, 0.0, 1.0);
		} 
				
		for (unsigned int Key = 0; Key < KeyCount; ++Key)
		{
			const double KeyTime = Key * NormalizedTimeIncrement;

			if (KeyTime > DSTKeyStart && KeyTime < DSTKeyEnd )
			{
				continue;
			}
			InBuilder->AddRotationKey(KeyTime, FRotator(0.0, EarthDaySequenceActor->GetCelestialVaultAngle(KeyTime * 24.0), 0.0), RCIM_Linear);
		}

		// If we changed DST this day, add additional keys around the DST Switch hour.
		if (DSTKeyStart != -1.0 && DSTKeyEnd != -1.0)
		{
			InBuilder->AddRotationKey(DSTKeyStart, FRotator(0.0, EarthDaySequenceActor->GetCelestialVaultAngle(DSTKeyStart * 24.0), 0.0), RCIM_Linear);
			InBuilder->AddRotationKey(DSTKeyEnd, FRotator(0.0, EarthDaySequenceActor->GetCelestialVaultAngle(DSTKeyEnd * 24.0), 0.0), RCIM_Linear);
		}
	}

	// Create the Moon Disc Animation
	UStaticMeshComponent* MoonDiscComponent = EarthDaySequenceActor->MoonDiscComponent;
	UDirectionalLightComponent* MoonLightComponent = EarthDaySequenceActor->MoonLightComponent;

	if (MoonDiscComponent && MoonLightComponent)
	{
		const double NormalizedTimeIncrement = 1.0 / FMath::Max(static_cast<signed>(KeyCount) - 1, 1);
		for (unsigned int Key = 0; Key < KeyCount; ++Key)
		{
			const double KeyTime = Key * NormalizedTimeIncrement;

			FDateTime KeyDateTime = LocalTimeMidnight + FTimespan::FromSeconds(KeyTime * 24.0 * 60.0 * 60.0);
			FDateTime UTCTime = UCelestialMaths::LocalTimeToUTCTime(KeyDateTime, EarthDaySequenceActor->GMT_TimeZone, EarthDaySequenceActor->IsDaylightSavingsAtTimeOfDay(KeyTime * 24.0));
			double JulianDay = UCelestialMaths::UTCDateTimeToJulianDate(UTCTime);

			FPlanetaryBody  MoonInfo = EarthDaySequenceActor->GetMoon(JulianDay);

			if (Key == 0)
			{
				EarthDaySequenceActor->SetMoonDiscAge(MoonInfo.Age);
			}


			// Animate Disc
			InBuilder->SetActiveBoundObject(MoonDiscComponent);
			InBuilder->AddTransformKey(KeyTime, MoonInfo.UELocalTransform);

			// Animate Light
			InBuilder->SetActiveBoundObject(MoonLightComponent);
			InBuilder->AddRotationKey(KeyTime, FRotationMatrix::MakeFromX(MoonInfo.DirectionTowardEarth).Rotator());
		}
	}

	// Create the SunLight Animation
	if (UDirectionalLightComponent* SunLightComponent = EarthDaySequenceActor->SunLightComponent)
	{
		InBuilder->SetActiveBoundObject(SunLightComponent);
		
		const double NormalizedTimeIncrement = 1.0 / FMath::Max(static_cast<signed>(KeyCount) - 1, 1);
		for (unsigned int Key = 0; Key < KeyCount; ++Key)
		{
			const double KeyTime = Key * NormalizedTimeIncrement;

			FDateTime KeyDateTime = LocalTimeMidnight + FTimespan::FromSeconds(KeyTime * 24 * 60 * 60);
			FDateTime UTCTime = UCelestialMaths::LocalTimeToUTCTime(KeyDateTime, EarthDaySequenceActor->GMT_TimeZone, EarthDaySequenceActor->IsDaylightSavingsAtTimeOfDay(KeyTime * 24.0));
			double JulianDay = UCelestialMaths::UTCDateTimeToJulianDate(UTCTime);

			FStellarBody SunInfo = EarthDaySequenceActor->GetSun(JulianDay);
			// Animate Light
			InBuilder->AddRotationKey(KeyTime, FRotationMatrix::MakeFromX(SunInfo.DirectionTowardEarth).Rotator());
		}
	}
	
	FProceduralDaySequence::BuildSequence(InBuilder);
}
