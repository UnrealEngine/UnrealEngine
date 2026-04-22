// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosVDMetricsViewSettings.h"
#include "ChaosVD/Public/ChaosVDSettingsManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosVDMetricsViewSettings)

TStrongObjectPtr<UChaosVDMetricsViewSettings> UChaosVDMetricsViewSettings::DefaultSettings;

UChaosVDMetricsViewSettings::UChaosVDMetricsViewSettings()
{
	SetDefaults();
}

void UChaosVDMetricsViewSettings::PostInitProperties()
{
	Super::PostInitProperties();
	HeatmapCellSize = FMath::Clamp(HeatmapCellSize, 1000, 12800);
}

uint32 UChaosVDMetricsViewSettings::GetHeatmapCellSize() const
{
	return HeatmapCellSize;
}

void UChaosVDMetricsViewSettings::SetHeatmapCellSize(uint32 InValue)
{
	if (UChaosVDMetricsViewSettings* MetricsSettings = FChaosVDSettingsManager::Get().GetSettingsObject<UChaosVDMetricsViewSettings>())
	{
		MetricsSettings->HeatmapCellSize = InValue;
		MetricsSettings->BroadcastSettingsChanged();
	}
}

void UChaosVDMetricsViewSettings::SetHeatmapCellMinThreshold(ChaosVDCollisionComplexityFilteringOptions Complexity, ChaosVDParticleMetricsType Metrics, double InMin)
{
	if (UChaosVDMetricsViewSettings* MetricsSettings = FChaosVDSettingsManager::Get().GetSettingsObject<UChaosVDMetricsViewSettings>())
	{
		MetricsSettings->MetricSettings.Find(Metrics)->SetMinThreshold(Complexity, InMin);
		MetricsSettings->BroadcastSettingsChanged();
	}
}

double UChaosVDMetricsViewSettings::GetHeatmapCellMinThreshold(ChaosVDCollisionComplexityFilteringOptions Complexity, ChaosVDParticleMetricsType Metrics) const
{
	const FChaosVDMetricsSettings* MetricSetting = MetricSettings.Find(Metrics);
	return MetricSetting ? MetricSettings.Find(Metrics)->GetMinThreshold(Complexity) : 0;
}

void UChaosVDMetricsViewSettings::SetHeatmapCellMaxThreshold(ChaosVDCollisionComplexityFilteringOptions Complexity, ChaosVDParticleMetricsType Metrics, double InMax)
{
	if (UChaosVDMetricsViewSettings* MetricsSettings = FChaosVDSettingsManager::Get().GetSettingsObject<UChaosVDMetricsViewSettings>())
	{
		MetricsSettings->MetricSettings.Find(Metrics)->SetMaxThreshold(Complexity, InMax);
		MetricsSettings->BroadcastSettingsChanged();
	}
}

double UChaosVDMetricsViewSettings::GetHeatmapCellMaxThreshold(ChaosVDCollisionComplexityFilteringOptions Complexity, ChaosVDParticleMetricsType Metrics) const
{
	const FChaosVDMetricsSettings* MetricSetting = MetricSettings.Find(Metrics);
	return MetricSetting ? MetricSetting->GetMaxThreshold(Complexity) : 0;
}

void UChaosVDMetricsViewSettings::SetHeatmapColorSettings(FChaosVDHeatmapColorSettings& InSettings)
{
	if (UChaosVDMetricsViewSettings* MetricsSettings = FChaosVDSettingsManager::Get().GetSettingsObject<UChaosVDMetricsViewSettings>())
	{
		MetricsSettings->HeatmapColorSettings = InSettings;
		MetricsSettings->BroadcastSettingsChanged();
	}
}

// Normal UE default object will contain the serialized values. Save a copy here for the reset to defaults feature.
const UChaosVDMetricsViewSettings* UChaosVDMetricsViewSettings::GetDefaultSettings()
{
	if (DefaultSettings)
	{
		return DefaultSettings.Get();
	}
	else
	{
		DefaultSettings = TStrongObjectPtr<UChaosVDMetricsViewSettings>(NewObject<UChaosVDMetricsViewSettings>());
		DefaultSettings->SetDefaults();
		return DefaultSettings.Get();
	}
}

void UChaosVDMetricsViewSettings::SetDefaults()
{
	FChaosVDMetricsSettings& DensityDefaultSettings = MetricSettings.FindOrAdd(ChaosVDParticleMetricsType::PrimitiveDensity);
	DensityDefaultSettings.SimpleMinThreshold = 0.001;
	DensityDefaultSettings.SimpleMaxThreshold = 0.04;
	DensityDefaultSettings.ComplexMinThreshold = 0.002;
	DensityDefaultSettings.ComplexMaxThreshold = 0.5;
	DensityDefaultSettings.AllMinThreshold = 0.003;
	DensityDefaultSettings.AllMaxThreshold = 3;

	FChaosVDMetricsSettings& MemoryDefaultSettings = MetricSettings.FindOrAdd(ChaosVDParticleMetricsType::MemoryUsage);
	MemoryDefaultSettings.SimpleMinThreshold = 0.001 * 3 * 4;
	MemoryDefaultSettings.SimpleMaxThreshold = 0.33 * 3 * 4;
	MemoryDefaultSettings.ComplexMinThreshold = 0.002 * 3 * 3 * 4;
	MemoryDefaultSettings.ComplexMaxThreshold = 0.5 * 3 * 3 * 4;
	MemoryDefaultSettings.AllMinThreshold = 0.007 * 3 * 4;
	MemoryDefaultSettings.AllMaxThreshold = 1.8 * 3 * 4;

	HeatmapCellSize = 2000;
}