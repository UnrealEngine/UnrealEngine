// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutomationWorkerMessages.h"
#include "Misc/AutomationTest.h"

FAutomationWorkerSingleTestReply::FAutomationWorkerSingleTestReply(const FAutomationTestInfo& InTestInfo)
{
	DisplayName = InTestInfo.GetDisplayName();
	FullTestPath = InTestInfo.GetFullTestPath();
	TestName = InTestInfo.GetTestName();
	TestParameter = InTestInfo.GetTestParameter();
	SourceFile = InTestInfo.GetSourceFile();
	SourceFileLine = InTestInfo.GetSourceFileLine();
	AssetPath = InTestInfo.GetAssetPath();
	OpenCommand = InTestInfo.GetOpenCommand();
	TestFlags = (uint32)InTestInfo.GetTestFlags();
	NumParticipantsRequired = InTestInfo.GetNumParticipantsRequired();
	TestTags = InTestInfo.GetTestTags();
	SortPriority = InTestInfo.GetSortPriority();
}

FAutomationTestInfo FAutomationWorkerSingleTestReply::GetTestInfo() const
{
	FAutomationTestInfo Info(
		DisplayName,
		FullTestPath,
		TestName,
		(EAutomationTestFlags)TestFlags,
		NumParticipantsRequired,
		TestParameter,
		SourceFile,
		SourceFileLine,
		AssetPath,
		OpenCommand,
		TestTags);

	Info.SetSortPriority(SortPriority);

	return Info;
}

FAutomationScreenshotMetadata::FAutomationScreenshotMetadata(const FAutomationScreenshotData& Data)
{
	static_assert((sizeof(FAutomationScreenshotMetadata) + sizeof(FString)) == sizeof(FAutomationScreenshotData), "These objects must match in size, to ensure we're copying all the members, except for FAutomationScreenshotData.Path, which we don't copy over.");

	// Human readable name and associated context the screenshot was taken in.
	ScreenShotName = Data.ScreenShotName;
	VariantName = Data.VariantName;
	Context = Data.Context;
	TestName = Data.TestName;
	Notes = Data.Notes;

	// Unique Id so we know if this screenshot has already been imported.
	Id = Data.Id;
	Commit = Data.Commit;

	// Resolution Details
	Width = Data.Width;
	Height = Data.Height;

	// RHI Details
	Rhi = Data.Rhi;
	Platform = Data.Platform;
	FeatureLevel = Data.FeatureLevel;
	bIsStereo = Data.bIsStereo;
	bIsSubstrate = Data.bIsSubstrate;

	// Hardware Details
	Vendor = Data.Vendor;
	AdapterName = Data.AdapterName;
	AdapterInternalDriverVersion = Data.AdapterInternalDriverVersion;
	AdapterUserDriverVersion = Data.AdapterUserDriverVersion;
	UniqueDeviceId = Data.UniqueDeviceId;

	// Quality Levels
	ResolutionQuality = Data.ResolutionQuality;
	ViewDistanceQuality = Data.ViewDistanceQuality;
	AntiAliasingQuality = Data.AntiAliasingQuality;
	ShadowQuality = Data.ShadowQuality;
	GlobalIlluminationQuality = Data.GlobalIlluminationQuality;
	ReflectionQuality = Data.ReflectionQuality;
	PostProcessQuality = Data.PostProcessQuality;
	TextureQuality = Data.TextureQuality;
	EffectsQuality = Data.EffectsQuality;
	FoliageQuality = Data.FoliageQuality;
	ShadingQuality = Data.ShadingQuality;

	// Enabled Features
	// TBD

	// Comparison Requests
	bHasComparisonRules = Data.bHasComparisonRules;
	ToleranceRed = Data.ToleranceRed;
	ToleranceGreen = Data.ToleranceGreen;
	ToleranceBlue = Data.ToleranceBlue;
	ToleranceAlpha = Data.ToleranceAlpha;
	ToleranceMinBrightness = Data.ToleranceMinBrightness;
	ToleranceMaxBrightness = Data.ToleranceMaxBrightness;
	
	MaximumLocalError = Data.MaximumLocalError;
	MaximumGlobalError = Data.MaximumGlobalError;

	bIgnoreAntiAliasing = Data.bIgnoreAntiAliasing;
	bIgnoreColors = Data.bIgnoreColors;
}

FAutomationWorkerTelemetryItem::FAutomationWorkerTelemetryItem(const FAutomationTelemetryData& InItem)
	: DataPoint(InItem.DataPoint)
	, Measurement(InItem.Measurement)
	, Context(InItem.Context)
{
}
