// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RTCStatsCollector.h"

#include "Logging.h"
#include "PixelStreaming2PluginSettings.h"
#include "PixelStreaming2StatCategories.h"
#include "PixelStreaming2StatNames.h"
#include "EpicRtcStreamer.h"
#include "Templates/Overload.h"
#include "UtilsString.h"
#include "UtilsTemplates.h"
#include "Stats.h"

namespace UE::PixelStreaming2
{
	namespace Private
	{
		// The name of the type a stat variant is currently holding, for diagnostics.
		FString GetStatVariantTypeName(const FStatVariant& Variant)
		{
			auto TypeNameVisitor = UE::Overload(
				[](TYPE_OF_NULLPTR) -> FString
				{
					return TEXT("TYPE_OF_NULLPTR");
				},
				[](const FString&) -> FString
				{
					return TEXT("FString");
				},
				[](double) -> FString
				{
					return TEXT("double");
				},
				[](bool) -> FString
				{
					return TEXT("bool");
				},
				[]<typename T>(const T&) -> FString
				{
					static_assert(TAlwaysFalse_V<T>, "Unhandled FStatVariant alternative. Add an overload for it above.");
					return {};
				});

			return ::Visit(TypeNameVisitor, Variant);
		}
	} // namespace Private

	/**
	 * ---------- FStat ----------
	 */

	FStat FStat::Numeric(FStatConfig Config, double InitialValue, int NDecimalPlacesToPrint, bool bSmooth)
	{
		return FStat(Config, InitialValue, NDecimalPlacesToPrint, bSmooth);
	}

	FStat FStat::Textual(FStatConfig Config, FString InitialValue)
	{
		return FStat(Config, InitialValue);
	}

	FStat FStat::Boolean(FStatConfig Config, bool bInitialValue)
	{
		return FStat(Config, bInitialValue);
	}

	FStat::FStat(FStatConfig Config, double InitialValue, int NDecimalPlacesToPrint, bool bSmooth)
		: Name(Config.Name)
		, DisplayFlags(Config.DisplayFlags)
		, Alias(Config.Alias)
		, NDecimalPlacesToPrint(NDecimalPlacesToPrint)
		, bSmooth(bSmooth)
		, StatVariant(TInPlaceType<double>(), InitialValue)
	{
	}

	FStat::FStat(FStatConfig Config, FString InitialValue)
		: Name(Config.Name)
		, DisplayFlags(Config.DisplayFlags)
		, Alias(Config.Alias)
		, StatVariant(TInPlaceType<FString>(), InitialValue)
	{
		checkf(!(Config.DisplayFlags & EDisplayFlags::GRAPH), TEXT("Text based stats cannot be graphed"));
	}

	FStat::FStat(FStatConfig Config, bool bInitialValue)
		: Name(Config.Name)
		, DisplayFlags(Config.DisplayFlags)
		, Alias(Config.Alias)
		, StatVariant(TInPlaceType<bool>(), bInitialValue)
	{
		checkf(!(Config.DisplayFlags & EDisplayFlags::GRAPH), TEXT("Boolean based stats cannot be graphed"));
	}

	FString FStat::ToString()
	{
		auto ToStringVisitor = UE::Overload(
			[](TYPE_OF_NULLPTR) -> FString
			{
				checkNoEntry();
				return {};
			},
			[](const FString& Value) -> FString
			{
				return Value;
			},
			[this](double Value) -> FString
			{
				return FString::Printf(TEXT("%.*f"), NDecimalPlacesToPrint, Value);
			},
			[](bool bValue) -> FString
			{
				return bValue ? TEXT("true") : TEXT("false");
			},
			[]<typename T>(const T&) -> FString
			{
				static_assert(Private::TAlwaysFalse_V<T>, "Unhandled FStatVariant alternative. Add an overload for it above.");
				return {};
			});

		return ::Visit(ToStringVisitor, StatVariant);
	}

	bool FStat::SetValue(FStatVariant ValueVariant)
	{
		if (ValueVariant.IsType<TYPE_OF_NULLPTR>())
		{
			return false;
		}

		if (ValueVariant.GetIndex() != StatVariant.GetIndex())
		{
			UE_LOGFMT(LogPixelStreaming2RTC, Warning, "Attempted to assign a {ValueType} to a {StatType} stat!. The operation wasn't successful!", Private::GetStatVariantTypeName(ValueVariant), Private::GetStatVariantTypeName(StatVariant));
			return false;
		}

		PrevStatVariant = StatVariant;

		auto SetValueVisitor = UE::Overload(
			[](TYPE_OF_NULLPTR) -> bool
			{
				// Filtered out above, so this alternative can never reach the visitor.
				checkNoEntry();
				return false;
			},
			[this](const FString& NewValue) -> bool
			{
				const FString PrevValue = StatVariant.Get<FString>();

				StatVariant.Set<FString>(NewValue);

				return PrevValue != NewValue;
			},
			[this](double NewValue) -> bool
			{
				const double PrevValue = StatVariant.Get<double>();

				if (bSmooth)
				{
					const int MaxSamples = 60;
					const int NumSamplesToUse = FGenericPlatformMath::Min(MaxSamples, NumSamples + 1);

					if (NumSamplesToUse < MaxSamples)
					{
						NewValue = CalcMA(PrevValue, NumSamples - 1, NewValue);
					}
					else
					{
						NewValue = CalcEMA(PrevValue, NumSamples - 1, NewValue);
					}
					NumSamples++;
				}

				StatVariant.Set<double>(NewValue);

				return PrevValue != NewValue;
			},
			[this](bool bNewValue) -> bool
			{
				const bool bPrevValue = StatVariant.Get<bool>();

				StatVariant.Set<bool>(bNewValue);

				return bPrevValue != bNewValue;
			},
			[]<typename T>(const T&) -> bool
			{
				static_assert(Private::TAlwaysFalse_V<T>, "Unhandled FStatVariant alternative. Add an overload for it above.");
				return false;
			});

		return ::Visit(SetValueVisitor, ValueVariant);
	}

	FStatVariant FStat::GetValueVariant() const 
	{ 
		return StatVariant; 
	}

	template <>
	FString FStat::GetValue()
	{
		if (!StatVariant.IsType<FString>())
		{
			checkf(false, TEXT("Tried to get a string value from a non-string stat!"));
			return TEXT("");
		}

		return StatVariant.Get<FString>();
	}

	template <>
	double FStat::GetValue()
	{
		if (!StatVariant.IsType<double>())
		{
			checkf(false, TEXT("Tried to get a numeric value from a non-numeric stat!"));
			return -1.f;
		}

		return StatVariant.Get<double>();
	}

	template <>
	bool FStat::GetValue()
	{
		if (!StatVariant.IsType<bool>())
		{
			checkf(false, TEXT("Tried to get a boolean value from a non-boolean stat!"));
			return false;
		}

		return StatVariant.Get<bool>();
	}

	template <>
	FString FStat::GetPrevValue()
	{
		if (!PrevStatVariant.IsType<FString>())
		{
			checkf(false, TEXT("Tried to get a string value from a non-string stat!"));
			return TEXT("");
		}

		return PrevStatVariant.Get<FString>();
	}

	template <>
	double FStat::GetPrevValue()
	{
		if (!PrevStatVariant.IsType<double>())
		{
			checkf(false, TEXT("Tried to get a numeric value from a non-numeric stat!"));
			return -1.f;
		}

		return PrevStatVariant.Get<double>();
	}

	template <>
	bool FStat::GetPrevValue()
	{
		if (!PrevStatVariant.IsType<bool>())
		{
			checkf(false, TEXT("Tried to get a boolean value from a non-boolean stat!"));
			return false;
		}

		return PrevStatVariant.Get<bool>();
	}

	bool FStat::operator==(const FStat& Other) const
	{
		return Name == Other.Name;
	}

	bool FStat::IsHidden()
	{
		return DisplayFlags == EDisplayFlags::HIDDEN;
	}

	bool FStat::ShouldGraph()
	{
		return DisplayFlags & EDisplayFlags::GRAPH;
	}

	bool FStat::ShouldDisplayText()
	{
		return DisplayFlags & EDisplayFlags::TEXT;
	}

	FName FStat::GetName() const
	{
		return Name;
	}

	FName FStat::GetDisplayName() const
	{
		return Alias.Get(Name);
	}

	double FStat::CalcMA(double InPrevAvg, int InNumSamples, double InValue)
	{
		const double Result = InNumSamples * InPrevAvg + InValue;
		return Result / (InPrevAvg + 1.0);
	}

	double FStat::CalcEMA(double InPrevAvg, int InNumSamples, double InValue)
	{
		const double Mult = 2.0 / (InNumSamples + 1.0);
		const double Result = (InValue - InPrevAvg) * Mult + InPrevAvg;
		return Result;
	}

	TSharedPtr<FRTCStatsCollector> FRTCStatsCollector::Create(const FString& PlayerId)
	{
		TSharedPtr<FRTCStatsCollector> StatsCollector = TSharedPtr<FRTCStatsCollector>(new FRTCStatsCollector(PlayerId));

		if (UPixelStreaming2PluginSettings::FDelegates* Delegates = UPixelStreaming2PluginSettings::Delegates())
		{
			Delegates->OnWebRTCDisableStatsChanged.AddSP(StatsCollector.ToSharedRef(), &FRTCStatsCollector::OnWebRTCDisableStatsChanged);
		}

		return StatsCollector;
	}

	FRTCStatsCollector::FRTCStatsCollector()
		: FRTCStatsCollector(INVALID_PLAYER_ID)
	{
	}

	FRTCStatsCollector::FRTCStatsCollector(const FString& PlayerId)
		: AssociatedPlayerId(PlayerId)
		, LastCalculationCycles(FPlatformTime::Cycles64())
		, bIsEnabled(!UPixelStreaming2PluginSettings::CVarWebRTCDisableStats.GetValueOnAnyThread())
		, CandidatePairStatsSink(MakeUnique<FCandidatePairStatsSink>(PixelStreaming2StatCategories::CandidatePair))
	{
	}

	void FRTCStatsCollector::OnWebRTCDisableStatsChanged(IConsoleVariable* Var)
	{
		bIsEnabled = !Var->GetBool();
	}

	void FRTCStatsCollector::Process(const EpicRtcConnectionStats& InStats)
	{
		FStats* PSStats = FStats::Get();
		if (!bIsEnabled || !PSStats || IsEngineExitRequested())
		{
			return;
		}

		uint64 CyclesNow = FPlatformTime::Cycles64();
		double SecondsDelta = FGenericPlatformTime::ToSeconds64(CyclesNow - LastCalculationCycles);

		// Local video stats
		for (uint64 i = 0; i < InStats._localVideoTracks._size; i++)
		{
			const EpicRtcLocalVideoTrackStats& LocalVideoTrackStats = InStats._localVideoTracks._ptr[i];

			// Process video source stats
			if (!VideoSourceSinks.Contains(i))
			{
				FString SinkName = FString::Printf(TEXT("%ls [%llu]"), *PixelStreaming2StatCategories::VideoSource, i);
				VideoSourceSinks.Add(i, MakeUnique<FVideoSourceStatsSink>(SinkName));
			}

			VideoSourceSinks[i]->Process(LocalVideoTrackStats._source, AssociatedPlayerId, SecondsDelta);

			// Process video codec stats
			if (!VideoCodecSinks.Contains(i))
			{
				FString SinkName = FString::Printf(TEXT("%ls [%llu]"), *PixelStreaming2StatCategories::VideoCodec, i);
				VideoCodecSinks.Add(i, MakeUnique<FVideoCodecStatsSink>(SinkName));
			}

			VideoCodecSinks[i]->Process(LocalVideoTrackStats._codec, AssociatedPlayerId, SecondsDelta);

			// Process video track rtp stats
			if (!LocalVideoTrackSinks.Contains(i))
			{
				LocalVideoTrackSinks.Add(i, {});
			}

			TMap<uint32, TUniquePtr<FRTPLocalVideoTrackStatsSink>>& SsrcSinks = LocalVideoTrackSinks[i];
			for (int j = 0; j < LocalVideoTrackStats._rtp._size; j++)
			{
				const EpicRtcLocalTrackRtpStats& RtpStats = LocalVideoTrackStats._rtp._ptr[j];

				if (!SsrcSinks.Contains(RtpStats._local._ssrc))
				{
					FString SinkName = FString::Printf(TEXT("%ls [%llu] (%ls)"), *PixelStreaming2StatCategories::LocalVideoTrack, i, *ToString(RtpStats._local._rid));
					SsrcSinks.Add(RtpStats._local._ssrc, MakeUnique<FRTPLocalVideoTrackStatsSink>(SinkName));
				}

				SsrcSinks[RtpStats._local._ssrc]->Process(RtpStats, AssociatedPlayerId, SecondsDelta);
			}
		}

		// Local audio stats
		for (uint64 i = 0; i < InStats._localAudioTracks._size; i++)
		{
			const EpicRtcLocalAudioTrackStats& LocalAudioTrackStats = InStats._localAudioTracks._ptr[i];

			// Process audio source stats
			if (!AudioSourceSinks.Contains(i))
			{
				FString SinkName = FString::Printf(TEXT("%ls [%llu]"), *PixelStreaming2StatCategories::AudioSource, i);
				AudioSourceSinks.Add(i, MakeUnique<FAudioSourceStatsSink>(SinkName));
			}

			AudioSourceSinks[i]->Process(LocalAudioTrackStats._source, AssociatedPlayerId, SecondsDelta);

			// Process audio codec stats
			if (!AudioCodecSinks.Contains(i))
			{
				FString SinkName = FString::Printf(TEXT("%ls [%llu]"), *PixelStreaming2StatCategories::AudioCodec, i);
				AudioCodecSinks.Add(i, MakeUnique<FAudioCodecStatsSink>(SinkName));
			}

			AudioCodecSinks[i]->Process(LocalAudioTrackStats._codec, AssociatedPlayerId, SecondsDelta);

			// Process audio track rtp stats
			if (!LocalAudioTrackSinks.Contains(i))
			{
				LocalAudioTrackSinks.Add(i, {});
			}

			TMap<uint32, TUniquePtr<FRTPLocalAudioTrackStatsSink>>& SsrcSinks = LocalAudioTrackSinks[i];
			const EpicRtcLocalTrackRtpStats&						RtpStats = LocalAudioTrackStats._rtp;

			if (!SsrcSinks.Contains(RtpStats._local._ssrc))
			{
				FString SinkName = FString::Printf(TEXT("%ls [%llu] (%ls)"), *PixelStreaming2StatCategories::LocalAudioTrack, i, *ToString(RtpStats._local._rid));
				SsrcSinks.Add(RtpStats._local._ssrc, MakeUnique<FRTPLocalAudioTrackStatsSink>(SinkName));
			}

			SsrcSinks[RtpStats._local._ssrc]->Process(RtpStats, AssociatedPlayerId, SecondsDelta);
		}

		// remote video stats
		for (uint64 i = 0; i < InStats._remoteVideoTracks._size; i++)
		{
			const EpicRtcRemoteTrackStats& RemoteVideoTrackStats = InStats._remoteVideoTracks._ptr[i];

			// Process video track rtp stats
			if (!RemoteVideoTrackSinks.Contains(i))
			{
				RemoteVideoTrackSinks.Add(i, {});
			}

			TMap<uint32, TUniquePtr<FRTPRemoteVideoTrackStatsSink>>& SsrcSinks = RemoteVideoTrackSinks[i];
			const EpicRtcRemoteTrackRtpStats&					RtpStats = RemoteVideoTrackStats._rtp;

			if (!SsrcSinks.Contains(RtpStats._local._ssrc))
			{
				FString SinkName = FString::Printf(TEXT("%ls [%llu] (%u)"), *PixelStreaming2StatCategories::RemoteVideoTrack, i, RtpStats._local._ssrc);
				SsrcSinks.Add(RtpStats._local._ssrc, MakeUnique<FRTPRemoteVideoTrackStatsSink>(SinkName));
			}

			SsrcSinks[RtpStats._local._ssrc]->Process(RtpStats, AssociatedPlayerId, SecondsDelta);
		}

		// remote audio stats
		for (uint64 i = 0; i < InStats._remoteAudioTracks._size; i++)
		{
			const EpicRtcRemoteTrackStats& RemoteAudioTrackStats = InStats._remoteAudioTracks._ptr[i];

			// Process audio track rtp stats
			if (!RemoteAudioTrackSinks.Contains(i))
			{
				RemoteAudioTrackSinks.Add(i, {});
			}

			TMap<uint32, TUniquePtr<FRTPRemoteAudioTrackStatsSink>>& SsrcSinks = RemoteAudioTrackSinks[i];
			const EpicRtcRemoteTrackRtpStats&					RtpStats = RemoteAudioTrackStats._rtp;

			if (!SsrcSinks.Contains(RtpStats._local._ssrc))
			{
				FString SinkName = FString::Printf(TEXT("%ls [%llu] (%u)"), *PixelStreaming2StatCategories::RemoteAudioTrack, i, RtpStats._local._ssrc);
				SsrcSinks.Add(RtpStats._local._ssrc, MakeUnique<FRTPRemoteAudioTrackStatsSink>(SinkName));
			}

			SsrcSinks[RtpStats._local._ssrc]->Process(RtpStats, AssociatedPlayerId, SecondsDelta);
		}

		// data track stats
		for (uint64 i = 0; i < InStats._dataTracks._size; i++)
		{
			const EpicRtcDataTrackStats& DataTrackStats = InStats._dataTracks._ptr[i];

			// Process data track stats
			if (!DataTrackSinks.Contains(i))
			{
				FString SinkName = FString::Printf(TEXT("%ls [%llu]"), *PixelStreaming2StatCategories::DataChannel, i);
				DataTrackSinks.Add(i, MakeUnique<FDataTrackStatsSink>(SinkName));
			}

			DataTrackSinks[i]->Process(DataTrackStats, AssociatedPlayerId, SecondsDelta);
		}

		// transport stats
		if (InStats._transports._size > 0)
		{
			//(Nazar.Rudenko): More than one transport is possible only if we are not using bundle which we do
			const EpicRtcTransportStats& Transport = InStats._transports._ptr[0];
			FString						 SelectedPairId = ToString(Transport._selectedCandidatePairId);
			for (int i = 0; i < Transport._candidatePairs._size; i++)
			{
				FString PairId = ToString(Transport._candidatePairs._ptr[i]._id);
				if (SelectedPairId == PairId)
				{
					CandidatePairStatsSink->Process(Transport._candidatePairs._ptr[i], AssociatedPlayerId, SecondsDelta);
				}
			}
		}

		LastCalculationCycles = CyclesNow;
	}
	/**
	 * ---------- FRTPLocalVideoTrackSink ----------
	 */
	FRTCStatsCollector::FRTPLocalVideoTrackStatsSink::FRTPLocalVideoTrackStatsSink(const FString& InCategory)
		: FStatsSink(InCategory)
	{
		// These stats will be extracted from the stat reports and emitted straight to screen
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::FirCount }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::PliCount }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::NackCount }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::RetransmittedBytesSent }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::TotalEncodeBytesTarget }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::KeyFramesEncoded }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::FrameWidth }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::FrameHeight }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::HugeFramesSent }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::PacketsLost }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::Jitter }, 0.f, 2));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::RoundTripTime }, 0.f, 2));
		AddStat(FStat::Textual({ .Name = PixelStreaming2StatNames::EncoderImplementation }));
		AddStat(FStat::Textual({ .Name = PixelStreaming2StatNames::QualityLimitationReason }));
		AddStat(FStat::Textual({ .Name = PixelStreaming2StatNames::Rid }));

		// These are values used to calculate extra values (stores time deltas etc)
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::TargetBitrate, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::FramesSent, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::BytesSent, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::QPSum, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::TotalEncodeTime, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::FramesEncoded, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::TotalPacketSendDelay, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::PacketsSent, .DisplayFlags = EDisplayFlags::HIDDEN }));

		// Calculated stats below:
		// FramesSent Per Second
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* SrcStat = StatSource.Get(PixelStreaming2StatNames::FramesSent);
			if (SrcStat && SrcStat->GetValue<double>() > 0)
			{
				const double PerSecond = (SrcStat->GetValue<double>() - SrcStat->GetPrevValue<double>()) / Period;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::FramesSentPerSecond, .DisplayFlags = static_cast<EDisplayFlags>(EDisplayFlags::TEXT | EDisplayFlags::GRAPH) }, PerSecond);
			}
			return {};
		});

		// Megabits sent Per Second
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* SrcStat = StatSource.Get(PixelStreaming2StatNames::BytesSent);
			if (SrcStat && SrcStat->GetValue<double>() > 0)
			{
				const double PerSecond = (SrcStat->GetValue<double>() - SrcStat->GetPrevValue<double>()) / Period;
				const double MegabitsPerSecond = PerSecond / 1'000'000.0 * 8.0;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::BitrateMegabits }, MegabitsPerSecond, 2);
			}
			return {};
		});

		// Bits sent Per Second
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* SrcStat = StatSource.Get(PixelStreaming2StatNames::BytesSent);
			if (SrcStat && SrcStat->GetValue<double>() > 0)
			{
				const double PerSecond = (SrcStat->GetValue<double>() - SrcStat->GetPrevValue<double>()) / Period;
				const double BitsPerSecond = PerSecond * 8.0;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::Bitrate, .DisplayFlags = EDisplayFlags::HIDDEN }, BitsPerSecond);
			}
			return {};
		});

		// Target megabits sent Per Second
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* TargetBpsStats = StatSource.Get(PixelStreaming2StatNames::TargetBitrate);
			if (TargetBpsStats && TargetBpsStats->GetValue<double>() > 0)
			{
				const double TargetBps = (TargetBpsStats->GetValue<double>() + TargetBpsStats->GetPrevValue<double>()) * 0.5f;
				const double MegabitsPerSecond = TargetBps / 1'000'000.0;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::TargetBitrateMegabits }, MegabitsPerSecond, 2);
			}
			return {};
		});

		// Encoded fps
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* SrcStat = StatSource.Get(PixelStreaming2StatNames::FramesEncoded);
			if (SrcStat && SrcStat->GetValue<double>() > 0)
			{
				const double PerSecond = (SrcStat->GetValue<double>() - SrcStat->GetPrevValue<double>()) / Period;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::EncodedFramesPerSecond }, PerSecond);
			}
			return {};
		});

		// Avg QP Per Frame
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* QPSumStat = StatSource.Get(PixelStreaming2StatNames::QPSum);
			FStat* EncodedFramesPerSecond = StatSource.Get(PixelStreaming2StatNames::EncodedFramesPerSecond);
			if (QPSumStat && QPSumStat->GetValue<double>() > 0
				&& EncodedFramesPerSecond && EncodedFramesPerSecond->GetValue<double>() > 0.0)
			{
				const double QPSumDeltaPerSecond = (QPSumStat->GetValue<double>() - QPSumStat->GetPrevValue<double>()) / Period;
				const double MeanQPPerFrame = QPSumDeltaPerSecond / EncodedFramesPerSecond->GetValue<double>();
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::MeanQPPerSecond }, MeanQPPerFrame);
			}
			return {};
		});

		// Mean EncodeTime (ms) Per Frame
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* TotalEncodeTimeStat = StatSource.Get(PixelStreaming2StatNames::TotalEncodeTime);
			FStat* EncodedFramesPerSecond = StatSource.Get(PixelStreaming2StatNames::EncodedFramesPerSecond);
			if (TotalEncodeTimeStat && TotalEncodeTimeStat->GetValue<double>() > 0
				&& EncodedFramesPerSecond && EncodedFramesPerSecond->GetValue<double>() > 0.0)
			{
				const double TotalEncodeTimePerSecond = (TotalEncodeTimeStat->GetValue<double>() - TotalEncodeTimeStat->GetPrevValue<double>()) / Period;
				const double MeanEncodeTimePerFrameMs = TotalEncodeTimePerSecond / EncodedFramesPerSecond->GetValue<double>() * 1000.0;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::MeanEncodeTime }, MeanEncodeTimePerFrameMs, 2);
			}
			return {};
		});

		// Mean SendDelay (ms) Per Packet
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* TotalSendDelayStat = StatSource.Get(PixelStreaming2StatNames::TotalPacketSendDelay);
			FStat* TotalPacketsSent = StatSource.Get(PixelStreaming2StatNames::PacketsSent);
			if (TotalSendDelayStat && TotalSendDelayStat->GetValue<double>() > 0.0
				&& TotalPacketsSent && TotalPacketsSent->GetValue<double>() > 0.0)
			{
				const double MeanSendDelayPerPacketMs = (TotalSendDelayStat->GetValue<double>() / TotalPacketsSent->GetValue<double>()) * 1000.0;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::MeanSendDelay }, MeanSendDelayPerPacketMs, 2);
			}
			return {};
		});
	}

	void FRTCStatsCollector::FRTPLocalVideoTrackStatsSink::Process(const EpicRtcLocalTrackRtpStats& InStats, const FString& PeerId, double SecondsDelta)
	{
		FStats* PSStats = FStats::Get();
		if (!PSStats)
		{
			return;
		}

		for (TPair<FName, FStat>& Tuple : Stats)
		{
			FStatVariant NewValue;
			if (Tuple.Key == PixelStreaming2StatNames::FirCount)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._firCount);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::PliCount)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._pliCount);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::NackCount)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._nackCount);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::RetransmittedBytesSent)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._retransmittedBytesSent);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::TotalEncodeBytesTarget)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._totalEncodedBytesTarget);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::KeyFramesEncoded)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._keyFramesEncoded);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::FrameWidth)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._frameWidth);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::FrameHeight)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._frameHeight);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::HugeFramesSent)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._hugeFramesSent);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::TotalPacketSendDelay)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._totalPacketSendDelay);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::TargetBitrate)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._targetBitrate);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::FramesSent)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._framesSent);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::BytesSent)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._bytesSent);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::QPSum)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._qpSum);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::TotalEncodeTime)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._totalEncodeTime);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::FramesEncoded)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._framesEncoded);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::EncoderImplementation)
			{
				NewValue = FStatVariant(TInPlaceType<FString>(), ToString(InStats._local._encoderImplementation));
			}
			else if (Tuple.Key == PixelStreaming2StatNames::PacketsSent)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._packetsSent);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::PacketsLost)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._remote._packetsLost);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::Jitter)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._remote._jitter * 1000.0);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::RoundTripTime)
			{
				// Skipped without an RTCP measurement, so the HUD shows nothing rather than a 0 that reads as a real 0ms RTT.
				if (InStats._remote._roundTripTimeMeasurements > 0)
				{
					NewValue = FStatVariant(TInPlaceType<double>(), InStats._remote._roundTripTime * 1000.0);
				}
			}
			else if (Tuple.Key == PixelStreaming2StatNames::QualityLimitationReason)
			{
				NewValue = FStatVariant(TInPlaceType<FString>(), ToString(InStats._local._qualityLimitationReason));
			}
			else if (Tuple.Key == PixelStreaming2StatNames::Rid)
			{
				NewValue = FStatVariant(TInPlaceType<FString>(), ToString(InStats._local._rid));
			}

			if (NewValue.IsType<TYPE_OF_NULLPTR>())
			{
				continue;
			}

			if (Tuple.Value.SetValue(NewValue))
			{
				PSStats->StorePeerStat(PeerId, Category, Tuple.Value);
			}
		}

		PostProcess(PSStats, PeerId, SecondsDelta);
	}

	/**
	 * ---------- FRTPLocalAudioTrackStatsSink ----------
	 */
	FRTCStatsCollector::FRTPLocalAudioTrackStatsSink::FRTPLocalAudioTrackStatsSink(const FString& InCategory)
		: FStatsSink(InCategory)
	{
		// These stats will be extracted from the stat reports and emitted straight to screen
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::NackCount }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::RetransmittedBytesSent }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::PacketsLost }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::Jitter }, 0.f, 2));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::RoundTripTime }, 0.f, 2));

		// These are values used to calculate extra values (stores time deltas etc)
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::TargetBitrate, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::BytesSent, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::TotalPacketSendDelay, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::PacketsSent, .DisplayFlags = EDisplayFlags::HIDDEN }));

		// Calculated stats below:
		// Kilobits sent Per Second, audio rarely reaches Mbps so Kbps is the readable scale
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* BytesSentStat = StatSource.Get(PixelStreaming2StatNames::BytesSent);
			if (BytesSentStat && BytesSentStat->GetValue<double>() > 0)
			{
				const double BytesSentPerSecond = (BytesSentStat->GetValue<double>() - BytesSentStat->GetPrevValue<double>()) / Period;
				const double KilobitsPerSecond = BytesSentPerSecond / 1'000.0 * 8.0;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::BitrateKilobits }, KilobitsPerSecond, 2);
			}
			return {};
		});

		// Bits sent Per Second
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* BytesSentStat = StatSource.Get(PixelStreaming2StatNames::BytesSent);
			if (BytesSentStat && BytesSentStat->GetValue<double>() > 0)
			{
				const double BytesSentPerSecond = (BytesSentStat->GetValue<double>() - BytesSentStat->GetPrevValue<double>()) / Period;
				const double BitsPerSecond = BytesSentPerSecond * 8.0;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::Bitrate, .DisplayFlags = EDisplayFlags::HIDDEN }, BitsPerSecond);
			}
			return {};
		});

		// Target kilobits sent Per Second
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* TargetBpsStats = StatSource.Get(PixelStreaming2StatNames::TargetBitrate);
			if (TargetBpsStats && TargetBpsStats->GetValue<double>() > 0)
			{
				const double TargetBps = (TargetBpsStats->GetValue<double>() + TargetBpsStats->GetPrevValue<double>()) * 0.5f;
				const double KilobitsPerSecond = TargetBps / 1'000.0;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::TargetBitrateKilobits }, KilobitsPerSecond, 2);
			}
			return {};
		});

		// Mean SendDelay (ms) Per Packet
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* TotalSendDelayStat = StatSource.Get(PixelStreaming2StatNames::TotalPacketSendDelay);
			FStat* TotalPacketsSent = StatSource.Get(PixelStreaming2StatNames::PacketsSent);
			if (TotalSendDelayStat && TotalSendDelayStat->GetValue<double>() > 0.0
				&& TotalPacketsSent && TotalPacketsSent->GetValue<double>() > 0.0)
			{
				const double MeanSendDelayPerPacketMs = (TotalSendDelayStat->GetValue<double>() / TotalPacketsSent->GetValue<double>()) * 1000.0;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::MeanSendDelay }, MeanSendDelayPerPacketMs, 2);
			}
			return {};
		});
	}

	void FRTCStatsCollector::FRTPLocalAudioTrackStatsSink::Process(const EpicRtcLocalTrackRtpStats& InStats, const FString& PeerId, double SecondsDelta)
	{
		FStats* PSStats = FStats::Get();
		if (!PSStats)
		{
			return;
		}

		for (TPair<FName, FStat>& Tuple : Stats)
		{
			FStatVariant NewValue;
			if (Tuple.Key == PixelStreaming2StatNames::NackCount)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._nackCount);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::RetransmittedBytesSent)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._retransmittedBytesSent);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::TotalPacketSendDelay)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._totalPacketSendDelay);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::PacketsSent)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._packetsSent);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::TargetBitrate)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._targetBitrate);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::BytesSent)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._bytesSent);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::PacketsLost)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._remote._packetsLost);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::Jitter)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._remote._jitter * 1000.0);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::RoundTripTime)
			{
				// Skipped without an RTCP measurement, so the HUD shows nothing rather than a 0 that reads as a real 0ms RTT.
				if (InStats._remote._roundTripTimeMeasurements > 0)
				{
					NewValue = FStatVariant(TInPlaceType<double>(), InStats._remote._roundTripTime * 1000.0);
				}
			}

			if (NewValue.IsType<TYPE_OF_NULLPTR>())
			{
				continue;
			}

			if (Tuple.Value.SetValue(NewValue))
			{
				PSStats->StorePeerStat(PeerId, Category, Tuple.Value);
			}
		}

		PostProcess(PSStats, PeerId, SecondsDelta);
	}

	/**
	 * ---------- FRTPRemoteVideoTrackStatsSink ----------
	 */
	FRTCStatsCollector::FRTPRemoteVideoTrackStatsSink::FRTPRemoteVideoTrackStatsSink(const FString& InCategory)
		: FStatsSink(InCategory)
	{
		// These stats will be extracted from the stat reports and emitted straight to screen
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::FirCount }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::PliCount }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::NackCount }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::RetransmittedBytesReceived }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::RetransmittedPacketsReceived }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::KeyFramesDecoded }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::FrameWidth }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::FrameHeight }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::PacketsLost }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::Jitter }, 0.f, 2));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::RoundTripTime }, 0.f, 2));
		AddStat(FStat::Textual({ .Name = PixelStreaming2StatNames::DecoderImplementation }));

		// These are values used to calculate extra values (stores time deltas etc)
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::FramesReceived, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::BytesReceived, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::QPSum, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::FramesDecoded, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::TotalDecodeTime, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::JitterBufferDelay, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::JitterBufferEmittedCount, .DisplayFlags = EDisplayFlags::HIDDEN }));

		// Calculated stats below:
		// FramesReceived Per Second
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* FramesReceivedStat = StatSource.Get(PixelStreaming2StatNames::FramesReceived);
			if (FramesReceivedStat && FramesReceivedStat->GetValue<double>() > 0)
			{
				const double FramesReceivedPerSecond = (FramesReceivedStat->GetValue<double>() - FramesReceivedStat->GetPrevValue<double>()) / Period;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::FramesReceivedPerSecond, .DisplayFlags = static_cast<EDisplayFlags>(EDisplayFlags::TEXT | EDisplayFlags::GRAPH) }, FramesReceivedPerSecond);
			}
			return {};
		});

		// Megabits received Per Second
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* BytesReceivedStat = StatSource.Get(PixelStreaming2StatNames::BytesReceived);
			if (BytesReceivedStat && BytesReceivedStat->GetValue<double>() > 0)
			{
				const double BytesReceivedPerSecond = (BytesReceivedStat->GetValue<double>() - BytesReceivedStat->GetPrevValue<double>()) / Period;
				const double MegabitsPerSecond = BytesReceivedPerSecond / 1'000'000.0 * 8.0;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::BitrateMegabits }, MegabitsPerSecond, 2);
			}
			return {};
		});

		// Bits received Per Second
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* BytesReceivedStat = StatSource.Get(PixelStreaming2StatNames::BytesReceived);
			if (BytesReceivedStat && BytesReceivedStat->GetValue<double>() > 0)
			{
				const double BytesReceivedPerSecond = (BytesReceivedStat->GetValue<double>() - BytesReceivedStat->GetPrevValue<double>()) / Period;
				const double BitsPerSecond = BytesReceivedPerSecond * 8.0;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::Bitrate, .DisplayFlags = EDisplayFlags::HIDDEN }, BitsPerSecond);
			}
			return {};
		});

		// Decoded fps
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* DecodedFramesStat = StatSource.Get(PixelStreaming2StatNames::FramesDecoded);
			if (DecodedFramesStat && DecodedFramesStat->GetValue<double>() > 0)
			{
				const double DecodedFramesPerSecond = (DecodedFramesStat->GetValue<double>() - DecodedFramesStat->GetPrevValue<double>()) / Period;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::DecodedFramesPerSecond }, DecodedFramesPerSecond);
			}
			return {};
		});

		// Avg QP Per Frame. Inbound tracks decode rather than encode, so this is per decoded frame.
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* QPSumStat = StatSource.Get(PixelStreaming2StatNames::QPSum);
			FStat* DecodedFramesPerSecond = StatSource.Get(PixelStreaming2StatNames::DecodedFramesPerSecond);
			if (QPSumStat && QPSumStat->GetValue<double>() > 0
				&& DecodedFramesPerSecond && DecodedFramesPerSecond->GetValue<double>() > 0.0)
			{
				const double QPSumDeltaPerSecond = (QPSumStat->GetValue<double>() - QPSumStat->GetPrevValue<double>()) / Period;
				const double MeanQPPerFrame = QPSumDeltaPerSecond / DecodedFramesPerSecond->GetValue<double>();
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::MeanQPPerSecond }, MeanQPPerFrame);
			}
			return {};
		});

		// Mean DecodeTime (ms) Per Frame
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* TotalDecodeTimeStat = StatSource.Get(PixelStreaming2StatNames::TotalDecodeTime);
			FStat* DecodedFramesPerSecond = StatSource.Get(PixelStreaming2StatNames::DecodedFramesPerSecond);
			if (TotalDecodeTimeStat && TotalDecodeTimeStat->GetValue<double>() > 0
				&& DecodedFramesPerSecond && DecodedFramesPerSecond->GetValue<double>() > 0.0)
			{
				const double TotalDecodeTimePerSecond = (TotalDecodeTimeStat->GetValue<double>() - TotalDecodeTimeStat->GetPrevValue<double>()) / Period;
				const double MeanDecodeTimePerFrameMs = TotalDecodeTimePerSecond / DecodedFramesPerSecond->GetValue<double>() * 1000.0;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::MeanDecodeTime }, MeanDecodeTimePerFrameMs, 2);
			}
			return {};
		});

		// Mean JitterBufferDelay (ms). The spec divisor is the emitted count, frames for video and samples for audio, so one form covers both.
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* JitterBufferDelayStat = StatSource.Get(PixelStreaming2StatNames::JitterBufferDelay);
			FStat* EmittedCountStat = StatSource.Get(PixelStreaming2StatNames::JitterBufferEmittedCount);
			if (JitterBufferDelayStat && JitterBufferDelayStat->GetValue<double>() > 0
				&& EmittedCountStat && EmittedCountStat->GetValue<double>() > 0)
			{
				const double DelayDelta = JitterBufferDelayStat->GetValue<double>() - JitterBufferDelayStat->GetPrevValue<double>();
				const double EmittedDelta = EmittedCountStat->GetValue<double>() - EmittedCountStat->GetPrevValue<double>();
				if (EmittedDelta > 0.0)
				{
					return FStat::Numeric({ .Name = PixelStreaming2StatNames::MeanJitterBufferDelay }, DelayDelta / EmittedDelta * 1000.0, 2);
				}
			}
			return {};
		});
	}

	void FRTCStatsCollector::FRTPRemoteVideoTrackStatsSink::Process(const EpicRtcRemoteTrackRtpStats& InStats, const FString& PeerId, double SecondsDelta)
	{
		FStats* PSStats = FStats::Get();
		if (!PSStats)
		{
			return;
		}

		for (TPair<FName, FStat>& Tuple : Stats)
		{
			FStatVariant NewValue;
			if (Tuple.Key == PixelStreaming2StatNames::FirCount)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._firCount);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::PliCount)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._pliCount);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::NackCount)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._nackCount);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::RetransmittedBytesReceived)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._retransmittedBytesReceived);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::RetransmittedPacketsReceived)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._retransmittedPacketsReceived);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::KeyFramesDecoded)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._keyFramesDecoded);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::FrameWidth)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._frameWidth);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::FrameHeight)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._frameHeight);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::FramesReceived)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._framesReceived);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::BytesReceived)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._bytesReceived);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::QPSum)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._qpSum);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::FramesDecoded)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._framesDecoded);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::PacketsLost)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._packetsLost);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::Jitter)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._jitter * 1000.0);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::TotalDecodeTime)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._totalDecodeTime);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::JitterBufferDelay)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._jitterBufferDelay);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::JitterBufferEmittedCount)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._jitterBufferEmittedCount);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::DecoderImplementation)
			{
				NewValue = FStatVariant(TInPlaceType<FString>(), ToString(InStats._local._decoderImplementation));
			}
			else if (Tuple.Key == PixelStreaming2StatNames::RoundTripTime)
			{
				// Skipped without an RTCP measurement, so the HUD shows nothing rather than a 0 that reads as a real 0ms RTT.
				if (InStats._remote._roundTripTimeMeasurements > 0)
				{
					NewValue = FStatVariant(TInPlaceType<double>(), InStats._remote._roundTripTime * 1000.0);
				}
			}

			if (NewValue.IsType<TYPE_OF_NULLPTR>())
			{
				continue;
			}

			if (Tuple.Value.SetValue(NewValue))
			{
				PSStats->StorePeerStat(PeerId, Category, Tuple.Value);
			}
		}

		PostProcess(PSStats, PeerId, SecondsDelta);
	}

	/**
	 * ---------- FRTPRemoteAudioTrackStatsSink ----------
	 */
	FRTCStatsCollector::FRTPRemoteAudioTrackStatsSink::FRTPRemoteAudioTrackStatsSink(const FString& InCategory)
		: FStatsSink(InCategory)
	{
		// These stats will be extracted from the stat reports and emitted straight to screen
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::NackCount }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::RetransmittedBytesReceived }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::RetransmittedPacketsReceived }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::PacketsLost }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::Jitter }, 0.f, 2));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::RoundTripTime }, 0.f, 2));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::AudioLevel }, 0.f, 3));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::TotalSamplesDuration }, 0.f, 2));
		AddStat(FStat::Textual({ .Name = PixelStreaming2StatNames::DecoderImplementation }));

		// These are values used to calculate extra values (stores time deltas etc)
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::BytesReceived, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::JitterBufferDelay, .DisplayFlags = EDisplayFlags::HIDDEN }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::JitterBufferEmittedCount, .DisplayFlags = EDisplayFlags::HIDDEN }));

		// Calculated stats below:
		// Kilobits received Per Second, audio rarely reaches Mbps so Kbps is the readable scale
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* BytesReceivedStat = StatSource.Get(PixelStreaming2StatNames::BytesReceived);
			if (BytesReceivedStat && BytesReceivedStat->GetValue<double>() > 0)
			{
				const double BytesReceivedPerSecond = (BytesReceivedStat->GetValue<double>() - BytesReceivedStat->GetPrevValue<double>()) / Period;
				const double KilobitsPerSecond = BytesReceivedPerSecond / 1'000.0 * 8.0;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::BitrateKilobits }, KilobitsPerSecond, 2);
			}
			return {};
		});

		// Bits received Per Second
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* BytesReceivedStat = StatSource.Get(PixelStreaming2StatNames::BytesReceived);
			if (BytesReceivedStat && BytesReceivedStat->GetValue<double>() > 0)
			{
				const double BytesReceivedPerSecond = (BytesReceivedStat->GetValue<double>() - BytesReceivedStat->GetPrevValue<double>()) / Period;
				const double BitsPerSecond = BytesReceivedPerSecond * 8.0;
				return FStat::Numeric({ .Name = PixelStreaming2StatNames::Bitrate, .DisplayFlags = EDisplayFlags::HIDDEN }, BitsPerSecond);
			}
			return {};
		});

		// Mean JitterBufferDelay (ms). For audio the emitted count is in samples rather than frames.
		Calculators.Add([](FStatsSink& StatSource, double Period) -> TOptional<FStat> {
			FStat* JitterBufferDelayStat = StatSource.Get(PixelStreaming2StatNames::JitterBufferDelay);
			FStat* EmittedCountStat = StatSource.Get(PixelStreaming2StatNames::JitterBufferEmittedCount);
			if (JitterBufferDelayStat && JitterBufferDelayStat->GetValue<double>() > 0
				&& EmittedCountStat && EmittedCountStat->GetValue<double>() > 0)
			{
				const double DelayDelta = JitterBufferDelayStat->GetValue<double>() - JitterBufferDelayStat->GetPrevValue<double>();
				const double EmittedDelta = EmittedCountStat->GetValue<double>() - EmittedCountStat->GetPrevValue<double>();
				if (EmittedDelta > 0.0)
				{
					return FStat::Numeric({ .Name = PixelStreaming2StatNames::MeanJitterBufferDelay }, DelayDelta / EmittedDelta * 1000.0, 2);
				}
			}
			return {};
		});
	}

	void FRTCStatsCollector::FRTPRemoteAudioTrackStatsSink::Process(const EpicRtcRemoteTrackRtpStats& InStats, const FString& PeerId, double SecondsDelta)
	{
		FStats* PSStats = FStats::Get();
		if (!PSStats)
		{
			return;
		}

		for (TPair<FName, FStat>& Tuple : Stats)
		{
			FStatVariant NewValue;
			if (Tuple.Key == PixelStreaming2StatNames::NackCount)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._nackCount);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::RetransmittedBytesReceived)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._retransmittedBytesReceived);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::RetransmittedPacketsReceived)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._retransmittedPacketsReceived);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::PacketsLost)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._packetsLost);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::Jitter)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._jitter * 1000.0);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::AudioLevel)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._audioLevel);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::TotalSamplesDuration)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._totalSamplesDuration);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::DecoderImplementation)
			{
				NewValue = FStatVariant(TInPlaceType<FString>(), ToString(InStats._local._decoderImplementation));
			}
			else if (Tuple.Key == PixelStreaming2StatNames::BytesReceived)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._bytesReceived);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::JitterBufferDelay)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._jitterBufferDelay);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::JitterBufferEmittedCount)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._local._jitterBufferEmittedCount);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::RoundTripTime)
			{
				// Skipped without an RTCP measurement, so the HUD shows nothing rather than a 0 that reads as a real 0ms RTT.
				if (InStats._remote._roundTripTimeMeasurements > 0)
				{
					NewValue = FStatVariant(TInPlaceType<double>(), InStats._remote._roundTripTime * 1000.0);
				}
			}

			if (NewValue.IsType<TYPE_OF_NULLPTR>())
			{
				continue;
			}

			if (Tuple.Value.SetValue(NewValue))
			{
				PSStats->StorePeerStat(PeerId, Category, Tuple.Value);
			}
		}

		PostProcess(PSStats, PeerId, SecondsDelta);
	}

	/**
	 * ---------- FRTPVideoSourceSink ----------
	 */
	FRTCStatsCollector::FVideoSourceStatsSink::FVideoSourceStatsSink(const FString& InCategory)
		: FStatsSink(InCategory)
	{
		// Track video source fps
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::SourceFps }));
	}

	void FRTCStatsCollector::FVideoSourceStatsSink::Process(const EpicRtcVideoSourceStats& InStats, const FString& PeerId, double SecondsDelta)
	{
		FStats* PSStats = FStats::Get();
		if (!PSStats)
		{
			return;
		}

		for (TPair<FName, FStat>& Tuple : Stats)
		{
			FStatVariant NewValue;
			if (Tuple.Key == PixelStreaming2StatNames::SourceFps)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._framesPerSecond);
			}

			if (NewValue.IsType<TYPE_OF_NULLPTR>())
			{
				continue;
			}

			if (Tuple.Value.SetValue(NewValue))
			{
				PSStats->StorePeerStat(PeerId, Category, Tuple.Value);
			}
		}

		PostProcess(PSStats, PeerId, SecondsDelta);
	}

	/**
	 * ---------- FRTPVideoCodecSink ----------
	 */
	FRTCStatsCollector::FVideoCodecStatsSink::FVideoCodecStatsSink(const FString& InCategory)
		: FStatsSink(InCategory)
	{
		AddStat(FStat::Textual({ .Name = PixelStreaming2StatNames::MimeType }));
	}

	void FRTCStatsCollector::FVideoCodecStatsSink::Process(const EpicRtcCodecStats& InStats, const FString& PeerId, double SecondsDelta)
	{
		FStats* PSStats = FStats::Get();
		if (!PSStats)
		{
			return;
		}

		for (TPair<FName, FStat>& Tuple : Stats)
		{
			FStatVariant NewValue;
			if (Tuple.Key == PixelStreaming2StatNames::MimeType)
			{
				NewValue = FStatVariant(TInPlaceType<FString>(), ToString(InStats._mimeType));
			}

			if (NewValue.IsType<TYPE_OF_NULLPTR>())
			{
				continue;
			}

			if (Tuple.Value.SetValue(NewValue))
			{
				PSStats->StorePeerStat(PeerId, Category, Tuple.Value);
			}
		}

		PostProcess(PSStats, PeerId, SecondsDelta);
	}

	/**
	 * ---------- FRTPAudioSourceSink ----------
	 */
	FRTCStatsCollector::FAudioSourceStatsSink::FAudioSourceStatsSink(const FString& InCategory)
		: FStatsSink(InCategory)
	{
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::AudioLevel }, 0.f, 2));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::TotalSamplesDuration }));
	}

	void FRTCStatsCollector::FAudioSourceStatsSink::Process(const EpicRtcAudioSourceStats& InStats, const FString& PeerId, double SecondsDelta)
	{
		FStats* PSStats = FStats::Get();
		if (!PSStats)
		{
			return;
		}

		for (TPair<FName, FStat>& Tuple : Stats)
		{
			FStatVariant NewValue;
			if (Tuple.Key == PixelStreaming2StatNames::AudioLevel)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._audioLevel);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::TotalSamplesDuration)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._totalSamplesDuration);
			}

			if (NewValue.IsType<TYPE_OF_NULLPTR>())
			{
				continue;
			}

			if (Tuple.Value.SetValue(NewValue))
			{
				PSStats->StorePeerStat(PeerId, Category, Tuple.Value);
			}
		}

		PostProcess(PSStats, PeerId, SecondsDelta);
	}

	/**
	 * ---------- FRTPAudioCodecSink ----------
	 */
	FRTCStatsCollector::FAudioCodecStatsSink::FAudioCodecStatsSink(const FString& InCategory)
		: FStatsSink(InCategory)
	{
		AddStat(FStat::Textual({ .Name = PixelStreaming2StatNames::MimeType }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::Channels }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::ClockRate }));
	}

	void FRTCStatsCollector::FAudioCodecStatsSink::Process(const EpicRtcCodecStats& InStats, const FString& PeerId, double SecondsDelta)
	{
		FStats* PSStats = FStats::Get();
		if (!PSStats)
		{
			return;
		}

		for (TPair<FName, FStat>& Tuple : Stats)
		{
			FStatVariant NewValue;
			if (Tuple.Key == PixelStreaming2StatNames::MimeType)
			{
				NewValue = FStatVariant(TInPlaceType<FString>(), ToString(InStats._mimeType));
			}
			else if (Tuple.Key == PixelStreaming2StatNames::Channels)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._channels);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::ClockRate)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._clockRate);
			}

			if (NewValue.IsType<TYPE_OF_NULLPTR>())
			{
				continue;
			}

			if (Tuple.Value.SetValue(NewValue))
			{
				PSStats->StorePeerStat(PeerId, Category, Tuple.Value);
			}
		}

		PostProcess(PSStats, PeerId, SecondsDelta);
	}

	/**
	 * ----------- FDataChannelSink -----------
	 */
	FRTCStatsCollector::FDataTrackStatsSink::FDataTrackStatsSink(const FString& InCategory)
		: FStatsSink(InCategory)
	{
		// These names are added as aliased names because `bytesSent` is ambiguous stat that is used across inbound-rtp, outbound-rtp, and data-channel
		// so to disambiguate which state we are referring to we record the `bytesSent` stat for the data-channel but store and report it as `data-channel-bytesSent`
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::MessagesSent, .Alias = PixelStreaming2StatNames::DataChannelMessagesSent, .DisplayFlags = static_cast<EDisplayFlags>(EDisplayFlags::TEXT | EDisplayFlags::GRAPH) }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::MessagesReceived, .Alias = PixelStreaming2StatNames::DataChannelMessagesReceived, .DisplayFlags = static_cast<EDisplayFlags>(EDisplayFlags::TEXT | EDisplayFlags::GRAPH) }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::BytesSent, .Alias = PixelStreaming2StatNames::DataChannelBytesSent, .DisplayFlags = static_cast<EDisplayFlags>(EDisplayFlags::TEXT | EDisplayFlags::GRAPH) }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::BytesReceived, .Alias = PixelStreaming2StatNames::DataChannelBytesReceived, .DisplayFlags = static_cast<EDisplayFlags>(EDisplayFlags::TEXT | EDisplayFlags::GRAPH) }));
	}

	void FRTCStatsCollector::FDataTrackStatsSink::Process(const EpicRtcDataTrackStats& InStats, const FString& PeerId, double SecondsDelta)
	{
		FStats* PSStats = FStats::Get();
		if (!PSStats)
		{
			return;
		}

		for (TPair<FName, FStat>& Tuple : Stats)
		{
			FStatVariant NewValue;
			if (Tuple.Key == PixelStreaming2StatNames::MessagesSent)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._messagesSent);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::MessagesReceived)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._messagesReceived);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::BytesSent)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._bytesSent);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::BytesReceived)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._bytesReceived);
			}

			if (NewValue.IsType<TYPE_OF_NULLPTR>())
			{
				continue;
			}

			if (Tuple.Value.SetValue(NewValue))
			{
				PSStats->StorePeerStat(PeerId, Category, Tuple.Value);
			}
		}

		PostProcess(PSStats, PeerId, SecondsDelta);
	}

	/**
	 * ---------- FRTPAudioSourceSink ----------
	 */
	FRTCStatsCollector::FCandidatePairStatsSink::FCandidatePairStatsSink(const FString& InCategory)
		: FStatsSink(InCategory)
	{
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::AvailableOutgoingBitrate }));
		AddStat(FStat::Numeric({ .Name = PixelStreaming2StatNames::AvailableIncomingBitrate }));
	}

	void FRTCStatsCollector::FCandidatePairStatsSink::Process(const EpicRtcIceCandidatePairStats& InStats, const FString& PeerId, double SecondsDelta)
	{
		FStats* PSStats = FStats::Get();
		if (!PSStats)
		{
			return;
		}

		for (TPair<FName, FStat>& Tuple : Stats)
		{
			FStatVariant NewValue;
			if (Tuple.Key == PixelStreaming2StatNames::AvailableOutgoingBitrate)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._availableOutgoingBitrate);
			}
			else if (Tuple.Key == PixelStreaming2StatNames::AvailableIncomingBitrate)
			{
				NewValue = FStatVariant(TInPlaceType<double>(), InStats._availableIncomingBitrate);
			}

			if (NewValue.IsType<TYPE_OF_NULLPTR>())
			{
				continue;
			}

			if (Tuple.Value.SetValue(NewValue))
			{
				PSStats->StorePeerStat(PeerId, Category, Tuple.Value);
			}
		}

		PostProcess(PSStats, PeerId, SecondsDelta);
	}

	/**
	 * --------- FStatsSink ------------------------
	 */
	FRTCStatsCollector::FStatsSink::FStatsSink(const FString& InCategory)
		: Category(InCategory)
	{
	}

	void FRTCStatsCollector::FStatsSink::PostProcess(FStats* PSStats, const FString& PeerId, double SecondsDelta)
	{
		// Every rate calculator divides by SecondsDelta. Two reports in the same tick is pathological, so skipping the pass is fine.
		if (SecondsDelta <= 0.0)
		{
			return;
		}

		for (auto& Calculator : Calculators)
		{
			TOptional<FStat> OptStatData = Calculator(*this, SecondsDelta);
			if (OptStatData.IsSet())
			{
				FStat& StatData = *OptStatData;
				AddStat(StatData);
				PSStats->StorePeerStat(PeerId, Category, StatData);
			}
		}
	}
} // namespace UE::PixelStreaming2