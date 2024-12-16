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

	if(InArchive.IsLoading())
	{
		SampleTrackIndex = FSampleTrackIndex(*GetContainer());
	}
	return true;
}

void FControlRigReplayTracks::Reset()
{
	FSampleTrackHost::Reset();
	SampleTrackIndex = FSampleTrackIndex();
	ParentIndices.Reset();
}

int32 FControlRigReplayTracks::AddTimeSample(float InTime)
{
	return GetContainer()->AddTimeSample(InTime);
}

int32 FControlRigReplayTracks::AddTimeSampleFromDeltaTime(float InDeltaTime)
{
	if(GetContainer()->GetTimeSamples().IsEmpty())
	{
		return GetContainer()->AddTimeSample(0.f);
	}
	const float LastTime = GetContainer()->GetTimeSamples().Last();
	return GetContainer()->AddTimeSample(LastTime + InDeltaTime);
}

void FControlRigReplayTracks::GetTimeIndex(float InTime, int32& InOutTimeIndex) const
{
	GetContainer()->GetTimeIndex(InTime, InOutTimeIndex);
}

const TArray<float>& FControlRigReplayTracks::GetTimeSamples() const
{
	return GetContainer()->GetTimeSamples();
}

void FControlRigReplayTracks::StoreHierarchy(URigHierarchy* InHierarchy, const TArrayView<FRigElementKey>& InKeys, bool bStorePose,
	bool bStoreComponents, bool bStoreMetadata)
{
	static const FName TopologyHashName = TEXT("TopologyHash");
	static const FName MetadataVersionName = TEXT("MetadataVersion");
	static const FName ParentIndicesName = TEXT("ParentIndices");

	const TSharedPtr<FSampleTrack<uint32>> TopologyHashTrack = StaticCastSharedPtr<FSampleTrack<uint32>>(GetContainer()->FindOrAddTrack(TopologyHashName, FSampleTrackBase::ETrackType_Uint32));
	const TSharedPtr<FSampleTrack<uint32>> MetadataVersionTrack = StaticCastSharedPtr<FSampleTrack<uint32>>(GetContainer()->FindOrAddTrack(MetadataVersionName, FSampleTrackBase::ETrackType_Uint32));
	const TSharedPtr<FSampleTrack<TArray<int32>>> ParentIndicesTrack = StaticCastSharedPtr<FSampleTrack<TArray<int32>>>(GetContainer()->FindOrAddTrack(ParentIndicesName, FSampleTrackBase::ETrackType_Int32Array));

	ParentIndices.SetNum(InHierarchy->Num(), EAllowShrinking::No);
	InHierarchy->ForEach([this, InHierarchy](const FRigBaseElement* InElement) -> bool
	{
		ParentIndices[InElement->GetIndex()] = InHierarchy->GetIndex(InHierarchy->GetDefaultParent(InElement->GetKey()));
		return true;
	});

	TopologyHashTrack->AddSample(InHierarchy->GetTopologyHash());
	MetadataVersionTrack->AddSample(InHierarchy->GetMetadataTagVersion());
	ParentIndicesTrack->AddSample(ParentIndices);

	ForEachElement(InHierarchy, InKeys, [this, InHierarchy, bStorePose, bStoreComponents, bStoreMetadata](FRigBaseElement* InElement, bool& bSuccess)
	{
		if(bStorePose)
		{
			StorePose(InHierarchy, InElement);
		}
		if(bStoreComponents)
		{
			StoreComponents(InHierarchy, InElement);
		}
		if(bStoreMetadata)
		{
			StoreMetaData(InHierarchy, InElement);
		}
	});
}

bool FControlRigReplayTracks::RestoreHierarchy(int32 InTimeIndex, URigHierarchy* InHierarchy, const TArrayView<FRigElementKey>& InKeys,
	TReportFunction InReportFunction, bool bRestorePose, bool bRestoreComponents, bool bRestoreMetadata) const
{
	return ForEachElement(InHierarchy, InKeys,
	[this, InTimeIndex, InHierarchy, InReportFunction, bRestorePose, bRestoreComponents, bRestoreMetadata](FRigBaseElement* InElement, bool& bSuccess)
	{
		if(bRestorePose)
		{
			if(!RestorePose(InTimeIndex, InHierarchy, InElement, InReportFunction))
			{
				bSuccess = false;
			}
		}
		if(bRestoreComponents)
		{
			if(!RestoreComponents(InTimeIndex, InHierarchy, InElement, InReportFunction))
			{
				bSuccess = false;
			}
		}
		if(bRestoreMetadata)
		{
			if(!RestoreMetaData(InTimeIndex, InHierarchy, InElement, InReportFunction))
			{
				bSuccess = false;
			}
		}
	});
}

void FControlRigReplayTracks::StorePose(URigHierarchy* InHierarchy, const TArrayView<FRigElementKey>& InKeys)
{
	ForEachElement(InHierarchy, InKeys, [this, InHierarchy](FRigBaseElement* InElement, bool& bSuccess)
	{
		StorePose(InHierarchy, InElement);
	});
}

void FControlRigReplayTracks::StorePose(URigHierarchy* InHierarchy, FRigBaseElement* InElement)
{
	if(!InElement->IsA<FRigTransformElement>() && !InElement->IsA<FRigCurveElement>())
	{
		return;
	}

	FSampleTrackContainer* Storage = GetContainer();
	const FName& TrackName = GetTrackName(InElement->GetKey());
	if(FRigCurveElement* Curve = Cast<FRigCurveElement>(InElement))
	{
		const TSharedPtr<FSampleTrack<float>> Track = StaticCastSharedPtr<FSampleTrack<float>>(Storage->FindOrAddTrack(TrackName, FSampleTrackBase::ETrackType_Float));
		Track->AddSample(InHierarchy->GetCurveValue(Curve));
		return;
	}
	
	TSharedPtr<FSampleTrack<FTransform3f>> Track = Storage->FindTrack<FTransform3f>(TrackName);
	if(!Track.IsValid())
	{
		Track = Storage->AddTransformTrack(TrackName);
		SampleTrackIndex.Update(*Storage);
	}
	const FTransform LocalTransform = InHierarchy->GetLocalTransform(InElement->GetIndex());
	Track->AddSample(FTransform3f(LocalTransform));
}

bool FControlRigReplayTracks::RestorePose(int32 InTimeIndex, URigHierarchy* InHierarchy, const TArrayView<FRigElementKey>& InKeys, TReportFunction InReportFunction) const
{
	return ForEachElement(InHierarchy, InKeys, [this, InTimeIndex, InHierarchy, InReportFunction](FRigBaseElement* InElement, bool& bSuccess)
	{
		if(!RestorePose(InTimeIndex, InHierarchy, InElement, InReportFunction))
		{
			bSuccess = false;
		}
	});
}

bool FControlRigReplayTracks::RestorePose(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseElement* InElement, TReportFunction InReportFunction) const
{
	if(!InElement->IsA<FRigTransformElement>() && !InElement->IsA<FRigCurveElement>())
	{
		return true;
	}

	const FSampleTrackContainer* Storage = GetContainer();
	const FName& TrackName = GetTrackName(InElement->GetKey());

	if(FRigCurveElement* Curve = Cast<FRigCurveElement>(InElement))
	{
		const TSharedPtr<const FSampleTrack<float>> Track = Storage->FindTrack<float>(TrackName);
		if(!Track)
		{
			if(InReportFunction)
			{
				InReportFunction(EMessageSeverity::Warning, TrackName, TEXT("Track not found."));
			}
			return false;
		}
		InHierarchy->SetCurveValue(Curve, Track->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex));
		return true;
	}
	
	if(const TSharedPtr<const FSampleTrack<FTransform3f>> Track = Storage->FindTrack<FTransform3f>(TrackName))
	{
		const FTransform3f& Transform = Track->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
		InHierarchy->SetLocalTransform(InElement->GetIndex(), FTransform(Transform));
	}
	else
	{
		if(InReportFunction)
		{
			InReportFunction(EMessageSeverity::Warning, TrackName, TEXT("Track not found."));
		}
		return false;
	}
	return true;
}

void FControlRigReplayTracks::StoreComponents(URigHierarchy* InHierarchy, const TArrayView<FRigComponentKey>& InKeys)
{
	ForEachComponent(InHierarchy, InKeys, [this, InHierarchy](FRigBaseComponent* InComponent, bool& bSuccess)
	{
		StoreComponent(InHierarchy, InComponent);
	});
}

void FControlRigReplayTracks::StoreComponents(URigHierarchy* InHierarchy, FRigBaseElement* InElement)
{
	TArray<FRigComponentKey> ComponentKeys = InElement->GetComponentKeys();
	if(!ComponentKeys.IsEmpty())
	{
		ForEachComponent(InHierarchy, ComponentKeys, [this, InHierarchy](FRigBaseComponent* InComponent, bool& bSuccess)
		{
			StoreComponent(InHierarchy, InComponent);
		});
	}
}

void FControlRigReplayTracks::StoreComponent(URigHierarchy* InHierarchy, FRigBaseComponent* InComponent)
{
	FSampleTrackContainer* Storage = GetContainer();
	const FName& TrackName = GetTrackName(InComponent->GetKey());
	TSharedPtr<FSampleTrack<FInstancedStruct>> Track = Storage->FindTrack<FInstancedStruct>(TrackName);
	if(Track)
	{
		check(Track->GetTrackType() == FSampleTrackBase::ETrackType_Struct);
		check(Track->GetScriptStruct() == InComponent->GetScriptStruct());
	}
	else
	{
		Track = Storage->AddStructTrack(TrackName, InComponent->GetScriptStruct());
		SampleTrackIndex.Update(*Storage);
	}
	FInstancedStruct Struct(InComponent->GetScriptStruct());
	Struct.GetScriptStruct()->CopyScriptStruct(Struct.GetMutableMemory(), InComponent);
	Track->AddSample(Struct);
}

bool FControlRigReplayTracks::RestoreComponents(int32 InTimeIndex, URigHierarchy* InHierarchy, const TArrayView<FRigComponentKey>& InKeys, TReportFunction InReportFunction) const
{
	return ForEachComponent(InHierarchy, InKeys, [this, InTimeIndex, InHierarchy, InReportFunction](FRigBaseComponent* InComponent, bool& bSuccess)
	{
		if(!RestoreComponent(InTimeIndex, InHierarchy, InComponent, InReportFunction))
		{
			bSuccess = false;
		}
	});
}

bool FControlRigReplayTracks::RestoreComponents(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseElement* InElement, TReportFunction InReportFunction) const
{
	TArray<FRigComponentKey> ComponentKeys = InElement->GetComponentKeys();
	if(!ComponentKeys.IsEmpty())
	{
		return ForEachComponent(InHierarchy, ComponentKeys, [this, InTimeIndex, InHierarchy, InReportFunction](FRigBaseComponent* InComponent, bool& bSuccess)
		{
			if(!RestoreComponent(InTimeIndex, InHierarchy, InComponent, InReportFunction))
			{
				bSuccess = false;
			}
		});
	}
	return true;
}

bool FControlRigReplayTracks::RestoreComponent(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseComponent* InComponent, TReportFunction InReportFunction) const
{
	const FSampleTrackContainer* Storage = GetContainer();
	const FName& TrackName = GetTrackName(InComponent->GetKey());
	if(const TSharedPtr<const FSampleTrack<FInstancedStruct>> Track = Storage->FindTrack<FInstancedStruct>(TrackName))
	{
		if(Track->GetScriptStruct() != InComponent->GetScriptStruct())
		{
			if(InReportFunction)
			{
				InReportFunction(EMessageSeverity::Error, TrackName, TEXT("Component doesn't match track scriptstruct"));
			}
			return false;
		}
		TGuardValue<int32> GuardIndexInHierarchy(InComponent->IndexInHierarchy, InComponent->IndexInHierarchy);
		TGuardValue<int32> GuardIndexInElement(InComponent->IndexInElement, InComponent->IndexInElement);
		TGuardValue<bool> GuardSelected(InComponent->bSelected, InComponent->bSelected);

		const FInstancedStruct& Struct = Track->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
		Struct.GetScriptStruct()->CopyScriptStruct(InComponent, Struct.GetMemory());
	}
	else
	{
		if(InReportFunction)
		{
			InReportFunction(EMessageSeverity::Warning, TrackName, TEXT("Track not found."));
		}
		return false;
	}
	return true;
}

void FControlRigReplayTracks::StoreMetaData(URigHierarchy* InHierarchy, const TArrayView<FRigElementKey>& InKeys)
{
	ForEachElement(InHierarchy, InKeys, [this, InHierarchy](FRigBaseElement* InElement, bool& bSuccess)
	{
		StoreMetaData(InHierarchy, InElement);
	});
}

void FControlRigReplayTracks::StoreMetaData(URigHierarchy* InHierarchy, FRigBaseElement* InElement)
{
	const TArray<FName> MetadataNames = InHierarchy->GetMetadataNames(InElement->GetKey());
	for(const FName& MetadataName : MetadataNames)
	{
		if(FRigBaseMetadata* Metadata = InElement->GetMetadata(MetadataName))
		{
			StoreMetaData(InHierarchy, InElement, Metadata);
		}
	}
}

void FControlRigReplayTracks::StoreMetaData(URigHierarchy* InHierarchy, FRigBaseElement* InElement, FRigBaseMetadata* InMetadata)
{
	FSampleTrackContainer* Storage = GetContainer();
	const FName TrackName = GetTrackName(InElement->GetKey(), InMetadata->GetName());
	const FSampleTrackBase::ETrackType TrackType = GetTrackTypeFromMetadata(InMetadata->GetType());
	TSharedPtr<FSampleTrackBase> Track = Storage->FindTrack(TrackName);
	if(Track)
	{
		check(Track->GetTrackType() == TrackType);
	}
	else
	{
		Track = Storage->AddTrack(TrackName, TrackType);
		SampleTrackIndex.Update(*Storage);
	}
	
	switch(InMetadata->GetType())
	{
		case ERigMetadataType::Bool:
		{
			const bool& Value = static_cast<FRigBoolMetadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<bool>>(Track)->AddSample(Value);
			break;
		}
		case ERigMetadataType::BoolArray:
		{
			const TArray<bool>& Value = static_cast<FRigBoolArrayMetadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<TArray<bool>>>(Track)->AddSample(Value);
			break;
		}
		case ERigMetadataType::Float:
		{
			const float& Value = static_cast<FRigFloatMetadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<float>>(Track)->AddSample(Value);
			break;
		}
		case ERigMetadataType::FloatArray:
		{
			const TArray<float>& Value = static_cast<FRigFloatArrayMetadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<TArray<float>>>(Track)->AddSample(Value);
			break;
		}
		case ERigMetadataType::Int32:
		{
			const int32& Value = static_cast<FRigInt32Metadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<int32>>(Track)->AddSample(Value);
			break;
		}
		case ERigMetadataType::Int32Array:
		{
			const TArray<int32>& Value = static_cast<FRigInt32ArrayMetadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<TArray<int32>>>(Track)->AddSample(Value);
			break;
		}
		case ERigMetadataType::Name:
		{
			const FName& Value = static_cast<FRigNameMetadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<FName>>(Track)->AddSample(Value);
			break;
		}
		case ERigMetadataType::NameArray:
		{
			const TArray<FName>& Value = static_cast<FRigNameArrayMetadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<TArray<FName>>>(Track)->AddSample(Value);
			break;
		}
		case ERigMetadataType::Vector:
		{
			const FVector& Value = static_cast<FRigVectorMetadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<FVector3f>>(Track)->AddSample(FVector3f(Value));
			break;
		}
		case ERigMetadataType::VectorArray:
		{
			const TArray<FVector>& Value = static_cast<FRigVectorArrayMetadata*>(InMetadata)->GetValue();
			TArray<FVector3f> ConvertedValue;
			ConvertedValue.Reserve(Value.Num());
			for(const FVector& SingleValue : Value)
			{
				ConvertedValue.Emplace(SingleValue);
			}
			StaticCastSharedPtr<FSampleTrack<TArray<FVector3f>>>(Track)->AddSample(ConvertedValue);
			break;
		}
		case ERigMetadataType::Rotator:
		{
			const FRotator& Value = static_cast<FRigRotatorMetadata*>(InMetadata)->GetValue();
			StaticCastSharedPtr<FSampleTrack<FVector3f>>(Track)->AddSample(FVector3f(Value.Euler()));
			break;
		}
		case ERigMetadataType::RotatorArray:
		{
			const TArray<FRotator>& Value = static_cast<FRigRotatorArrayMetadata*>(InMetadata)->GetValue();
			TArray<FVector3f> ConvertedValue;
			ConvertedValue.Reserve(Value.Num());
			for(const FRotator& SingleValue : Value)
			{
				ConvertedValue.Emplace(SingleValue.Euler());
			}
			StaticCastSharedPtr<FSampleTrack<TArray<FVector3f>>>(Track)->AddSample(ConvertedValue);
			break;
		}
		case ERigMetadataType::Quat:
		{
			const FQuat& Value = static_cast<FRigQuatMetadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<FQuat4f>>(Track)->AddSample(FQuat4f(Value));
			break;
		}
		case ERigMetadataType::QuatArray:
		{
			const TArray<FQuat>& Value = static_cast<FRigQuatArrayMetadata*>(InMetadata)->GetValue(); 
			TArray<FQuat4f> ConvertedValue;
			ConvertedValue.Reserve(Value.Num());
			for(const FQuat& SingleValue : Value)
			{
				ConvertedValue.Emplace(SingleValue);
			}
			StaticCastSharedPtr<FSampleTrack<TArray<FQuat4f>>>(Track)->AddSample(ConvertedValue);
			break;
		}
		case ERigMetadataType::Transform:
		{
			const FTransform& Value = static_cast<FRigTransformMetadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<FTransform3f>>(Track)->AddSample(FTransform3f(Value));
			break;
		}
		case ERigMetadataType::TransformArray:
		{
			const TArray<FTransform>& Value = static_cast<FRigTransformArrayMetadata*>(InMetadata)->GetValue(); 
			TArray<FTransform3f> ConvertedValue;
			ConvertedValue.Reserve(Value.Num());
			for(const FTransform& SingleValue : Value)
			{
				ConvertedValue.Emplace(SingleValue);
			}
			StaticCastSharedPtr<FSampleTrack<TArray<FTransform3f>>>(Track)->AddSample(ConvertedValue);
			break;
		}
		case ERigMetadataType::LinearColor:
		{
			const FLinearColor& Value = static_cast<FRigLinearColorMetadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<FLinearColor>>(Track)->AddSample(Value);
			break;
		}
		case ERigMetadataType::LinearColorArray:
		{
			const TArray<FLinearColor>& Value = static_cast<FRigLinearColorArrayMetadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<TArray<FLinearColor>>>(Track)->AddSample(Value);
			break;
		}
		case ERigMetadataType::RigElementKey:
		{
			const FRigElementKey& Value = static_cast<FRigElementKeyMetadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<FRigElementKey>>(Track)->AddSample(Value);
			break;
		}
		case ERigMetadataType::RigElementKeyArray:
		{
			const TArray<FRigElementKey>& Value = static_cast<FRigElementKeyArrayMetadata*>(InMetadata)->GetValue(); 
			StaticCastSharedPtr<FSampleTrack<TArray<FRigElementKey>>>(Track)->AddSample(Value);
			break;
		}
		case ERigMetadataType::Invalid:
		{
			break;
		}
	}
}

bool FControlRigReplayTracks::RestoreMetaData(int32 InTimeIndex, URigHierarchy* InHierarchy, const TArrayView<FRigElementKey>& InKeys, TReportFunction InReportFunction) const
{
	return ForEachElement(InHierarchy, InKeys, [this, InTimeIndex, InHierarchy, InReportFunction](FRigBaseElement* InElement, bool& bSuccess)
	{
		if(!RestoreMetaData(InTimeIndex, InHierarchy, InElement, InReportFunction))
		{
			bSuccess = false;
		}
	});
}

bool FControlRigReplayTracks::RestoreMetaData(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseElement* InElement, TReportFunction InReportFunction) const
{
	bool bSuccess = true;
	const TArray<FName> MetadataNames = InHierarchy->GetMetadataNames(InElement->GetKey());
	for(const FName& MetadataName : MetadataNames)
	{
		if(FRigBaseMetadata* Metadata = InElement->GetMetadata(MetadataName))
		{
			if(!RestoreMetaData(InTimeIndex, InHierarchy, InElement, Metadata, InReportFunction))
			{
				bSuccess = false;
			}
		}
	}
	return bSuccess;
}

bool FControlRigReplayTracks::RestoreMetaData(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseElement* InElement, FRigBaseMetadata* InMetadata, TReportFunction InReportFunction) const
{
	const FSampleTrackContainer* Storage = GetContainer();
	const FName TrackName = GetTrackName(InElement->GetKey(), InMetadata->GetName());
	const TSharedPtr<const FSampleTrackBase> Track = Storage->FindTrack(TrackName);
	if(!Track.IsValid())
	{
		if(InReportFunction)
		{
			InReportFunction(EMessageSeverity::Warning, TrackName, TEXT("Track not found."));
		}
		return false;
	}
	if(Track->GetTrackType() != GetTrackTypeFromMetadata(InMetadata->GetType()))
	{
		if(InReportFunction)
		{
			InReportFunction(EMessageSeverity::Error, TrackName, TEXT("Track has incorrect type."));
		}
		return false;
	}
	
	switch(InMetadata->GetType())
	{
		case ERigMetadataType::Bool:
		{
			const bool& Value = StaticCastSharedPtr<const FSampleTrack<bool>>(Track)->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
			static_cast<FRigBoolMetadata*>(InMetadata)->SetValue(Value);
			break;
		}
		case ERigMetadataType::BoolArray:
		{
			const TArray<bool>& Value = StaticCastSharedPtr<const FSampleTrack<TArray<bool>>>(Track)->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
			static_cast<FRigBoolArrayMetadata*>(InMetadata)->SetValue(Value);
			break;
		}
		case ERigMetadataType::Float:
		{
			const float& Value = StaticCastSharedPtr<const FSampleTrack<float>>(Track)->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
			static_cast<FRigFloatMetadata*>(InMetadata)->SetValue(Value);
			break;
		}
		case ERigMetadataType::FloatArray:
		{
			const TArray<float>& Value = StaticCastSharedPtr<const FSampleTrack<TArray<float>>>(Track)->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
			static_cast<FRigFloatArrayMetadata*>(InMetadata)->SetValue(Value);
			break;
		}
		case ERigMetadataType::Int32:
		{
			const int32& Value = StaticCastSharedPtr<const FSampleTrack<int32>>(Track)->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
			static_cast<FRigInt32Metadata*>(InMetadata)->SetValue(Value);
			break;
		}
		case ERigMetadataType::Int32Array:
		{
			const TArray<int32>& Value = StaticCastSharedPtr<const FSampleTrack<TArray<int32>>>(Track)->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
			static_cast<FRigInt32ArrayMetadata*>(InMetadata)->SetValue(Value);
			break;
		}
		case ERigMetadataType::Name:
		{
			const FName& Value = StaticCastSharedPtr<const FSampleTrack<FName>>(Track)->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
			static_cast<FRigNameMetadata*>(InMetadata)->SetValue(Value);
			break;
		}
		case ERigMetadataType::NameArray:
		{
			const TArray<FName>& Value = StaticCastSharedPtr<const FSampleTrack<TArray<FName>>>(Track)->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
			static_cast<FRigNameArrayMetadata*>(InMetadata)->SetValue(Value);
			break;
		}
		case ERigMetadataType::Vector:
		{
			const FVector3f& Value = StaticCastSharedPtr<const FSampleTrack<FVector3f>>(Track)->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
			static_cast<FRigVectorMetadata*>(InMetadata)->SetValue(FVector(Value));
			break;
		}
		case ERigMetadataType::VectorArray:
		{
			const TArray<FVector3f>& Value = StaticCastSharedPtr<const FSampleTrack<TArray<FVector3f>>>(Track)->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
			TArray<FVector> ConvertedValue;
			ConvertedValue.Reserve(Value.Num());
			for(const FVector3f& SingleValue : Value)
			{
				ConvertedValue.Emplace(SingleValue);
			}
			static_cast<FRigVectorArrayMetadata*>(InMetadata)->SetValue(ConvertedValue);
			break;
		}
		case ERigMetadataType::Rotator:
		{
			const FVector3f& Value = StaticCastSharedPtr<const FSampleTrack<FVector3f>>(Track)->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
			static_cast<FRigRotatorMetadata*>(InMetadata)->SetValue(FRotator::MakeFromEuler(FVector(Value)));
			break;
		}
		case ERigMetadataType::RotatorArray:
		{
			const TArray<FVector3f>& Value = StaticCastSharedPtr<const FSampleTrack<TArray<FVector3f>>>(Track)->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
			TArray<FRotator> ConvertedValue;
			ConvertedValue.Reserve(Value.Num());
			for(const FVector3f& SingleValue : Value)
			{
				ConvertedValue.Add(FRotator::MakeFromEuler(FVector(SingleValue)));
			}
			static_cast<FRigRotatorArrayMetadata*>(InMetadata)->SetValue(ConvertedValue);
			break;
		}
		case ERigMetadataType::Quat:
		{
			const FQuat4f& Value = StaticCastSharedPtr<const FSampleTrack<FQuat4f>>(Track)->GetValueAtTimeIndex(InTimeIndex, SampleTrackIndex);
			static_cast<FRigQuatMetadata*>(InMetadata)->SetValue(FQuat(Value)); 
			break;
		}
		case ERigMetadataType::QuatArray:
		{
			const TArray<FQuat4f>& Value = StaticCastSharedPtr<const FSampleTrack<TArray<FQuat4f>>>(Track)->GetValueAtSampleIndex(InTimeIndex);
			TArray<FQuat> ConvertedValue;
			ConvertedValue.Reserve(Value.Num());
			for(const FQuat4f& SingleValue : Value)
			{
				ConvertedValue.Emplace(SingleValue);
			}
			static_cast<FRigQuatArrayMetadata*>(InMetadata)->SetValue(ConvertedValue); 
			break;
		}
		case ERigMetadataType::Transform:
		{
			const FTransform3f& Value = StaticCastSharedPtr<const FSampleTrack<FTransform3f>>(Track)->GetValueAtSampleIndex(InTimeIndex);
			static_cast<FRigTransformMetadata*>(InMetadata)->SetValue(FTransform(Value)); 
			break;
		}
		case ERigMetadataType::TransformArray:
		{
			const TArray<FTransform3f>& Value = StaticCastSharedPtr<const FSampleTrack<TArray<FTransform3f>>>(Track)->GetValueAtSampleIndex(InTimeIndex);
			TArray<FTransform> ConvertedValue;
			ConvertedValue.Reserve(Value.Num());
			for(const FTransform3f& SingleValue : Value)
			{
				ConvertedValue.Emplace(SingleValue);
			}
			static_cast<FRigTransformArrayMetadata*>(InMetadata)->SetValue(ConvertedValue); 
			break;
		}
		case ERigMetadataType::LinearColor:
		{
			const FLinearColor& Value = StaticCastSharedPtr<const FSampleTrack<FLinearColor>>(Track)->GetValueAtSampleIndex(InTimeIndex);
			static_cast<FRigLinearColorMetadata*>(InMetadata)->SetValue(Value); 
			break;
		}
		case ERigMetadataType::LinearColorArray:
		{
			const TArray<FLinearColor>& Value = StaticCastSharedPtr<const FSampleTrack<TArray<FLinearColor>>>(Track)->GetValueAtSampleIndex(InTimeIndex);
			static_cast<FRigLinearColorArrayMetadata*>(InMetadata)->SetValue(Value); 
			break;
		}
		case ERigMetadataType::RigElementKey:
		{
			const FRigElementKey& Value = StaticCastSharedPtr<const FSampleTrack<FRigElementKey>>(Track)->GetValueAtSampleIndex(InTimeIndex);
			static_cast<FRigElementKeyMetadata*>(InMetadata)->SetValue(Value); 
			break;
		}
		case ERigMetadataType::RigElementKeyArray:
		{
			const TArray<FRigElementKey>& Value = StaticCastSharedPtr<const FSampleTrack<TArray<FRigElementKey>>>(Track)->GetValueAtSampleIndex(InTimeIndex);
			static_cast<FRigElementKeyArrayMetadata*>(InMetadata)->SetValue(Value); 
			break;
		}
		case ERigMetadataType::Invalid:
		{
			if(InReportFunction)
			{
				InReportFunction(EMessageSeverity::Error, TrackName, TEXT("Unsupported Metadata Type."));
			}
			return false;
		}
	}
	return true;
}

void FControlRigReplayTracks::StoreVariables(URigVMHost* InHost)
{
	FSampleTrackContainer* Storage = GetContainer();
	for (TFieldIterator<FProperty> PropertyIt(InHost->GetClass()); PropertyIt; ++PropertyIt)
	{
		const FProperty* Property = *PropertyIt;
		if(Property->IsNative())
		{
			continue;
		}

		const UScriptStruct* ScriptStruct = nullptr;
		if(const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			ScriptStruct = StructProperty->Struct;
		}
		else if(const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
		{
			if(const FStructProperty* InnerStructProperty = CastField<FStructProperty>(ArrayProperty->Inner))
			{
				ScriptStruct = InnerStructProperty->Struct;
			}
		}

		const FName& TrackName = GetTrackName(Property);
		const FSampleTrackBase::ETrackType TrackType = GetTrackTypeFromProperty(Property);
		TSharedPtr<FSampleTrackBase> Track = Storage->FindTrack(TrackName);
		if(Track)
		{
			check(Track->GetTrackType() == TrackType);
			check(Track->GetScriptStruct() == ScriptStruct);
		}
		else
		{
			Track = Storage->AddTrack(TrackName, TrackType, ScriptStruct);
		}
		const uint8* Memory = Property->ContainerPtrToValuePtr<uint8>(InHost);
		Track->AddSampleFromProperty(Property, Memory);
	}
}

bool FControlRigReplayTracks::RestoreVariables(int32 InTimeIndex, URigVMHost* InHost, TReportFunction InReportFunction) const
{
	const FSampleTrackContainer* Storage = GetContainer();
	bool bSuccess = true;
	for (TFieldIterator<FProperty> PropertyIt(InHost->GetClass()); PropertyIt; ++PropertyIt)
	{
		const FProperty* Property = *PropertyIt;
		if(Property->IsNative())
		{
			continue;
		}

		const FName& TrackName = GetTrackName(Property);
		const FSampleTrackBase::ETrackType TrackType = GetTrackTypeFromProperty(Property);
		const TSharedPtr<const FSampleTrackBase> Track = Storage->FindTrack(TrackName);
		if(Track)
		{
			check(Track->GetTrackType() == TrackType);
			uint8* Memory = Property->ContainerPtrToValuePtr<uint8>(InHost);
			Track->GetSampleForProperty(InTimeIndex, SampleTrackIndex, Property, Memory);
		}
		else
		{
			if(InReportFunction)
			{
				InReportFunction(EMessageSeverity::Warning, TrackName, TEXT("Track not found."));
			}
			bSuccess = false;
		}
	}
	return bSuccess;
}

bool FControlRigReplayTracks::ForEachElement(URigHierarchy* InHierarchy, const TArrayView<FRigElementKey>& InKeys, TFunction<void(FRigBaseElement*, bool&)> InFunction)
{
	bool bSuccess = true;
	if(InKeys.IsEmpty())
	{
		InHierarchy->Traverse([InFunction, &bSuccess](FRigBaseElement* InElement, bool& bContinue)
		{
			InFunction(InElement, bSuccess);
			bContinue = true;
		}, true);
	}
	else
	{
		for(const FRigElementKey& Key : InKeys)
		{
			if(FRigBaseElement* Element = InHierarchy->Find(Key))
			{
				InFunction(Element, bSuccess);
			}
		}
	}
	return bSuccess;
}

bool FControlRigReplayTracks::ForEachComponent(URigHierarchy* InHierarchy, const TArrayView<FRigComponentKey>& InKeys,
	TFunction<void(FRigBaseComponent*, bool&)> InFunction)
{
	TArrayView<FRigComponentKey> View = InKeys;
	TArray<FRigComponentKey> AllComponentKeys;
	if(View.IsEmpty())
	{
		AllComponentKeys = InHierarchy->GetAllComponentKeys();
		View = TArrayView<FRigComponentKey>(AllComponentKeys);
	}

	bool bSuccess = true;
	for(const FRigComponentKey& Key : View)
	{
		if(FRigBaseComponent* Component = InHierarchy->FindComponent(Key))
		{
			InFunction(Component, bSuccess);
		}
	}
	return bSuccess;
}

const FName& FControlRigReplayTracks::GetTrackName(const FRigElementKey& InElementKey) const
{
	if(const FName* ExistingTrackName = ElementKeyToTrackName.Find(InElementKey))
	{
		return *ExistingTrackName;
	}
	const FName TrackName = *InElementKey.ToString();
	return ElementKeyToTrackName.Add(InElementKey, TrackName);
}

const FName& FControlRigReplayTracks::GetTrackName(const FRigComponentKey& InComponentKey) const
{
	if(const FName* ExistingTrackName = ComponentKeyToTrackName.Find(InComponentKey))
	{
		return *ExistingTrackName;
	}
	const FName TrackName = *InComponentKey.ToString();
	return ComponentKeyToTrackName.Add(InComponentKey, TrackName);
}

const FName& FControlRigReplayTracks::GetTrackName(const FRigElementKey& InElementKey, const FName& InMetadataName) const
{
	const TTuple<FRigElementKey,FName> MetadataKey(InElementKey, InMetadataName);
	if(const FName* ExistingTrackName = MetadataToTrackName.Find(MetadataKey))
	{
		return *ExistingTrackName;
	}
	FStringBuilderBase Builder;
	Builder.Append(InElementKey.ToString());
	Builder.AppendChar(TEXT(':'));
	Builder.Append(InMetadataName.ToString());
	const FName TrackName = Builder.ToString();
	return MetadataToTrackName.Add(MetadataKey, TrackName);
}

const FName& FControlRigReplayTracks::GetTrackName(const FProperty* InProperty) const
{
	check(InProperty);
	if(const FName* ExistingTrackName = PropertyNameToTrackName.Find(InProperty->GetFName()))
	{
		return *ExistingTrackName;
	}
	FStringBuilderBase Builder;
	Builder.Append(TEXT("Variable:"));
	Builder.Append(InProperty->GetName());
	const FName TrackName = Builder.ToString();
	return PropertyNameToTrackName.Add(InProperty->GetFName(), TrackName);
}

FSampleTrackBase::ETrackType FControlRigReplayTracks::GetTrackTypeFromMetadata(ERigMetadataType InMetadataType)
{
	switch(InMetadataType)
	{
		case ERigMetadataType::Bool:
		{
			return FSampleTrackBase::ETrackType_Bool;
		}
		case ERigMetadataType::BoolArray:
		{
			return FSampleTrackBase::ETrackType_BoolArray;
		}
		case ERigMetadataType::Float:
		{
			return FSampleTrackBase::ETrackType_Float;
		}
		case ERigMetadataType::FloatArray:
		{
			return FSampleTrackBase::ETrackType_FloatArray;
		}
		case ERigMetadataType::Int32:
		{
			return FSampleTrackBase::ETrackType_Int32;
		}
		case ERigMetadataType::Int32Array:
		{
			return FSampleTrackBase::ETrackType_Int32Array;
		}
		case ERigMetadataType::Name:
		{
			return FSampleTrackBase::ETrackType_Name;
		}
		case ERigMetadataType::NameArray:
		{
			return FSampleTrackBase::ETrackType_NameArray;
		}
		case ERigMetadataType::Vector:
		case ERigMetadataType::Rotator:
		{
			return FSampleTrackBase::ETrackType_Vector3f;
		}
		case ERigMetadataType::VectorArray:
		case ERigMetadataType::RotatorArray:
		{
			return FSampleTrackBase::ETrackType_Vector3fArray;
		}
		case ERigMetadataType::Quat:
		{
			return FSampleTrackBase::ETrackType_Quatf;
		}
		case ERigMetadataType::QuatArray:
		{
			return FSampleTrackBase::ETrackType_QuatfArray;
		}
		case ERigMetadataType::Transform:
		{
			return FSampleTrackBase::ETrackType_Transformf;
		}
		case ERigMetadataType::TransformArray:
		{
			return FSampleTrackBase::ETrackType_TransformfArray;
		}
		case ERigMetadataType::LinearColor:
		{
			return FSampleTrackBase::ETrackType_LinearColor;
		}
		case ERigMetadataType::LinearColorArray:
		{
			return FSampleTrackBase::ETrackType_LinearColorArray;
		}
		case ERigMetadataType::RigElementKey:
		{
			return FSampleTrackBase::ETrackType_ElementKey;
		}
		case ERigMetadataType::RigElementKeyArray:
		{
			return FSampleTrackBase::ETrackType_ElementKeyArray;
		}
		case ERigMetadataType::Invalid:
		{
			break;
		}
	}
	return FSampleTrackBase::ETrackType_Unknown;
}

FSampleTrackBase::ETrackType FControlRigReplayTracks::GetTrackTypeFromProperty(const FProperty* InProperty)
{
	check(InProperty);

	static constexpr uint8 SingleToArrayOffset = uint8(FSampleTrackBase::ETrackType_BoolArray)-uint8(FSampleTrackBase::ETrackType_Bool);

	bool bIsArray = false;
	if(const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(InProperty))
	{
		InProperty = ArrayProperty->Inner;
		bIsArray = true;
	}

	FSampleTrackBase::ETrackType TrackType = FSampleTrackBase::ETrackType_Unknown; 
	
	if(InProperty->IsA<FBoolProperty>())
	{
		TrackType = FSampleTrackBase::ETrackType_Bool;
	}
	else if(InProperty->IsA<FFloatProperty>() || InProperty->IsA<FDoubleProperty>())
	{
		TrackType = FSampleTrackBase::ETrackType_Float;
	}
	else if(InProperty->IsA<FIntProperty>() || InProperty->IsA<FInt16Property>())
	{
		TrackType = FSampleTrackBase::ETrackType_Int32;
	}
	else if(InProperty->IsA<FUInt32Property>() || InProperty->IsA<FUInt16Property>() ||  InProperty->IsA<FByteProperty>() || InProperty->IsA<FEnumProperty>())
	{
		TrackType = FSampleTrackBase::ETrackType_Uint32;
	}
	else if(InProperty->IsA<FNameProperty>())
	{
		TrackType = FSampleTrackBase::ETrackType_Name;
	}
	else if(InProperty->IsA<FStrProperty>())
	{
		TrackType = FSampleTrackBase::ETrackType_String;
	}
	else if(InProperty->IsA<FStructProperty>())
	{
		TrackType = FSampleTrackBase::ETrackType_Struct;
	}

	if(bIsArray)
	{
		TrackType = (FSampleTrackBase::ETrackType)(uint8(TrackType) + SingleToArrayOffset);
	}

	return TrackType;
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

bool UControlRigReplay::StartRecording(UControlRig* InControlRig)
{
	if(InControlRig == nullptr)
	{
		return false;
	}

	(void)StopRecording();
	(void)StopReplay();

	Tracks.Reset();
	RecordControlRig = InControlRig;
	ClearDelegates(InControlRig);

	EventQueue = InControlRig->EventQueue;
	TimeAtStartOfRecording = TimeOfLastFrame = FPlatformTime::Seconds();

	PreConstructionHandle = InControlRig->OnPreConstruction_AnyThread().AddLambda(
		[this](UControlRig* InControlRig, const FName& InEventName)
		{
			// nothing to do here
		}
	);

	PreEventHandle = InControlRig->OnPreExecuted_AnyThread().AddLambda(
		[this](URigVMHost* InRigVMHost, const FName& InEventName)
		{
			UControlRig* ControlRig = Cast<UControlRig>(InRigVMHost);
			if (!ControlRig)
			{
				return;
			}

			if (InEventName == FRigUnit_PrepareForExecution::EventName)
			{
				return;
			}
			
			if (InEventName != EventQueue[0])
			{
				return;
			}

			// todo: record a frame if we are recording backwards?
		}
	);

	PostEventHandle = InControlRig->OnExecuted_AnyThread().AddLambda(
		[this](URigVMHost* InRigVMHost, const FName& InEventName)
		{
			UControlRig* ControlRig = Cast<UControlRig>(InRigVMHost);
			if (!ControlRig)
			{
				return;
			}

			if (InEventName == FRigUnit_PrepareForExecution::EventName)
			{
				return;
			}

			if (InEventName != EventQueue.Last())
			{
				return;
			}

			const double CurrentTime = FPlatformTime::Seconds(); 
			const double DeltaTime = CurrentTime - TimeOfLastFrame;
			TimeOfLastFrame = CurrentTime;

			Tracks.AddTimeSampleFromDeltaTime(static_cast<float>(DeltaTime));
			Tracks.StoreHierarchy(ControlRig->GetHierarchy());
			Tracks.StoreVariables(ControlRig);
		}
	);

	if(Tracks.GetContainer()->NumTracks() == 0)
	{
		InControlRig->RequestInit();
	}
	
	return true;
}

bool UControlRigReplay::StopRecording()
{
	if(UControlRig* ControlRig = RecordControlRig.Get())
	{
		ClearDelegates(ControlRig);
		RecordControlRig.Reset();
		Tracks.Compact();
		return true;
	}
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
