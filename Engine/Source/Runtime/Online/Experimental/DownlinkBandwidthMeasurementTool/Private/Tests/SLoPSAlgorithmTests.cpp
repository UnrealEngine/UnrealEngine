// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "SLoPS/SLoPSRateController.h"
#include "Tests/SLoPSFluidPathModel.h"

struct FSLoPSRateControllerTestAccess
{
	static void ApplyVerdict(FSLoPSRateController& Controller, uint64 Rate, ESLoPSFleetVerdict Verdict, uint64 Bytes)
	{
		Controller.ApplyVerdict(Rate, Verdict, Bytes);
	}
};

namespace UE::SLoPS::Tests
{
	inline constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

	constexpr uint64 Mbit = 125000;					// bytes per second in 1 Mbit/s
	constexpr uint64 StandardCeiling = 12000000;    // Lmax / MinPeriodSeconds: 96 Mbit/s. The standard rules apply up to here.
	constexpr uint64 MaxCeiling = 150000000;        // Lmax / FastMinPeriodSeconds: 1.2 Gbit/s
	constexpr uint64 Omega = 125000;
	constexpr uint64 Chi = 187500;
	constexpr float EpsilonFloat = static_cast<float>(UE::SLoPS::Epsilon);

	void ApplyVerdict(FSLoPSRateController& Controller, uint64 Rate, ESLoPSFleetVerdict Verdict, uint64 Bytes)
	{
		FSLoPSRateControllerTestAccess::ApplyVerdict(Controller, Rate, Verdict, Bytes);
	}

	FSLoPSConfig MakeConfig(uint64 InitialMax = StandardCeiling)
	{
		FSLoPSConfig Config;
		Config.InitialMaxBytesPerSecond = InitialMax;
		return Config;
	}

	FSLoPSLimits MakeLimits(uint64 InitialMax = StandardCeiling)
	{
		return FSLoPSLimits::FromConfig(MakeConfig(InitialMax));
	}

	FSLoPSStreamRecord MakeStream(const FSLoPSConfig& Config, uint64 Rate, FSLoPSFluidPathModel& Path)
	{
		const FSLoPSLimits Limits = FSLoPSLimits::FromConfig(Config);
		FSLoPSStreamRecord Record;
		Path.Send(FSLoPSStreamParams::Make(0, 0, Rate, Limits), Record);
		return Record;
	}

	void RemoveEntry(FSLoPSStreamRecord& Record, int32 Index)
	{
		Record.Packets.RemoveAt(Index);
	}

	FSLoPSTrendResult MakeResult(ESLoPSStreamTrend Trend, float LossRate = 0.f)
	{
		FSLoPSTrendResult Result;
		Result.Trend = Trend;
		Result.LossRate = LossRate;
		return Result;
	}

	void AddStreams(FSLoPSFleetEvaluator& Evaluator, int32 Count, ESLoPSStreamTrend Trend, float LossRate = 0.f)
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Evaluator.AddStream(MakeResult(Trend, LossRate));
		}
	}

	bool HasVerdict(const FSLoPSFleetEvaluator& Evaluator, ESLoPSFleetVerdict Expected)
	{
		const TOptional<ESLoPSFleetVerdict> Verdict = Evaluator.GetVerdict();
		return Verdict.IsSet() && Verdict.GetValue() == Expected;
	}

	// Closed loop: controller -> Make -> path model -> Classify -> evaluator -> controller
	FSLoPSRateController RunSearch(const FSLoPSConfig& Config, FSLoPSFluidPathModel& Path, uint64 ServerCap = 0)
	{
		const FSLoPSLimits Limits = FSLoPSLimits::FromConfig(Config);
		FSLoPSRateController Controller(Limits, ServerCap);
		FSLoPSFleetEvaluator Evaluator;
		FSLoPSStreamRecord Record;

		// The 100-fleet limit stops a broken controller from looping forever; MaxFleets stops a working one first
		for (uint32 FleetId = 0; !Controller.IsFinished() && FleetId < 100; ++FleetId)
		{
			const FSLoPSStreamParams FleetParams = FSLoPSStreamParams::Make(FleetId, 0, Controller.GetNextRate(), Limits);
			Evaluator.Reset(FleetParams, Limits);

			for (uint16 StreamIdx = 0; Evaluator.GetStreamsNeeded() > 0; ++StreamIdx)
			{
				FSLoPSStreamParams Params = FleetParams;
				Params.StreamIdx = StreamIdx;
				Path.Send(Params, Record);
				Evaluator.AddStream(FSLoPSTrendAnalyzer::Classify(Record, Limits));
			}

			Controller.ApplyVerdict(Evaluator);
		}
		return Controller;
	}

	FString Describe(const FSLoPSRateController& Controller)
	{
		const TPair<uint64, uint64> Range = Controller.GetRange();
		return FString::Printf(TEXT("range %.2f-%.2f Mbit/s, fleets %d, bytes %llu, reason %d"),
			static_cast<double>(Range.Key) / static_cast<double>(Mbit), static_cast<double>(Range.Value) / static_cast<double>(Mbit),
			Controller.GetFleetsRun(), Controller.GetBytesConsumed(), static_cast<int32>(Controller.GetTerminationReason()));
	}

	// A search that reports only grey ends at [0, ceiling]. The containment check alone cannot catch that.
	bool IsNarrow(const FSLoPSRateController& Controller)
	{
		const TPair<uint64, uint64> Range = Controller.GetRange();
		return Range.Value - Range.Key <= 2 * Controller.GetGreyResolution();
	}

	// Feeds the controller exact verdicts for a known A
	ESLoPSFleetVerdict Oracle(uint64 Rate, uint64 TrueAvailable)
	{
		return Rate > TrueAvailable ? ESLoPSFleetVerdict::RateAbove : ESLoPSFleetVerdict::RateBelow;
	}

	// ---------------------------------------------------------------- StreamParams

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSStreamParamsShapes, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.StreamParams.Shapes", TestFlags)
		bool FSLoPSStreamParamsShapes::RunTest(const FString& Parameters)
	{
		const FSLoPSLimits Limits = MakeLimits();

		const FSLoPSStreamParams Normal = FSLoPSStreamParams::Make(1, 2, 2500000, Limits);
		UTEST_EQUAL("Fleet id is kept", Normal.FleetId, 1u);
		UTEST_EQUAL("L = R * Tmin", Normal.PacketBytes, 250);
		UTEST_EQUAL_TOLERANCE("T = Tmin", Normal.PeriodSeconds, 100e-6, 1e-12);
		UTEST_EQUAL("Effective rate equals R", Normal.EffectiveRateBytesPerSecond, uint64(2500000));
		UTEST_EQUAL("At T = Tmin, and keeps K = 100", Normal.NumPackets, 100);

		const FSLoPSStreamParams Slow = FSLoPSStreamParams::Make(0, 0, 1000000, Limits);
		UTEST_EQUAL("Below Lmin, L = Lmin", Slow.PacketBytes, 200);
		UTEST_EQUAL_TOLERANCE("Below Lmin, T = Lmin / R", Slow.PeriodSeconds, 200e-6, 1e-12);
		UTEST_EQUAL("Below Lmin, effective rate equals R", Slow.EffectiveRateBytesPerSecond, uint64(1000000));

		// Above Lmax / Tmin, L stays at Lmax and T gets shorter;and adds packets to keep the stream 10 ms long.
		const FSLoPSStreamParams Fast = FSLoPSStreamParams::Make(0, 0, 20000000, Limits);
		UTEST_EQUAL("Above Lmax / Tmin, L = Lmax", Fast.PacketBytes, 1200);
		UTEST_EQUAL_TOLERANCE("Above Lmax / Tmin, T = Lmax / R", Fast.PeriodSeconds, 60e-6, 1e-12);
		UTEST_EQUAL("Below the cap, the effective rate equals R", Fast.EffectiveRateBytesPerSecond, uint64(20000000));
		UTEST_EQUAL("K keeps the stream at least 10 ms long", Fast.NumPackets, 167);
		UTEST_EQUAL("GetStreamBytes = K * L", Fast.GetStreamBytes(), uint64(167 * 1200));

		// Above the cap, the fastest shape is sent and the effective rate is the cap
		const FSLoPSStreamParams Capped = FSLoPSStreamParams::Make(0, 0, 200000000, Limits);
		UTEST_EQUAL("Above the cap, L = Lmax", Capped.PacketBytes, 1200);
		UTEST_EQUAL_TOLERANCE("Above the cap, T = FastMinPeriodSeconds", Capped.PeriodSeconds, 8e-6, 1e-12);
		UTEST_EQUAL("Above the cap, the effective rate is the cap", Capped.EffectiveRateBytesPerSecond, MaxCeiling);
		UTEST_EQUAL("K is clamped to MaxPacketsPerStream", Capped.NumPackets, 500);

		// R = 0 is not tested here: the ensure fires once per session, so a second run would not see it
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSStreamParamsPeriodLimits, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.StreamParams.PeriodLimits", TestFlags)
		bool FSLoPSStreamParamsPeriodLimits::RunTest(const FString& Parameters)
	{
		const FSLoPSLimits Limits = MakeLimits();
		for (double Rate = 50000.0; Rate < 400000000.0; Rate *= 1.07)
		{
			const FSLoPSStreamParams Params = FSLoPSStreamParams::Make(0, 0, static_cast<uint64>(Rate), Limits);
			const double Floor = Rate <= static_cast<double>(StandardCeiling) ? Limits.GetConfig().MinPeriodSeconds : Limits.GetConfig().FastMinPeriodSeconds;

			UTEST_TRUE(*FString::Printf(TEXT("T >= its floor at %.0f B/s"), Rate), Params.PeriodSeconds >= Floor * (1.0 - UE::SLoPS::Epsilon));
			UTEST_TRUE(*FString::Printf(TEXT("Lmin <= L <= Lmax at %.0f B/s"), Rate), Params.PacketBytes >= Limits.GetConfig().MinPacketBytes && Params.PacketBytes <= Limits.GetConfig().MaxPacketBytes);
			UTEST_TRUE(*FString::Printf(TEXT("Effective rate <= R at %.0f B/s"), Rate), Params.EffectiveRateBytesPerSecond <= static_cast<uint64>(Rate));
			UTEST_TRUE(*FString::Printf(TEXT("Effective rate <= the cap at %.0f B/s"), Rate), Params.EffectiveRateBytesPerSecond <= MaxCeiling);
			UTEST_TRUE(*FString::Printf(TEXT("K is within [PacketsPerStream, MaxPacketsPerStream] at %.0f B/s"), Rate),
				Params.NumPackets >= Limits.GetConfig().PacketsPerStream && Params.NumPackets <= Limits.GetConfig().MaxPacketsPerStream);
			UTEST_TRUE(*FString::Printf(TEXT("The stream lasts at least 10 ms, or K is at its maximum, at %.0f B/s"), Rate),
				Params.GetStreamDurationSeconds() >= Limits.GetConfig().MinStreamSeconds * (1.0 - UE::SLoPS::Epsilon) || Params.NumPackets == Limits.GetConfig().MaxPacketsPerStream);
		}
		return true;
	}

	// ---------------------------------------------------------------- StreamRecord

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSStreamRecordLossRate, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.StreamRecord.LossRate", TestFlags)
		bool FSLoPSStreamRecordLossRate::RunTest(const FString& Parameters)
	{
		FSLoPSStreamRecord Record;
		Record.Reset(FSLoPSStreamParams::Make(0, 0, 2500000, MakeLimits()));
		for (uint16 SeqNum = 0; SeqNum < 100; ++SeqNum)
		{
			Record.Packets.Emplace(SeqNum, 0, 0);
		}

		UTEST_EQUAL_TOLERANCE("No loss", Record.GetLossRate(), 0.f, EpsilonFloat);

		Record.Packets.Emplace(static_cast<uint16>(5), 0, 0);
		Record.Packets.Emplace(static_cast<uint16>(500), 0, 0);
		UTEST_EQUAL_TOLERANCE("Duplicates and out-of-range values are ignored", Record.GetLossRate(), 0.f, EpsilonFloat);

		Record.PacketsSentReported = 200;
		UTEST_EQUAL_TOLERANCE("The sender's count is clamped to K", Record.GetLossRate(), 0.f, EpsilonFloat);

		Record.Packets.RemoveAt(0, 50);
		Record.PacketsSentReported = -1;
		UTEST_EQUAL_TOLERANCE("Half missing with no sender count uses K", Record.GetLossRate(), 0.5f, 0.011f);

		Record.Reset(Record.Params);
		UTEST_EQUAL("Reset clears the capture", Record.Packets.Num(), 0);
		UTEST_EQUAL("Reset clears the sender count", Record.PacketsSentReported, -1);
		UTEST_TRUE("Reset keeps the allocation", Record.Packets.Max() >= 100);

		FSLoPSStreamRecord Partial;
		Partial.Reset(Record.Params);
		for (uint16 SeqNum = 0; SeqNum < 60; ++SeqNum)
		{
			Partial.Packets.Emplace(SeqNum, 0, 0);
		}
		Partial.PacketsSentReported = 80;
		UTEST_EQUAL_TOLERANCE("A sender count below K is the expected count", Partial.GetLossRate(), 0.25f, EpsilonFloat);

		return true;
	}

	// ---------------------------------------------------------------- Trend math

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSTrendMath, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.Trend.Math", TestFlags)
		bool FSLoPSTrendMath::RunTest(const FString& Parameters)
	{
		TArray<double> Ramp;
		for (int32 Index = 0; Index < 100; ++Index)
		{
			Ramp.Add(Index);
		}
		const TArray<double> Medians = FSLoPSTrendAnalyzer::ComputeGroupMedians(Ramp);
		UTEST_EQUAL("100 samples give 10 groups", Medians.Num(), 10);
		for (int32 Group = 0; Group < Medians.Num(); ++Group)
		{
			UTEST_EQUAL_TOLERANCE(*FString::Printf(TEXT("Median of group %d"), Group), Medians[Group], 10.0 * Group + 4.5, UE::SLoPS::Epsilon);
		}

		UTEST_EQUAL_TOLERANCE("PCT of a strict increase", FSLoPSTrendAnalyzer::ComputePCT(Medians), 1.f, EpsilonFloat);
		UTEST_EQUAL_TOLERANCE("PDT of a strict increase", FSLoPSTrendAnalyzer::ComputePDT(Medians), 1.f, EpsilonFloat);

		const TArray<double> Flat = { 5.0, 5.0, 5.0, 5.0 };
		UTEST_EQUAL_TOLERANCE("PCT of flat medians", FSLoPSTrendAnalyzer::ComputePCT(Flat), 0.f, EpsilonFloat);
		UTEST_EQUAL_TOLERANCE("PDT of flat medians is 0", FSLoPSTrendAnalyzer::ComputePDT(Flat), 0.f, EpsilonFloat);

		const TArray<double> Alternating = { 1.0, 2.0, 1.0, 2.0, 1.0 };
		UTEST_EQUAL_TOLERANCE("PCT of alternating medians", FSLoPSTrendAnalyzer::ComputePCT(Alternating), 0.5f, EpsilonFloat);
		UTEST_EQUAL_TOLERANCE("PDT of alternating medians", FSLoPSTrendAnalyzer::ComputePDT(Alternating), 0.f, EpsilonFloat);
		return true;
	}

	// ---------------------------------------------------------------- Trend classification

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSTrendClassifyRates, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.Trend.Classify.Rates", TestFlags)
		bool FSLoPSTrendClassifyRates::RunTest(const FString& Parameters)
	{
		// The false-positive rate for flat streams. If this fails, revisit the PCT/PDT thresholds.
		const FSLoPSLimits Limits = MakeLimits();
		FSLoPSFluidPathModel Path(11);
		const uint64 Available = static_cast<uint64>(Path.AvailableBytesPerSecond);

		constexpr int32 NumStreams = 50;
		int32 NumIncreasing = 0;
		int32 NumFlat = 0;
		for (int32 Index = 0; Index < NumStreams; ++Index)
		{
			NumIncreasing += FSLoPSTrendAnalyzer::Classify(MakeStream(Limits.GetConfig(), Available * 2, Path), Limits).Trend == ESLoPSStreamTrend::Increasing;
			NumFlat += FSLoPSTrendAnalyzer::Classify(MakeStream(Limits.GetConfig(), Available / 2, Path), Limits).Trend == ESLoPSStreamTrend::NonIncreasing;
		}
		AddInfo(FString::Printf(TEXT("R = 2A: %d/%d Increasing. R = A/2: %d/%d NonIncreasing."), NumIncreasing, NumStreams, NumFlat, NumStreams));

		UTEST_TRUE("At least 90% of streams at R = 2A are Increasing", NumIncreasing >= NumStreams * 9 / 10);
		UTEST_TRUE("At least 90% of streams at R = A/2 are NonIncreasing", NumFlat >= NumStreams * 9 / 10);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSTrendClassifyInvariance, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.Trend.Classify.Invariance", TestFlags)
		bool FSLoPSTrendClassifyInvariance::RunTest(const FString& Parameters)
	{
		const FSLoPSLimits Limits = MakeLimits();
		constexpr uint64 Rate = 5000000;

		FSLoPSFluidPathModel Path(21);
		FSLoPSFluidPathModel OffsetPath(21);
		OffsetPath.ClockOffsetUs = 1000000000;

		const FSLoPSStreamRecord Record = MakeStream(Limits.GetConfig(), Rate, Path);
		const FSLoPSTrendResult Base = FSLoPSTrendAnalyzer::Classify(Record, Limits);
		const FSLoPSTrendResult Offset = FSLoPSTrendAnalyzer::Classify(MakeStream(Limits.GetConfig(), Rate, OffsetPath), Limits);
		UTEST_EQUAL_TOLERANCE("A clock offset does not change PCT", Offset.PCT, Base.PCT, EpsilonFloat);
		UTEST_EQUAL_TOLERANCE("A clock offset does not change PDT", Offset.PDT, Base.PDT, EpsilonFloat);

		// Duplicates arrive 5 ms after the original, and two neighbors from different median groups arrive swapped.
		// If de-dup kept the late copy, the first group median would rise and PCT/PDT would change.
		FSLoPSStreamRecord Shuffled = Record;
		for (int32 Index = 0; Index < 10; ++Index)
		{
			const FSLoPSPacketSample& Original = Record.Packets[Index];
			Shuffled.Packets.Emplace(Original.Seq, Original.SenderTimeUs, Original.ReceiveTimeUs + 5000);
		}

		Shuffled.Packets.Swap(9, 10);   // K = 100: groups of 10, so 9 and 10 are in different groups

		const FSLoPSTrendResult ShuffledResult = FSLoPSTrendAnalyzer::Classify(Shuffled, Limits);
		UTEST_EQUAL_TOLERANCE("Duplicates and reordering do not change PCT", ShuffledResult.PCT, Base.PCT, EpsilonFloat);
		UTEST_EQUAL_TOLERANCE("Duplicates and reordering do not change PDT", ShuffledResult.PDT, Base.PDT, EpsilonFloat);
		UTEST_EQUAL_TOLERANCE("Duplicates do not count as received", ShuffledResult.LossRate, 0.f, EpsilonFloat);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSTrendClassifyDiscards, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.Trend.Classify.Discards", TestFlags)
		bool FSLoPSTrendClassifyDiscards::RunTest(const FString& Parameters)
	{
		const FSLoPSLimits Limits = MakeLimits();
		FSLoPSFluidPathModel Path(31);
		const FSLoPSStreamRecord Record = MakeStream(Limits.GetConfig(), 5000000, Path);

		FSLoPSStreamRecord HeavyLoss = Record;
		for (int32 Index = 0; Index < 20; ++Index)
		{
			RemoveEntry(HeavyLoss, 10);
		}
		const FSLoPSTrendResult HeavyResult = FSLoPSTrendAnalyzer::Classify(HeavyLoss, Limits);
		UTEST_TRUE("20% loss is discarded as ExcessiveLoss", HeavyResult.DiscardReason == ESLoPSDiscardReason::ExcessiveLoss);
		UTEST_EQUAL_TOLERANCE("The loss rate is reported for a discarded stream", HeavyResult.LossRate, 0.2f, static_cast<float>(UE::SLoPS::Epsilon));

		FSLoPSStreamRecord LightLoss = Record;
		for (int32 Index = 0; Index < 5; ++Index)
		{
			RemoveEntry(LightLoss, 10);
		}
		const FSLoPSTrendResult LightResult = FSLoPSTrendAnalyzer::Classify(LightLoss, Limits);
		UTEST_TRUE("5% loss is not discarded", LightResult.DiscardReason == ESLoPSDiscardReason::None);

		// Every fifth packet leaves two periods late, which makes two bad gaps each
		FSLoPSStreamRecord BadSpacing = Record;
		const int64 TwoPeriodsUs = FMath::RoundToInt64(2.0 * Record.Params.PeriodSeconds * 1e6);
		for (int32 Index = 5; Index < BadSpacing.Packets.Num(); Index += 5)
		{
			BadSpacing.Packets[Index].SenderTimeUs += TwoPeriodsUs;
		}
		UTEST_TRUE("Bad sender spacing is discarded", FSLoPSTrendAnalyzer::Classify(BadSpacing, Limits).DiscardReason == ESLoPSDiscardReason::SenderSpacing);

		FSLoPSConfig ShortConfig = Limits.GetConfig();
		ShortConfig.PacketsPerStream = 8;   // floor(sqrt(8)) = 2 groups
		ShortConfig.MinStreamSeconds = 0.0;
		UTEST_TRUE("Fewer than 3 groups is TooFewPackets",
			FSLoPSTrendAnalyzer::Classify(MakeStream(ShortConfig, 5000000, Path), FSLoPSLimits::FromConfig(ShortConfig)).DiscardReason == ESLoPSDiscardReason::TooFewPackets);
		return true;
	}

	// ---------------------------------------------------------------- Fleet

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSFleetVerdicts, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.Fleet.Verdicts", TestFlags)
		bool FSLoPSFleetVerdicts::RunTest(const FString& Parameters)
	{
		// N = 12, f = 0.7, so the threshold is ceil(8.4) = 9

		const FSLoPSLimits Limits = MakeLimits();
		FSLoPSFleetEvaluator Evaluator;

		Evaluator.Reset(FSLoPSStreamParams::Make(0, 0, 1, Limits), Limits);
		AddStreams(Evaluator, 9, ESLoPSStreamTrend::Increasing);
		AddStreams(Evaluator, 2, ESLoPSStreamTrend::NonIncreasing);
		UTEST_FALSE("No verdict before N valid streams", Evaluator.GetVerdict().IsSet());
		UTEST_EQUAL("One more stream is needed", Evaluator.GetStreamsNeeded(), 1);
		AddStreams(Evaluator, 1, ESLoPSStreamTrend::NonIncreasing);
		UTEST_TRUE("9 of 12 Increasing is RateAbove", HasVerdict(Evaluator, ESLoPSFleetVerdict::RateAbove));
		UTEST_EQUAL("No streams needed after a verdict", Evaluator.GetStreamsNeeded(), 0);

		Evaluator.Reset(FSLoPSStreamParams::Make(1, 0, 1, Limits), Limits);
		AddStreams(Evaluator, 9, ESLoPSStreamTrend::NonIncreasing);
		AddStreams(Evaluator, 3, ESLoPSStreamTrend::Increasing);
		UTEST_TRUE("9 of 12 NonIncreasing is RateBelow", HasVerdict(Evaluator, ESLoPSFleetVerdict::RateBelow));

		Evaluator.Reset(FSLoPSStreamParams::Make(2, 0, 1, Limits), Limits);
		AddStreams(Evaluator, 8, ESLoPSStreamTrend::Increasing);
		AddStreams(Evaluator, 4, ESLoPSStreamTrend::NonIncreasing);
		UTEST_TRUE("8 of 12 is GreyRegion", HasVerdict(Evaluator, ESLoPSFleetVerdict::GreyRegion));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSFleetLossAndDiscards, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.Fleet.LossAndDiscards", TestFlags)
		bool FSLoPSFleetLossAndDiscards::RunTest(const FString& Parameters)
	{
		const FSLoPSLimits Limits = MakeLimits();
		FSLoPSFleetEvaluator Evaluator;

		Evaluator.Reset(FSLoPSStreamParams::Make(0, 0, 1, Limits), Limits);
		AddStreams(Evaluator, 1, ESLoPSStreamTrend::Increasing, 0.11f);
		UTEST_TRUE("One stream above 10% loss aborts the fleet", HasVerdict(Evaluator, ESLoPSFleetVerdict::AbortedLoss));

		Evaluator.Reset(FSLoPSStreamParams::Make(1, 0, 1, Limits), Limits);
		AddStreams(Evaluator, 3, ESLoPSStreamTrend::Increasing, 0.05f);
		UTEST_FALSE("3 moderate-loss streams do not abort", Evaluator.GetVerdict().IsSet());
		AddStreams(Evaluator, 1, ESLoPSStreamTrend::Increasing, 0.05f);
		UTEST_TRUE("4 moderate-loss streams abort", HasVerdict(Evaluator, ESLoPSFleetVerdict::AbortedLoss));

		Evaluator.Reset(FSLoPSStreamParams::Make(2, 0, 1, Limits), Limits);
		AddStreams(Evaluator, 1, ESLoPSStreamTrend::Discarded, 0.2f);
		UTEST_TRUE("A discarded stream's loss still aborts", HasVerdict(Evaluator, ESLoPSFleetVerdict::AbortedLoss));

		Evaluator.Reset(FSLoPSStreamParams::Make(3, 0, 1, Limits), Limits);
		AddStreams(Evaluator, 12, ESLoPSStreamTrend::Discarded);
		UTEST_FALSE("Discarded streams do not count toward N", Evaluator.GetVerdict().IsSet());
		UTEST_EQUAL("12 replacement streams are allowed", Evaluator.GetStreamsNeeded(), 12);
		AddStreams(Evaluator, 12, ESLoPSStreamTrend::Discarded);
		UTEST_TRUE("2N attempts without N valid streams is Inconclusive", HasVerdict(Evaluator, ESLoPSFleetVerdict::Inconclusive));
		UTEST_EQUAL("Streams evaluated counts every attempt", Evaluator.GetStreamsEvaluated(), 24);
		return true;
	}

	// ---------------------------------------------------------------- Rate controller rules

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSRateRules, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.Rate.Rules", TestFlags)
		bool FSLoPSRateRules::RunTest(const FString& Parameters)
	{
		FSLoPSRateController Controller(MakeLimits(8000000));
		UTEST_EQUAL("The first rate is R0max", Controller.GetNextRate(), uint64(8000000));

		ApplyVerdict(Controller, 8000000, ESLoPSFleetVerdict::RateAbove, 0);
		UTEST_EQUAL("RateAbove sets Rmax", Controller.GetRange().Value, uint64(8000000));
		UTEST_EQUAL("No grey region: bisect", Controller.GetNextRate(), uint64(4000000));

		ApplyVerdict(Controller, 4000000, ESLoPSFleetVerdict::RateBelow, 0);
		UTEST_EQUAL("RateBelow sets Rmin", Controller.GetRange().Key, uint64(4000000));
		UTEST_EQUAL("RateBelow after a measured Rmax does not raise Rmax", Controller.GetRange().Value, uint64(8000000));
		UTEST_EQUAL("No grey region: bisect", Controller.GetNextRate(), uint64(6000000));

		ApplyVerdict(Controller, 6000000, ESLoPSFleetVerdict::GreyRegion, 0);
		UTEST_TRUE("The first grey verdict sets the grey region", Controller.GetGreyRegion().IsSet());
		UTEST_EQUAL("Grey at Gmax probes the upper side", Controller.GetNextRate(), uint64(7000000));

		FSLoPSRateController GreyCap(MakeLimits(0), 12000000);   // server cap = standard ceiling, so Rmax starts at the cap
		ApplyVerdict(GreyCap, 12000000, ESLoPSFleetVerdict::GreyRegion, 0);
		UTEST_FALSE("Grey at the ceiling does not stop the search", GreyCap.IsFinished());

		ApplyVerdict(Controller, 7000000, ESLoPSFleetVerdict::RateAbove, 0);
		UTEST_EQUAL("RateAbove with grey known: (Gmax + Rmax) / 2", Controller.GetNextRate(), uint64(6500000));
		ApplyVerdict(Controller, 6500000, ESLoPSFleetVerdict::RateAbove, 0);
		ApplyVerdict(Controller, 6250000, ESLoPSFleetVerdict::RateAbove, 0);
		ApplyVerdict(Controller, 6125000, ESLoPSFleetVerdict::RateAbove, 0);
		UTEST_EQUAL("The upper side is within chi, so the lower side is probed next", Controller.GetNextRate(), uint64(5000000));
		UTEST_FALSE("Not finished while the lower side is open", Controller.IsFinished());

		FSLoPSRateController Lossy(MakeLimits(8000000));
		ApplyVerdict(Lossy, 8000000, ESLoPSFleetVerdict::AbortedLoss, 0);
		UTEST_EQUAL("AbortedLoss sets Rmax", Lossy.GetRange().Value, uint64(8000000));
		UTEST_EQUAL("AbortedLoss bisects", Lossy.GetNextRate(), uint64(4000000));
		ApplyVerdict(Lossy, 7900000, ESLoPSFleetVerdict::RateBelow, 0);
		UTEST_TRUE("AbortedLoss marks Rmax as measured, so RateBelow next to it converges", Lossy.GetTerminationReason() == ESLoPSTerminationReason::Converged);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSRateGreyConverge, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.Rate.GreyConverge", TestFlags)
		bool FSLoPSRateGreyConverge::RunTest(const FString& Parameters)
	{
		// Standard rates: both sides of the grey region within chi
		for (const uint64 UpperGap : { Chi, Chi + 1 })
		{
			FSLoPSRateController Controller(MakeLimits(8000000));
			ApplyVerdict(Controller, 8000000, ESLoPSFleetVerdict::RateAbove, 0);
			ApplyVerdict(Controller, 4000000, ESLoPSFleetVerdict::RateBelow, 0);
			ApplyVerdict(Controller, 4000000 + Chi, ESLoPSFleetVerdict::GreyRegion, 0);
			ApplyVerdict(Controller, 8000000 - UpperGap, ESLoPSFleetVerdict::GreyRegion, 0);
			const bool bConverged = Controller.GetTerminationReason() == ESLoPSTerminationReason::GreyConverged;
			UTEST_EQUAL(*FString::Printf(TEXT("Upper gap %llu: GreyConverged only at <= chi"), UpperGap), bConverged, UpperGap <= Chi);
		}

		// Above 96 Mbit/s the grey threshold is 3% of Rmax: 0.03f * 100e6 truncates to 2,999,999
		for (const uint64 UpperGap : { uint64(2900000), uint64(3100000) })
		{
			FSLoPSRateController Controller(MakeLimits(100000000));
			ApplyVerdict(Controller, 100000000, ESLoPSFleetVerdict::RateAbove, 0);
			ApplyVerdict(Controller, 50000000, ESLoPSFleetVerdict::RateBelow, 0);
			ApplyVerdict(Controller, 52900000, ESLoPSFleetVerdict::GreyRegion, 0);
			ApplyVerdict(Controller, 100000000 - UpperGap, ESLoPSFleetVerdict::GreyRegion, 0);
			const bool bConverged = Controller.GetTerminationReason() == ESLoPSTerminationReason::GreyConverged;
			UTEST_EQUAL(*FString::Printf(TEXT("High rate, upper gap %llu: GreyConverged only within 3%%"), UpperGap), bConverged, UpperGap < 3000000);
		}

		// A grey region that the range moves past is dropped, not squeezed onto the range edge
		FSLoPSRateController Stale(MakeLimits(8000000));
		ApplyVerdict(Stale, 8000000, ESLoPSFleetVerdict::RateAbove, 0);
		ApplyVerdict(Stale, 6000000, ESLoPSFleetVerdict::GreyRegion, 0);
		ApplyVerdict(Stale, 7000000, ESLoPSFleetVerdict::RateBelow, 0);
		UTEST_FALSE("A grey region below Rmin is dropped", Stale.GetGreyRegion().IsSet());
		ApplyVerdict(Stale, 7180000, ESLoPSFleetVerdict::RateAbove, 0);
		UTEST_FALSE("A dropped grey region does not stop the search early", Stale.IsFinished());
		UTEST_EQUAL("The search bisects the range", Stale.GetNextRate(), uint64(7090000));

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSRateGrowthAndCeiling, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.Rate.GrowthAndCeiling", TestFlags)
		bool FSLoPSRateGrowthAndCeiling::RunTest(const FString& Parameters)
	{
		FSLoPSRateController Measured(MakeLimits(8000000));
		ApplyVerdict(Measured, 8000000, ESLoPSFleetVerdict::RateAbove, 0);
		ApplyVerdict(Measured, 7900000, ESLoPSFleetVerdict::RateBelow, 0);
		UTEST_EQUAL("A measured Rmax is not raised", Measured.GetRange().Value, uint64(8000000));
		UTEST_TRUE("Converged within omega", Measured.GetTerminationReason() == ESLoPSTerminationReason::Converged);

		FSLoPSRateController Growing(MakeLimits(1000000));
		ApplyVerdict(Growing, 1000000, ESLoPSFleetVerdict::RateBelow, 0);
		UTEST_EQUAL("RateBelow at the initial guess doubles Rmax", Growing.GetRange().Value, uint64(2000000));
		UTEST_EQUAL("The new Rmax is probed directly", Growing.GetNextRate(), uint64(2000000));

		// Above 96 Mbit/s, the search stops at 2% of Rmax. At Rmax = 100e6, that is 2e6.
		FSLoPSRateController HighRate(MakeLimits(100000000));
		ApplyVerdict(HighRate, 100000000, ESLoPSFleetVerdict::RateAbove, 0);
		ApplyVerdict(HighRate, 98500000, ESLoPSFleetVerdict::RateBelow, 0);
		UTEST_TRUE("A 1.5e6 range at 100e6 is converged", HighRate.GetTerminationReason() == ESLoPSTerminationReason::Converged);

		FSLoPSRateController GreyAtGuess(MakeLimits(2000000));
		ApplyVerdict(GreyAtGuess, 2000000, ESLoPSFleetVerdict::GreyRegion, 0);
		UTEST_EQUAL("Grey at the initial guess doubles Rmax", GreyAtGuess.GetRange().Value, uint64(4000000));
		UTEST_EQUAL("The new Rmax is probed directly after grey", GreyAtGuess.GetNextRate(), uint64(4000000));

		// The standard ceiling is no longer a ceiling. RateBelow there grows Rmax past it.
		FSLoPSRateController PastStandard(MakeLimits(StandardCeiling));
		ApplyVerdict(PastStandard, StandardCeiling, ESLoPSFleetVerdict::RateBelow, 0);
		UTEST_EQUAL("RateBelow at 96 Mbit/s doubles Rmax past it", PastStandard.GetRange().Value, uint64(2 * StandardCeiling));
		UTEST_EQUAL("The new Rmax is probed directly", PastStandard.GetNextRate(), uint64(2 * StandardCeiling));

		// RateBelow at the cap stops with Ceiling
		FSLoPSRateController AtCeiling(MakeLimits(MaxCeiling));
		ApplyVerdict(AtCeiling, MaxCeiling, ESLoPSFleetVerdict::RateBelow, 0);
		UTEST_TRUE("RateBelow at the cap stops with Ceiling", AtCeiling.GetTerminationReason() == ESLoPSTerminationReason::Ceiling);
		UTEST_TRUE("Ceiling counts as converged", AtCeiling.IsConverged());

		// The cap is 96 Mbit/s again
		FSLoPSConfig StandardOnly = MakeConfig(StandardCeiling);
		StandardOnly.FastMinPeriodSeconds = StandardOnly.MinPeriodSeconds;
		FSLoPSRateController StandardCap(FSLoPSLimits::FromConfig(StandardOnly));
		ApplyVerdict(StandardCap, StandardCeiling, ESLoPSFleetVerdict::RateBelow, 0);
		UTEST_TRUE("RateBelow at 96 Mbit/s stops with Ceiling", StandardCap.GetTerminationReason() == ESLoPSTerminationReason::Ceiling);

		FSLoPSRateController ServerCapped(MakeLimits(StandardCeiling), 5000000);
		UTEST_EQUAL("The server cap clamps the first rate", ServerCapped.GetNextRate(), uint64(5000000));

		FSLoPSRateController NoInitial(MakeLimits(0));
		UTEST_EQUAL("No R0max starts at the standard ceiling, not the cap", NoInitial.GetNextRate(), StandardCeiling);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSRateTermination, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.Rate.Termination", TestFlags)
		bool FSLoPSRateTermination::RunTest(const FString& Parameters)
	{
		constexpr uint64 TrueAvailable = 3300000;

		FSLoPSRateController Oracle(MakeLimits(8000000));
		while (!Oracle.IsFinished())
		{
			const uint64 Rate = Oracle.GetNextRate();
			ApplyVerdict(Oracle, Rate, UE::SLoPS::Tests::Oracle(Rate, TrueAvailable), 0);
		}
		const TPair<uint64, uint64> Range = Oracle.GetRange();
		UTEST_TRUE("Exact verdicts converge", Oracle.GetTerminationReason() == ESLoPSTerminationReason::Converged);
		UTEST_TRUE("The range contains A", Range.Key <= TrueAvailable && TrueAvailable <= Range.Value);
		UTEST_TRUE("The range is within omega", Range.Value - Range.Key <= Omega);

		FSLoPSConfig FewFleets = MakeConfig(8000000);
		FewFleets.MaxFleets = 2;
		FSLoPSRateController Limited(FSLoPSLimits::FromConfig(FewFleets));
		ApplyVerdict(Limited, 8000000, ESLoPSFleetVerdict::RateAbove, 0);
		ApplyVerdict(Limited, 4000000, ESLoPSFleetVerdict::RateBelow, 0);
		UTEST_TRUE("MaxFleets stops the search", Limited.GetTerminationReason() == ESLoPSTerminationReason::MaxFleets);

		FSLoPSConfig SmallBudget = MakeConfig(8000000);
		SmallBudget.MaxBytesBudget = 1000;
		FSLoPSRateController Budget(FSLoPSLimits::FromConfig(SmallBudget));
		ApplyVerdict(Budget, 8000000, ESLoPSFleetVerdict::RateAbove, 1000);
		UTEST_TRUE("The byte budget stops the search", Budget.GetTerminationReason() == ESLoPSTerminationReason::ByteBudget);

		FSLoPSRateController HighBudget(MakeLimits(StandardCeiling));
		UTEST_EQUAL("At 96 Mbit/s the configured budget applies", HighBudget.GetBytesBudget(), uint64(20 * 1024 * 1024));
		ApplyVerdict(HighBudget, StandardCeiling, ESLoPSFleetVerdict::RateBelow, 0);      // Rmax grows to 24e6
		UTEST_EQUAL("Above 96 Mbit/s the budget is 2 s at the peak Rmax", HighBudget.GetBytesBudget(), uint64(48000000));
		ApplyVerdict(HighBudget, 13000000, ESLoPSFleetVerdict::RateAbove, 0);             // Rmax drops to 13e6
		UTEST_EQUAL("The budget does not shrink with Rmax", HighBudget.GetBytesBudget(), uint64(48000000));
		ApplyVerdict(HighBudget, HighBudget.GetNextRate(), ESLoPSFleetVerdict::RateBelow, 48000000);
		UTEST_TRUE("The high-rate budget stops the search", HighBudget.GetTerminationReason() == ESLoPSTerminationReason::ByteBudget);

		FSLoPSRateController Timed(MakeLimits(8000000));
		Timed.Stop(ESLoPSTerminationReason::Timeout);
		Timed.Stop(ESLoPSTerminationReason::Aborted);
		UTEST_TRUE("The first external stop is kept", Timed.GetTerminationReason() == ESLoPSTerminationReason::Timeout);
		UTEST_FALSE("A timeout is not converged", Timed.IsConverged());

		// Above 96 Mbit/s, a second Inconclusive lowers the ceiling to just below the failed rate
		FSLoPSRateController HighUnclear(MakeLimits(2 * StandardCeiling));
		ApplyVerdict(HighUnclear, 2 * StandardCeiling, ESLoPSFleetVerdict::Inconclusive, 0);
		ApplyVerdict(HighUnclear, 2 * StandardCeiling, ESLoPSFleetVerdict::Inconclusive, 0);
		UTEST_FALSE("Two Inconclusive fleets above 96 Mbit/s do not abort", HighUnclear.IsFinished());
		UTEST_EQUAL("Rmax drops below the failed rate", HighUnclear.GetRange().Value, 2 * StandardCeiling - 1);
		UTEST_EQUAL("The search bisects below it", HighUnclear.GetNextRate(), (2 * StandardCeiling - 1) / 2);
		ApplyVerdict(HighUnclear, 2 * StandardCeiling - 1, ESLoPSFleetVerdict::RateBelow, 0);
		UTEST_TRUE("RateBelow at the lowered ceiling stops with Ceiling", HighUnclear.GetTerminationReason() == ESLoPSTerminationReason::Ceiling);

		FSLoPSRateController Unclear(MakeLimits(8000000));
		ApplyVerdict(Unclear, 8000000, ESLoPSFleetVerdict::Inconclusive, 0);
		UTEST_EQUAL("Inconclusive repeats the rate", Unclear.GetNextRate(), uint64(8000000));
		UTEST_FALSE("One Inconclusive does not stop", Unclear.IsFinished());
		ApplyVerdict(Unclear, 8000000, ESLoPSFleetVerdict::Inconclusive, 0);
		UTEST_TRUE("A second Inconclusive stops with Aborted", Unclear.GetTerminationReason() == ESLoPSTerminationReason::Aborted);
		return true;
	}

	// ---------------------------------------------------------------- Convergence

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSRateConverge, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.Rate.Converge.Available", TestFlags)
		bool FSLoPSRateConverge::RunTest(const FString& Parameters)
	{
		const FSLoPSLimits Limits = MakeLimits();
		const uint64 AvailableMbit[] = { 5, 20, 50, 90 };

		for (const uint64 Mbits : AvailableMbit)
		{
			const uint64 Available = Mbits * Mbit;
			FSLoPSFluidPathModel Path(static_cast<int32>(100 + Mbits));
			Path.AvailableBytesPerSecond = static_cast<double>(Available);

			const FSLoPSRateController Controller = RunSearch(Limits.GetConfig(), Path);
			const TPair<uint64, uint64> Range = Controller.GetRange();
			AddInfo(FString::Printf(TEXT("A = %llu Mbit/s: %s"), Mbits, *Describe(Controller)));

			UTEST_TRUE(*FString::Printf(TEXT("A = %llu Mbit/s converges"), Mbits),
				Controller.GetTerminationReason() == ESLoPSTerminationReason::Converged || Controller.GetTerminationReason() == ESLoPSTerminationReason::GreyConverged);
			UTEST_TRUE(*FString::Printf(TEXT("A = %llu Mbit/s is inside the range, within chi"), Mbits),
				Range.Key <= Available + Chi && Available <= Range.Value + Chi);
			UTEST_TRUE(*FString::Printf(TEXT("A = %llu Mbit/s gives a narrow range"), Mbits), IsNarrow(Controller));
			UTEST_TRUE(*FString::Printf(TEXT("A = %llu Mbit/s stays within MaxFleets"), Mbits), Controller.GetFleetsRun() <= Limits.GetConfig().MaxFleets);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSRateConvergeEdges, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.Rate.Converge.Edges", TestFlags)
		bool FSLoPSRateConvergeEdges::RunTest(const FString& Parameters)
	{
		{
			// A is above R0max
			const FSLoPSLimits Limits = MakeLimits();
			FSLoPSFluidPathModel Path(201);
			Path.AvailableBytesPerSecond = 5000000.0;
			const FSLoPSRateController Controller = RunSearch(Limits.GetConfig(), Path);
			const TPair<uint64, uint64> Range = Controller.GetRange();
			AddInfo(FString::Printf(TEXT("A above R0max: %s"), *Describe(Controller)));
			UTEST_TRUE("A above R0max converges", Controller.IsConverged());
			UTEST_TRUE("A above R0max is inside the range, within chi", Range.Key <= 5000000 + Chi && 5000000 <= Range.Value + Chi);
			UTEST_TRUE("A above R0max gives a narrow range", IsNarrow(Controller));
		}

		{
			// A is between 96 Mbit/s and the cap, so the search grows past the standard ceiling and measures it
			const FSLoPSLimits Limits = MakeLimits(1000000);
			FSLoPSFluidPathModel Path(202);
			Path.AvailableBytesPerSecond = 13500000.0;
			const FSLoPSRateController Controller = RunSearch(Limits.GetConfig(), Path);
			const TPair<uint64, uint64> Range = Controller.GetRange();
			const uint64 Tolerance = FMath::Max<uint64>(Chi, 405000);   // 3% of A, the high-rate grey resolution
			AddInfo(FString::Printf(TEXT("A above 96 Mbit/s: %s"), *Describe(Controller)));
			UTEST_TRUE("A above 96 Mbit/s converges", Controller.IsConverged() && Controller.GetTerminationReason() != ESLoPSTerminationReason::Ceiling);
			UTEST_TRUE("A above 96 Mbit/s is inside the range", Range.Key <= 13500000 + Tolerance && 13500000 <= Range.Value + Tolerance);
			UTEST_TRUE("A above 96 Mbit/s stays within MaxFleets", Controller.GetFleetsRun() <= Limits.GetConfig().MaxFleets);
			UTEST_TRUE("A above 96 Mbit/s gives a narrow range", IsNarrow(Controller));
		}

		{
			// A changes from stream to stream, so fleets near A get mixed verdicts
			const FSLoPSLimits Limits = MakeLimits();
			FSLoPSFluidPathModel Path(203);
			Path.AvailableBytesPerSecond = 2500000.0;
			Path.AvailableJitterBytesPerSecond = 500000.0;
			const FSLoPSRateController Controller = RunSearch(Limits.GetConfig(), Path);
			AddInfo(FString::Printf(TEXT("Varying A: %s"), *Describe(Controller)));
			UTEST_TRUE("A varying A produces a grey region", Controller.GetGreyRegion().IsSet());
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSStreamParamsStandardUnchanged, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.StreamParams.StandardUnchanged", TestFlags)
		bool FSLoPSStreamParamsStandardUnchanged::RunTest(const FString& Parameters)
	{
		// Up to 96 Mbit/s, the gigabit settings must not change any stream shape
		const FSLoPSConfig Gigabit = MakeConfig();
		FSLoPSConfig Standard = Gigabit;
		Standard.FastMinPeriodSeconds = Standard.MinPeriodSeconds;
		Standard.MinStreamSeconds = 0.0;

		for (double Rate = 50000.0; Rate <= static_cast<double>(StandardCeiling); Rate *= 1.05)
		{
			const FSLoPSStreamParams A = FSLoPSStreamParams::Make(0, 0, static_cast<uint64>(Rate), FSLoPSLimits::FromConfig(Gigabit));
			const FSLoPSStreamParams B = FSLoPSStreamParams::Make(0, 0, static_cast<uint64>(Rate), FSLoPSLimits::FromConfig(Standard));
			UTEST_TRUE(*FString::Printf(TEXT("Same shape at %.0f B/s"), Rate),
				A.PacketBytes == B.PacketBytes && A.NumPackets == B.NumPackets && A.PeriodSeconds == B.PeriodSeconds
				&& A.EffectiveRateBytesPerSecond == B.EffectiveRateBytesPerSecond);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSStreamParamsLimits, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.StreamParams.Limits", TestFlags)
		bool FSLoPSStreamParamsLimits::RunTest(const FString& Parameters)
	{
		FSLoPSConfig Bad;
		Bad.PacketsPerStream = 0;
		Bad.MaxPacketsPerStream = 100000;
		Bad.MinPacketBytes = 1500;
		Bad.MaxPacketBytes = 1200;          // below Lmin
		Bad.MinPeriodSeconds = 0.0;
		Bad.FastMinPeriodSeconds = 1.0;     // above Tmin
		Bad.StreamsPerFleet = 0;
		const FSLoPSLimits Limits = FSLoPSLimits::FromConfig(Bad);
		const FSLoPSConfig& C = Limits.GetConfig();
		UTEST_EQUAL("K is at least 1", C.PacketsPerStream, 1);
		UTEST_EQUAL("Kmax is at most 65536", C.MaxPacketsPerStream, UE::SLoPS::MaxSequenceCount);
		UTEST_EQUAL("Lmax is at least Lmin", C.MaxPacketBytes, 1500);
		UTEST_EQUAL_TOLERANCE("Tmin is at least 1 us", C.MinPeriodSeconds, UE::SLoPS::MinPeriodFloorSeconds, UE::SLoPS::Epsilon);
		UTEST_TRUE("The fast period is at most Tmin", C.FastMinPeriodSeconds <= C.MinPeriodSeconds);
		UTEST_EQUAL("N is at least 1", C.StreamsPerFleet, 1);
		UTEST_EQUAL("The standard rate and the cap use the same Lmax", Limits.GetStandardMaxRate(), Limits.GetMaxMeasurableRate());

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSLoPSRateConvergeGigabit, "System.Engine.Online.DownlinkBandwidthMeasurementTool.SLoPS.Rate.Converge.Gigabit", TestFlags)
		bool FSLoPSRateConvergeGigabit::RunTest(const FString& Parameters)
	{
		constexpr double GigabitPayload = 118'500'000.0;        // 1 Gbit/s Ethernet with 1200-byte payloads: 948 Mbit/s
		const FSLoPSLimits Limits = MakeLimits(0);              // No initial guess: start at 96 Mbit/s and grow

		struct FCase { const TCHAR* Name; double Available; double CoalescingUs; };
		const FCase Cases[] = {
				{ TEXT("300 Mbit/s"),          37'500'000.0,   0.0 },
				{ TEXT("600 Mbit/s, batched"), 75'000'000.0,   100.0 },
				{ TEXT("Idle 1 Gbit/s link"),  GigabitPayload, 0.0 },
				{ TEXT("Idle 1 Gbit/s link, batched"), GigabitPayload, 100.0 },
		};

		int32 Seed = 300;
		for (const FCase& Case : Cases)
		{
			FSLoPSFluidPathModel Path(Seed++);
			Path.CapacityBytesPerSecond = GigabitPayload;
			Path.AvailableBytesPerSecond = Case.Available;
			Path.NoiseSigmaUs = 20.0;
			Path.ReceiveCoalescingUs = Case.CoalescingUs;

			const FSLoPSRateController Controller = RunSearch(Limits.GetConfig(), Path);
			const TPair<uint64, uint64> Range = Controller.GetRange();
			const double Tolerance = 0.03 * Case.Available; // The 3% grey resolution
			AddInfo(FString::Printf(TEXT("%s: %s"), Case.Name, *Describe(Controller)));

			UTEST_TRUE(*FString::Printf(TEXT("%s gives a narrow range"), Case.Name), IsNarrow(Controller));
			UTEST_TRUE(*FString::Printf(TEXT("%s converges"), Case.Name),
				Controller.GetTerminationReason() == ESLoPSTerminationReason::Converged || Controller.GetTerminationReason() == ESLoPSTerminationReason::GreyConverged);
			UTEST_TRUE(*FString::Printf(TEXT("%s is inside the range, within 3%%"), Case.Name),
				static_cast<double>(Range.Key) <= Case.Available + Tolerance && Case.Available <= static_cast<double>(Range.Value) + Tolerance);
			UTEST_TRUE(*FString::Printf(TEXT("%s stays within MaxFleets"), Case.Name), Controller.GetFleetsRun() <= Limits.GetConfig().MaxFleets);
		}

		{
			// A 2.4 Gbit/s link with 2 Gbit/s available is above the 1.2 Gbit/s cap.
			FSLoPSFluidPathModel Path(310);
			Path.CapacityBytesPerSecond = 300'000'000.0;
			Path.AvailableBytesPerSecond = 250'000'000.0;
			const FSLoPSRateController Controller = RunSearch(Limits.GetConfig(), Path);
			AddInfo(FString::Printf(TEXT("Above the cap: %s"), *Describe(Controller)));
			UTEST_TRUE("Above the cap stops with Ceiling", Controller.GetTerminationReason() == ESLoPSTerminationReason::Ceiling);
		}
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
