// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#include "epic_rtc/core/stats.h"

namespace UE::PixelStreaming2
{
	class FStats;
	
	namespace RTCStatCategories
	{
		const FString LocalVideoTrack = TEXT("video-track-outbound");
		const FString LocalAudioTrack = TEXT("audio-track-outbound");
		const FString VideoSource = TEXT("video-source");
		const FString AudioSource = TEXT("audio-source");
		const FString DataChannel = TEXT("data-channel");
		const FString RemoteVideoTrack = TEXT("video-track-inbound");
		const FString RemoteAudioTrack = TEXT("audio-track-inbound");
		const FString CandidatePair = TEXT("candidate-pair");
	} // namespace RTCStatCategories

	struct PIXELSTREAMING2RTC_API FStatData
	{
	public:
		enum EDisplayFlags : uint8
		{
			HIDDEN = 0,
			TEXT = 1 << 0,
			GRAPH = 1 << 1,
		};

	public:
		FStatData(FName InStatName, double InStatValue, int InNDecimalPlacesToPrint, bool bInSmooth = false)
			: StatName(InStatName)
			, StatValue(InStatValue)
			, NDecimalPlacesToPrint(InNDecimalPlacesToPrint)
			, bSmooth(bInSmooth)
		{
		}

		bool operator==(const FStatData& Other) const
		{
			return Equals(Other);
		}

		bool Equals(const FStatData& Other) const
		{
			return StatName == Other.StatName;
		}

		bool IsHidden() { return DisplayFlags == EDisplayFlags::HIDDEN; }
		bool ShouldGraph() { return DisplayFlags & EDisplayFlags::GRAPH; }
		bool ShouldDisplayText() { return DisplayFlags & EDisplayFlags::TEXT; }

		FName			 StatName;
		double			 StatValue;
		int				 NDecimalPlacesToPrint;
		bool			 bSmooth;
		double			 LastEMA = 0;
		int				 NumSamples = 0;
		uint8			 DisplayFlags = EDisplayFlags::TEXT; // Some stats we only wish to store or broadcast, but not display
		TOptional<FName> Alias;								 // Some stats need an alias that they are stored by/queried by to disambiguate them from other stats
	};

	FORCEINLINE uint32 GetTypeHash(const FStatData& Obj)
	{
		// From UnrealString.h
		return GetTypeHash(Obj.StatName);
	}

	class PIXELSTREAMING2RTC_API FRTCStatsCollector
	{
	public:
		static TSharedPtr<FRTCStatsCollector> Create(const FString& PlayerId);

	private:
		FRTCStatsCollector();
		explicit FRTCStatsCollector(const FString& PlayerId);

		void OnWebRTCDisableStatsChanged(IConsoleVariable* Var);

	public:
		void Process(const EpicRtcConnectionStats& InStats);

	private:
		/**
		 * ---------- FRTCTrackedStat -------------------
		 * Tracks a stat from WebRTC. Stores the current value and previous value.
		 */
		class FRTCTrackedStat
		{
		public:
			FRTCTrackedStat(FName StatName, int NDecimalPlaces)
				: LatestStat(StatName, 0.0, NDecimalPlaces)
			{
			}

			FRTCTrackedStat(FName StatName, int NDecimalPlaces, uint8 DisplayFlags)
				: LatestStat(StatName, 0.0, NDecimalPlaces)
			{
				LatestStat.DisplayFlags = DisplayFlags;
			}

			FRTCTrackedStat(FName StatName, FName Alias, int NDecimalPlaces, uint8 DisplayFlags);

			double			 CalculateDelta(double Period) const;
			double			 Average() const;
			const FStatData& GetLatestStat() const { return LatestStat; }
			void			 SetLatestValue(double InValue);

		private:
			FStatData LatestStat;
			double	  PrevValue = 0.0;
		};

		class FStatsSink
		{
		public:
			FStatsSink(FName InCategory);
			virtual ~FStatsSink() = default;
			virtual void Add(FName StatName, int NDecimalPlaces)
			{
				Stats.Add(StatName, FRTCTrackedStat(StatName, NDecimalPlaces, FStatData::EDisplayFlags::TEXT));
			}

			virtual void AddAliased(FName StatName, FName AliasedName, int NDecimalPlaces, uint8 DisplayFlags);
			virtual void AddNonRendered(FName StatName)
			{
				Stats.Add(StatName, FRTCTrackedStat(StatName, 2, FStatData::EDisplayFlags::HIDDEN));
			}
			virtual void AddStatCalculator(const TFunction<TOptional<FStatData>(FStatsSink&, double)>& Calculator)
			{
				Calculators.Add(Calculator);
			}
			// returns true if the value is worth storing (false if it started and remains zero)
			virtual bool			 UpdateValue(double NewValue, FRTCTrackedStat* SetValueHere);
			virtual FRTCTrackedStat* Get(const FName& StatName)
			{
				return Stats.Find(StatName);
			}
			virtual FStatData* GetCalculatedStat(const FName& StatName)
			{
				return CalculatedStats.Find(StatName);
			}
			virtual void PostProcess(FStats* PSStats, const FString& PeerId, double SecondsDelta);

			// Stats that are stored as is.
			TMap<FName, FRTCTrackedStat> Stats;
			// Stats we calculate based on the stats map above. This calculation is done in FStatsSink::PostProcess by the `Calculators` below.
			TMap<FName, FStatData>										 CalculatedStats;
			TArray<TFunction<TOptional<FStatData>(FStatsSink&, double)>> Calculators;

		protected:
			FName Category;
		};

		class FRTPLocalVideoTrackStatsSink : public FStatsSink
		{
		public:
			FRTPLocalVideoTrackStatsSink(FName Category);
			virtual ~FRTPLocalVideoTrackStatsSink() = default;
			void Process(const EpicRtcLocalTrackRtpStats& InStats, const FString& PeerId, double SecondsDelta);
		};

		class FRTPLocalAudioTrackStatsSink : public FStatsSink
		{
		public:
			FRTPLocalAudioTrackStatsSink(FName Category);
			virtual ~FRTPLocalAudioTrackStatsSink() = default;
			void Process(const EpicRtcLocalTrackRtpStats& InStats, const FString& PeerId, double SecondsDelta);
		};

		class FRTPRemoteTrackStatsSink : public FStatsSink
		{
		public:
			FRTPRemoteTrackStatsSink(FName Category);
			virtual ~FRTPRemoteTrackStatsSink() = default;
			void Process(const EpicRtcRemoteTrackRtpStats& InStats, const FString& PeerId, double SecondsDelta);
		};

		class FVideoSourceStatsSink : public FStatsSink
		{
		public:
			FVideoSourceStatsSink(FName Category);
			virtual ~FVideoSourceStatsSink() = default;
			void Process(const EpicRtcVideoSourceStats& InStats, const FString& PeerId, double SecondsDelta);
		};

		class FAudioSourceStatsSink : public FStatsSink
		{
		public:
			FAudioSourceStatsSink(FName Category);
			virtual ~FAudioSourceStatsSink() = default;
			void Process(const EpicRtcAudioSourceStats& InStats, const FString& PeerId, double SecondsDelta);
		};

		/**
		 * ---------- FDataChannelSink -------------------
		 */
		class FDataTrackStatsSink : public FStatsSink
		{
		public:
			FDataTrackStatsSink(FName Category);
			virtual ~FDataTrackStatsSink() = default;

			void Process(const EpicRtcDataTrackStats& InStats, const FString& PeerId, double SecondsDelta);
		};

		class FCandidatePairStatsSink : public FStatsSink
		{
		public:
			FCandidatePairStatsSink(FName Category);
			virtual ~FCandidatePairStatsSink() = default;
			void Process(const EpicRtcIceCandidatePairStats& InStats, const FString& PeerId, double SecondsDelta);
		};

	private:
		FString AssociatedPlayerId;
		uint64	LastCalculationCycles;
		bool	bIsEnabled;

		//    index,         ssrc                          sink
		TMap<uint64, TMap<uint32, TUniquePtr<FRTPLocalVideoTrackStatsSink>>> LocalVideoTrackSinks;
		TMap<uint64, TMap<uint32, TUniquePtr<FRTPLocalAudioTrackStatsSink>>> LocalAudioTrackSinks;

		TMap<uint64, TMap<uint32, TUniquePtr<FRTPRemoteTrackStatsSink>>> RemoteVideoTrackSinks;
		TMap<uint64, TMap<uint32, TUniquePtr<FRTPRemoteTrackStatsSink>>> RemoteAudioTrackSinks;

		TMap<uint64, TUniquePtr<FVideoSourceStatsSink>> VideoSourceSinks;
		TMap<uint64, TUniquePtr<FAudioSourceStatsSink>> AudioSourceSinks;

		TMap<uint64, TUniquePtr<FDataTrackStatsSink>> DataTrackSinks;

		TUniquePtr<FCandidatePairStatsSink> CandidatePairStatsSink;
	};
} // namespace UE::PixelStreaming2