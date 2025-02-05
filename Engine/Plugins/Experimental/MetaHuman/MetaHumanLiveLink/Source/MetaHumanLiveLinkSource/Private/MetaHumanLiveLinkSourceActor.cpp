// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanLiveLinkSourceActor.h"
#include "MetaHumanLiveLinkSourceTypes.h"

#include "ILiveLinkClient.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/GameEngine.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"
#include "RenderingThread.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

DEFINE_LOG_CATEGORY(LogMetaHumanLiveLinkSourceActor);



static ILiveLinkClient* GetLiveLinkClient()
{
	if (IModularFeatures& ModularFeatures = IModularFeatures::Get();
		ModularFeatures.IsModularFeatureAvailable(ILiveLinkClient::ModularFeatureName))
	{
		return &ModularFeatures.GetModularFeature<ILiveLinkClient>(ILiveLinkClient::ModularFeatureName);
	}

	UE_LOG(LogMetaHumanLiveLinkSourceActor, Warning, TEXT("No Live Link client"));

	return nullptr;
}



AMetaHumanLiveLinkSourceActor::AMetaHumanLiveLinkSourceActor()
{
}

void AMetaHumanLiveLinkSourceActor::PostInitProperties()
{
	Super::PostInitProperties();

	if (ILiveLinkClient* LiveLinkClient = GetLiveLinkClient())
	{
		LiveLinkClient->OnLiveLinkSubjectsChanged().AddUObject(this, &AMetaHumanLiveLinkSourceActor::HandleSubjectsChanged);
	}

	HandleSubjectsChanged();
}

void AMetaHumanLiveLinkSourceActor::PostLoad()
{
	Super::PostLoad();

	HandleSubjectsChanged();
}

#if WITH_EDITOR
void AMetaHumanLiveLinkSourceActor::PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);
	HandleSubjectsChanged();
}
#endif // WITH_EDITOR

void AMetaHumanLiveLinkSourceActor::HandleSubjectsChanged()
{
	if (!VideoTexture)
	{
		VideoTexture = UTexture2D::CreateTransient(256, 256);
	}

	if (VideoTexture)
	{
		FTexture2DMipMap& Mip0 = VideoTexture->GetPlatformData()->Mips[0];
		if (uint8* TextureData = (uint8*)Mip0.BulkData.Lock(LOCK_READ_WRITE))
		{
			FMemory::Memzero(TextureData, VideoTexture->GetSizeX() * VideoTexture->GetSizeY() * 4);
			Mip0.BulkData.Unlock();
			VideoTexture->UpdateResource();
		}

		UMaterialInstanceDynamic* VideoMaterialInstance = Cast<UMaterialInstanceDynamic>(GetStaticMeshComponent()->GetMaterial(0));
		if (VideoMaterialInstance)
		{
			VideoMaterialInstance->SetTextureParameterValue(TEXT("Movie"), VideoTexture);
		}
	}

	if (ILiveLinkClient* LiveLinkClient = GetLiveLinkClient())
	{
		if (!SubjectKey.SubjectName.IsNone())
		{
			LiveLinkClient->UnregisterSubjectFramesHandle(
				SubjectKey.SubjectName,
				OnStaticDataAddedHandler,
				OnFrameDataAddedHandler);
		}

		SubjectKey = FLiveLinkSubjectKey();

		for (const FLiveLinkSubjectKey& SubjectKeyInRole : LiveLinkClient->GetSubjectsSupportingRole(UMetaHumanLiveLinkSourceRole::StaticClass(), true, true))
		{
			if (SubjectKeyInRole.SubjectName == SubjectName)
			{
				SubjectKey = SubjectKeyInRole;
			}
		}

		if (!SubjectKey.SubjectName.IsNone())
		{
			TSubclassOf<ULiveLinkRole> CurrentRole;
			FLiveLinkStaticDataStruct CurrentStaticData;

			const bool bRegistered = LiveLinkClient->RegisterForSubjectFrames(
				SubjectKey.SubjectName,
				FOnLiveLinkSubjectStaticDataAdded::FDelegate::CreateUObject(this, &AMetaHumanLiveLinkSourceActor::HandleStaticDataAdded),
				FOnLiveLinkSubjectFrameDataAdded::FDelegate::CreateUObject(this, &AMetaHumanLiveLinkSourceActor::HandleFrameDataAdded),
				OnStaticDataAddedHandler,
				OnFrameDataAddedHandler,
				CurrentRole,
				&CurrentStaticData
			);

			if (bRegistered)
			{
				HandleStaticDataAdded(SubjectKey, CurrentRole, CurrentStaticData);
				return;
			}
			else
			{
				UE_LOG(LogMetaHumanLiveLinkSourceActor, Warning, TEXT("Failed to register Live Link client"));
			}
		}
	}
	else
	{
		SubjectKey = FLiveLinkSubjectKey();
	}
}

void AMetaHumanLiveLinkSourceActor::HandleStaticDataAdded(FLiveLinkSubjectKey InSubjectKey, TSubclassOf<ULiveLinkRole> InSubjectRole, const FLiveLinkStaticDataStruct& InStaticData)
{
	if (InStaticData.IsValid())
	{
		if (const FMetaHumanLiveLinkSourceStaticData* StaticDataPtr = InStaticData.Cast<FMetaHumanLiveLinkSourceStaticData>())
		{
			SoundWave = NewObject<USoundWaveProcedural>(USoundWaveProcedural::StaticClass());
			SoundWave->SetSampleRate(StaticDataPtr->AudioSampleRate);
			SoundWave->NumChannels = StaticDataPtr->AudioNumChannels;
			SoundWave->Duration = INDEFINITELY_LOOPING_DURATION;
			SoundWave->bLooping = false;
			SoundWave->bCanProcessAsync = false;
			SoundWave->VirtualizationMode = EVirtualizationMode::PlayWhenSilent;

			AudioComponent = UGameplayStatics::SpawnSound2D(this, SoundWave);
			if (AudioComponent)
			{
				AudioComponent->SetVolumeMultiplier(70 / 100.0);
			}

			AudioDelayDataSize = StaticDataPtr->AudioDelay * StaticDataPtr->AudioSampleRate * StaticDataPtr->AudioNumChannels * 2;
			if (AudioDelayDataSize % 2 == 1)
			{
				AudioDelayDataSize++;
			}

			if (StaticDataPtr->VideoWidth > 0 && StaticDataPtr->VideoHeight > 0)
			{
				VideoTexture = UTexture2D::CreateTransient(StaticDataPtr->VideoWidth, StaticDataPtr->VideoHeight);

				UMaterialInstanceDynamic* VideoMaterialInstance = Cast<UMaterialInstanceDynamic>(GetStaticMeshComponent()->GetMaterial(0));
				if (VideoMaterialInstance)
				{
					VideoMaterialInstance->SetTextureParameterValue(TEXT("Movie"), VideoTexture);
				}

				FTexture2DMipMap& Mip0 = VideoTexture->GetPlatformData()->Mips[0];
				if (uint8* TextureData = (uint8*)Mip0.BulkData.Lock(LOCK_READ_WRITE))
				{
					FMemory::Memzero(TextureData, VideoTexture->GetSizeX() * VideoTexture->GetSizeY() * 4);
					Mip0.BulkData.Unlock();
					VideoTexture->UpdateResource();
				}

				float HeightScale = GetStaticMeshComponent()->GetRelativeScale3D().Y;
				float Aspect = ((float)StaticDataPtr->VideoWidth) / StaticDataPtr->VideoHeight * HeightScale;
				GetStaticMeshComponent()->SetRelativeScale3D(FVector(Aspect, HeightScale, 1));
			}
		}
	}
}

void AMetaHumanLiveLinkSourceActor::HandleFrameDataAdded(FLiveLinkSubjectKey InSubjectKey, TSubclassOf<ULiveLinkRole> InSubjectRole, const FLiveLinkFrameDataStruct& InFrameData)
{
	if (InFrameData.IsValid())
	{
		if (const FMetaHumanLiveLinkSourceFrameData* FrameDataPtr = InFrameData.Cast<FMetaHumanLiveLinkSourceFrameData>())
		{
#if WITH_EDITORONLY_DATA
			TMap<FName, double> Timestamps = FrameDataPtr->Timestamps;
			Timestamps.Add(TEXT("In Game Thread"), FPlatformTime::Seconds());

			ENQUEUE_RENDER_COMMAND(MetaHumanLiveLinkSourceActorTimestamps)([Timestamps](FRHICommandListImmediate& RHICmdList) mutable
			{
				Timestamps.Add(TEXT("In Render Thread"), FPlatformTime::Seconds());
				
				Timestamps.ValueSort(TLess<double>());
				TArray<TPair<FName, double>> TimestampArray = Timestamps.Array();

				for (int32 Index = 0; Index < TimestampArray.Num(); ++Index)
				{
					FString Message = FString::Printf(TEXT("TIMESTAMPS: [%s] [%.1f]"), *TimestampArray[Index].Key.ToString(), (TimestampArray[Index].Value - TimestampArray[0].Value) * 1000);

					if (Index > 0)
					{
						Message += FString::Printf(TEXT(" [%.1f]"), (TimestampArray[Index].Value - TimestampArray[Index - 1].Value) * 1000);
					}

					UE_LOG(LogTemp, Warning, TEXT("%s"), *Message);
				}
			});
#endif

			if (AudioDelayDataSize > 0)
			{
				TArray<uint8> AudioDelayBuffer;
				AudioDelayBuffer.SetNum(AudioDelayDataSize);

				SoundWave->QueueAudio(AudioDelayBuffer.GetData(), AudioDelayDataSize);

				AudioDelayDataSize = 0;
			}

			SoundWave->QueueAudio(FrameDataPtr->AudioSampleData.GetData(), FrameDataPtr->AudioSampleData.Num());

			if (!FrameDataPtr->VideoSampleData.IsEmpty())
			{
				FTexture2DMipMap& Mip0 = VideoTexture->GetPlatformData()->Mips[0];
				if (uint8* TextureData = (uint8*)Mip0.BulkData.Lock(LOCK_READ_WRITE))
				{
					FMemory::Memcpy(TextureData, FrameDataPtr->VideoSampleData.GetData(), FrameDataPtr->VideoSampleData.Num());
					Mip0.BulkData.Unlock();
					VideoTexture->UpdateResource();
				}
			}
		}
	}
}
