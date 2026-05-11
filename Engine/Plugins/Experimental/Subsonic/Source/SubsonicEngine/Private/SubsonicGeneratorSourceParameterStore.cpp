// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicGeneratorSourceParameterStore.h"

#include "AudioParameter.h"
#include "IAudioParameterInterfaceRegistry.h"
#include "MetasoundDataReference.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundLiteral.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTrigger.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"
#include "SubsonicBuiltInParameters.h"
#include "SubsonicParameterStore.h"

namespace UE::Subsonic
{
	namespace GeneratorSourceParameterStorePrivate
	{
		// Group name for the always-on built-in source parameters.
		static const FName DefaultGroup(TEXT("Default"));

		// Group name for MetaSound graph inputs that don't belong to any registered
		// interface. Includes both bare-name inputs and user-namespaced inputs
		// (e.g. "MyGroup.MyParam"); the menu's category-path logic splits namespaces
		// into expander sub-rows under this group.
		static const FName LooseLeafGroup(TEXT("Graph Inputs"));

		static EPropertyBagPropertyType MapAudioParamTypeToBagType(EAudioParameterType InType)
		{
			switch (InType)
			{
				case EAudioParameterType::Float:   return EPropertyBagPropertyType::Float;
				case EAudioParameterType::Integer: return EPropertyBagPropertyType::Int32;
				case EAudioParameterType::Boolean: return EPropertyBagPropertyType::Bool;
				case EAudioParameterType::String:  return EPropertyBagPropertyType::String;
				case EAudioParameterType::Object:  return EPropertyBagPropertyType::Object;
				case EAudioParameterType::None:
				default:                           return EPropertyBagPropertyType::None;
			}
		}

		// Maps a MetaSound DataType's PreferredLiteralType to the matching property-bag value
		// type. This is the canonical mapping for interface inputs - the registry knows the
		// real type of "Int32", "Bool", "WaveAsset", etc., regardless of whether the interface
		// declared a populated InitValue. Returns None for types we don't surface yet (arrays,
		// enums, Trigger, Invalid).
		static EPropertyBagPropertyType MapMetasoundLiteralTypeToBagType(Metasound::ELiteralType InType)
		{
			using namespace Metasound;
			switch (InType)
			{
				case ELiteralType::Boolean:      return EPropertyBagPropertyType::Bool;
				case ELiteralType::Integer:      return EPropertyBagPropertyType::Int32;
				case ELiteralType::Float:        return EPropertyBagPropertyType::Float;
				case ELiteralType::String:       return EPropertyBagPropertyType::String;
				case ELiteralType::UObjectProxy: return EPropertyBagPropertyType::Object;
				case ELiteralType::None:         return EPropertyBagPropertyType::Float;
				default:                         return EPropertyBagPropertyType::None;
			}
		}

		// Returns the bag type for an interface input. Prefers the MetaSound DataType registry's
		// PreferredLiteralType (canonical: knows the real type of "Int32", "Bool", "WaveAsset"
		// regardless of how InitValue was populated) and falls back to the FAudioParameter's
		// EAudioParameterType only when the registry can't supply a mapping.
		static EPropertyBagPropertyType ResolveInterfaceBagType(const Audio::FParameterInterface::FInput& Input)
		{
			Metasound::Frontend::FDataTypeRegistryInfo Info;
			if (!Input.DataType.IsNone()
				&& Metasound::Frontend::IDataTypeRegistry::Get().GetDataTypeInfo(Input.DataType, Info))
			{
				const EPropertyBagPropertyType FromRegistry = MapMetasoundLiteralTypeToBagType(Info.PreferredLiteralType);
				if (FromRegistry != EPropertyBagPropertyType::None)
				{
					return FromRegistry;
				}
			}
			return MapAudioParamTypeToBagType(Input.InitValue.ParamType);
		}

		// Returns the UClass to use when constructing an Object-typed FPropertyBagPropertyDesc
		// for a parameter whose MetaSound DataType is DataType. Falls back to UObject when the
		// DataType isn't registered or doesn't carry a proxy generator class.
		static const UObject* ResolveObjectDescriptorClass(FName DataType)
		{
			Metasound::Frontend::FDataTypeRegistryInfo Info;
			if (!DataType.IsNone()
				&& Metasound::Frontend::IDataTypeRegistry::Get().GetDataTypeInfo(DataType, Info)
				&& Info.ProxyGeneratorClass)
			{
				return Info.ProxyGeneratorClass;
			}
			return UObject::StaticClass();
		}

		// Maps an EAudioParameterType to the MetaSound DataType FName the editor menu uses for
		// icon/color lookup. Returns NAME_None for types that don't have a registered MetaSound
		// data type counterpart (Object, *Array, etc.); the editor falls back to a generic icon.
		static FName MapAudioParamTypeToMetasoundDataType(EAudioParameterType InType)
		{
			switch (InType)
			{
				case EAudioParameterType::Float:   return Metasound::GetMetasoundDataTypeName<float>();
				case EAudioParameterType::Integer: return Metasound::GetMetasoundDataTypeName<int32>();
				case EAudioParameterType::Boolean: return Metasound::GetMetasoundDataTypeName<bool>();
				case EAudioParameterType::String:  return Metasound::GetMetasoundDataTypeName<FString>();
				case EAudioParameterType::Trigger: return Metasound::GetMetasoundDataTypeName<Metasound::FTrigger>();
				case EAudioParameterType::None:    return Metasound::GetMetasoundDataTypeName<float>();
				default:                           return NAME_None;
			}
		}

		// Built-in source-parameter signature surfaced as the "Default" group in the menu.
		static const TArray<FAudioParameter>& GetDefaultGeneratorSourceSignature()
		{
			auto MakeSignature = []()
			{
				return TArray<FAudioParameter>
				{
					FAudioParameter(BuiltInParameters::Volume,         0.0f),
					FAudioParameter(BuiltInParameters::PitchShift,     0.0f),
					FAudioParameter(BuiltInParameters::HighpassCutoff, 0.0f),
					FAudioParameter(BuiltInParameters::LowpassCutoff,  0.0f),
					FAudioParameter(BuiltInParameters::FadeOutTime,    0.0f),
				};
			};
			static TArray<FAudioParameter> DefaultParams = MakeSignature();
			return DefaultParams;
		}

		static void SetDefaultValue(FName PropertyName, const FAudioParameter& Param, FInstancedPropertyBag& OutBag)
		{
			switch (Param.ParamType)
			{
			case EAudioParameterType::Float:
			case EAudioParameterType::None:
				OutBag.SetValueFloat(PropertyName, Param.FloatParam);
				break;
			case EAudioParameterType::Integer:
				OutBag.SetValueInt32(PropertyName, Param.IntParam);
				break;
			case EAudioParameterType::Boolean:
				OutBag.SetValueBool(PropertyName, Param.BoolParam);
				break;
			case EAudioParameterType::String:
				OutBag.SetValueString(PropertyName, Param.StringParam);
				break;
			case EAudioParameterType::Object:
				OutBag.SetValueObject(PropertyName, Param.ObjectParam);
				break;
			default:
				break;
			}
		}

		// Walks the audio parameter interface registry and invokes Callback for every input on
		// every interface the Sound implements. Shared by CollectAvailableParameters and
		// ResolveDefaultValue so the iteration predicate stays consistent.
		static void IterateSoundImplementedInputs(const USoundBase* Sound, TFunctionRef<void(FName InterfaceName, const Audio::FParameterInterface::FInput& Input)> Callback)
		{
			if (!Sound)
			{
				return;
			}

			Audio::IAudioParameterInterfaceRegistry::Get().IterateInterfaces([&](Audio::FParameterInterfacePtr Interface)
			{
				if (!Sound->ImplementsParameterInterface(Interface))
				{
					return;
				}

				const FName InterfaceName = Interface->GetName();
				for (const Audio::FParameterInterface::FInput& Input : Interface->GetInputs())
				{
					Callback(InterfaceName, Input);
				}
			});
		}

		// Collects every (de-duplicated) candidate parameter into a map keyed by unsanitized
		// parameter name. Always seeds the always-on Default group first so any later collision
		// (e.g., a graph input named "Volume") is suppressed in favor of the Default entry.
		// Subsequent passes add inputs reported from the Sound. This is currently tightly coupled
		// with MetaSound implementation and could use a pass to generalize.
		static TMap<FName, FAvailableSourceParameter> CollectAvailableParameters(const USoundBase* Sound)
		{
			TMap<FName, FAvailableSourceParameter> Result;

			// Pass 1: synthetic "Default" group - always present, independent of Sound.
			{
				int32 DeclarationOrder = 0;
				for (const FAudioParameter& Param : GetDefaultGeneratorSourceSignature())
				{
					const FName ParamName = Param.ParamName;
					if (ParamName.IsNone())
					{
						++DeclarationOrder;
						continue;
					}

					const EPropertyBagPropertyType BagType = MapAudioParamTypeToBagType(Param.ParamType);
					if (BagType == EPropertyBagPropertyType::None)
					{
						++DeclarationOrder;
						continue;
					}

					FAvailableSourceParameter Entry;
					Entry.InterfaceName = DefaultGroup;
					Entry.ParamName = ParamName;

#if WITH_EDITORONLY_DATA
					Entry.Info.InterfaceName = DefaultGroup;
					Entry.Info.DisplayName = FText::FromName(ParamName);
					Entry.Info.Description = FText::GetEmpty();
					Entry.Info.SortOrderIndex = DeclarationOrder++;
#endif // WITH_EDITORONLY_DATA

					Entry.InitValue = Param;
					Entry.BagDesc = FPropertyBagPropertyDesc(
						FInstancedPropertyBag::SanitizePropertyName(ParamName),
						BagType);
					Entry.DataType = MapAudioParamTypeToMetasoundDataType(Param.ParamType);
					Result.Add(ParamName, MoveTemp(Entry));
				}
			}

			// Pass 2: interface inputs the Sound implements.
			TArray<FAudioParameter> SoundParams;
			if (Sound)
			{
				Sound->GetAllDefaultParameters(SoundParams);
			}

			IterateSoundImplementedInputs(Sound, [&Result, &SoundParams](FName InterfaceName, const Audio::FParameterInterface::FInput& Input)
			{
				const FName ParamName = Input.InitValue.ParamName;
				if (ParamName.IsNone())
				{
					return;
				}

				// Use the MetaSound registry's PreferredLiteralType as the canonical type. The
				// FAudioParameter's ParamType is unreliable for interface inputs whose InitValue
				// was default-constructed - it returns None for non-float types and that
				// previously routed everything through the float picker.
				const EPropertyBagPropertyType BagType = ResolveInterfaceBagType(Input);
				if (BagType == EPropertyBagPropertyType::None)
				{
					return;
				}

				if (Result.Contains(ParamName))
				{
					return;
				}

				FAvailableSourceParameter Entry;
				Entry.InterfaceName = InterfaceName;
				Entry.ParamName = ParamName;

#if WITH_EDITORONLY_DATA
				Entry.Info.InterfaceName = InterfaceName;
				Entry.Info.DisplayName = Input.DisplayName;
				Entry.Info.Description = Input.Description;
				Entry.Info.SortOrderIndex = Input.SortOrderIndex;
#endif // WITH_EDITORONLY_DATA

				auto IsSoundParam = [&Input](const FAudioParameter& Param) { return Param.ParamName == Input.InitValue.ParamName; };
				const FAudioParameter* SoundParam = SoundParams.FindByPredicate(IsSoundParam);
				Entry.InitValue = SoundParam ? *SoundParam : Input.InitValue;
				// Object descriptors carry the proxy generator class so the asset picker filters
				// to compatible UObject subclasses (e.g. USoundWave for a WaveAsset input).
				const UObject* ValueClass = (BagType == EPropertyBagPropertyType::Object)
					? ResolveObjectDescriptorClass(Input.DataType)
					: nullptr;
				Entry.BagDesc = FPropertyBagPropertyDesc(
					FInstancedPropertyBag::SanitizePropertyName(ParamName),
					BagType,
					ValueClass);
				// Prefer the input's exact MetaSound DataType FName for the icon lookup; fall
				// back to the generic mapping when the interface declared no DataType (older
				// interfaces, or types that share an EAudioParameterType across registrations).
				Entry.DataType = Input.DataType.IsNone()
					? MapAudioParamTypeToMetasoundDataType(Input.InitValue.ParamType)
					: Input.DataType;
				Result.Add(ParamName, MoveTemp(Entry));
			});

			// Pass 3: graph inputs not already covered by an implemented interface. Includes
			// both bare-name inputs ("Volume") and user-namespaced inputs ("MyGroup.MyParam")
			// that authors define directly on the MetaSound graph. The Result.Contains guard
			// above prevents re-adding inputs Pass 2 already collected from interface metadata,
			// so anything reaching this loop is a graph-authored input regardless of whether
			// it carries a namespace.
			int32 DeclarationOrder = 0;
			for (const FAudioParameter& SoundParam : SoundParams)
			{
				const FName ParamName = SoundParam.ParamName;
				if (ParamName.IsNone() || Result.Contains(ParamName))
				{
					++DeclarationOrder;
					continue;
				}

				const EPropertyBagPropertyType BagType = MapAudioParamTypeToBagType(SoundParam.ParamType);
				if (BagType == EPropertyBagPropertyType::None)
				{
					++DeclarationOrder;
					continue;
				}

				FAvailableSourceParameter Entry;
				Entry.InterfaceName = LooseLeafGroup;
				Entry.ParamName = ParamName;

#if WITH_EDITORONLY_DATA
				Entry.Info.InterfaceName = LooseLeafGroup;
				Entry.Info.DisplayName = FText::FromName(ParamName);
				Entry.Info.Description = FText::GetEmpty();
				Entry.Info.SortOrderIndex = DeclarationOrder++;
#endif // WITH_EDITORONLY_DATA

				Entry.InitValue = SoundParam;
				// Loose-leaf graph inputs don't expose a DataType FName here, so Object
				// descriptors fall back to UObject and the asset picker shows all UObjects
				// (still functional, just unfiltered).
				const UObject* ValueClass = (BagType == EPropertyBagPropertyType::Object)
					? UObject::StaticClass()
					: nullptr;
				Entry.BagDesc = FPropertyBagPropertyDesc(
					FInstancedPropertyBag::SanitizePropertyName(ParamName),
					BagType,
					ValueClass);
				Entry.DataType = MapAudioParamTypeToMetasoundDataType(SoundParam.ParamType);
				Result.Add(ParamName, MoveTemp(Entry));
			}

			return Result;
		}
	} // namespace GeneratorSourceParameterStorePrivate

	bool FGeneratorSourceParameterStore::RemoveStaleParameters(const TMap<FName, FAvailableSourceParameter>& Available)
	{
		// Decide which added parameters survive and whether any metadata changed.
		TArray<FName> ToRemove;
		TMap<FName, FSourceParameterInfo> RefreshedInfo;

#if WITH_EDITORONLY_DATA
		bool bMetadataChanged = false;
#endif // WITH_EDITORONLY_DATA

		for (const TPair<FName, FSourceParameterInfo>& Existing : ParameterInfo)
		{
			if (const FAvailableSourceParameter* Current = Available.Find(Existing.Key))
			{
#if WITH_EDITORONLY_DATA
				FSourceParameterInfo Info = Existing.Value;
				if (Info.InterfaceName != Current->Info.InterfaceName
					|| Info.SortOrderIndex != Current->Info.SortOrderIndex
					|| !Info.DisplayName.EqualTo(Current->Info.DisplayName)
					|| !Info.Description.EqualTo(Current->Info.Description))
				{
					Info = Current->Info;
					bMetadataChanged = true;
				}

				RefreshedInfo.Add(Existing.Key, MoveTemp(Info));
#endif // WITH_EDITORONLY_DATA
			}
			else
			{
				ToRemove.Add(Existing.Key);
			}
		}

		if (ToRemove.IsEmpty()
#if WITH_EDITORONLY_DATA
			&& !bMetadataChanged
#endif // WITH_EDITORONLY_DATA
		)
		{
			return false;
		}

		// Prune the bag of removed entries. Values for surviving entries are left alone, which is
		// what preserves any user edits across Sound swaps.
		if (!ToRemove.IsEmpty())
		{
			TArray<FName> SanitizedToRemove;
			SanitizedToRemove.Reserve(ToRemove.Num());
			for (const FName& Name : ToRemove)
			{
				SanitizedToRemove.Add(FInstancedPropertyBag::SanitizePropertyName(Name));
			}
			Parameters.RemovePropertiesByName(SanitizedToRemove);
		}

		// Recompute cached group names from the surviving set.
		TSet<FName> NewInterfaceNames;
		for (const TPair<FName, FSourceParameterInfo>& Pair : RefreshedInfo)
		{
			NewInterfaceNames.Add(Pair.Value.InterfaceName);
		}

		ParameterInfo = MoveTemp(RefreshedInfo);
		CachedInterfaceNames = MoveTemp(NewInterfaceNames);
		return true;
	}

#if WITH_EDITOR
	TMap<FName, TArray<FAvailableSourceParameter>> FGeneratorSourceContext::GetAvailableParameters() const
	{
		using namespace GeneratorSourceParameterStorePrivate;

		TMap<FName, TArray<FAvailableSourceParameter>> Result;

		const TMap<FName, FAvailableSourceParameter> Available = CollectAvailableParameters(Sound);
		const TMap<FName, FSourceParameterInfo>& AlreadyAdded = SourceParameters.GetParameterInfo();

		for (const TPair<FName, FAvailableSourceParameter>& Pair : Available)
		{
			if (AlreadyAdded.Contains(Pair.Key))
			{
				continue;
			}
			Result.FindOrAdd(Pair.Value.InterfaceName).Add(Pair.Value);
		}

		for (TPair<FName, TArray<FAvailableSourceParameter>>& Pair : Result)
		{
			Pair.Value.Sort([](const FAvailableSourceParameter& Left, const FAvailableSourceParameter& Right)
			{
				return Left.Info.SortOrderIndex < Right.Info.SortOrderIndex;
			});
		}
		return Result;
	}

	bool FGeneratorSourceContext::RemoveStaleParameters()
	{
		using namespace GeneratorSourceParameterStorePrivate;

		const TMap<FName, FAvailableSourceParameter> Available = CollectAvailableParameters(Sound);
		return SourceParameters.RemoveStaleParameters(Available);
	}

	void FGeneratorSourceContext::RepopulateInterfaceParameterMetadata()
	{
		using namespace GeneratorSourceParameterStorePrivate;

		const TMap<FName, FAvailableSourceParameter> Available = CollectAvailableParameters(Sound);

		// Bag stores sanitized property names; ParameterInfo is keyed on the original
		// (unsanitized) parameter names. Build a sanitized -> entry lookup so we can match
		// each bag property back to the metadata that owns it.
		TMap<FName, const FAvailableSourceParameter*> SanitizedToImpl;
		SanitizedToImpl.Reserve(Available.Num());
		for (const TPair<FName, FAvailableSourceParameter>& Pair : Available)
		{
			SanitizedToImpl.Add(Pair.Value.BagDesc.Name, &Pair.Value);
		}

		TMap<FName, FSourceParameterInfo> NewInfo;
		TSet<FName> NewCachedNames;
		if (const UPropertyBag* BagStruct = SourceParameters.GetConstParameters().GetPropertyBagStruct())
		{
			for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
			{
				if (const FAvailableSourceParameter* const* Found = SanitizedToImpl.Find(Desc.Name))
				{
					NewInfo.Add((*Found)->ParamName, (*Found)->Info);
					NewCachedNames.Add((*Found)->Info.InterfaceName);
				}
			}
		}

		SourceParameters.SetParameterInfo(MoveTemp(NewInfo));
		SourceParameters.SetCachedInterfaceNames(MoveTemp(NewCachedNames));
	}

	bool FGeneratorSourceContext::ResolveDefaultValue(FName ParamName, FAudioParameter& OutValue) const
	{
		using namespace GeneratorSourceParameterStorePrivate;

		if (ParamName.IsNone())
		{
			return false;
		}

		// 1. Sound asset's live defaults. For MetaSounds, GetAllDefaultParameters returns the
		// graph-input default literals - this lets a sibling MetaSound override the built-in
		// Default-group values (e.g. a "Volume" graph input set to -3 dB wins over the
		// signature's 0 dB).
		if (Sound)
		{
			TArray<FAudioParameter> SoundDefaults;
			if (Sound->GetAllDefaultParameters(SoundDefaults))
			{
				for (FAudioParameter& Param : SoundDefaults)
				{
					if (Param.ParamName == ParamName)
					{
						OutValue = MoveTemp(Param);
						return true;
					}
				}
			}

			// 2. Audio parameter interface registry fallback for interface inputs the Sound
			// doesn't surface via GetAllDefaultParameters.
			bool bFound = false;
			IterateSoundImplementedInputs(Sound, [&OutValue, &bFound, ParamName](FName, const Audio::FParameterInterface::FInput& Input)
			{
				if (!bFound && Input.InitValue.ParamName == ParamName)
				{
					OutValue = Input.InitValue;
					bFound = true;
				}
			});
			if (bFound)
			{
				return true;
			}
		}

		// 3. Built-in Default-group signature fallback. Reached when Sound is null, when Sound
		// is a wave (no graph inputs / no interfaces), or when a MetaSound doesn't expose a
		// matching input name.
		for (const FAudioParameter& Param : GetDefaultGeneratorSourceSignature())
		{
			if (Param.ParamName == ParamName)
			{
				OutValue = Param;
				return true;
			}
		}

		return false;
	}

	const FSourceParameterInfo* FGeneratorSourceParameterStore::FindParameterInfo(FName Name) const
	{
		return ParameterInfo.Find(Name);
	}
#endif // WITH_EDITOR

	const TMap<FName, FSourceParameterInfo>& FGeneratorSourceParameterStore::GetAllParameterInfo() const
	{
		return ParameterInfo;
	}

	const TSet<FName>& FGeneratorSourceParameterStore::GetCachedInterfaceNames() const
	{
		return CachedInterfaceNames;
	}

	const FInstancedPropertyBag& FGeneratorSourceParameterStore::GetConstParameters() const
	{
		return Parameters;
	}

#if WITH_EDITOR
	bool FGeneratorSourceParameterStore::AddParameter(
		FName ParamName,
		const FSourceParameterInfo& Info,
		const FPropertyBagPropertyDesc& Desc,
		const FAudioParameter& DefaultValue)
	{
		using namespace GeneratorSourceParameterStorePrivate;

		if (ParamName.IsNone() || Desc.Name.IsNone() || Desc.ValueType == EPropertyBagPropertyType::None)
		{
			return false;
		}

		if (ParameterInfo.Contains(ParamName))
		{
			return false;
		}

		TArray<FPropertyBagPropertyDesc> SingleDesc;
		SingleDesc.Add(Desc);
		Parameters.AddProperties(SingleDesc);

		SetDefaultValue(Desc.Name, DefaultValue, Parameters);

		ParameterInfo.Add(ParamName, Info);
		CachedInterfaceNames.Add(Info.InterfaceName);
		return true;
	}

	FInstancedPropertyBag& FGeneratorSourceParameterStore::GetParameters()
	{
		return Parameters;
	}

	FName FGeneratorSourceParameterStore::GetParametersPropertyName()
	{
		return GET_MEMBER_NAME_CHECKED(FGeneratorSourceParameterStore, Parameters);
	}

	bool FGeneratorSourceParameterStore::RemoveParameter(FName ParamName)
	{
		if (!ParameterInfo.Contains(ParamName))
		{
			return false;
		}

		const FName SanitizedName = FInstancedPropertyBag::SanitizePropertyName(ParamName);
		Parameters.RemovePropertyByName(SanitizedName);

		ParameterInfo.Remove(ParamName);

		CachedInterfaceNames.Reset();
		for (const TPair<FName, FSourceParameterInfo>& Pair : ParameterInfo)
		{
			CachedInterfaceNames.Add(Pair.Value.InterfaceName);
		}
		return true;
	}
#endif // WITH_EDITOR

	const TMap<FName, FSourceParameterInfo>& FGeneratorSourceParameterStore::GetParameterInfo() const
	{
		return ParameterInfo;
	}

	bool FGeneratorSourceParameterStore::HasParameter(FName Name) const
	{
		const UPropertyBag* BagStruct = Parameters.GetPropertyBagStruct();
		return BagStruct != nullptr && BagStruct->FindPropertyDescByName(Name) != nullptr;
	}

	bool FGeneratorSourceParameterStore::IsEmpty() const
	{
		return Parameters.GetNumPropertiesInBag() == 0;
	}

	void FGeneratorSourceParameterStore::MergeInto(FGeneratorSourceParameterStore& OutStore) const
	{
		const UPropertyBag* BagStruct = Parameters.GetPropertyBagStruct();
		if (!BagStruct)
		{
			return;
		}

		const TConstArrayView<FPropertyBagPropertyDesc> Descs = BagStruct->GetPropertyDescs();
		if (Descs.IsEmpty())
		{
			return;
		}

		OutStore.Parameters.AddProperties(Descs);
		OutStore.Parameters.CopyMatchingValuesByName(Parameters);
	}

#if WITH_EDITOR
	void FGeneratorSourceParameterStore::SetParameterInfo(TMap<FName, FSourceParameterInfo> NewInfo)
	{
		ParameterInfo = MoveTemp(NewInfo);
	}

	void FGeneratorSourceParameterStore::SetCachedInterfaceNames(TSet<FName> NewNames)
	{
		CachedInterfaceNames = MoveTemp(NewNames);
	}
#endif // WITH_EDITOR
} // namespace UE::Subsonic
