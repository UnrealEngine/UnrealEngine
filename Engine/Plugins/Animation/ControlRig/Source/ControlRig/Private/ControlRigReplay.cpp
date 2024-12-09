// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigReplay.h"
#include "ControlRig.h"
#include "ControlRigObjectVersion.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"
#include "Units/Execution/RigUnit_BeginExecution.h"
#include "HAL/PlatformTime.h"
#if WITH_EDITOR
#include "AssetToolsModule.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(ControlRigReplay)

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/////// FControlRigReplayTracks
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

bool FControlRigReplayTracks::Serialize(FArchive& InArchive)
{
	if(!FSampleTrackHost::Serialize(InArchive))
	{
		return false;
	}
	return true;
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/////// UControlRigReplay
//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void UControlRigReplay::BeginDestroy()
{
	UObject::BeginDestroy();
}

void UControlRigReplay::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FControlRigObjectVersion::GUID);
	UObject::Serialize(Ar);

	if (EventQueue.IsEmpty())
	{
		EventQueue = {FRigUnit_BeginExecution::EventName};
	}
}

UControlRigReplay* UControlRigReplay::CreateNewAsset(FString InDesiredPackagePath, FString InBlueprintPathName, UClass* InAssetClass)
{
#if WITH_EDITOR
	const FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools");
	FString UniquePackageName;
	FString UniqueAssetName;
	AssetToolsModule.Get().CreateUniqueAssetName(InDesiredPackagePath, TEXT(""), UniquePackageName, UniqueAssetName);

	if (UniquePackageName.EndsWith(UniqueAssetName))
	{
		UniquePackageName = UniquePackageName.LeftChop(UniqueAssetName.Len() + 1);
	}

	UObject* NewAsset = AssetToolsModule.Get().CreateAsset(*UniqueAssetName, *UniquePackageName, InAssetClass, nullptr);
	if(NewAsset)
	{
		// make sure the package is never cooked.
		UPackage* Package = NewAsset->GetOutermost();
		Package->SetPackageFlags(Package->GetPackageFlags() | PKG_EditorOnly);
			
		if(UControlRigReplay* TestData = Cast<UControlRigReplay>(NewAsset))
		{
			TestData->ControlRigObjectPath = InBlueprintPathName;
			return TestData;
		}
	}
#endif
	return nullptr;
}

FVector2D UControlRigReplay::GetTimeRange() const
{
	return FVector2D(Tracks.GetContainer()->GetTimeRange());
}

bool UControlRigReplay::StartRecording(UControlRig* InControlRig, double InRecordingDuration)
{
	return false;
}

bool UControlRigReplay::StopRecording()
{
	return false;
}

EControlRigReplayPlaybackMode UControlRigReplay::GetPlaybackMode() const
{
	if(IsReplaying())
	{
		return EControlRigReplayPlaybackMode::ReplayInputs;
	}
	return EControlRigReplayPlaybackMode::Live;
}

bool UControlRigReplay::StartReplay(UControlRig* InControlRig)
{
	return false;
}

bool UControlRigReplay::StopReplay()
{
	if(UControlRig* ControlRig = ReplayControlRig.Get())
	{
		ClearDelegates(ControlRig);
		ReplayControlRig.Reset();
		return true;
	}
	return false;
}

bool UControlRigReplay::IsReplaying() const
{
	return ReplayControlRig.IsValid();
}

bool UControlRigReplay::IsRecording() const
{
	return RecordControlRig.IsValid();
}

bool UControlRigReplay::IsValidForTesting() const
{
	// todo
	return false;
}

bool UControlRigReplay::PerformTest(UControlRig* InSubject, TFunction<void(EMessageSeverity::Type, const FString&)> InLogFunction) const
{
	// todo
	return false;
}

void UControlRigReplay::ClearDelegates(UControlRig* InControlRig)
{
	if(InControlRig)
	{
		if(PreConstructionHandle.IsValid())
		{
			InControlRig->OnPreConstruction_AnyThread().Remove(PreConstructionHandle);
			PreConstructionHandle.Reset();
		}
		if(PreEventHandle.IsValid())
		{
			InControlRig->OnPreExecuted_AnyThread().Remove(PreEventHandle);
			PreEventHandle.Reset();
		}
		if(PostEventHandle.IsValid())
		{
			InControlRig->OnExecuted_AnyThread().Remove(PostEventHandle);
			PostEventHandle.Reset();
		}
	}
}
