// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicParameterStore.h"


namespace UE::Subsonic
{
	bool FSubsonicParameterStore::HasParameter(FName Name) const
	{
		return FindPropertyDescByName(Name) != nullptr;
	}

	void FSubsonicParameterStore::RemoveParameter(FName Name)
	{
		Parameters.RemovePropertyByName(Name);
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
		const UPropertyBag* OtherBagStruct = Other.Parameters.GetPropertyBagStruct();
		if (!OtherBagStruct)
		{
			return;
		}

		const TConstArrayView<FPropertyBagPropertyDesc> OtherDescs = OtherBagStruct->GetPropertyDescs();
		if (OtherDescs.IsEmpty())
		{
			return;
		}

		// Ensure all properties from Other exist in this bag, then override their values.
		Parameters.AddProperties(OtherDescs);
		Parameters.CopyMatchingValuesByName(Other.Parameters);
	}

	const FPropertyBagPropertyDesc* FSubsonicParameterStore::FindPropertyDescByName(FName Name) const
	{
		if (const UPropertyBag* BagStruct = Parameters.GetPropertyBagStruct())
		{
			if (const FPropertyBagPropertyDesc* Desc = BagStruct->FindPropertyDescByName(Name))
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

	ESubsonicParameterAccess FSubsonicParameterStore::GetParameterAccess(FName Name) const
	{
		// FInstancedPropertyBag stores descs (and their FProperty mirrors) under
		// sanitized names - dots become underscores, so an authored "My.Param"
		// lives in the bag as "My_Param". Canonicalize on input so callers can
		// pass either the user-authored name or the FProperty's FName and reach
		// the same access entry; the map below is always keyed by sanitized form.
		const FName SanitizedName = FInstancedPropertyBag::SanitizePropertyName(Name);
		const ESubsonicParameterAccess* FoundAccess = ParameterAccess.Find(SanitizedName);
		return FoundAccess != nullptr ? *FoundAccess : ESubsonicParameterAccess::Private;
	}

	void FSubsonicParameterStore::SetParameterAccess(FName Name, ESubsonicParameterAccess Access)
	{
		// Mirror GetParameterAccess: canonicalize to the bag's sanitized name so
		// the FindPropertyDescByName lookup hits the desc the bag actually stores
		// and the map below is keyed identically to what every read path uses.
		const FName SanitizedName = FInstancedPropertyBag::SanitizePropertyName(Name);
		if (Parameters.FindPropertyDescByName(SanitizedName) == nullptr)
		{
			return;
		}

		// Keep the map lean: `Private` is the default when the name is absent,
		// so record only non-default access levels.
		if (Access == ESubsonicParameterAccess::Private)
		{
			ParameterAccess.Remove(SanitizedName);
		}
		else
		{
			ParameterAccess.Add(SanitizedName, Access);
		}
	}

	void FSubsonicParameterStore::ForEachParameter(TFunctionRef<void(const FPropertyBagPropertyDesc&, ESubsonicParameterAccess Access)> Func) const
	{
		if (const UPropertyBag* RuntimeStruct = Parameters.GetPropertyBagStruct())
		{
			for (const FPropertyBagPropertyDesc& Desc : RuntimeStruct->GetPropertyDescs())
			{
				Func(Desc, GetParameterAccess(Desc.Name));
			}
		}
	}
#endif // WITH_EDITORONLY_DATA

	EPropertyBagResult FSubsonicParameterStore::SetValue(FName Name, const FProperty* SourceProperty, const void* SourceContainerAddress)
	{
		if (Name.IsNone() || SourceProperty == nullptr || SourceContainerAddress == nullptr)
		{
			return EPropertyBagResult::PropertyNotFound;
		}

		// AddProperty is a no-op when a matching property already exists (bOverwrite=true
		// still preserves existing values) and otherwise grows the bag's schema with the
		// incoming property's type. This lets callers treat the store as a "sparse
		// overlay" without having to pre-seed every slot.
		Parameters.AddProperty(Name, SourceProperty);
		return Parameters.SetValue(Name, SourceProperty, SourceContainerAddress);
	}

	bool FSubsonicParameterStore::Serialize(FArchive& Ar)
	{
#if WITH_EDITORONLY_DATA
		if (Ar.IsSaving() && Ar.IsCooking())
		{
			// Clone *this onto the stack, prune any parameter from the clone whose
			// access is not Public, then run default tagged-property serialization
			// against the clone. The live `*this` is never mutated, so mid-call
			// invariants and any concurrent observer of editor state are unaffected.
			// FInstancedPropertyBag has value semantics (deep copy), so the clone's
			// bag mutation is independent of the source.
			FSubsonicParameterStore Cooked = *this;

			if (const UPropertyBag* BagStruct = Cooked.Parameters.GetPropertyBagStruct())
			{
				TArray<FName> PrivateNames;
				for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
				{
					if (GetParameterAccess(Desc.Name) != ESubsonicParameterAccess::Public)
					{
						PrivateNames.Add(Desc.Name);
					}
				}
				if (!PrivateNames.IsEmpty())
				{
					Cooked.Parameters.RemovePropertiesByName(PrivateNames);
				}
			}

			UScriptStruct* Struct = StaticStruct();
			Struct->SerializeTaggedProperties(Ar, reinterpret_cast<uint8*>(&Cooked), Struct, nullptr);
			return true;
		}
#endif
		// Non-cook archives (in-editor saves, loads of any kind, transient, duplicate)
		// fall back to default tagged-property serialization.
		return false;
	}
} // namespace UE::Subsonic
