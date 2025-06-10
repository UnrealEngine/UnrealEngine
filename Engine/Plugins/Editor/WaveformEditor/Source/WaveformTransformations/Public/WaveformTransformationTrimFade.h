// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "IWaveformTransformation.h"

#include "WaveformTransformationTrimFade.generated.h"

#define UE_API WAVEFORMTRANSFORMATIONS_API

UENUM()
enum class EWaveEditorFadeMode : uint8
{
	Linear = 0,
	Exponetial,
	Logarithmic,
	Sigmoid
};

class FWaveTransformationTrimFade : public Audio::IWaveTransformation
{
public:
	UE_API explicit FWaveTransformationTrimFade(double InStartTime, double InEndTime, float InStartFadeTime, float InStartFadeCurve, float InStartSCurveSharpness, float InEndFadeTime, float InEndFadeCurve, float InEndSCurveSharpness);
	UE_API virtual void ProcessAudio(Audio::FWaveformTransformationWaveInfo& InOutWaveInfo) const override;

	virtual constexpr Audio::ETransformationPriority FileChangeLengthPriority() const override { return Audio::ETransformationPriority::High; }

private:
	double StartTime = 0.0;
	double EndTime = 0.0;

	float StartFadeTime = 0.f;
	float StartFadeCurve = 0.f;
	float StartSCurveSharpness = 0.f;

	float EndFadeTime = 0.f;
	float EndFadeCurve = 0.f;
	float EndSCurveSharpness = 0.f;
};

UCLASS(MinimalAPI)
class UWaveformTransformationTrimFade : public UWaveformTransformationBase
{
	GENERATED_BODY()
public:

#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif // WITH_EDITOR

	UPROPERTY(EditAnywhere, Category = "Trim", meta=(ClampMin = 0.0))
	double StartTime = 0.0;

	UPROPERTY(EditAnywhere, Category = "Trim")
	double EndTime = -1.0;

	// Relative to StartTime
	UPROPERTY(EditAnywhere, Category = "Fade", meta = (ClampMin = 0.0, DisplayName = "Fade-In Duration"))
	float StartFadeTime = 0.f;

	UPROPERTY(EditAnywhere, Category = "Fade", meta=(ClampMin = -0.1, ClampMax = 10.0, DisplayName = "Fade-In Curve"))
	float StartFadeCurve = 1.f;

	UPROPERTY(EditAnywhere, Category = "Fade", meta = (ClampMin = -1.0, ClampMax = 1.0, DisplayName = "S-Curve Sharpness", EditCondition = "StartFadeCurve < 0", EditConditionHides))
	float StartSCurveSharpness = 0.1f;

	// Relative to EndTime. Fade out starts at EndTime - EndFadeTime and ends at EndTime
	UPROPERTY(EditAnywhere, Category = "Fade", meta = (ClampMin = 0.0, DisplayName = "Fade-Out Duration"))
	float EndFadeTime = 0.f;

	UPROPERTY(EditAnywhere, Category = "Fade", meta=(ClampMin = -0.1, ClampMax = 10.0, DisplayName = "Fade-Out Curve"))
	float EndFadeCurve = 1.f;

	UPROPERTY(EditAnywhere, Category = "Fade", meta = (ClampMin = -1.0, ClampMax = 1.0, DisplayName = "S-Curve Sharpness", EditCondition = "EndFadeCurve < 0", EditConditionHides))
	float EndSCurveSharpness = 0.1;
	
	static UE_API const TMap<EWaveEditorFadeMode, float> FadeModeToCurveValueMap;

	UE_API virtual Audio::FTransformationPtr CreateTransformation() const override;

	UE_API void UpdateConfiguration(FWaveTransformUObjectConfiguration& InOutConfiguration) override;
	virtual constexpr Audio::ETransformationPriority GetTransformationPriority() const { return Audio::ETransformationPriority::High; }

	static UE_API const double GetFadeInCurveValue(const float StartFadeCurve, const double FadeFraction, const float SCurveSharpness = 0);
	static UE_API const double GetFadeOutCurveValue(const float EndFadeCurve, const double FadeFraction, const float SCurveSharpness = 0);
	
private:	
	UE_API void UpdateDurationProperties(const float InAvailableDuration);
	float AvailableWaveformDuration = -1.f;
};

// class UBaseClass;
//
// namespace  MyNamespace
// {
// 	class IBaseInterface;
// }



// // no good
// #include "IBaseInterface.h" // in other module but that module is listed in the build.cs so we good there
// #include "DerivedClass.generated.h"
//
// class PLUGIN_API FDerivedClass : public MyNamespace::IBaseInterface // error: Class 'MyNamespace' Not Found
// {
// public:
// 	virtual void DoThing() const;
// };
//
// UCLASS()
// class PLUGIN_API UDerivedClass : public UBaseClass
// {
// 	GENERATED_BODY()
// public:
// 	TSharedPtr<MyNamespace::IBaseInterface> CreateFObject();
// };
//
// // fine
// #include "IBaseInterface.h"
// #include "DerivedClass.generated.h"
//
// namespace MyNamespace
// {
// 	class PLUGIN_API FDerivedClass : public MyNamespace::IBaseInterface
// 	{
// 	public:
// 		virtual void DoThing() const;
// 	};
// }
//
// UCLASS()
// class PLUGIN_API UDerivedClass : public UBaseClass
// {
// 	GENERATED_BODY()
// public:
// 	TSharedPtr<MyNamespace::IBaseInterface> CreateFObject();
// };

#undef UE_API
