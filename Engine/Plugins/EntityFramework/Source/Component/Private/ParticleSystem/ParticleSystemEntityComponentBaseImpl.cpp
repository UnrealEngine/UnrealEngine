// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ParticleSystem/ParticleSystemEntityComponentBaseImpl.h"

#include "Entity.h"
#include "ParticleSystemEntityComponent.h"
#include "TransformEntityComponent.h"

#include "Assets/AssetTypes.h"
#include "Engine/Texture.h"
#include "Misc/LargeWorldRenderPosition.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstanceController.h"
#include "NiagaraSystemInstanceControllerAccess.h"
#include "NiagaraTypes.h"
#include "NiagaraUserRedirectionParameterStore.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"

DEFINE_LOG_CATEGORY(LogParticleSystemEntity);

namespace ParticleSystemEntityComponentPrivate
{
	/** The two branch write UNiagaraComponent's own setters use: deferred while a simulation is live, stored otherwise. */
	template<typename ValueType>
	static void SetParameter(FNiagaraSystemInstanceController* Controller, FNiagaraUserRedirectionParameterStore* Parameters, const FNiagaraTypeDefinition& Type, FName InName, const ValueType& InValue)
	{
		if (Controller)
		{
			FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(*Controller, InName, InValue);
		}
		else if (Parameters)
		{
			Parameters->SetParameterValue(InValue, FNiagaraVariable(Type, InName), true);
		}
	}

	/** Same shape for object valued parameters, which the store writes through a different entry point. */
	template<typename ObjectType>
	static void SetObjectParameter(FNiagaraSystemInstanceController* Controller, FNiagaraUserRedirectionParameterStore* Parameters, const FNiagaraTypeDefinition& Type, FName InName, ObjectType* InValue)
	{
		if (Controller)
		{
			FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(*Controller, InName, TWeakObjectPtr<ObjectType>(InValue));
		}
		else if (Parameters)
		{
			Parameters->SetUObject(InValue, FNiagaraVariable(Type, InName));
		}
	}
}

//------------------------------------------------------------------------------------------------
//------------------------------------------------------------------------------------------------

namespace verse
{
namespace particle_system_component_private
{
	static bool SetStructParameter(FParticleSystemEntityComponentBaseImpl& Implementation, const UObject* ObjectSource, const FStructProperty* StructProperty, FName ParameterName)
	{
		if (StructProperty->Struct)
		{
			if (StructProperty->Struct == StaticStruct<verse::vector2>())
			{
				const verse::vector2* VerseVector = StructProperty->ContainerPtrToValuePtr<verse::vector2>(ObjectSource);
				Implementation.SetVariableVec2(ParameterName, verse::SpatialMath::ToFVector2D(*VerseVector));
				return true;
			}
			if (StructProperty->Struct == StaticStruct<verse::vector3>())
			{
				const verse::vector3* VerseVector = StructProperty->ContainerPtrToValuePtr<verse::vector3>(ObjectSource);
				Implementation.SetVariableVec3(ParameterName, verse::SpatialMath::ToFVector(*VerseVector));
				return true;
			}
			if (StructProperty->Struct == StaticStruct<FVVector3>())
			{
				const FVVector3* VerseVector = StructProperty->ContainerPtrToValuePtr<FVVector3>(ObjectSource);
				// @Todo Figure out if this is a scalar or a translation/position
				Implementation.SetVariableVec3(ParameterName, VerseSpatialMath::ToFVector(*VerseVector));
				return true;
			}
			if (StructProperty->Struct == StaticStruct<verse::color>())
			{
				const verse::color* VerseColor = StructProperty->ContainerPtrToValuePtr<verse::color>(ObjectSource);
				const FLinearColor LinearColor = verse::Colors::ToFLinearColor(*VerseColor);
				Implementation.SetVariableLinearColor(ParameterName, LinearColor);
				return true;
			}
		}
		return false;
	}

	static bool SetOptionalParameter(FParticleSystemEntityComponentBaseImpl& Implementation, const UObject* ObjectSource, const FOptionalProperty* OptionalProperty, FName ParameterName)
	{
		if (const FObjectProperty* OptionalObjectProperty = CastField<FObjectProperty>(OptionalProperty->GetValueProperty()))
		{
			const void* OptionalObjectSource = OptionalProperty->ContainerPtrToValuePtr<void>(ObjectSource);

			const bool bIsOptionalSet = OptionalProperty->IsSet(OptionalObjectSource);
			if ( OptionalObjectProperty->PropertyClass == material::StaticClass() )
			{
				UMaterialInterface* MaterialInterface = nullptr;
				if ( bIsOptionalSet )
				{
					material* VerseMaterial = Cast<material>(OptionalObjectProperty->GetObjectPropertyValue_InContainer(OptionalObjectSource));
					MaterialInterface = VerseMaterial ? VerseMaterial->GetMaterialInterface() : nullptr;
				}
				Implementation.SetVariableMaterial(ParameterName, MaterialInterface);
				return true;
			}
			else if (OptionalObjectProperty->PropertyClass == texture::StaticClass())
			{
				UTexture* Texture = nullptr;
				if (bIsOptionalSet)
				{
					texture* VerseTexture = Cast<texture>(OptionalObjectProperty->GetObjectPropertyValue_InContainer(OptionalObjectSource));
					Texture = VerseTexture ? VerseTexture->Get<UTexture>() : nullptr;
				}
				Implementation.SetVariableTexture(ParameterName, Texture);
				return true;
			}
			else if (OptionalObjectProperty->PropertyClass == entity::StaticClass())
			{
				entity* Entity = nullptr;
				if (bIsOptionalSet)
				{
					Entity = Cast<entity>(OptionalObjectProperty->GetObjectPropertyValue_InContainer(OptionalObjectSource));
				}
				Implementation.SetVariableObject(ParameterName, Entity);
				return true;
			}
		}
		return false;
	}

	//-OPT: Avoid having to convert the various types into temp arrays
	static bool SetArrayParameter(FParticleSystemEntityComponentBaseImpl& Implementation, const UObject* ObjectSource, const FArrayProperty* ArrayProperty, FName ParameterName)
	{
		if (ArrayProperty->Inner)
		{
			if (CastField<const FBoolProperty>(ArrayProperty->Inner))
			{
				// Note: Due to BoolProperty masking only test the first bit
				const TArray<uint8>* ArrayData = ArrayProperty->ContainerPtrToValuePtr<TArray<uint8>>(ObjectSource);
				TArray<bool> TempArray;
				TempArray.SetNumUninitialized(ArrayData->Num());
				for (int32 i = 0; i < TempArray.Num(); ++i)
				{
					const uint8& Value = (*ArrayData)[i];
					TempArray[i] = (Value & 0x1) != 0;
				}
				Implementation.SetVariableArrayBool(ParameterName, TempArray);
				return true;
			}

			if (CastField<const FInt64Property>(ArrayProperty->Inner))
			{
				const TArray<int64>* ArrayData = ArrayProperty->ContainerPtrToValuePtr<TArray<int64>>(ObjectSource);
				Implementation.SetVariableArrayInt32(ParameterName, *ArrayData);
				return true;
			}

			if (CastField<const FDoubleProperty>(ArrayProperty->Inner))
			{
				const TArray<double>* ArrayData = ArrayProperty->ContainerPtrToValuePtr<TArray<double>>(ObjectSource);
				Implementation.SetVariableArrayFloat(ParameterName, *ArrayData);
				return true;
			}

			if (const FStructProperty* ArrayStructProperty = CastField<FStructProperty>(ArrayProperty->Inner))
			{
				if (ArrayStructProperty->Struct == nullptr)
				{
					return false;
				}

				if (ArrayStructProperty->Struct == StaticStruct<verse::vector2>())
				{
					const TArray<verse::vector2>* ArrayData = ArrayProperty->ContainerPtrToValuePtr<TArray<verse::vector2>>(ObjectSource);
					TArray<FVector2f> TempArray;
					TempArray.SetNumUninitialized(ArrayData->Num());
					for (int32 i = 0; i < TempArray.Num(); ++i)
					{
						const verse::vector2& Value = (*ArrayData)[i];
						TempArray[i] = FVector2f(verse::SpatialMath::ToFVector2D(Value));
					}
					Implementation.SetVariableArrayVec2(ParameterName, TempArray);
					return true;
				}

				if (ArrayStructProperty->Struct == StaticStruct<verse::vector3>())
				{
					const TArray<verse::vector3>* ArrayData = ArrayProperty->ContainerPtrToValuePtr<TArray<verse::vector3>>(ObjectSource);

					// vector3 array represents both a Position & FVector3f so we need to figure out which one this is
					if (Implementation.HasPositionArrayParameter(ParameterName))
					{
						TArray<FVector> TempArray;
						TempArray.SetNumUninitialized(ArrayData->Num());
						for (int32 i = 0; i < TempArray.Num(); ++i)
						{
							const verse::vector3& Value = (*ArrayData)[i];
							TempArray[i] = verse::SpatialMath::ToFVector(Value);
						}
						Implementation.SetVariableArrayPosition(ParameterName, TempArray);
					}
					else
					{
						TArray<FVector3f> TempArray;
						TempArray.SetNumUninitialized(ArrayData->Num());
						for (int32 i = 0; i < TempArray.Num(); ++i)
						{
							const verse::vector3& Value = (*ArrayData)[i];
							TempArray[i] = FVector3f(verse::SpatialMath::ToFVector(Value));
						}
						Implementation.SetVariableArrayVec3(ParameterName, TempArray);
					}
					return true;
				}

				if (ArrayStructProperty->Struct == StaticStruct<FVVector3>())
				{
					const TArray<FVVector3>* ArrayData = ArrayProperty->ContainerPtrToValuePtr<TArray<FVVector3>>(ObjectSource);

					// vector3 array represents both a Position & FVector3f so we need to figure out which one this is
					if (Implementation.HasPositionArrayParameter(ParameterName))
					{
						TArray<FVector> TempArray;
						TempArray.SetNumUninitialized(ArrayData->Num());
						for (int32 i = 0; i < TempArray.Num(); ++i)
						{
							const FVVector3& Value = (*ArrayData)[i];
							// @Todo Figure out if this is a scalar or a translation/position
							TempArray[i] = VerseSpatialMath::ToFVector(Value);
						}
						Implementation.SetVariableArrayPosition(ParameterName, TempArray);
					}
					else
					{
						TArray<FVector3f> TempArray;
						TempArray.SetNumUninitialized(ArrayData->Num());
						for (int32 i = 0; i < TempArray.Num(); ++i)
						{
							const FVVector3& Value = (*ArrayData)[i];
							// @Todo Figure out if this is a scalar or a translation/position
							TempArray[i] = FVector3f(VerseSpatialMath::ToFVector(Value));
						}
						Implementation.SetVariableArrayVec3(ParameterName, TempArray);
					}
					return true;
				}

				if (ArrayStructProperty->Struct == StaticStruct<verse::color>())
				{
					const TArray<verse::color>* ArrayData = ArrayProperty->ContainerPtrToValuePtr<TArray<verse::color>>(ObjectSource);
					TArray<FLinearColor> TempArray;
					TempArray.SetNumUninitialized(ArrayData->Num());
					for (int32 i = 0; i < TempArray.Num(); ++i)
					{
						const verse::color& Value = (*ArrayData)[i];
						TempArray[i] = verse::Colors::ToFLinearColor(Value);
					}
					Implementation.SetVariableArrayColor(ParameterName, TempArray);
					return true;
				}
			}
		}
		return false;
	}

	/** The Niagara user parameter a Verse property drives. Returns false for a property that did not come from Verse. */
	static bool GetParameterNameFromProperty(const FProperty* InProperty, FName& OutParameterName)
	{
		// If the name wasn't mangled it didn't come from Verse
		//-OPT: We should avoid strings and use FNameBuilder instead, this should tricky into the Verse side also
		bool bWasUnmangled = false;
		FString UnmangledName = Verse::Names::Private::UnmangleCasedName(InProperty->GetFName(), &bWasUnmangled);
		if (!bWasUnmangled)
		{
			return false;
		}

		// A parameter reflected with getter/setter accessors - every array, and the rest when accessors are enabled - keeps
		// its value in a storage var named "<mangled public name>__Internal", and the Niagara parameter is named after the
		// public var. Without this, the initial value of every array parameter is written to a name Niagara cannot find.
		// Matches GetAccessorStoragePublicName in VerseMaterialReflection.
		UnmangledName.RemoveFromEnd(TEXT("__Internal"), ESearchCase::CaseSensitive);

		// A field a class gets from a Verse interface it implements is stored under the encoded qualified name
		// "(/Path/To/interface:)Field", while the Niagara parameter is named after the field alone.
		const FString DecodedName = Verse::Names::Private::DecodeName(UnmangledName);
		if (Verse::Names::IsFullPath(DecodedName))
		{
			UnmangledName = FString(Verse::Names::RemoveQualifier(DecodedName));
		}

		OutParameterName = FName(UnmangledName);
		return true;
	}

	bool SetParameterFromProperty(FParticleSystemEntityComponentBaseImpl& Implementation, const UObject* ObjectSource, const FProperty* InProperty)
	{
		FName ParameterName;
		if (!GetParameterNameFromProperty(InProperty, ParameterName))
		{
			return false;
		}

		if (const FBoolProperty* BoolProperty = CastField<const FBoolProperty>(InProperty))
		{
			const bool BoolValue = BoolProperty->GetPropertyValue_InContainer(ObjectSource);
			Implementation.SetVariableBool(ParameterName, BoolValue);
			return true;
		}

		if (const FInt64Property* Int64Property = CastField<const FInt64Property>(InProperty))
		{
			const int64 IntValue = Int64Property->GetPropertyValue_InContainer(ObjectSource);
			Implementation.SetVariableInt(ParameterName, int32(IntValue));
			return true;
		}

		if (const FDoubleProperty* DoubleProperty = CastField<const FDoubleProperty>(InProperty))
		{
			const double DoubleValue = DoubleProperty->GetPropertyValue_InContainer(ObjectSource);
			Implementation.SetVariableFloat(ParameterName, float(DoubleValue));
			return true;
		}

		if (const FStructProperty* StructProperty = CastField<FStructProperty>(InProperty))
		{
			return SetStructParameter(Implementation, ObjectSource, StructProperty, ParameterName);
		}

		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(InProperty))
		{
			return SetOptionalParameter(Implementation, ObjectSource, OptionalProperty, ParameterName);
		}

		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(InProperty))
		{
			return SetArrayParameter(Implementation, ObjectSource, ArrayProperty, ParameterName);
		}

		return false;
	}

	//-OPT: Build a mapping from component properties -> parameters for quick pushing data.
	bool SetParametersFromVerseProperties(FParticleSystemEntityComponentBaseImpl& Implementation, const UObject* ObjectSource)
	{
		bool bAnyParameterBound = false;

		UVerseClass* CurrentClass = Cast<UVerseClass>(ObjectSource->GetClass());
		while (CurrentClass != nullptr && !CurrentClass->IsNativeBound())
		{
			for (TFieldIterator<FProperty> It(CurrentClass, EFieldIteratorFlags::ExcludeSuper); It; ++It)
			{
				FProperty* Prop = *It;
				if (Prop && (Prop->GetPropertyFlags() & CPF_Net))
				{
					bAnyParameterBound |= SetParameterFromProperty(Implementation, ObjectSource, Prop);
				}
			}

			CurrentClass = Cast<UVerseClass>(CurrentClass->GetSuperClass());
		}
		return bAnyParameterBound;
	}

	FVector GetLWCTileOriginForLocation(const UNiagaraSystem* System, const FVector& WorldLocation)
	{
		if (System == nullptr || !System->SupportsLargeWorldCoordinates())
		{
			return FVector::ZeroVector;
		}
		return FVector(FLargeWorldRenderScalar::GetTileFor(WorldLocation)) * FLargeWorldRenderScalar::GetTileSize();
	}
} //namespace particle_system_component_private
}

FParticleSystemEntityComponentBaseImpl::FParticleSystemEntityComponentBaseImpl(verse::particle_system_component& InOwner)
	: Owner(&InOwner)
{
}

FParticleSystemEntityComponentBaseImpl::~FParticleSystemEntityComponentBaseImpl() = default;

UNiagaraSystem* FParticleSystemEntityComponentBaseImpl::GetOwnerNiagaraSystem() const
{
	return Owner->GetNiagaraSystemFromAsset();
}

TOptional<FTransform> FParticleSystemEntityComponentBaseImpl::GetOwnerGlobalTransform() const
{
	if (Owner->TransformComponent.IsValid())
	{
		// Where the entity is drawn, matching what particle_system_component::UpdateTransform pushes afterwards.
		return UE::SceneGraphAPI::GetRenderGlobalFTransform(Owner->GetEntityChecked());
	}
	return {};
}

bool FParticleSystemEntityComponentBaseImpl::GetOwnerTickPostPhysics() const
{
	return Owner->TickPostPhysicsInternal.Get();
}

ENiagaraSystemRuntimeRequirement FParticleSystemEntityComponentBaseImpl::GetOwnerHostRuntimeRequirements(const UNiagaraSystem& InSystem) const
{
	return Owner->GetHostRuntimeRequirements(InSystem);
}

FParticleSystemEntityComponentBaseImpl* FParticleSystemEntityComponentBaseImpl::GetCurrentImplementation(const verse::particle_system_component& InOwner)
{
	return InOwner.Implementation.Get();
}

#if WITH_EDITOR
void FParticleSystemEntityComponentBaseImpl::RequestOwnerRecreateImplementation(bool bActivate) const
{
	Owner->RequestRecreateImplementation(bActivate);
}

bool FParticleSystemEntityComponentBaseImpl::GetOwnerShouldReplacementPlay() const
{
	return Owner->ShouldReplacementPlay();
}
#endif // WITH_EDITOR

void FParticleSystemEntityComponentBaseImpl::SetVariableBool(FName InName, bool InValue)
{
	// The controller takes a bool but the store needs Niagara's four byte FNiagaraBool, matching GetBoolDef.
	if (FNiagaraSystemInstanceController* Controller = GetSystemInstanceController())
	{
		FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(*Controller, InName, InValue);
	}
	else if (FNiagaraUserRedirectionParameterStore* Parameters = GetOverrideParameters())
	{
		Parameters->SetParameterValue(FNiagaraBool(InValue), FNiagaraVariable(FNiagaraTypeDefinition::GetBoolDef(), InName), true);
	}
}

void FParticleSystemEntityComponentBaseImpl::SetVariableInt(FName InName, int32 InValue)
{
	ParticleSystemEntityComponentPrivate::SetParameter(GetSystemInstanceController(), GetOverrideParameters(), FNiagaraTypeDefinition::GetIntDef(), InName, InValue);
}

void FParticleSystemEntityComponentBaseImpl::SetVariableFloat(FName InName, float InValue)
{
	ParticleSystemEntityComponentPrivate::SetParameter(GetSystemInstanceController(), GetOverrideParameters(), FNiagaraTypeDefinition::GetFloatDef(), InName, InValue);
}

void FParticleSystemEntityComponentBaseImpl::SetVariableVec2(FName InName, FVector2D InValue)
{
	const FVector2f Value(InValue);
	ParticleSystemEntityComponentPrivate::SetParameter(GetSystemInstanceController(), GetOverrideParameters(), FNiagaraTypeDefinition::GetVec2Def(), InName, Value);
}

void FParticleSystemEntityComponentBaseImpl::SetVariableVec3(FName InName, FVector InValue)
{
	// The same Verse vector3 reaches either a vec3 or a position user parameter, and only the asset knows which.
	// Writing a position as a vec3 skips the LWC rebase, so hand it over. Matches UNiagaraComponent::SetVariableVec3:
	// only when there is no vec3 of that name, and a name that is neither is written as a vec3.
	FNiagaraUserRedirectionParameterStore* Parameters = GetOverrideParameters();
	if (Parameters
		&& Parameters->IndexOf(FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), InName)) == INDEX_NONE
		&& Parameters->GetPositionParameterValue(InName))
	{
		SetVariablePosition(InName, InValue);
		return;
	}

	const FVector3f Value(InValue);
	ParticleSystemEntityComponentPrivate::SetParameter(GetSystemInstanceController(), Parameters, FNiagaraTypeDefinition::GetVec3Def(), InName, Value);
}

void FParticleSystemEntityComponentBaseImpl::SetVariablePosition(FName InName, FVector InValue)
{
	// Matches UNiagaraComponent::SetVariablePosition: only redirected when a vec3 of that name exists, and a name that
	// is neither is written as a position.
	FNiagaraUserRedirectionParameterStore* Parameters = GetOverrideParameters();
	if (Parameters
		&& !Parameters->GetPositionParameterValue(InName)
		&& Parameters->IndexOf(FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), InName)) != INDEX_NONE)
	{
		SetVariableVec3(InName, InValue);
		return;
	}

	if (FNiagaraSystemInstanceController* Controller = GetSystemInstanceController())
	{
		FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(*Controller, InName, InValue);
	}
	else if (Parameters)
	{
		// Not SetParameterValue: a position parameter carries its own LWC handling.
		Parameters->SetPositionParameterValue(InValue, InName, true);
	}
}

void FParticleSystemEntityComponentBaseImpl::SetVariableLinearColor(FName InName, const FLinearColor& InValue)
{
	ParticleSystemEntityComponentPrivate::SetParameter(GetSystemInstanceController(), GetOverrideParameters(), FNiagaraTypeDefinition::GetColorDef(), InName, InValue);
}

void FParticleSystemEntityComponentBaseImpl::SetVariableMaterial(FName InName, UMaterialInterface* InValue)
{
	ParticleSystemEntityComponentPrivate::SetObjectParameter(GetSystemInstanceController(), GetOverrideParameters(), FNiagaraTypeDefinition::GetUMaterialDef(), InName, InValue);
}

void FParticleSystemEntityComponentBaseImpl::SetVariableTexture(FName InName, UTexture* InValue)
{
	ParticleSystemEntityComponentPrivate::SetObjectParameter(GetSystemInstanceController(), GetOverrideParameters(), FNiagaraTypeDefinition::GetUTextureDef(), InName, InValue);
}

void FParticleSystemEntityComponentBaseImpl::SetVariableObject(FName InName, UObject* InValue)
{
	ParticleSystemEntityComponentPrivate::SetObjectParameter(GetSystemInstanceController(), GetOverrideParameters(), FNiagaraTypeDefinition::GetUObjectDef(), InName, InValue);
}
