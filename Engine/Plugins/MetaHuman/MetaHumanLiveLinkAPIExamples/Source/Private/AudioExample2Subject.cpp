// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioExample2Subject.h"

#include "Misc/FileHelper.h"
#include "Audio.h"



FAudioExample2Subject::FAudioExample2Subject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanAudioBaseLiveLinkSubjectSettings* InSettings, const FString& InWAVFilename) : FMetaHumanAudioBaseLiveLinkSubject(InLiveLinkClient, InSourceGuid, InSubjectName, InSettings)
{
	WAVFilename = InWAVFilename;
}

void FAudioExample2Subject::MediaSamplerMain()
{
	bool bIsOK = false;

	TArray<uint8> WAVData;
	if (FFileHelper::LoadFileToArray(WAVData, *WAVFilename))
	{
		FWaveModInfo WAVInfo;
		if (WAVInfo.ReadWaveInfo(WAVData.GetData(), WAVData.Num()))
		{
			const int16* Data = (const int16*) WAVInfo.SampleDataStart; // Audio data is 16 bit

			const int32 TotalNumSamples = *WAVInfo.pWaveDataSize / (*WAVInfo.pChannels * 2); // 2 uint8s make the 16 bits audio data

			int32 Sample = 0;
			while (IsRunning() && Sample < TotalNumSamples)
			{
				FAudioSample AudioSample;
				AudioSample.NumChannels = *WAVInfo.pChannels;
				AudioSample.SampleRate = *WAVInfo.pSamplesPerSec;
				GetSampleTime(FFrameRate(20, 1), AudioSample.Time, AudioSample.TimeSource); // Use a timecode derived from the system clock. Frame rate is 20 fps

				for (AudioSample.NumSamples = 0; AudioSample.NumSamples < AudioSample.SampleRate / 20 && Sample < TotalNumSamples; ++AudioSample.NumSamples, ++Sample) // A 20th of a seconds worth
				{
					for (int32 Channel = 0; Channel < AudioSample.NumChannels; ++Channel)
					{
						AudioSample.Data.Add(*Data++ / 32767.0); // 32767 is max value of an int16
					}
				}

				AddAudioSample(MoveTemp(AudioSample));

				FPlatformProcess::Sleep(1.0 / 20.0); // Sleep for 20th of a second
			}

			bIsOK = true;
		}
	}

	if (!bIsOK)
	{
		// Error handling. Call SetError and exit function. Error message will be
		// written to the log and displayed in the subject's details panel.

		const FString ErrorMessage = FString::Printf(TEXT("Failed to load WAV file %s"), *WAVFilename);

		UE_LOG(LogMetaHumanLocalLiveLinkSubject, Error, TEXT("%s"), *ErrorMessage);

		SetError(ErrorMessage);
	}
}
