// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/VerseParticleDataChannel.h"

#include "Colors/VerseColor.h"
#include "Engine/Texture.h"
#include "SpatialMath/Vector2_Deprecated.h"
#include "SpatialMath/Vector3_Deprecated.h"
#include "SpatialMath/Vector3.h"
#include "VerseVM/VVMNames.h"
#include "EngineUtils.h"

#include "NiagaraDataChannelAsset.h"
#include "NiagaraDataChannelAccessor.h"
#include "NiagaraDataChannelDebugUtilities.h"
#include "NiagaraDataChannelFunctionLibrary.h"
#include "NiagaraDataChannelHandler.h"
#include "NiagaraDataChannel.h"
#include "NiagaraWorldManager.h"

namespace verse::Assets
{
namespace VerseDataChannelPrivate
{
static bool WritePropertyToDataChannel(UNiagaraDataChannelWriter* DataChannelWriter, int iInstance, const void* ObjectSource, const FProperty* InProperty)
{
	// If the name wasn't mangled it didn't come from Verse
	//-OPT: We should avoid strings and use FNameBuilder instead, this should tricky into the Verse side also
	bool bWasUnmangled = false;
	FString UnmangledName = Verse::Names::Private::UnmangleCasedName(InProperty->GetFName(), &bWasUnmangled);
	if (!bWasUnmangled)
	{
		return false;
	}

	if (const FBoolProperty* BoolProperty = CastField<const FBoolProperty>(InProperty))
	{
		const bool BoolValue = BoolProperty->GetPropertyValue_InContainer(ObjectSource);
		DataChannelWriter->WriteBool(FName(UnmangledName), iInstance, BoolValue);
		return true;
	}

	if (const FInt64Property* Int64Property = CastField<const FInt64Property>(InProperty))
	{
		const int64 IntValue = Int64Property->GetPropertyValue_InContainer(ObjectSource);
		DataChannelWriter->WriteInt(FName(UnmangledName), iInstance, int32(IntValue));
		return true;
	}

	if (const FDoubleProperty* DoubleProperty = CastField<const FDoubleProperty>(InProperty))
	{
		const double DoubleValue = DoubleProperty->GetPropertyValue_InContainer(ObjectSource);
		DataChannelWriter->WriteFloat(FName(UnmangledName), iInstance, float(DoubleValue));
		return true;
	}

	if (const FStructProperty* StructProperty = CastField<FStructProperty>(InProperty))
	{
		if (StructProperty->Struct == StaticStruct<verse::vector2>())
		{
			const verse::vector2* VerseVector = StructProperty->ContainerPtrToValuePtr<verse::vector2>(ObjectSource);
			DataChannelWriter->WriteVector2D(FName(UnmangledName), iInstance, verse::SpatialMath::ToFVector2D(*VerseVector));
			return true;
		}
		if (StructProperty->Struct == StaticStruct<verse::vector3>())
		{
			const verse::vector3* VerseVector = StructProperty->ContainerPtrToValuePtr<verse::vector3>(ObjectSource);
			DataChannelWriter->WriteVector(FName(UnmangledName), iInstance, verse::SpatialMath::ToFVector(*VerseVector));
			return true;
		}
		if (StructProperty->Struct == StaticStruct<FVVector3>())
		{
			const FVVector3* VerseVector = StructProperty->ContainerPtrToValuePtr<FVVector3>(ObjectSource);
			// @Todo Figure out if this is a scalar or a translation/position
			//NiagaraComponent->SetVariableVec3(FName(UnmangledName), VerseSpatialMath::ToFVector(*VerseVector));
			DataChannelWriter->WritePosition(FName(UnmangledName), iInstance, VerseSpatialMath::ToFVector(*VerseVector));
			return true;
		}
		if (StructProperty->Struct == StaticStruct<verse::color>())
		{
			const verse::color* VerseColor = StructProperty->ContainerPtrToValuePtr<verse::color>(ObjectSource);
			const FLinearColor LinearColor = verse::Colors::ToFLinearColor(*VerseColor);
			DataChannelWriter->WriteLinearColor(FName(UnmangledName), iInstance, LinearColor);
			return true;
		}
	}
	return false;
}

void WriteToDataChannel(UWorld* World, UNiagaraDataChannelAsset* DataChannelAsset, const UScriptStruct* PayloadStruct, const void* PayloadData)
{
	UNiagaraDataChannel* DataChannel = DataChannelAsset ? DataChannelAsset->Get() : nullptr;
	if (DataChannel == nullptr)
	{
		return;
	}

	FNiagaraDataChannelSearchParameters SearchParameters;
	//SearchParameters.Location = FVector::ZeroVector;		//-TODO: Need to figure what we want to pipe in here, should it be part of the generated function?

	const int32 NumInstances = 1;
	const FString DebugSource;

	UNiagaraDataChannelWriter* DataChannelWriter = UNiagaraDataChannelLibrary::CreateDataChannelWriter(World, DataChannel, SearchParameters, NumInstances, true, true, true, DebugSource);
	if (DataChannelWriter == nullptr)
	{
		return;
	}

	for ( int32 iInstance=0; iInstance < NumInstances; ++iInstance)
	{
		for (TFieldIterator<FProperty> It(PayloadStruct, EFieldIteratorFlags::ExcludeSuper); It; ++It)
		{
			if (FProperty* Property = *It)
			{
				WritePropertyToDataChannel(DataChannelWriter, iInstance, PayloadData, Property);
			}
		}
	}
}

} //namespace VerseDataChannelPrivate

void WriteToDataChannelFromVerseInternal(TNonNullPtr<particle_data_channel> ParticleDataChannel, const FVerseValue& Payload)
{
#if WITH_VERSE_BPVM
	//-TODO: Need to send to client!
	const verse::FContentScope* ContentScope = verse::FContentScopeGuard::IsActive() ? &verse::FContentScopeGuard::GetActiveScope().Get() : nullptr;
	const UObject* WorldContext = ContentScope ? ContentScope->GetWorldContext() : nullptr;
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (World == nullptr)
	{
		//UE_LOGF(LogVerseInterop, Error, "%ls No Content Scope was provided or no World Context was found!", ANSI_TO_TCHAR(__FUNCTION__));
		return;
	}

	check(Payload.GetType().Kind == UE::Verse::FRuntimeType::EKind::Struct);
	const UE::Verse::FRuntimeTypeStruct& PayloadType = static_cast<const UE::Verse::FRuntimeTypeStruct&>(Payload.GetType());
	const void* PayloadObject = Payload.GetDataPointer();

	static bool GUseReplicationActor = true;
	if (GUseReplicationActor)
	{
		// Find existing replication actor
		// Note: Could use a subsystem instead, which should be more optimal?
		AParticleDataChannelReplication* ReplicationActor = nullptr;
		{
			for (TActorIterator<AParticleDataChannelReplication> It(World); It; ++It)
			{
				AParticleDataChannelReplication* Actor = *It;
				if (IsValid(Actor))
				{
					ReplicationActor = Actor;
					break;
				}
			}
		}

		if (ReplicationActor == nullptr)
		{
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.ObjectFlags = RF_Transient;
		#if WITH_EDITOR
			SpawnParameters.bHideFromSceneOutliner = true;
		#endif // WITH_EDITOR

			ReplicationActor = World->SpawnActor<AParticleDataChannelReplication>(SpawnParameters);
		}

		FParticleDataChannelReplicationPayload ReplicationPayload;
		ReplicationPayload.DataChannelAsset = ParticleDataChannel.Get();
		ReplicationPayload.Payload.InitializeAs(PayloadType.GetStruct(), static_cast<const uint8*>(PayloadObject));
		ReplicationActor->Client_ReceivePayload(ReplicationPayload);
	}
	else
	{
		UNiagaraDataChannelAsset* DataChannelAsset = ParticleDataChannel.Get()->Get<UNiagaraDataChannelAsset>();
		VerseDataChannelPrivate::WriteToDataChannel(World, DataChannelAsset, PayloadType.GetStruct(), PayloadObject);
	}
#endif
}
} //namespace verse

AParticleDataChannelReplication::AParticleDataChannelReplication(const FObjectInitializer& ObjectInitializer)
{
	bReplicates = true;
	bNetLoadOnClient = false;
}

void AParticleDataChannelReplication::Client_ReceivePayload_Implementation(const FParticleDataChannelReplicationPayload& Payload)
{
	if (UNiagaraDataChannelAsset* DataChannelAsset = Payload.DataChannelAsset->Get<UNiagaraDataChannelAsset>())
	{
		verse::Assets::VerseDataChannelPrivate::WriteToDataChannel(GetWorld(), DataChannelAsset, Payload.Payload.GetScriptStruct(), Payload.Payload.GetMemory());
	}
}
