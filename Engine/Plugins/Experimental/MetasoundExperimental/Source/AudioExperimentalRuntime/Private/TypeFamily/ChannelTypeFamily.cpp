// Copyright Epic Games, Inc. All Rights Reserved.

#include "TypeFamily/ChannelTypeFamily.h"

#include "Algo/Transform.h"
#include "CoreGlobals.h"

#include "HAL/FileManager.h"
#include "ChannelAgnostic/ChannelAgnosticTranscoding.h"
#include "Containers/Map.h"
#include "DSP/SphericalHarmonicCalculator.h"
#include "DSP/Vbap.h"

namespace Audio
{
	namespace ChannelTypeFamilyPrviate
	{
		static FString MakePrettyString(const TArray<FDiscreteChannelTypeFamily::FSpeaker>& InSpeakers)
		{
			return FString::JoinBy(InSpeakers,TEXT(", "), [](FDiscreteChannelTypeFamily::FSpeaker InSpeaker) -> FString
			{
				return FString::Printf(TEXT("[Name=%s,Az=%2.2f, El=%2.2f]"), LexToString(InSpeaker.Speaker), InSpeaker.AzimuthDegrees, InSpeaker.ElevationDegrees);
			});
		}
	}
	
	class FChannelRegistryImpl final : public IChannelTypeRegistry 
	{
		TMap<FName, TSharedRef<const FChannelTypeFamily>> Types;
	public:
		UE_NONCOPYABLE(FChannelRegistryImpl);
		FChannelRegistryImpl() = default;
		virtual ~FChannelRegistryImpl() override = default;
	protected:
		virtual bool RegisterType(const FName& InUniqueName, TUniquePtr<FTypeFamily> InType) override
		{
			static const FName ChannelTypeName = TEXT("Cat");
			const FTypeFamily* Type = FindTypeInternal(ChannelTypeName);
			if (Type && !InType->IsA(Type))
			{
				// Not a cat. (maybe a dog?)
				return false;	
			}
			
			// TODO: thread safety here.
			if (Types.Find(InUniqueName) != nullptr)
			{
				return false;
			}
			
			// Safe to cast it and add.
			TSharedRef<FChannelTypeFamily> Ref(static_cast<FChannelTypeFamily*>(InType.Release()));
			
			// Add to master list of registered types.
			check(Types.Find(InUniqueName) == nullptr);
			Types.Emplace(InUniqueName,MoveTemp(Ref));
			
			return true;
		}	
		virtual const FTypeFamily* FindTypeInternal(const FName InUniqueName) const override
		{
			if (const auto Found = Types.Find(InUniqueName))
			{
				return &(Found->Get());
			}
			return nullptr;
		}

		virtual TArray<TSharedRef<const FChannelTypeFamily>> GetAllChannelFormats() const override
		{
			TArray<TSharedRef<const FChannelTypeFamily>> AllFormats;
			Types.GenerateValueArray(AllFormats);
			return AllFormats;
		};
	};

	int32 FSoundfieldChannelTypeFamily::OrderToNumChannels(const int32 InOrder)
	{
		return FSphericalHarmonicCalculator::OrderToNumChannels(InOrder);
	}

	TOptional<FChannelTypeFamily::FChannelName> FSoundfieldChannelTypeFamily::GetChannelName(const int32 InChannelIndex) const
	{
		if (InChannelIndex < 0)
		{
			return {};
		}

		int32 OrderNum=0;
		int32 DegreeNum=0;
		FSphericalHarmonicCalculator::IndexToOrderAndDegree(InChannelIndex, OrderNum, DegreeNum);
		const FName ChannelName = *FString::Printf(TEXT("ACN %d"), InChannelIndex); // *ChannelName.ToString(),	 (<-- Indexed' FName appears to fail for Node config UX, so use Sprintf'd one).ChannelName(TEXT("ACN"),InChannelIndex; 
		return FChannelName
		{
			.Name = ChannelName,  
			.FriendlyName = FString::Printf(TEXT("ACN=%d, Order=%d, Degree=%d"), InChannelIndex, Order, DegreeNum)
		};
	}
	

	IChannelTypeRegistry& GetChannelRegistry()
	{
		static FChannelRegistryImpl Registry;
		return Registry;
	}

   FChannelTypeFamily::FChannelTypeFamily(
	   const FName& InUniqueName,
	   const FName& InFamilyTypeName,
	   const int32 InNumChannels,
	   FChannelTypeFamily* InParentType,
	   const FString& InFriendlyName,
	   const bool InbIsParentsDefault,
	   const bool InbIsAbstract)
	   : Super(InUniqueName, InParentType, InFriendlyName)
	   , bIsAbstract(InbIsAbstract)
	   , bIsParentsDefault(InbIsParentsDefault)
	   , NumChannelsPrivate(InNumChannels)
	   , FamilyType(InFamilyTypeName)
	{
		check(InNumChannels >= 0);
		check(!InUniqueName.IsNone());
		if (bIsParentsDefault)
		{
			check(InParentType);
			check(InParentType->DefaultChild == nullptr); 
			InParentType->DefaultChild = this;
		}
	}

   FChannelTypeFamily::FTranscoder FChannelTypeFamily::GetTranscoder(const FGetTranscoderParams& InParam) const
   {
		FTranscoderResolver Resolver(InParam);
		Accept(Resolver);
		return Resolver.MoveResult();
   }

   FDiscreteChannelTypeFamily::FDiscreteChannelTypeFamily(const FName& InUniqueName, FChannelTypeFamily* InParentType, const FString& InFriendlyName, const TArray<FSpeaker>& InOrder, const bool bIsParentsDefault, const bool bIsAbstract)
		: Super(InUniqueName, GetFamilyTypeName(), InOrder.Num(), InParentType, InFriendlyName, bIsParentsDefault, bIsAbstract)
		, Order(InOrder)
		, Panner(MakePanner(InOrder))
	{
		checkf(InParentType, TEXT("Type=%s, Has a Null Parent"), *GetName().ToString());
	}

    FDiscreteChannelTypeFamily::~FDiscreteChannelTypeFamily()
	{
		// Needed for TUnique deleter, as panner is forward declared in header.
	}

   TOptional<FChannelTypeFamily::FChannelName> FDiscreteChannelTypeFamily::GetChannelName(const int32 InChannelIndex) const
	{
		check(InChannelIndex >= 0 && InChannelIndex < NumChannels());
		if (Order.IsValidIndex(InChannelIndex))
		{
			const ESpeakerShortNames Speaker = Order[InChannelIndex].Speaker;
			const FName SpeakerName = LexToString(Speaker);
			return
			{ // Optional.
					{ 
						.Name = SpeakerName,
						.FriendlyName = SpeakerName.ToString() 
					}
			};
		}
		return {};
	}

	TUniquePtr<IDiscretePanner> FDiscreteChannelTypeFamily::MakePanner(const TArray<FSpeaker>& InOrder)
	{
		// Just using 2D VBap for now.
		TArray<IDiscretePanner::FSpeaker> Speakers;
		for (int32 Channel = 0; Channel < InOrder.Num(); Channel++)
		{
			const FSpeaker& Speaker = InOrder[Channel];

			// Add all speakers that are considered 'spatialized'
			// This excludes channels that not, like LFE and possibly (Centre channel for dialog). 
			if (Speaker.bIsSpatialized)
			{
				IDiscretePanner::FSpeaker PannerSpeaker
				{
					.AzimuthDegrees = Speaker.AzimuthDegrees,
					.ElevationDegrees = Speaker.ElevationDegrees,
					.ChannelID = static_cast<int32>(Speaker.Speaker),
					.ChannelIndex = Channel
				};
				Speakers.Add(PannerSpeaker);
			}
		}
		
		if (Speakers.Num() > 0)
		{
			return MakeUnique<FVBap2D>(Speakers);
		}
		return {};
	}

	void RegisterChannelLayouts(IChannelTypeRegistry& Registry)
	{
		// Register root type.
		Registry.RegisterType(TEXT("Cat"), MakeUnique<FChannelTypeFamily>(TEXT("Cat"), TEXT("Cat"),  0, nullptr, TEXT("Base Cat"), false, true));
		FChannelTypeFamily* BaseCat = Registry.FindChannel(TEXT("Cat"));
		check(BaseCat);

		Registry.RegisterType(
			TEXT("Cat:Discrete"),
			MakeUnique<FDiscreteChannelTypeFamily>(
						TEXT("Cat:Discrete"),
						BaseCat,
						TEXT("Discrete Channel Format"),
						TArray<FDiscreteChannelTypeFamily::FSpeaker>(),
						false,
						true)
			);
		Registry.RegisterType(
			TEXT("Cat:Soundfield"),
			MakeUnique<FSoundfieldChannelTypeFamily>(
				TEXT("Cat:Soundfield"),
				0, BaseCat, TEXT("Soundfield Format"),
				false,
				true));
	}
}


const TCHAR* LexToString(const ESpeakerShortNames InSpeaker)
{
	// No code gen support here, so role this manually.
#define CASE_AND_STRING(X) case ESpeakerShortNames::X: return TEXT(#X)

	using enum ESpeakerShortNames;
	switch (InSpeaker)
	{
	CASE_AND_STRING(FL);   // Front Left
	CASE_AND_STRING(FR);   // Front Right
	CASE_AND_STRING(FC);   // Front Center
	CASE_AND_STRING(LFE);  // Low-Frequency Effects (Subwoofer)
	CASE_AND_STRING(FLC);  // Front Left Center
	CASE_AND_STRING(FRC);  // Front Right Center
	CASE_AND_STRING(SL);   // Side Left
	CASE_AND_STRING(SR);   // Side Right
	CASE_AND_STRING(BL);   // Back Left
	CASE_AND_STRING(BR);   // Back Right
	CASE_AND_STRING(BC);   // Back Center
	CASE_AND_STRING(TFL);  // Top Front Left
	CASE_AND_STRING(TFR);  // Top Front Right
	CASE_AND_STRING(TBL);  // Top Back Left
	CASE_AND_STRING(TBR);  // Top Back Right
	default:
		break;
	}
	return nullptr;
}
