// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Cache/IAudioCachedMessage.h"
#include "Providers/AudioMeterProvider.h"
#include "Messages/AnalyzerMessageQueue.h"
#if WITH_EDITOR
#include "Sound/AudioSettings.h"
#endif // WITH_EDITOR
#include "Trace/Analyzer.h"
#include "Views/TableDashboardViewFactory.h"

#if !WITH_EDITOR
#include "Common/PagedArray.h"
#include "TraceServices/Model/AnalysisSession.h"
#endif // !WITH_EDITOR

namespace UE::Audio::Insights
{
	namespace SubmixMessageNames
	{
		extern const FName SubmixLoaded;
		extern const FName SubmixIsAlivePing;
		extern const FName SubmixHasActivity;
		extern const FName SubmixEnvelopeValues;
		extern const FName SubmixUnloaded;
	};

	struct FSubmixMessageBase : public IAudioCachedMessage
	{
		FSubmixMessageBase() = default;
		FSubmixMessageBase(const UE::Trace::IAnalyzer::FOnEventContext& InContext);

		virtual uint32 GetID() const override { return SubmixId; };
		virtual uint32 GetSizeOf() const override { return sizeof(FSubmixMessageBase); };

		::Audio::FDeviceId DeviceId = INDEX_NONE;
		uint32 SubmixId = INDEX_NONE;
	};

	struct FSubmixLoadedMessage : public FSubmixMessageBase
	{
		FSubmixLoadedMessage() = default;
		FSubmixLoadedMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext);

		virtual uint32 GetSizeOf() const override;
		virtual const FName GetMessageName() const override { return SubmixMessageNames::SubmixLoaded; }

		FString Name;
		int32 NumChannels = 0;
		bool bIsMainSubmix = false;
	};

	struct FSubmixHasActivityMessage : public FSubmixMessageBase
	{
		FSubmixHasActivityMessage() = default;
		FSubmixHasActivityMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext);

		virtual uint32 GetSizeOf() const override { return sizeof(FSubmixHasActivityMessage); };
		virtual const FName GetMessageName() const override { return SubmixMessageNames::SubmixHasActivity; }

		bool bHasActivity = false;
	};

	struct FSubmixEnvelopeValuesMessage : public FSubmixMessageBase
	{
		FSubmixEnvelopeValuesMessage() = default;
		FSubmixEnvelopeValuesMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext);

		virtual uint32 GetSizeOf() const override;
		virtual const FName GetMessageName() const override { return SubmixMessageNames::SubmixEnvelopeValues; }

		TArray<float> EnvelopeValues;
	};

	struct FSubmixUnloadedMessage : public FSubmixMessageBase
	{
		FSubmixUnloadedMessage() = default;
		FSubmixUnloadedMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext);

		virtual uint32 GetSizeOf() const override { return sizeof(FSubmixUnloadedMessage); };
		virtual const FName GetMessageName() const override { return SubmixMessageNames::SubmixUnloaded; }

	};


	class FSubmixMessages
	{
		UE::Audio::Insights::TAnalyzerMessageQueue<FSubmixLoadedMessage> LoadedMessages{ 0.1 };
		UE::Audio::Insights::TAnalyzerMessageQueue<FSubmixHasActivityMessage> HasActivityMessages{ 0.1 };
		UE::Audio::Insights::TAnalyzerMessageQueue<FSubmixEnvelopeValuesMessage> EnvelopeValuesMessages{ 0.1 };
		UE::Audio::Insights::TAnalyzerMessageQueue<FSubmixUnloadedMessage> UnloadedMessages{ 0.1 };

		friend class FSubmixTraceProvider;
	};

#if !WITH_EDITOR
	struct FSubmixSessionCachedMessages
	{
		FSubmixSessionCachedMessages(TraceServices::IAnalysisSession& InSession)
			: LoadedCachedMessages(InSession.GetLinearAllocator(), 4096)
			, HasActivityCachedMessages(InSession.GetLinearAllocator(), 4096)
			, EnvelopeValuesCachedMessages(InSession.GetLinearAllocator(), 4096)
			, UnloadedCachedMessages(InSession.GetLinearAllocator(), 4096)
		{

		}

		TraceServices::TPagedArray<FSubmixLoadedMessage> LoadedCachedMessages;
		TraceServices::TPagedArray<FSubmixHasActivityMessage> HasActivityCachedMessages;
		TraceServices::TPagedArray<FSubmixEnvelopeValuesMessage> EnvelopeValuesCachedMessages;
		TraceServices::TPagedArray<FSubmixUnloadedMessage> UnloadedCachedMessages;
	};
#endif // !WITH_EDITOR

	struct FSubmixDashboardEntry : public IObjectDashboardEntry
	{
		FSubmixDashboardEntry()
			: AudioMeterInfo(MakeShared<FAudioMeterInfo>())
		{

		}

		// Copy constructor - make sure we take a deep copy of FAudioMeterInfo
		FSubmixDashboardEntry(FSubmixDashboardEntry& Other)
			: SubmixId(Other.SubmixId)
			, Timestamp(Other.Timestamp)
			, AudioMeterInfo(MakeShared<FAudioMeterInfo>(*Other.AudioMeterInfo))
			, Name(Other.Name)
			, bHasActivity(Other.bHasActivity)
			, bIsMainSubmix(Other.bIsMainSubmix)
		{
		}

		virtual ~FSubmixDashboardEntry() = default;

		FSubmixDashboardEntry& operator=(const FSubmixDashboardEntry& Other)
		{
			if (this == &Other)
			{
				return *this;
			}

			SubmixId = Other.SubmixId;
			Timestamp = Other.Timestamp;
			AudioMeterInfo = MakeShared<FAudioMeterInfo>(*Other.AudioMeterInfo);
			Name = Other.Name;
			bHasActivity = Other.bHasActivity;
			bIsMainSubmix = Other.bIsMainSubmix;

			return *this;
		}

		virtual FText GetDisplayName() const override { return FText::FromString(FSoftObjectPath(Name).GetAssetName()); }
		virtual const UObject* GetObject() const override { return FSoftObjectPath(Name).ResolveObject(); }
		virtual UObject* GetObject() override { return FSoftObjectPath(Name).ResolveObject(); }
		virtual bool IsValid() const override { return SubmixId != static_cast<uint32>(INDEX_NONE); }

		bool IsMainSubmix() const
		{
			return bIsMainSubmix;
		}

		uint32 SubmixId = INDEX_NONE;
		double Timestamp = 0.0;

		TSharedRef<FAudioMeterInfo> AudioMeterInfo;

		FString Name;
		bool bHasActivity = false;
		bool bIsMainSubmix = false;
	};
} // namespace UE::Audio::Insights
