// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Playable/AvaPlayableRemoteControl.h"

#include "Action/RCAction.h"
#include "Action/RCActionContainer.h"
#include "Action/RCPropertyIdAction.h"
#include "AvaMediaSerializationUtils.h"
#include "Backends/JsonStructDeserializerBackend.h"
#include "Backends/JsonStructSerializerBackend.h"
#include "Behaviour/Builtin/Path/RCSetAssetByPathBehaviour.h"
#include "Behaviour/RCBehaviour.h"
#include "Components/StaticMeshComponent.h"
#include "Controller/RCController.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "IRemoteControlModule.h"
#include "RCVirtualProperty.h"
#include "RemoteControlPropertyIdRegistry.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/CopyQualifiersFromTo.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"

DEFINE_LOG_CATEGORY(LogAvaPlayableRemoteControl);

namespace UE::AvaPlayableRemoteControl::Private
{
	/**
	 * Safely casts a Remote Control Entity from one Type to the other
	 * @param InEntity the entity to cast
	 * @return the entity casted to the desired type if it was derived from it. nullptr otherwise
	 */
	template<typename To, typename From>
	TSharedPtr<TCopyQualifiersFromTo_T<From, To>> CastEntity(const TSharedPtr<From>& InEntity)
	{
		const UScriptStruct* EntityStruct = InEntity.IsValid() ? InEntity->GetStruct() : nullptr;
		if (EntityStruct && EntityStruct->IsChildOf(To::StaticStruct()))
		{
			return StaticCastSharedPtr<TCopyQualifiersFromTo_T<From, To>>(InEntity);
		}
		return nullptr;
	}

	bool ResolveObjectPropertyForReadOnly(UObject* Object, FRCFieldPathInfo PropertyPath, FRCObjectReference& OutObjectRef, FString& OutErrorText)
	{
		if (!Object)
		{
			OutErrorText = FString::Printf(TEXT("Invalid object to resolve property '%s'"), *PropertyPath.GetFieldName().ToString());
			return false;
		}

		bool bSuccess = true;
		
		if (PropertyPath.GetSegmentCount() != 0)
		{
			if (PropertyPath.Resolve(Object))
			{
				OutObjectRef = FRCObjectReference{ERCAccess::READ_ACCESS, Object, MoveTemp(PropertyPath)};
			}
			else
			{
				OutErrorText = FString::Printf(TEXT("Object property: %s could not be resolved on object: %s"), *PropertyPath.GetFieldName().ToString(), *Object->GetPathName());
				bSuccess = false;
			}
		}
		else
		{
			OutObjectRef = FRCObjectReference{ERCAccess::READ_ACCESS, Object};
		}
		return bSuccess;
	}
	
	inline bool GetObjectRef(const TSharedPtr<const FRemoteControlProperty>& InField, const ERCAccess InAccess, FRCObjectReference& OutObjectRef)
	{
		if (!InField.IsValid())
		{
			return false;
		}
		if (UObject* FieldBoundObject = InField->GetBoundObject(); IsValid(FieldBoundObject))
		{
			FString ErrorText;
			bool bSuccess = false;
			
			if (InAccess == ERCAccess::READ_ACCESS)
			{
				// Fix for private/protected properties: we allow reading the property even if private/protected.
				// This is necessary for the case of private/protect props that have a setter.
				// RC doesn't have a path to allow reading those (it doesn't support getters).
				bSuccess = ResolveObjectPropertyForReadOnly(FieldBoundObject, InField->FieldPathInfo, OutObjectRef, ErrorText);
			}
			else
			{
				bSuccess = IRemoteControlModule::Get().ResolveObjectProperty(InAccess, FieldBoundObject, InField->FieldPathInfo, OutObjectRef, &ErrorText);
			}

			if (bSuccess)
			{
				return true;
			}
			
			UE_LOGF(LogAvaPlayableRemoteControl, Error,
				"Couldn\'t resolve object property \"%ls\" in object \"%ls\": %ls",
				*InField->FieldName.ToString(), *FieldBoundObject->GetPathName(), *ErrorText);
		}
		else
		{
			UE_LOGF(LogAvaPlayableRemoteControl, Error,
				"Couldn\'t resolve object property \"%ls\": Invalid Field Bound Object.",
				*InField->FieldName.ToString());
		}
		return false;
	}

	inline bool HasAccess(const TSharedPtr<const FRemoteControlEntity>& InRemoteControlEntity, const ERCAccess InAccess, FString& OutErrorText)
	{
		using namespace UE::AvaPlayableRemoteControl::Private;

		if (!InRemoteControlEntity.IsValid())
		{
			OutErrorText = TEXT("Entity is null"); 
			return false;
		}

		TSharedPtr<const FRemoteControlProperty> Field = CastEntity<FRemoteControlProperty>(InRemoteControlEntity);
		if (!Field.IsValid())
		{
			OutErrorText = FString::Printf(TEXT("Wrong Entity type \"%s\", expected \"%s\"."), *GetNameSafe(InRemoteControlEntity->GetStruct()), *GetNameSafe(FRemoteControlProperty::StaticStruct())); 
			return false;
		}
		
		if (UObject* FieldBoundObject = Field->GetBoundObject(); IsValid(FieldBoundObject))
		{
			FRCObjectReference DummyObjectRef;
			if (InAccess == ERCAccess::READ_ACCESS)
			{
				return	ResolveObjectPropertyForReadOnly(FieldBoundObject, Field->FieldPathInfo, DummyObjectRef, OutErrorText);
			}
			return IRemoteControlModule::Get().ResolveObjectProperty(InAccess, FieldBoundObject, Field->FieldPathInfo, DummyObjectRef, &OutErrorText);
		}
		
		OutErrorText = TEXT("Invalid bound object");
		return false;
	}

	/**
	 * Reads the mesh path requested by a serialized value (e.g. {"StaticMesh": "/Game/Path.Asset"}). An empty path or null clears the mesh.
	 * @return false if the value isn't a valid mesh value.
	 */
	bool GetRequestedStaticMeshPath(const TArrayView<const uint8>& InValue, FSoftObjectPath& OutMeshPath)
	{
		const FString ValueAsString = FString::ConstructFromPtrSize(reinterpret_cast<const TCHAR*>(InValue.GetData()), InValue.Num() / sizeof(TCHAR));
		TSharedPtr<FJsonObject> ValueObject;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ValueAsString), ValueObject) || !ValueObject.IsValid())
		{
			return false;
		}

		const TSharedPtr<FJsonValue> MeshValue = ValueObject->TryGetField(UStaticMeshComponent::GetMemberNameChecked_StaticMesh().ToString());
		if (!MeshValue.IsValid() || (MeshValue->Type != EJson::String && MeshValue->Type != EJson::Null))
		{
			return false;
		}

		OutMeshPath = MeshValue->Type == EJson::String ? FSoftObjectPath(MeshValue->AsString()) : FSoftObjectPath();
		return true;
	}

	/**
	 * UStaticMeshComponent::SetStaticMesh refuses changes on components with Static mobility once the world has begun play
	 * (e.g. Motion Design playables), and only reports it in the PIE message log with the transient level instance path.
	 * Warn with the source level and the fix instead.
	 */
	void WarnIfStaticMeshChangeIsRefused(const FRemoteControlProperty& InField, const FRCObjectReference& InObjectRef, const TArrayView<const uint8>& InValue)
	{
		const UStaticMeshComponent* Component = Cast<UStaticMeshComponent>(InObjectRef.Object.Get());
		const FProperty* Property = InObjectRef.Property.Get();
		if (!IsValid(Component) || !Property || Property->GetFName() != UStaticMeshComponent::GetMemberNameChecked_StaticMesh())
		{
			return;
		}

		// Same condition as UStaticMeshComponent::SetStaticMesh (AreDynamicDataChangesAllowed is protected: not in the
		// owner's construction script, registered and Static).
		const UWorld* World = Component->GetWorld();
		const AActor* Owner = Component->GetOwner();
		if (!World || !World->HasBegunPlay() || !Owner || Component->IsOwnerRunningUserConstructionScript()
			|| !Component->IsRegistered() || Component->Mobility != EComponentMobility::Static)
		{
			return;
		}

		// Compare paths: the requested mesh may not be loaded yet.
		FSoftObjectPath RequestedMeshPath;
		if (!GetRequestedStaticMeshPath(InValue, RequestedMeshPath) || RequestedMeshPath == FSoftObjectPath(Component->GetStaticMesh()))
		{
			return;
		}

		// Playables load an instance of the level: report the level it was loaded from (the level's package, not an external actor package).
		const ULevel* Level = Owner->GetLevel();
		const UPackage* Package = Level ? Level->GetPackage() : Component->GetPackage();
		FString LevelName = Package->GetLoadedPath().GetPackageName();
		if (LevelName.IsEmpty())
		{
			LevelName = Package->GetName();
		}

		UE_LOGF(LogAvaPlayableRemoteControl, Warning, "Remote Control value of \"%ls\" can't change the mesh of \"%ls\" (%ls) in level \"%ls\" at runtime: the component's Mobility is Static. Set its Mobility to Movable in the level.",
			*InField.GetLabel().ToString(), *Owner->GetActorNameOrLabel(), *Component->GetName(), *LevelName);
	}
}

bool UE::AvaPlayableRemoteControl::HasReadAccess(const TSharedPtr<const FRemoteControlEntity>& InRemoteControlEntity, FString& OutErrorText)
{
	using namespace UE::AvaPlayableRemoteControl::Private;
	return HasAccess(InRemoteControlEntity, ERCAccess::READ_ACCESS, OutErrorText);
}

bool UE::AvaPlayableRemoteControl::HasWriteAccess(const TSharedPtr<const FRemoteControlEntity>& InRemoteControlEntity, FString& OutErrorText)
{
	using namespace UE::AvaPlayableRemoteControl::Private;
	return HasAccess(InRemoteControlEntity, ERCAccess::WRITE_ACCESS, OutErrorText);
}

EAvaPlayableRemoteControlResult UE::AvaPlayableRemoteControl::GetValueOfEntity(const TSharedPtr<const FRemoteControlEntity>& InRemoteControlEntity, TArray<uint8>& OutValue)
{
	using namespace UE::AvaPlayableRemoteControl::Private;
	OutValue.Reset();

	TSharedPtr<const FRemoteControlProperty> Field = CastEntity<FRemoteControlProperty>(InRemoteControlEntity);
	if (!Field.IsValid())
	{
		return EAvaPlayableRemoteControlResult::InvalidParameter;
	}

	FRCObjectReference ObjectRef;
	if (!GetObjectRef(Field, ERCAccess::READ_ACCESS, ObjectRef))
	{
		return EAvaPlayableRemoteControlResult::ReadAccessDenied;
	}
	FMemoryWriter Writer = FMemoryWriter(OutValue);
	FJsonStructSerializerBackend WriterBackend = FJsonStructSerializerBackend(Writer, EStructSerializerBackendFlags::Default);
	return IRemoteControlModule::Get().GetObjectProperties(ObjectRef, WriterBackend) ? EAvaPlayableRemoteControlResult::Completed : EAvaPlayableRemoteControlResult::ReadPropertyFailed;
}

EAvaPlayableRemoteControlResult UE::AvaPlayableRemoteControl::GetValueOfEntity(const TSharedPtr<const FRemoteControlEntity>& InRemoteControlEntity, FString& OutValue)
{
	TArray<uint8> ValueAsBytes;
	const EAvaPlayableRemoteControlResult Result = GetValueOfEntity(InRemoteControlEntity, ValueAsBytes);
	AvaMediaSerializationUtils::JsonValueConversion::BytesToString(ValueAsBytes, OutValue);
	return Result;
}

EAvaPlayableRemoteControlResult UE::AvaPlayableRemoteControl::SetValueOfEntity(const TSharedPtr<FRemoteControlEntity>& InRemoteControlEntity, const TArrayView<const uint8>& InValue)
{
	using namespace UE::AvaPlayableRemoteControl::Private;

	TSharedPtr<FRemoteControlProperty> Field = CastEntity<FRemoteControlProperty>(InRemoteControlEntity);
	if (!Field.IsValid())
	{
		return EAvaPlayableRemoteControlResult::InvalidParameter;
	}
	
	FRCObjectReference ObjectRefRead;
	if (GetObjectRef(Field, ERCAccess::READ_ACCESS, ObjectRefRead))
	{
		TArray<uint8> CurrentValueAsBytes;
		FMemoryWriter Writer(CurrentValueAsBytes);
		FJsonStructSerializerBackend WriterBackend = FJsonStructSerializerBackend(Writer, EStructSerializerBackendFlags::Default);
		if (IRemoteControlModule::Get().GetObjectProperties(ObjectRefRead, WriterBackend))
		{
			if (CurrentValueAsBytes == InValue)
			{
				// if the given value is already set, don't do anything
				return EAvaPlayableRemoteControlResult::UpToDate;
			}
		}
	}

	FRCObjectReference ObjectRefWrite;
	if (!GetObjectRef(Field, ERCAccess::WRITE_ACCESS, ObjectRefWrite))
	{
		return EAvaPlayableRemoteControlResult::WriteAccessDenied;
	}

	WarnIfStaticMeshChangeIsRefused(*Field, ObjectRefWrite, InValue);

	FMemoryReaderView Reader(InValue);
	FJsonStructDeserializerBackend ReaderBackend = FJsonStructDeserializerBackend(Reader);

	// Notes:
	// - if RemoteControl.EnableOngoingChangeOptimization is enabled, PostEditChangeProperty is not called right away
	// there might be a delay (of 0.2 seconds) before it is called.
	// - OnPropertyChangedDelegate (OnExposedPropertiesModified()) is a "per frame" event and is broadcast from URemoteControlPreset::OnEndFrame().
	const bool bDeserializationSucceeded = IRemoteControlModule::Get().SetObjectProperties(ObjectRefWrite, ReaderBackend, ERCPayloadType::Json);

	if (!bDeserializationSucceeded && !ReaderBackend.GetLastErrorMessage().IsEmpty())
	{
		UObject* FieldBoundObject = Field->GetBoundObject();
		UE_LOGF(LogAvaPlayableRemoteControl, Error,
			"Couldn\'t set object property \"%ls\" in object \"%ls\" - Deserializer Error: %ls",
			*Field->FieldName.ToString(), IsValid(FieldBoundObject) ? *FieldBoundObject->GetPathName() : TEXT("[InvalidFieldBoundObject]"),
			*ReaderBackend.GetLastErrorMessage());
	}

#if WITH_EDITOR
	UObject* const Object = ObjectRefWrite.Object.Get();
	if (bDeserializationSucceeded && IsValid(Object))
	{
		FEditPropertyChain EditPropertyChain;
		ObjectRefWrite.PropertyPathInfo.ToEditPropertyChain(EditPropertyChain);

		// Note: Only PostEditChangeChainProperty is called here because PostEditChangeProperty is already dealt with in RC.
		// Ideally, this should be in RC so that PostEditChangeProperty does not get called twice.
		if (!EditPropertyChain.IsEmpty())
		{
			FPropertyChangedEvent PropertyEvent = ObjectRefWrite.PropertyPathInfo.ToPropertyChangedEvent(EPropertyChangeType::ValueSet);

			FPropertyChangedChainEvent ChainEvent(EditPropertyChain, PropertyEvent);

			TArray<TMap<FPropertyChangeEventContainerKey, int32>> ArrayIndicesPerObject;
			{
				TMap<FPropertyChangeEventContainerKey, int32> ArrayIndices;
				ArrayIndices.Reserve(ObjectRefWrite.PropertyPathInfo.Segments.Num());

				for (FRCFieldPathSegment& Segment : ObjectRefWrite.PropertyPathInfo.Segments)
				{
					ArrayIndices.Add(Segment.ResolvedData.Field, Segment.ArrayIndex);
				}

				ArrayIndicesPerObject.Add(MoveTemp(ArrayIndices));
			}

			ChainEvent.ObjectIteratorIndex = 0;
			ChainEvent.SetArrayIndexPerObject(ArrayIndicesPerObject);

			Object->PostEditChangeChainProperty(ChainEvent);
		}
	}
#endif

	return bDeserializationSucceeded ? EAvaPlayableRemoteControlResult::Completed : EAvaPlayableRemoteControlResult::WritePropertyFailed;
}

EAvaPlayableRemoteControlResult UE::AvaPlayableRemoteControl::SetValueOfEntity(const TSharedPtr<FRemoteControlEntity>& InRemoteControlEntity, const FString& InValue)
{
	return SetValueOfEntity(InRemoteControlEntity, AvaMediaSerializationUtils::JsonValueConversion::ValueToConstBytesView(InValue));
}

EAvaPlayableRemoteControlResult UE::AvaPlayableRemoteControl::GetValueOfController(URCVirtualPropertyBase* InController, TArray<uint8>& OutValue)
{
	OutValue.Reset();

	if (!InController)
	{
		return EAvaPlayableRemoteControlResult::InvalidParameter;
	}

	FMemoryWriter Writer = FMemoryWriter(OutValue);
	FJsonStructSerializerBackend WriterBackend = FJsonStructSerializerBackend(Writer, EStructSerializerBackendFlags::Default);
	InController->SerializeToBackend(WriterBackend);
	return EAvaPlayableRemoteControlResult::Completed;
}

EAvaPlayableRemoteControlResult UE::AvaPlayableRemoteControl::GetValueOfController(URCVirtualPropertyBase* InController, FString& OutValue)
{
	TArray<uint8> ValueAsBytes;
	const EAvaPlayableRemoteControlResult Result = GetValueOfController(InController, ValueAsBytes);

	AvaMediaSerializationUtils::JsonValueConversion::BytesToString(ValueAsBytes, OutValue);
	return Result;
}

EAvaPlayableRemoteControlResult UE::AvaPlayableRemoteControl::SetValueOfController(URCVirtualPropertyBase* InController, const TArrayView<const uint8>& InValue)
{
	if (!InController)
	{
		return EAvaPlayableRemoteControlResult::InvalidParameter;
	}

	// TODO: Use the RC error callback to catch errors in the controller actions.
	FMemoryReaderView Reader(InValue);
	FJsonStructDeserializerBackend ReaderBackend = FJsonStructDeserializerBackend(Reader);
	return InController->DeserializeFromBackend(ReaderBackend) ? EAvaPlayableRemoteControlResult::Completed : EAvaPlayableRemoteControlResult::WritePropertyFailed;
}

EAvaPlayableRemoteControlResult UE::AvaPlayableRemoteControl::SetValueOfController(URCVirtualPropertyBase* InController, const FString& InValue)
{
	return SetValueOfController(InController, AvaMediaSerializationUtils::JsonValueConversion::ValueToConstBytesView(InValue));
}

EAvaPlayableRemoteControlResult UE::AvaPlayableRemoteControl::SetValueOfController(URCVirtualPropertyBase* InController, const FString& InValue, bool bInBehaviorsEnabled)
{
	if (bInBehaviorsEnabled)
	{
		return SetValueOfController(InController, InValue);
	}
	
	FScopedPushControllerBehavioursEnable PushBehavioursEnable(InController, false);
	return SetValueOfController(InController, InValue);
}

FString UE::AvaPlayableRemoteControl::EnumToString(EAvaPlayableRemoteControlResult InValue)
{
	return StaticEnum<EAvaPlayableRemoteControlResult>()->GetNameStringByValue(static_cast<int64>(InValue));
}

namespace UE::AvaPlayableRemoteControl
{
	FScopedPushControllerBehavioursEnable::FScopedPushControllerBehavioursEnable(URCVirtualPropertyBase* InVirtualProperty, bool bInBehavioursEnabled)
		: VirtualProperty(InVirtualProperty)
	{
		if (URCController* const Controller = Cast<URCController>(InVirtualProperty))
		{
			PreviousBehavioursEnabled.Reserve(Controller->GetBehaviors().Num());
			for (URCBehaviour* const Behavior : Controller->GetBehaviors())
			{
				if (Behavior)
				{
					PreviousBehavioursEnabled.Add(Behavior->bIsEnabled);
					Behavior->bIsEnabled = bInBehavioursEnabled;
				}
			}
		}
	}

	FScopedPushControllerBehavioursEnable::~FScopedPushControllerBehavioursEnable()
	{
		if (URCController* const Controller = Cast<URCController>(VirtualProperty))
		{
			int32 BehaviourIndex = 0;
			for (URCBehaviour* const Behavior : Controller->GetBehaviors())
			{
				if (Behavior)
				{
					Behavior->bIsEnabled = PreviousBehavioursEnabled[BehaviourIndex++];
				}
			}
		}
	}
}