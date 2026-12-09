// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicParameterStore.h"

#include "Algo/AllOf.h"
#include "SubsonicDataStoreHandle.h"
#include "UObject/UnrealType.h"


namespace UE::Subsonic
{
	namespace ParameterStorePrivate
	{
		// Dispatches by FProperty subclass and forwards to the bag's strongly-typed SetValueX setters; an array or a set is
		// copied whole.
		// BagName must already be a bag key.
		EPropertyBagResult WriteValue(FInstancedPropertyBag& Parameters, FName BagName, const FProperty* SourceProperty, const void* SourceContainerAddress)
		{
			// The bag has no typed setter for an array or a set, so the value is copied whole into a slot of the same type.
			if (SourceProperty->IsA<FArrayProperty>() || SourceProperty->IsA<FSetProperty>())
			{
				const FPropertyBagPropertyDesc* Desc = Parameters.FindPropertyDescByName(BagName);
				const FProperty* SlotProperty = Desc ? Desc->CachedProperty : nullptr;
				uint8* BagMemory = Parameters.GetMutableValue().GetMemory();
				if (!SlotProperty || !BagMemory || !SlotProperty->SameType(SourceProperty))
				{
					return EPropertyBagResult::TypeMismatch;
				}

				void* SlotValue = SlotProperty->ContainerPtrToValuePtr<void>(BagMemory);
				SlotProperty->CopyCompleteValue(SlotValue, SourceContainerAddress);
				return EPropertyBagResult::Success;
			}

			if (const FBoolProperty* BoolProp = CastField<FBoolProperty>(SourceProperty))
			{
				// FBoolProperty handles native-bool / bitfield variants internally;
				// always go through GetPropertyValue rather than reinterpreting the
				// raw byte.
				return Parameters.SetValueBool(BagName, BoolProp->GetPropertyValue(SourceContainerAddress));
			}

			if (CastField<FByteProperty>(SourceProperty))
			{
				return Parameters.SetValueByte(BagName, *static_cast<const uint8*>(SourceContainerAddress));
			}

			if (CastField<FIntProperty>(SourceProperty))
			{
				return Parameters.SetValueInt32(BagName, *static_cast<const int32*>(SourceContainerAddress));
			}

			if (CastField<FInt64Property>(SourceProperty))
			{
				return Parameters.SetValueInt64(BagName, *static_cast<const int64*>(SourceContainerAddress));
			}

			if (CastField<FFloatProperty>(SourceProperty))
			{
				return Parameters.SetValueFloat(BagName, *static_cast<const float*>(SourceContainerAddress));
			}

			if (CastField<FDoubleProperty>(SourceProperty))
			{
				return Parameters.SetValueDouble(BagName, *static_cast<const double*>(SourceContainerAddress));
			}

			if (CastField<FNameProperty>(SourceProperty))
			{
				return Parameters.SetValueName(BagName, *static_cast<const FName*>(SourceContainerAddress));
			}

			if (CastField<FStrProperty>(SourceProperty))
			{
				return Parameters.SetValueString(BagName, *static_cast<const FString*>(SourceContainerAddress));
			}

			if (const FObjectProperty* ObjectProp = CastField<FObjectProperty>(SourceProperty))
			{
				// Covers FObjectProperty and FClassProperty (the latter derives from
				// FObjectProperty). The bag's SetValueObject accepts UClass* through
				// UObject* implicit conversion when the slot type is Class.
				return Parameters.SetValueObject(BagName, ObjectProp->GetObjectPropertyValue(SourceContainerAddress));
			}

			if (const FSoftObjectProperty* SoftObjectProp = CastField<FSoftObjectProperty>(SourceProperty))
			{
				// Separate branch is needed because FSoftObjectProperty is a sibling of FObjectProperty under
				// FObjectPropertyBase rather than subclasses, so the branch above cannot reach them. The path
				// is forwarded rather than a resolved object so an unloaded asset stays unloaded.
				return Parameters.SetValueSoftPath(BagName, SoftObjectProp->GetPropertyValue(SourceContainerAddress).ToSoftObjectPath());
			}

			if (const FStructProperty* StructProp = CastField<FStructProperty>(SourceProperty))
			{
				return Parameters.SetValueStruct(BagName, FConstStructView(StructProp->Struct, static_cast<const uint8*>(SourceContainerAddress)));
			}

			return EPropertyBagResult::TypeMismatch;
		}

		// Whether two descriptions hold the same type: the containers, the value and key types, and the class, struct or enum
		// each names. CompatibleType compares classes for objects alone, so a soft object or a class naming another class
		// passes it both ways.
		bool HasSameType(const FPropertyBagPropertyDesc& Desc, const FPropertyBagPropertyDesc& OtherDesc)
		{
			return Desc.ContainerTypes == OtherDesc.ContainerTypes
				&& Desc.ValueType == OtherDesc.ValueType
				&& Desc.ValueTypeObject == OtherDesc.ValueTypeObject
				&& Desc.KeyType == OtherDesc.KeyType
				&& Desc.KeyTypeObject == OtherDesc.KeyTypeObject;
		}
	} // namespace ParameterStorePrivate

	bool FSubsonicParameterStore::HasParameter(FName SanitizedBagName) const
	{
		return FindPropertyDescByName(SanitizedBagName) != nullptr;
	}

	void FSubsonicParameterStore::RemoveParameter(FName SanitizedBagName)
	{
		Parameters.RemovePropertyByName(SanitizedBagName);
	}

	void FSubsonicParameterStore::Reset()
	{
		Parameters = FInstancedPropertyBag { };
	}

	bool FSubsonicParameterStore::IsEmpty() const
	{
		bool bEmpty = Parameters.GetNumPropertiesInBag() == 0;
		return bEmpty;
	}

	void FSubsonicParameterStore::MergeFrom(const FSubsonicParameterStore& Other)
	{
		MergeFrom(Other.Parameters);
	}

	void FSubsonicParameterStore::MergeFrom(const FInstancedPropertyBag& Other)
	{
		const UPropertyBag* OtherBagStruct = Other.GetPropertyBagStruct();
		if (!OtherBagStruct)
		{
			return;
		}

		const TConstArrayView<FPropertyBagPropertyDesc> OtherDescs = OtherBagStruct->GetPropertyDescs();
		if (OtherDescs.IsEmpty())
		{
			return;
		}

		// Ensure all properties from Other exist in this bag, then overwrite the values. If each one is here already with its
		// exact type, then only the values copy, since growing the bag looks its layout up again and moves its values, which a
		// store script writes each frame would otherwise pay for on every write.
		const bool bHasEveryProperty = Algo::AllOf(OtherDescs, [this](const FPropertyBagPropertyDesc& OtherDesc)
		{
			const FPropertyBagPropertyDesc* Desc = FindPropertyDescByName(OtherDesc.Name);
			return Desc && ParameterStorePrivate::HasSameType(*Desc, OtherDesc);
		});
		if (!bHasEveryProperty)
		{
			Parameters.AddProperties(OtherDescs);
		}
		Parameters.CopyMatchingValuesByName(Other);
	}

	const FPropertyBagPropertyDesc* FSubsonicParameterStore::FindPropertyDescByName(FName SanitizedBagName) const
	{
		if (const UPropertyBag* BagStruct = Parameters.GetPropertyBagStruct())
		{
			if (const FPropertyBagPropertyDesc* Desc = BagStruct->FindPropertyDescByName(SanitizedBagName))
			{
				return Desc;
			}
		}

		return nullptr;
	}

	const FInstancedPropertyBag& FSubsonicParameterStore::GetConstParameters() const
	{
		return Parameters;
	}

#if WITH_EDITORONLY_DATA
	FInstancedPropertyBag& FSubsonicParameterStore::GetParameters()
	{
		return Parameters;
	}

	FName FSubsonicParameterStore::GetParameterAccessPropertyName()
	{
		return GET_MEMBER_NAME_CHECKED(FSubsonicParameterStore, ParameterAccess);
	}

	FName FSubsonicParameterStore::GetParametersPropertyName()
	{
		return GET_MEMBER_NAME_CHECKED(FSubsonicParameterStore, Parameters);
	}

	ESubsonicMemberAccess FSubsonicParameterStore::GetMemberAccess(FName SanitizedBagName) const
	{
		const ESubsonicMemberAccess* FoundAccess = ParameterAccess.Find(SanitizedBagName);
		return FoundAccess != nullptr ? *FoundAccess : ESubsonicMemberAccess::Private;
	}

	bool FSubsonicParameterStore::IsKeptByCook(FName SanitizedBagName) const
	{
		const FPropertyBagPropertyDesc* Desc = Parameters.FindPropertyDescByName(SanitizedBagName);
		return Desc && (GetMemberAccess(SanitizedBagName) == ESubsonicMemberAccess::Public || Core::DataStoreNames::IsAudioHandleParameter(*Desc));
	}

	void FSubsonicParameterStore::RememberParameterNames() const
	{
		RememberedNames.Reset();
		if (const UPropertyBag* Bag = Parameters.GetPropertyBagStruct())
		{
			for (const FPropertyBagPropertyDesc& Desc : Bag->GetPropertyDescs())
			{
				RememberedNames.Add(Desc.ID, Desc.Name);
			}
		}
	}

	FName FSubsonicParameterStore::FindRenamedParameter(const FName OldName) const
	{
		const FGuid* ID = RememberedNames.FindKey(OldName);
		const UPropertyBag* Bag = ID ? Parameters.GetPropertyBagStruct() : nullptr;
		const FPropertyBagPropertyDesc* Desc = Bag ? Bag->FindPropertyDescByID(*ID) : nullptr;
		return Desc && Desc->Name != OldName ? Desc->Name : NAME_None;
	}

	void FSubsonicParameterStore::MoveAccessToRenamedParameters()
	{
		const UPropertyBag* Bag = Parameters.GetPropertyBagStruct();
		if (!Bag || ParameterAccess.IsEmpty())
		{
			return;
		}

		// Each name a parameter left, with the name it holds now.
		TMap<FName, FName> NewNames;
		for (const TPair<FGuid, FName>& Remembered : RememberedNames)
		{
			const FPropertyBagPropertyDesc* Desc = Bag->FindPropertyDescByID(Remembered.Key);
			if (Desc && Desc->Name != Remembered.Value)
			{
				NewNames.Add(Remembered.Value, Desc->Name);
			}
		}

		// If a parameter was renamed, then the level under its old name moves to its new one, and a level already under the
		// new name goes, since no other parameter holds that name. Every level moves at once, so two parameters that swapped
		// names each keep their own.
		TMap<FName, ESubsonicMemberAccess> MovedAccess;
		for (const TPair<FName, FName>& Rename : NewNames)
		{
			if (const ESubsonicMemberAccess* Access = ParameterAccess.Find(Rename.Key))
			{
				MovedAccess.Add(Rename.Value, *Access);
			}
		}
		for (const TPair<FName, FName>& Rename : NewNames)
		{
			ParameterAccess.Remove(Rename.Key);
			ParameterAccess.Remove(Rename.Value);
		}
		ParameterAccess.Append(MoveTemp(MovedAccess));
	}

	void FSubsonicParameterStore::SetMemberAccess(FName SanitizedBagName, ESubsonicMemberAccess Access)
	{
		if (Parameters.FindPropertyDescByName(SanitizedBagName) == nullptr)
		{
			return;
		}

		// Keep the map lean: `Private` is the default when the name is absent,
		// so record only non-default access levels.
		if (Access == ESubsonicMemberAccess::Private)
		{
			ParameterAccess.Remove(SanitizedBagName);
		}
		else
		{
			ParameterAccess.Add(SanitizedBagName, Access);
		}
	}

	void FSubsonicParameterStore::ForEachParameter(TFunctionRef<void(const FPropertyBagPropertyDesc&, ESubsonicMemberAccess Access)> Func) const
	{
		if (const UPropertyBag* RuntimeStruct = Parameters.GetPropertyBagStruct())
		{
			for (const FPropertyBagPropertyDesc& Desc : RuntimeStruct->GetPropertyDescs())
			{
				Func(Desc, GetMemberAccess(Desc.Name));
			}
		}
	}

	FSubsonicParameterStore FSubsonicParameterStore::MakeCookedCopy() const
	{
		// FInstancedPropertyBag has value semantics (deep copy), so the copy's bag mutation is
		// independent of the source.
		FSubsonicParameterStore Cooked = *this;

		if (const UPropertyBag* BagStruct = Cooked.Parameters.GetPropertyBagStruct())
		{
			TArray<FName> StrippedNames;
			for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
			{
				if (!IsKeptByCook(Desc.Name))
				{
					StrippedNames.Add(Desc.Name);
				}
			}
			if (!StrippedNames.IsEmpty())
			{
				Cooked.Parameters.RemovePropertiesByName(StrippedNames);
			}
		}

		return Cooked;
	}
#endif // WITH_EDITORONLY_DATA

	EPropertyBagResult FSubsonicParameterStore::SetValue(FName Name, const FProperty* SourceProperty, const void* SourceContainerAddress, bool bSanitizeName)
	{
		if (Name.IsNone() || SourceProperty == nullptr || SourceContainerAddress == nullptr)
		{
			return EPropertyBagResult::PropertyNotFound;
		}

		// The bag stores every slot under the sanitized form of its name and its lookups do not sanitize,
		// so an authored name would add the slot under one key and then fail to write it under another.
		const FName BagName = bSanitizeName ? FInstancedPropertyBag::SanitizePropertyName(Name) : Name;

		const bool bWasAlreadyPresent = FindPropertyDescByName(BagName) != nullptr;

		// AddProperty leaves a slot alone when its type already matches, retypes it when it does not
		// (migrating the value only where the new type can hold it), and grows the bag's schema when
		// the slot is absent. This lets callers treat the store as a "sparse overlay" without having
		// to pre-seed every slot.
		Parameters.AddProperty(BagName, SourceProperty);

		const EPropertyBagResult Result = ParameterStorePrivate::WriteValue(Parameters, BagName, SourceProperty, SourceContainerAddress);

		// The schema grew before the type dispatch ran, so an unsupported type would strand a slot that
		// was created but never written, and an empty slot still outranks whatever it overlays. Only a
		// slot this call introduced is withdrawn; a pre-existing slot keeps the type AddProperty gave it.
		if (Result != EPropertyBagResult::Success && !bWasAlreadyPresent)
		{
			Parameters.RemovePropertyByName(BagName);
		}

		return Result;
	}

	bool FSubsonicParameterStore::Serialize(FArchive& Ar)
	{
#if WITH_EDITORONLY_DATA
		if (Ar.IsSaving() && Ar.IsCooking())
		{
			// Clone *this onto the stack without any parameter whose access is not Public, then
			// run default tagged-property serialization against the clone. The live `*this` is
			// never mutated, so mid-call invariants and any concurrent observer of editor state
			// are unaffected.
			FSubsonicParameterStore Cooked = MakeCookedCopy();

			UScriptStruct* Struct = StaticStruct();
			Struct->SerializeTaggedProperties(Ar, reinterpret_cast<uint8*>(&Cooked), Struct, nullptr);
			return true;
		}

		if (Ar.IsLoading() && Ar.IsFilterEditorOnly())
		{
			// The data holds no access levels, and a cook keeps only the Public parameters.
			UScriptStruct* Struct = StaticStruct();
			Struct->SerializeTaggedProperties(Ar, reinterpret_cast<uint8*>(this), Struct, nullptr);
			ParameterAccess.Reset();
			if (const UPropertyBag* BagStruct = Parameters.GetPropertyBagStruct())
			{
				for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
				{
					ParameterAccess.Add(Desc.Name, ESubsonicMemberAccess::Public);
				}
			}
			return true;
		}
#endif
		// Other archives (in-editor saves, other loads, transient, duplicate) fall back to
		// default tagged-property serialization.
		return false;
	}
} // namespace UE::Subsonic
