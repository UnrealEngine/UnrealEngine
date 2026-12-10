// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataSources/AudioToolkitLoudnessValues.h"
#include "Misc/AutomationTest.h"
#include "Settings/AudioToolkitLoudnessMeterPanelWidgetSettings.h"
#include "Utils/AudioToolkitLoudnessMeterUtils.h"
#include "Widgets/SAudioToolkitLoudnessMeterPanelWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#define AUDIO_TOOLKIT_LOUDNESS_METER_PANEL_TEST_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

// The panel builds text and bars, whose styles need a running Slate application.
#define AUDIO_TOOLKIT_LOUDNESS_METER_PANEL_WIDGET_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

namespace AudioToolkitLoudnessMeterPanelWidgetTestsPrivate
{
	using EMetric = EAudioToolkitLoudnessMetric;
	using UE::Audio::WidgetToolkit::FAudioToolkitLoudnessValues;

	FAudioToolkitLoudnessValues MakeValues(float InMomentary, float InShortTerm, float InIntegrated, float InTruePeakDb)
	{
		return FAudioToolkitLoudnessValues{
			.AnalysisTimeSeconds = 1.0f,
			.MomentaryLoudness   = InMomentary,
			.ShortTermLoudness   = InShortTerm,
			.IntegratedLoudness  = InIntegrated,
			.LoudnessRange       = FFloatInterval(-30.0f, -20.0f),
			.TruePeakDb          = InTruePeakDb };
	}
}

// Each row lists the metrics it shows in its own order; a metric listed twice keeps its first place and one not listed
// goes at the end.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitLoudnessMeterPanelDisplayOrderTest, "AudioWidgetToolkit.LoudnessMeterPanel.DisplayOrder", AUDIO_TOOLKIT_LOUDNESS_METER_PANEL_TEST_FLAGS)
bool FAudioToolkitLoudnessMeterPanelDisplayOrderTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace AudioToolkitLoudnessMeterPanelWidgetTestsPrivate;
	using ERow = LoudnessMeterUtils::ERow;

	FAudioToolkitLoudnessMeterPanelWidgetSettings Settings;

	const TArray<EMetric> DefaultValues = { EMetric::Integrated, EMetric::LoudnessRange, EMetric::TruePeak };
	const TArray<EMetric> DefaultMeters = { EMetric::ShortTerm, EMetric::Momentary };

	TestTrue(TEXT("By default the values row shows Integrated, Range and True Peak"), LoudnessMeterUtils::GetDisplayedMetrics(Settings, ERow::Values) == DefaultValues);
	TestTrue(TEXT("By default the meters row shows Short Term and Momentary"), LoudnessMeterUtils::GetDisplayedMetrics(Settings, ERow::Meters) == DefaultMeters);

	Settings.ValueOrder = { EMetric::TruePeak, EMetric::Integrated, EMetric::TruePeak };
	Settings.ShortTerm.bShowValue = true;
	Settings.Momentary.bShowValue = true;

	const TArray<EMetric> ReorderedValues = { EMetric::TruePeak, EMetric::Integrated, EMetric::ShortTerm, EMetric::Momentary, EMetric::LoudnessRange };

	TestTrue(TEXT("The values row follows its order, without duplicates, with the missing metrics at the end"), LoudnessMeterUtils::GetDisplayedMetrics(Settings, ERow::Values) == ReorderedValues);
	TestTrue(TEXT("The meters row keeps its own order"), LoudnessMeterUtils::GetDisplayedMetrics(Settings, ERow::Meters) == DefaultMeters);

	return true;
}

// A dragged metric lands before or after the one it is dropped on, at either end too.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitLoudnessMeterPanelMoveMetricTest, "AudioWidgetToolkit.LoudnessMeterPanel.MoveMetric", AUDIO_TOOLKIT_LOUDNESS_METER_PANEL_TEST_FLAGS)
bool FAudioToolkitLoudnessMeterPanelMoveMetricTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace AudioToolkitLoudnessMeterPanelWidgetTestsPrivate;

	TArray<EMetric> Order = LoudnessMeterPanelWidgetSettingsDefaults::MakeDefaultOrder();

	LoudnessMeterUtils::MoveMetric(Order, EMetric::TruePeak, EMetric::Integrated, false /*bInInsertAfter*/);
	TestTrue(TEXT("Dropped before the first metric, it becomes the first"), Order == TArray<EMetric>{ EMetric::TruePeak, EMetric::Integrated, EMetric::ShortTerm, EMetric::Momentary, EMetric::LoudnessRange });

	LoudnessMeterUtils::MoveMetric(Order, EMetric::TruePeak, EMetric::LoudnessRange, true /*bInInsertAfter*/);
	TestTrue(TEXT("Dropped after the last metric, it becomes the last"), Order == LoudnessMeterPanelWidgetSettingsDefaults::MakeDefaultOrder());

	LoudnessMeterUtils::MoveMetric(Order, EMetric::Integrated, EMetric::Momentary, true /*bInInsertAfter*/);
	TestTrue(TEXT("Dropped after a metric in the middle, it follows it"), Order == TArray<EMetric>{ EMetric::ShortTerm, EMetric::Momentary, EMetric::Integrated, EMetric::LoudnessRange, EMetric::TruePeak });

	const TArray<EMetric> OrderBeforeSelfDrop = Order;
	LoudnessMeterUtils::MoveMetric(Order, EMetric::Momentary, EMetric::Momentary, true /*bInInsertAfter*/);
	TestTrue(TEXT("Dropped on itself, nothing moves"), Order == OrderBeforeSelfDrop);

	TArray<EMetric> PartialOrder = { EMetric::Momentary };
	LoudnessMeterUtils::MoveMetric(PartialOrder, EMetric::TruePeak, EMetric::Momentary, false /*bInInsertAfter*/);
	TestTrue(TEXT("A partial order is completed before the move"), PartialOrder == TArray<EMetric>{ EMetric::TruePeak, EMetric::Momentary, EMetric::Integrated, EMetric::ShortTerm, EMetric::LoudnessRange });

	return true;
}

// The relative scale reads loudness in LU against the target; the true peak stays in dB and the range size in LU.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitLoudnessMeterPanelRelativeScaleTest, "AudioWidgetToolkit.LoudnessMeterPanel.RelativeScale", AUDIO_TOOLKIT_LOUDNESS_METER_PANEL_TEST_FLAGS)
bool FAudioToolkitLoudnessMeterPanelRelativeScaleTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace AudioToolkitLoudnessMeterPanelWidgetTestsPrivate;

	FAudioToolkitLoudnessMeterPanelWidgetSettings Settings;

	TestEqual(TEXT("Absolute loudness reads in LUFS"), LoudnessMeterUtils::GetUnitsText(EMetric::Momentary, Settings).ToString(), FString(TEXT("LUFS")));
	TestEqual(TEXT("Absolute loudness is shown as measured"), LoudnessMeterUtils::ToDisplayedLevel(-20.0f, EMetric::Momentary, Settings), -20.0f);

	const FFloatInterval AbsoluteScale = LoudnessMeterUtils::ComputeScaleRange(EMetric::ShortTerm, Settings);
	TestEqual(TEXT("The absolute scale starts a range below the offset"), AbsoluteScale.Min, -60.0f);
	TestEqual(TEXT("The absolute scale ends at the offset"), AbsoluteScale.Max, 0.0f);

	Settings.bRelativeScale = true;

	TestEqual(TEXT("Relative loudness reads in LU"), LoudnessMeterUtils::GetUnitsText(EMetric::Momentary, Settings).ToString(), FString(TEXT("LU")));
	TestEqual(TEXT("Relative loudness is measured against the target"), LoudnessMeterUtils::ToDisplayedLevel(-20.0f, EMetric::Momentary, Settings), 3.0f);
	TestEqual(TEXT("The true peak stays in dB"), LoudnessMeterUtils::GetUnitsText(EMetric::TruePeak, Settings).ToString(), FString(TEXT("dB")));
	TestEqual(TEXT("The true peak is shown as measured"), LoudnessMeterUtils::ToDisplayedLevel(-3.0f, EMetric::TruePeak, Settings), -3.0f);
	TestEqual(TEXT("The range size reads in LU"), LoudnessMeterUtils::GetUnitsText(EMetric::LoudnessRange, Settings).ToString(), FString(TEXT("LU")));
	TestEqual(TEXT("The range size is shown as measured"), LoudnessMeterUtils::ToDisplayedLevel(8.0f, EMetric::LoudnessRange, Settings), 8.0f);

	const FFloatInterval RelativeScale = LoudnessMeterUtils::ComputeScaleRange(EMetric::ShortTerm, Settings);
	TestEqual(TEXT("The relative scale moves with the target (bottom)"), RelativeScale.Min, -37.0f);
	TestEqual(TEXT("The relative scale moves with the target (top)"), RelativeScale.Max, 23.0f);

	const FFloatInterval TruePeakScale = LoudnessMeterUtils::ComputeScaleRange(EMetric::TruePeak, Settings);
	TestEqual(TEXT("The true peak scale stays in dB (bottom)"), TruePeakScale.Min, -60.0f);
	TestEqual(TEXT("The true peak scale stays in dB (top)"), TruePeakScale.Max, 0.0f);

	TestEqual(TEXT("The target line sits at 0 LU"), LoudnessMeterUtils::GetDisplayedReferenceLevel(EMetric::Integrated, Settings).Get(-1.0f), 0.0f);
	TestFalse(TEXT("The range bar marks no reference level"), LoudnessMeterUtils::GetDisplayedReferenceLevel(EMetric::LoudnessRange, Settings).IsSet());

	// "-" and the infinity sign, built from its character code so this file stays ASCII.
	FString MinusInfinityText(TEXT("-"));
	MinusInfinityText.AppendChar(static_cast<TCHAR>(0x221E));

	TestEqual(TEXT("The floor level reads minus infinity"), LoudnessMeterUtils::FormatLevelText(EMetric::Momentary, LoudnessMeterUtils::MinusInfinityLevel, Settings).ToString(), MinusInfinityText);
	TestEqual(TEXT("An unmeasured level reads minus infinity"), LoudnessMeterUtils::FormatLevelText(EMetric::Momentary, TOptional<float>(), Settings).ToString(), MinusInfinityText);
	TestTrue(TEXT("An unmeasured range size reads empty"), LoudnessMeterUtils::FormatLevelText(EMetric::LoudnessRange, TOptional<float>(), Settings).IsEmpty());

	return true;
}

// Loudness above the target and a true peak above its limit read in red; the range never does.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitLoudnessMeterPanelThresholdTest, "AudioWidgetToolkit.LoudnessMeterPanel.Threshold", AUDIO_TOOLKIT_LOUDNESS_METER_PANEL_TEST_FLAGS)
bool FAudioToolkitLoudnessMeterPanelThresholdTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace AudioToolkitLoudnessMeterPanelWidgetTestsPrivate;

	FAudioToolkitLoudnessMeterPanelWidgetSettings Settings;

	TestTrue(TEXT("Loudness above the target is over"), LoudnessMeterUtils::IsAboveReference(EMetric::ShortTerm, -22.0f, Settings));
	TestFalse(TEXT("Loudness below the target is not"), LoudnessMeterUtils::IsAboveReference(EMetric::ShortTerm, -24.0f, Settings));
	TestTrue(TEXT("A true peak above the limit is over"), LoudnessMeterUtils::IsAboveReference(EMetric::TruePeak, -0.5f, Settings));
	TestFalse(TEXT("A true peak below the limit is not"), LoudnessMeterUtils::IsAboveReference(EMetric::TruePeak, -1.5f, Settings));
	TestFalse(TEXT("The range is never over"), LoudnessMeterUtils::IsAboveReference(EMetric::LoudnessRange, 100.0f, Settings));

	// The threshold compares measured loudness, so the relative scale does not move it.
	Settings.bRelativeScale = true;

	TestTrue(TEXT("On the relative scale, loudness above the target is still over"), LoudnessMeterUtils::IsAboveReference(EMetric::ShortTerm, -22.0f, Settings));

	return true;
}

// The panel holds the highest Short Term, Momentary and True Peak values for the tiles that hold them; a max reset, a
// restarted analysis and an empty result forget them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitLoudnessMeterPanelHoldMaxTest, "AudioWidgetToolkit.LoudnessMeterPanel.HoldMax", AUDIO_TOOLKIT_LOUDNESS_METER_PANEL_WIDGET_TEST_FLAGS)
bool FAudioToolkitLoudnessMeterPanelHoldMaxTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace AudioToolkitLoudnessMeterPanelWidgetTestsPrivate;
	using ERow = LoudnessMeterUtils::ERow;

	FAudioToolkitLoudnessMeterPanelWidgetSettings Settings;
	Settings.ShortTerm.bHoldMaxForMeter = true;
	Settings.Integrated.bHoldMaxForValue = true;

	const TSharedRef<SAudioToolkitLoudnessMeterPanelWidget> Panel = SNew(SAudioToolkitLoudnessMeterPanelWidget)
		.Settings(Settings);

	Panel->SetData(MakeValues(-18.0f, -20.0f, -25.0f, -3.0f));
	Panel->SetData(MakeValues(-28.0f, -30.0f, -26.0f, -6.0f));

	TestEqual(TEXT("A held bar shows the highest short term loudness"), Panel->GetDisplayedLevel(EMetric::ShortTerm, ERow::Meters).Get(0.0f), -20.0f);
	TestEqual(TEXT("A number that does not hold shows the latest short term loudness"), Panel->GetDisplayedLevel(EMetric::ShortTerm, ERow::Values).Get(0.0f), -30.0f);
	TestEqual(TEXT("The true peak holds by default"), Panel->GetDisplayedLevel(EMetric::TruePeak, ERow::Values).Get(0.0f), -3.0f);
	TestEqual(TEXT("The integrated loudness cannot hold, so it shows the latest"), Panel->GetDisplayedLevel(EMetric::Integrated, ERow::Values).Get(0.0f), -26.0f);
	TestEqual(TEXT("The range shows its size"), Panel->GetDisplayedLevel(EMetric::LoudnessRange, ERow::Values).Get(0.0f), 10.0f);

	Panel->ResetMaxLevel(EMetric::ShortTerm);

	TestFalse(TEXT("A reset max is forgotten until the next values"), Panel->GetDisplayedLevel(EMetric::ShortTerm, ERow::Meters).IsSet());

	Panel->SetData(MakeValues(-28.0f, -32.0f, -26.0f, -6.0f));

	TestEqual(TEXT("After a reset the max starts from the next value"), Panel->GetDisplayedLevel(EMetric::ShortTerm, ERow::Meters).Get(0.0f), -32.0f);
	TestEqual(TEXT("A reset of one metric keeps the others' max"), Panel->GetDisplayedLevel(EMetric::TruePeak, ERow::Values).Get(0.0f), -3.0f);

	// A shorter analysis time than the last result's, as when the provider starts over on a new sample rate.
	FAudioToolkitLoudnessValues RestartedValues = MakeValues(-28.0f, -34.0f, -26.0f, -9.0f);
	RestartedValues.AnalysisTimeSeconds = 0.5f;

	Panel->SetData(RestartedValues);

	TestEqual(TEXT("A restarted analysis holds its own true peak"), Panel->GetDisplayedLevel(EMetric::TruePeak, ERow::Values).Get(0.0f), -9.0f);
	TestEqual(TEXT("A restarted analysis holds its own short term max"), Panel->GetDisplayedLevel(EMetric::ShortTerm, ERow::Meters).Get(0.0f), -34.0f);

	Panel->SetData(FAudioToolkitLoudnessValues());

	TestFalse(TEXT("An empty result forgets the true peak max"), Panel->GetDisplayedLevel(EMetric::TruePeak, ERow::Values).IsSet());
	TestFalse(TEXT("An empty result forgets the short term max"), Panel->GetDisplayedLevel(EMetric::ShortTerm, ERow::Meters).IsSet());

	return true;
}

#undef AUDIO_TOOLKIT_LOUDNESS_METER_PANEL_TEST_FLAGS
#undef AUDIO_TOOLKIT_LOUDNESS_METER_PANEL_WIDGET_TEST_FLAGS

#endif // WITH_DEV_AUTOMATION_TESTS
