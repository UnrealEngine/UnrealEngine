// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaveformEditorSubsystem.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetToolsModule.h"
#include "Audio.h"
#include "AudioEditorModule.h"
#include "AudioEditorScriptingUtils.h"
#include "DSP/FloatArrayMath.h"
#include "Misc/NamePermissionList.h"
#include "ScopedTransaction.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/Package.h"
#include "WaveformAudioAnalysisFunctions.h"
#include "WaveformEditorModule.h"
#include "WaveformEditorWaveWriter.h"
#include "WaveformTransformationMarkers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WaveformEditorSubsystem)

#define LOCTEXT_NAMESPACE "WaveformEditorSubsystem"

namespace UE::WaveformEditorSubsystem::Private
{
	bool CheckCanEditMarkers(const TCHAR* FunctionName, USoundWave* SoundWave)
	{
		using namespace UE::Audio::EditorScripting;

		if (!SoundWave)
		{
			RaiseError(FunctionName, TEXT("SoundWave must not be None"));
			return false;
		}

		if (FModuleManager::LoadModuleChecked<IAudioEditorModule>("AudioEditor").IsRestrictedMode())
		{
			RaiseError(FunctionName, TEXT("the Waveform Editor isn't available in this editor"));
			return false;
		}

		if (!CheckCanWriteAsset(FunctionName, SoundWave))
		{
			return false;
		}

		// Without imported audio the transformations are never configured, so the markers would be wiped on their first update.
		if (SoundWave->IsA<USoundWaveProcedural>() || SoundWave->TotalSamples == 0)
		{
			RaiseError(FunctionName, FString::Printf(TEXT("'%s' has no imported audio"), *ToDisplayPath(SoundWave)));
			return false;
		}

		// Not an error: scripts may stage markers before switching the origin.
		if (SoundWave->GetCuePointOrigin() == ESoundWaveCuePointOrigin::WaveFile)
		{
			FFrame::KismetExecutionMessage(*FString::Printf(TEXT("%s: '%s' plays the cue points from its .wav file, so marker edits won't be heard until its cue_point_origin is MARKER_TRANSFORMATION"),
				FunctionName, *ToDisplayPath(SoundWave)), ELogVerbosity::Warning);
		}

		return true;
	}

	UWaveformTransformationMarkers* FindMarkerTransformation(const USoundWave& SoundWave)
	{
		for (const TObjectPtr<UWaveformTransformationBase>& Transformation : SoundWave.Transformations)
		{
			if (UWaveformTransformationMarkers* Markers = Cast<UWaveformTransformationMarkers>(Transformation))
			{
				return Markers;
			}
		}
		return nullptr;
	}

	FSoundWaveCuePoint* FindMarker(TArray<FSoundWaveCuePoint>& CuePoints, int32 MarkerId)
	{
		return CuePoints.FindByPredicate([MarkerId](const FSoundWaveCuePoint& CuePoint)
		{
			return CuePoint.CuePointID == MarkerId;
		});
	}

	// Call inside a transaction.
	UWaveCueArray& GetOrAddMarkers(USoundWave& SoundWave)
	{
		SoundWave.Modify();

		UWaveformTransformationMarkers* MarkersTransformation = FindMarkerTransformation(SoundWave);
		if (!MarkersTransformation)
		{
			EObjectFlags Flags = SoundWave.GetMaskedFlags(RF_PropagateToSubObjects);
			if (SoundWave.HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
			{
				Flags |= RF_ArchetypeObject;
			}
			MarkersTransformation = NewObject<UWaveformTransformationMarkers>(&SoundWave, NAME_None, Flags);
			SoundWave.Transformations.Add(MarkersTransformation);
		}

		// Configuring can move state on any transformation, and the first configuration of the markers replaces them with the
		// wave's cue points, so all of it has to be in the transaction.
		for (const TObjectPtr<UWaveformTransformationBase>& Transformation : SoundWave.Transformations)
		{
			if (Transformation)
			{
				Transformation->Modify();
			}
		}
		check(MarkersTransformation->Markers);
		MarkersTransformation->Markers->Modify();
		SoundWave.UpdateTransformations();

		return *MarkersTransformation->Markers;
	}

	void NotifyTransformationsChanged(USoundWave& SoundWave)
	{
		FProperty* TransformationsProperty = FindFProperty<FProperty>(USoundWave::StaticClass(), GET_MEMBER_NAME_CHECKED(USoundWave, Transformations));
		FPropertyChangedEvent ChangedEvent(TransformationsProperty, EPropertyChangeType::ValueSet);
		SoundWave.PostEditChangeProperty(ChangedEvent);
		SoundWave.MarkPackageDirty();
	}

	// Call inside Transaction. Raises and cancels Transaction if there's no such marker.
	FSoundWaveCuePoint* FindMarkerToEdit(const TCHAR* FunctionName, USoundWave& SoundWave, int32 MarkerId, FScopedTransaction& Transaction)
	{
		using namespace UE::Audio::EditorScripting;

		// Don't add a Markers transformation only to find the ID isn't among the cue points it would start from.
		TArray<FSoundWaveCuePoint> ImportedCuePoints = SoundWave.GetSoundWaveCuePoints();
		FSoundWaveCuePoint* CuePoint = nullptr;
		if (FindMarkerTransformation(SoundWave) || FindMarker(ImportedCuePoints, MarkerId))
		{
			CuePoint = FindMarker(GetOrAddMarkers(SoundWave).CuesAndLoops, MarkerId);
		}

		if (!CuePoint)
		{
			RaiseError(FunctionName, FString::Printf(TEXT("'%s' has no marker with ID %d"), *ToDisplayPath(&SoundWave), MarkerId));
			Transaction.Cancel();
		}
		return CuePoint;
	}

	bool CheckMarkerRange(const TCHAR* FunctionName, const USoundWave& SoundWave, int64 FramePosition, int64 FrameLength, bool bIsLoopRegion)
	{
		using namespace UE::Audio::EditorScripting;

		const int64 NumFrames = static_cast<int64>(SoundWave.TotalSamples);
		if (FramePosition < 0 || FramePosition >= NumFrames)
		{
			RaiseError(FunctionName, FString::Printf(TEXT("frame %lld is outside '%s', which has %lld frames"), FramePosition, *ToDisplayPath(&SoundWave), NumFrames));
			return false;
		}

		if (bIsLoopRegion && (FrameLength < UWaveCueArray::MinLoopSize || FrameLength > NumFrames - FramePosition))
		{
			RaiseError(FunctionName, FString::Printf(TEXT("a loop region must be at least %lld frames long and end within the %lld frames of '%s'"),
				UWaveCueArray::MinLoopSize, NumFrames, *ToDisplayPath(&SoundWave)));
			return false;
		}

		return true;
	}

	int32 AddCuePoint(const TCHAR* FunctionName, USoundWave* SoundWave, const FString& Label, int64 FramePosition, int64 FrameLength, bool bIsLoopRegion)
	{
		if (!CheckCanEditMarkers(FunctionName, SoundWave) || !CheckMarkerRange(FunctionName, *SoundWave, FramePosition, FrameLength, bIsLoopRegion))
		{
			return INDEX_NONE;
		}

		FScopedTransaction Transaction(bIsLoopRegion ? LOCTEXT("AddLoopRegion", "Add Loop Region") : LOCTEXT("AddMarker", "Add Marker"));
		UWaveCueArray& Markers = GetOrAddMarkers(*SoundWave);

		int32 HighestId = INDEX_NONE;
		for (const FSoundWaveCuePoint& CuePoint : Markers.CuesAndLoops)
		{
			HighestId = FMath::Max(HighestId, CuePoint.CuePointID);
		}
		if (HighestId == MAX_int32)
		{
			UE::Audio::EditorScripting::RaiseError(FunctionName, FString::Printf(TEXT("'%s' already uses the highest marker ID"), *UE::Audio::EditorScripting::ToDisplayPath(SoundWave)));
			Transaction.Cancel();
			return INDEX_NONE;
		}

		FSoundWaveCuePoint NewCuePoint;
		NewCuePoint.CuePointID = HighestId + 1;
		NewCuePoint.Label = Label;
		NewCuePoint.FramePosition = FramePosition;
		if (bIsLoopRegion)
		{
			NewCuePoint.FrameLength = FrameLength;
			NewCuePoint.SetLoopRegion(true);
		}
		Markers.CuesAndLoops.Add(NewCuePoint);

		NotifyTransformationsChanged(*SoundWave);
		return NewCuePoint.CuePointID;
	}

	// Measures what plays: the imported audio run through the wave's transformations, as the Waveform Editor does.
	bool AnalyzeTransformedLoudness(USoundWave& SoundWave)
	{
		TArray<uint8> RawPCMData;
		uint32 SampleRate = 0;
		TArray<EAudioSpeakers> ChannelOrder;
		if (!SoundWave.GetImportedSoundWaveData(RawPCMData, SampleRate, ChannelOrder) || SampleRate == 0 || ChannelOrder.IsEmpty())
		{
			return false;
		}

		const int32 NumSamples = RawPCMData.Num() / sizeof(int16);
		::Audio::FAlignedFloatBuffer Buffer;
		Buffer.SetNumUninitialized(NumSamples);
		::Audio::ArrayPcm16ToFloat(MakeArrayView(reinterpret_cast<const int16*>(RawPCMData.GetData()), NumSamples), Buffer);

		::Audio::FWaveformTransformationWaveInfo TransformationInfo;
		TransformationInfo.Audio = &Buffer;
		TransformationInfo.NumChannels = ChannelOrder.Num();
		TransformationInfo.SampleRate = SampleRate;
		for (const ::Audio::FTransformationPtr& Transformation : SoundWave.CreateTransformations())
		{
			Transformation->ProcessAudio(TransformationInfo);
		}

		if (Buffer.IsEmpty())
		{
			return false;
		}

		const float SamplePeakDB = WaveformAudioAnalysis::GetPeakSampleValue(Buffer);
		const float LUFS = WaveformAudioAnalysis::GetLUFS(Buffer, TransformationInfo.SampleRate, TransformationInfo.NumChannels, WaveformAnalysis::GetLoudnessChannelWeights(SoundWave, ChannelOrder));
		SoundWave.SetLoudnessValues(LUFS, SamplePeakDB);

		IAssetRegistry::GetChecked().AssetUpdateTags(&SoundWave, EAssetRegistryTagsCaller::FullUpdate);
		SoundWave.MarkPackageDirty();
		return true;
	}
}

USoundWave* UWaveformEditorSubsystem::ExportTransformedSoundWave(
	USoundWave* SoundWave,
	const FString& PackagePath,
	const FString& AssetName,
	EWaveformExportChannelFormat ChannelFormat)
{
	using namespace UE::Audio::EditorScripting;

	const TCHAR* FunctionName = TEXT("ExportTransformedSoundWave");
	if (!SoundWave)
	{
		RaiseError(FunctionName, TEXT("SoundWave must not be None"));
		return nullptr;
	}

	// The Waveform Editor doesn't register in restricted mode (UEFN), so its export isn't offered there either.
	if (FModuleManager::LoadModuleChecked<IAudioEditorModule>("AudioEditor").IsRestrictedMode())
	{
		RaiseError(FunctionName, TEXT("the Waveform Editor isn't available in this editor"));
		return nullptr;
	}

	if (!CheckCanReadAsset(FunctionName, SoundWave))
	{
		return nullptr;
	}

	if (SoundWave->IsA<USoundWaveProcedural>() || SoundWave->NumChannels == 0 || SoundWave->TotalSamples == 0)
	{
		RaiseError(FunctionName, FString::Printf(TEXT("'%s' has no imported audio to export"), *ToDisplayPath(SoundWave)));
		return nullptr;
	}

	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	const TSharedRef<FPathPermissionList>& CreatePermissions = AssetTools.GetAssetClassPathPermissionList(EAssetClassAction::CreateAsset);
	if (CreatePermissions->HasFiltering() && !CreatePermissions->PassesFilter(USoundWave::StaticClass()->GetClassPathName().ToString()))
	{
		RaiseError(FunctionName, TEXT("sound waves can't be created in this editor"));
		return nullptr;
	}

	FString InternalPackagePath;
	if (!CheckCanCreateAsset(FunctionName, PackagePath, AssetName, InternalPackagePath))
	{
		return nullptr;
	}

	FWaveformEditorWaveWriter WaveWriter(SoundWave);
	if (ChannelFormat == EWaveformExportChannelFormat::Mono)
	{
		WaveWriter.SetExportChannelsFormat(WaveformEditorWaveWriter::EChannelFormat::Mono);
	}
	else if (ChannelFormat == EWaveformExportChannelFormat::Stereo)
	{
		WaveWriter.SetExportChannelsFormat(WaveformEditorWaveWriter::EChannelFormat::Stereo);
	}

	Audio::TSampleBuffer<int16> Buffer = WaveWriter.GenerateSampleBuffer();
	if (Buffer.GetNumSamples() == 0)
	{
		RaiseError(FunctionName, FString::Printf(TEXT("couldn't read the imported audio of '%s'"), *ToDisplayPath(SoundWave)));
		return nullptr;
	}

	// The editor's export writes through FSoundWavePCMWriter, which caps the output at two channels.
	if (Buffer.GetNumChannels() > 2)
	{
		Buffer.MixBufferToChannels(2);
	}

	TArray<uint8> WaveFile;
	SerializeWaveFile(WaveFile, reinterpret_cast<const uint8*>(Buffer.GetData()), Buffer.GetNumSamples() * sizeof(int16), Buffer.GetNumChannels(), Buffer.GetSampleRate());

	// Using the source as the template copies its settings, as the editor's export does.
	UPackage* Package = CreatePackage(*(InternalPackagePath / AssetName));
	USoundWave* NewWave = NewObject<USoundWave>(Package, *AssetName, RF_Public | RF_Standalone | RF_Transactional, SoundWave);
	NewWave->ResetInvalidTemplateArguments();
	NewWave->RawData.UpdatePayload(FSharedBuffer::Clone(WaveFile.GetData(), WaveFile.Num()));
	NewWave->Duration = static_cast<float>(Buffer.GetNumFrames()) / Buffer.GetSampleRate();
	NewWave->SetImportedSampleRate(Buffer.GetSampleRate());
	NewWave->SetSampleRate(Buffer.GetSampleRate());
	NewWave->NumChannels = Buffer.GetNumChannels();
	NewWave->TotalSamples = Buffer.GetNumFrames();
	NewWave->InvalidateCompressedData(true /* bFreeResources */);

	// The Markers transformation writes its cue points into the new data, shifted for any trim.
	NewWave->OverwriteSoundWaveDataWithTransformationData(SoundWave->Transformations);

	FAssetRegistryModule::AssetCreated(NewWave);
	NewWave->MarkPackageDirty();
	return NewWave;
}

int32 UWaveformEditorSubsystem::AddMarker(USoundWave* SoundWave, const FString& Label, int64 FramePosition)
{
	return UE::WaveformEditorSubsystem::Private::AddCuePoint(TEXT("AddMarker"), SoundWave, Label, FramePosition, 0, false /* bIsLoopRegion */);
}

int32 UWaveformEditorSubsystem::AddLoopRegion(USoundWave* SoundWave, const FString& Label, int64 StartFrame, int64 NumFrames)
{
	return UE::WaveformEditorSubsystem::Private::AddCuePoint(TEXT("AddLoopRegion"), SoundWave, Label, StartFrame, NumFrames, true /* bIsLoopRegion */);
}

bool UWaveformEditorSubsystem::SetMarker(USoundWave* SoundWave, int32 MarkerId, const FString& Label, int64 FramePosition, int64 FrameLength)
{
	using namespace UE::WaveformEditorSubsystem::Private;

	const TCHAR* FunctionName = TEXT("SetMarker");
	if (!CheckCanEditMarkers(FunctionName, SoundWave))
	{
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("SetMarker", "Set Marker"));
	FSoundWaveCuePoint* CuePoint = FindMarkerToEdit(FunctionName, *SoundWave, MarkerId, Transaction);
	if (!CuePoint)
	{
		return false;
	}

	const bool bIsLoopRegion = CuePoint->IsLoopRegion();
	const int64 NewFrameLength = FrameLength == INDEX_NONE ? CuePoint->FrameLength : FrameLength;
	if (!CheckMarkerRange(FunctionName, *SoundWave, FramePosition, NewFrameLength, bIsLoopRegion))
	{
		Transaction.Cancel();
		return false;
	}

	CuePoint->Label = Label;
	CuePoint->FramePosition = FramePosition;
	if (bIsLoopRegion)
	{
		CuePoint->FrameLength = NewFrameLength;
	}

	NotifyTransformationsChanged(*SoundWave);
	return true;
}

bool UWaveformEditorSubsystem::RemoveMarker(USoundWave* SoundWave, int32 MarkerId)
{
	using namespace UE::WaveformEditorSubsystem::Private;

	const TCHAR* FunctionName = TEXT("RemoveMarker");
	if (!CheckCanEditMarkers(FunctionName, SoundWave))
	{
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("RemoveMarker", "Remove Marker"));
	if (!FindMarkerToEdit(FunctionName, *SoundWave, MarkerId, Transaction))
	{
		return false;
	}

	UWaveformTransformationMarkers* MarkersTransformation = FindMarkerTransformation(*SoundWave);
	UWaveCueArray& Markers = *MarkersTransformation->Markers;
	const int32 Index = Markers.CuesAndLoops.IndexOfByPredicate([MarkerId](const FSoundWaveCuePoint& CuePoint)
	{
		return CuePoint.CuePointID == MarkerId;
	});
	if (Markers.CuesAndLoops[Index].IsLoopRegion())
	{
		MarkersTransformation->ResetLoopPreviewing();
	}
	Markers.CuesAndLoops.RemoveAt(Index);
	if (Markers.SelectedCue == MarkerId)
	{
		Markers.SelectedCue = INDEX_NONE;
	}

	NotifyTransformationsChanged(*SoundWave);
	return true;
}

TArray<FSoundWaveCuePoint> UWaveformEditorSubsystem::GetMarkers(USoundWave* SoundWave)
{
	using namespace UE::Audio::EditorScripting;

	const TCHAR* FunctionName = TEXT("GetMarkers");
	if (!SoundWave)
	{
		RaiseError(FunctionName, TEXT("SoundWave must not be None"));
		return {};
	}

	if (!CheckCanReadAsset(FunctionName, SoundWave))
	{
		return {};
	}

	const UWaveformTransformationMarkers* MarkersTransformation = UE::WaveformEditorSubsystem::Private::FindMarkerTransformation(*SoundWave);
	if (!MarkersTransformation || !MarkersTransformation->Markers)
	{
		return SoundWave->GetSoundWaveCuePoints();
	}
	return MarkersTransformation->Markers->CuesAndLoops;
}

void UWaveformEditorSubsystem::AnalyzeLoudness(USoundWave* SoundWave)
{
	using namespace UE::Audio::EditorScripting;

	const TCHAR* FunctionName = TEXT("AnalyzeLoudness");
	if (!SoundWave)
	{
		RaiseError(FunctionName, TEXT("SoundWave must not be None"));
		return;
	}

	if (!CheckCanWriteAsset(FunctionName, SoundWave))
	{
		return;
	}

	if (SoundWave->IsA<USoundWaveProcedural>() || SoundWave->TotalSamples == 0)
	{
		RaiseError(FunctionName, FString::Printf(TEXT("'%s' has no imported audio"), *ToDisplayPath(SoundWave)));
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("AnalyzeLoudness", "Analyze Loudness"));
	// The analysis dirties the package itself, and only once it has new values.
	SoundWave->Modify(false /* bAlwaysMarkDirty */);
	const bool bAnalyzed = SoundWave->Transformations.IsEmpty()
		? WaveformAnalysis::AnalyzeSoundWaveLoudness(SoundWave)
		: UE::WaveformEditorSubsystem::Private::AnalyzeTransformedLoudness(*SoundWave);
	if (!bAnalyzed)
	{
		Transaction.Cancel();
		RaiseError(FunctionName, FString::Printf(TEXT("couldn't read the imported audio of '%s'"), *ToDisplayPath(SoundWave)));
	}
}

#undef LOCTEXT_NAMESPACE
