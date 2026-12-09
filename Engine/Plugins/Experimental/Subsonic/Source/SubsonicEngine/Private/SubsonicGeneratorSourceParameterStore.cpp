// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicGeneratorSourceParameterStore.h"

#include "AudioParameter.h"
#include "IAudioParameterInterfaceRegistry.h"
#include "MetasoundDataReference.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundLiteral.h"
#include "MetasoundParameterPack.h"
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
		static const FLazyName DefaultGroup("Default");

		struct FResolvedBagType
		{
			EPropertyBagContainerType Container = EPropertyBagContainerType::None;
			EPropertyBagPropertyType Value = EPropertyBagPropertyType::None;

			bool IsArray() const { return Container == EPropertyBagContainerType::Array; }
			bool IsValid() const { return Value != EPropertyBagPropertyType::None; }
		};

		FPropertyBagPropertyDesc MakeBagDesc(FName SanitizedName, const FResolvedBagType& Type, const UObject* ValueClass)
		{
			if (Type.IsArray())
			{
				return FPropertyBagPropertyDesc(SanitizedName, EPropertyBagContainerType::Array, Type.Value, ValueClass);
			}
			return FPropertyBagPropertyDesc(SanitizedName, Type.Value, ValueClass);
		}

		FResolvedBagType MapAudioParamTypeToBagType(EAudioParameterType InType)
		{
			switch (InType)
			{
				case EAudioParameterType::Float: return { EPropertyBagContainerType::None,  EPropertyBagPropertyType::Float };
				case EAudioParameterType::Integer: return { EPropertyBagContainerType::None,  EPropertyBagPropertyType::Int32 };
				case EAudioParameterType::Boolean: return { EPropertyBagContainerType::None,  EPropertyBagPropertyType::Bool };
				case EAudioParameterType::String: return { EPropertyBagContainerType::None,  EPropertyBagPropertyType::String };
				case EAudioParameterType::Object: return { EPropertyBagContainerType::None,  EPropertyBagPropertyType::Object };
				case EAudioParameterType::FloatArray: return { EPropertyBagContainerType::Array, EPropertyBagPropertyType::Float };
				case EAudioParameterType::IntegerArray: return { EPropertyBagContainerType::Array, EPropertyBagPropertyType::Int32 };
				case EAudioParameterType::BooleanArray: return { EPropertyBagContainerType::Array, EPropertyBagPropertyType::Bool };
				case EAudioParameterType::StringArray: return { EPropertyBagContainerType::Array, EPropertyBagPropertyType::String };
				case EAudioParameterType::ObjectArray: return { EPropertyBagContainerType::Array, EPropertyBagPropertyType::Object };
				case EAudioParameterType::None:
				default: return { };
			}
		}

		// Maps a MetaSound DataType's PreferredLiteralType to the matching property-bag shape.
		// This is the canonical mapping for interface inputs - the registry knows the real type of
		// "Int32", "Bool", "WaveAsset", "Float:Array", etc., regardless of whether the interface
		// declared a populated InitValue. Returns an invalid result for types not surfaced (enums,
		// Trigger, NoneArray, Invalid).
		static FResolvedBagType MapMetasoundLiteralTypeToBagType(Metasound::ELiteralType InType)
		{
			using namespace Metasound;
			switch (InType)
			{
				case ELiteralType::Boolean: return { EPropertyBagContainerType::None,  EPropertyBagPropertyType::Bool };
				case ELiteralType::Integer: return { EPropertyBagContainerType::None,  EPropertyBagPropertyType::Int32 };
				case ELiteralType::Float: return { EPropertyBagContainerType::None,  EPropertyBagPropertyType::Float };
				case ELiteralType::String: return { EPropertyBagContainerType::None,  EPropertyBagPropertyType::String };
				case ELiteralType::UObjectProxy: return { EPropertyBagContainerType::None,  EPropertyBagPropertyType::Object };
				case ELiteralType::None: return { EPropertyBagContainerType::None,  EPropertyBagPropertyType::Float };
				case ELiteralType::BooleanArray: return { EPropertyBagContainerType::Array, EPropertyBagPropertyType::Bool };
				case ELiteralType::IntegerArray: return { EPropertyBagContainerType::Array, EPropertyBagPropertyType::Int32 };
				case ELiteralType::FloatArray: return { EPropertyBagContainerType::Array, EPropertyBagPropertyType::Float };
				case ELiteralType::StringArray: return { EPropertyBagContainerType::Array, EPropertyBagPropertyType::String };
				case ELiteralType::UObjectProxyArray: return { EPropertyBagContainerType::Array, EPropertyBagPropertyType::Object };
				default: return { };
			}
		}

		static FResolvedBagType ResolveBagTypeFromDataType(FName DataType, EAudioParameterType FallbackParamType)
		{
			using namespace Metasound::Frontend;

			FDataTypeRegistryInfo Info;
			if (!DataType.IsNone() && IDataTypeRegistry::Get().GetDataTypeInfo(DataType, Info))
			{
				const FResolvedBagType FromRegistry = MapMetasoundLiteralTypeToBagType(Info.PreferredLiteralType);
				if (FromRegistry.IsValid())
				{
					return FromRegistry;
				}
			}
			return MapAudioParamTypeToBagType(FallbackParamType);
		}

		static FResolvedBagType ResolveInterfaceBagType(const Audio::FParameterInterface::FInput& Input)
		{
			return ResolveBagTypeFromDataType(Input.DataType, Input.InitValue.ParamType);
		}

		// Proxy generator class the registry associates with an object DataType, or UObject for an
		// unregistered or non-object type.
		static const UObject* ResolveObjectDescriptorClass(FName DataType)
		{
			using namespace Metasound::Frontend;

			FDataTypeRegistryInfo Info;
			if (!DataType.IsNone()
				&& IDataTypeRegistry::Get().GetDataTypeInfo(DataType, Info)
				&& Info.ProxyGeneratorClass)
			{
				return Info.ProxyGeneratorClass;
			}
			return UObject::StaticClass();
		}

		FName MapAudioParamTypeToMetasoundDataType(EAudioParameterType InType)
		{
			using namespace Metasound;

			switch (InType)
			{
				case EAudioParameterType::Float:
				{
					return GetMetasoundDataTypeName<float>();
				}
				
				case EAudioParameterType::Integer:
				{
					return GetMetasoundDataTypeName<int32>();
				}
				
				case EAudioParameterType::Boolean:
				{
					return GetMetasoundDataTypeName<bool>();
				}
				
				case EAudioParameterType::String:
				{
					return GetMetasoundDataTypeName<FString>();
				}
				
				case EAudioParameterType::Trigger:
				{
					return GetMetasoundDataTypeName<FTrigger>();
				}
				
				case EAudioParameterType::None:
				{
					return GetMetasoundDataTypeName<float>();
				}
				
				case EAudioParameterType::FloatArray:
				{
					return CreateArrayTypeNameFromElementTypeName(GetMetasoundDataTypeName<float>());
				}
				
				case EAudioParameterType::IntegerArray:
				{
					return CreateArrayTypeNameFromElementTypeName(GetMetasoundDataTypeName<int32>());
				}
				
				case EAudioParameterType::BooleanArray:
				{
					return CreateArrayTypeNameFromElementTypeName(GetMetasoundDataTypeName<bool>());
				}
				
				case EAudioParameterType::StringArray: 
				{
					return CreateArrayTypeNameFromElementTypeName(GetMetasoundDataTypeName<FString>());
				}
				
				default:
				{
					return NAME_None;
				}
			}
		}

		// Built-in source-parameter signature surfaced as the "Default" group in the menu.
		static const TArray<FAudioParameter>& GetDefaultGeneratorSourceSignature()
		{
			auto MakeSignature = []()
			{
				return TArray<FAudioParameter>
				{
					FAudioParameter(BuiltInParameters::Volume, 0.0f),
					FAudioParameter(BuiltInParameters::PitchShift, 0.0f),
					FAudioParameter(BuiltInParameters::HighpassCutoff, 0.0f),
					FAudioParameter(BuiltInParameters::LowpassCutoff, 0.0f),
					FAudioParameter(BuiltInParameters::ReleaseTime, 0.0f),
				};
			};
			static TArray<FAudioParameter> DefaultParams = MakeSignature();
			return DefaultParams;
		}

		template <typename ElementType, typename SetterType>
		static void SeedBagArray(FInstancedPropertyBag& OutBag, FName PropertyName, const TArray<ElementType>& SourceArray, SetterType Setter)
		{
			TValueOrError<FPropertyBagArrayRef, EPropertyBagResult> ArrayResult = OutBag.GetMutableArrayRef(PropertyName);
			if (!ArrayResult.IsValid())
			{
				return;
			}

			FPropertyBagArrayRef& ArrayRef = ArrayResult.GetValue();
			ArrayRef.EmptyValues();
			for (const ElementType& Element : SourceArray)
			{
				const int32 NewIndex = ArrayRef.AddValue();
				Setter(ArrayRef, NewIndex, Element);
			}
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
			case EAudioParameterType::FloatArray:
				SeedBagArray(OutBag, PropertyName, Param.ArrayFloatParam,
					[](FPropertyBagArrayRef& ArrayRef, int32 Index, float Element) { ArrayRef.SetValueFloat(Index, Element); });
				break;
			case EAudioParameterType::IntegerArray:
				SeedBagArray(OutBag, PropertyName, Param.ArrayIntParam,
					[](FPropertyBagArrayRef& ArrayRef, int32 Index, int32 Element) { ArrayRef.SetValueInt32(Index, Element); });
				break;
			case EAudioParameterType::BooleanArray:
				SeedBagArray(OutBag, PropertyName, Param.ArrayBoolParam,
					[](FPropertyBagArrayRef& ArrayRef, int32 Index, bool Element) { ArrayRef.SetValueBool(Index, Element); });
				break;
			case EAudioParameterType::StringArray:
				SeedBagArray(OutBag, PropertyName, Param.ArrayStringParam,
					[](FPropertyBagArrayRef& ArrayRef, int32 Index, const FString& Element) { ArrayRef.SetValueString(Index, Element); });
				break;
			case EAudioParameterType::ObjectArray:
				SeedBagArray(OutBag, PropertyName, Param.ArrayObjectParam,
					[](FPropertyBagArrayRef& ArrayRef, int32 Index, const TObjectPtr<UObject>& Element) { ArrayRef.SetValueObject(Index, Element.Get()); });
				break;
			default:
				break;
			}
		}

		// Walks the audio parameter interface registry and invokes Callback for every input on every interface the Sound implements.
		static void IterateSoundImplementedInputs(const USoundBase* Sound, TFunctionRef<void(FName InterfaceName, const Audio::FParameterInterface::FInput& Input)> Callback)
		{
			if (Sound)
			{
				Audio::IAudioParameterInterfaceRegistry::Get().IterateInterfaces([&](Audio::FParameterInterfacePtr Interface)
				{
					if (Sound->ImplementsParameterInterface(Interface))
					{
						const FName InterfaceName = Interface->GetName();
						for (const Audio::FParameterInterface::FInput& Input : Interface->GetInputs())
						{
							Callback(InterfaceName, Input);
						}
					}
				});
			}
		}

		// Collects every (de-duplicated) candidate parameter into a map keyed by the bag's
		// sanitized property name (matches FPropertyBagPropertyDesc::Name). Grouping for
		// every entry is the parameter name's namespace prefix ("Foo" for "Foo.Bar";
		// NAME_None for bare names); interface membership is not a separate grouping
		// concept. Always seeds the always-on Default group first so any later collision
		// (e.g., a graph input named "Volume") is suppressed in favor of the Default
		// entry. The audio-parameter-interface registry is consulted as a metadata
		// enrichment source (richer DataType, Description, SortOrderIndex, proxy class)
		// and as a completeness fallback for interface-declared inputs the Sound's
		// runtime input map doesn't surface.
		static TMap<FName, FAvailableSourceParameter> CollectAvailableParameters(const USoundBase* Sound)
		{
			TMap<FName, FAvailableSourceParameter> Result;

			// Pass 1: "Default" group - always present, independent of Sound reference existing or supporting input parameters.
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

					const FResolvedBagType BagType = MapAudioParamTypeToBagType(Param.ParamType);
					if (!BagType.IsValid())
					{
						++DeclarationOrder;
						continue;
					}

					FAvailableSourceParameter Entry;

#if WITH_EDITORONLY_DATA
					Entry.Info.ParameterName = ParamName;
					Entry.Info.ParameterGroup = DefaultGroup;
					Entry.Info.DisplayName = FText::FromName(ParamName);
					Entry.Info.Description = FText::GetEmpty();
					Entry.Info.SortOrderIndex = DeclarationOrder++;
#endif // WITH_EDITORONLY_DATA

					Entry.InitValue = Param;
					// The Default group is always scalar, so no Object element class applies.
					Entry.BagDesc = MakeBagDesc(
						FInstancedPropertyBag::SanitizePropertyName(ParamName),
						BagType,
						nullptr);
					Entry.DataType = MapAudioParamTypeToMetasoundDataType(Param.ParamType);
					const FName SanitizedKey = Entry.BagDesc.Name;
					Result.Add(SanitizedKey, MoveTemp(Entry));
				}
			}

			if (!Sound)
			{
				return Result;
			}

			TArray<FAudioParameter> SoundParams;
			Sound->GetAllDefaultParameters(SoundParams);

			// Snapshot every implemented interface's inputs into a name -> FInput lookup.
			// Hold a strong ref to each interface for the lifetime of this function so the
			// cached FInput pointers stay valid past the registry's IterateInterfaces callback
			// (FParameterInterfacePtr is a TSharedPtr; the registry hands them in by value).
			TArray<Audio::FParameterInterfacePtr> KeptInterfaces;
			TMap<FName, const Audio::FParameterInterface::FInput*> RegistryByName;
			Audio::IAudioParameterInterfaceRegistry::Get().IterateInterfaces([&KeptInterfaces, &RegistryByName, Sound](Audio::FParameterInterfacePtr Interface)
			{
				if (!Sound->ImplementsParameterInterface(Interface))
				{
					return;
				}
				KeptInterfaces.Add(Interface);
				for (const Audio::FParameterInterface::FInput& Input : Interface->GetInputs())
				{
					RegistryByName.Add(Input.InitValue.ParamName, &Input);
				}
			});

			// Builds one FAvailableSourceParameter from (ParamName, InitValue, optional
			// registry entry, bag type, fallback sort index). The namespace component of
			// ParamName drives grouping; the registry entry, when present, supplies richer
			// metadata than the FAudioParameter alone carries.
			auto BuildEntry = [](
				FName ParamName,
				const FAudioParameter& InitValue,
				const Audio::FParameterInterface::FInput* RegistryInput,
				FResolvedBagType BagType,
				int32 FallbackSortOrder) -> FAvailableSourceParameter
			{
				FName Namespace;
				FName LeafName;
				Audio::FParameterPath::SplitName(ParamName, Namespace, LeafName);

				// Object descriptors carry the proxy generator class so the asset picker filters to
				// the compatible class (e.g. USoundWave for a WaveAsset input). Resolve from the
				// declared vertex type: the registry input's DataType when present, else the
				// parameter's own TypeName. An array type is reduced to its element type so an object
				// array filters by element class. Falls back to UObject when the type is unresolved.
				const UObject* ValueClass = nullptr;
				FName ObjectDataType;
				if (BagType.Value == EPropertyBagPropertyType::Object)
				{
					ObjectDataType = (RegistryInput && !RegistryInput->DataType.IsNone())
						? RegistryInput->DataType
						: InitValue.TypeName;
					if (BagType.IsArray() && !ObjectDataType.IsNone())
					{
						ObjectDataType = Metasound::CreateElementTypeNameFromArrayTypeName(ObjectDataType);
					}
					ValueClass = ResolveObjectDescriptorClass(ObjectDataType);
				}

				FAvailableSourceParameter Entry;

#if WITH_EDITORONLY_DATA
				Entry.Info.ParameterName = ParamName;
				Entry.Info.ObjectDataType = ObjectDataType;
				Entry.Info.ParameterGroup = Namespace;
				Entry.Info.DisplayName = FText::FromName(LeafName);
				Entry.Info.Description = RegistryInput ? RegistryInput->Description : FText::GetEmpty();
				Entry.Info.SortOrderIndex = RegistryInput ? RegistryInput->SortOrderIndex : FallbackSortOrder;
#endif // WITH_EDITORONLY_DATA

				Entry.InitValue = InitValue;
				Entry.BagDesc = MakeBagDesc(
					FInstancedPropertyBag::SanitizePropertyName(ParamName),
					BagType,
					ValueClass);
				// Prefer the exact MetaSound DataType FName for icon lookup: the registry input's
				// DataType when present, else the parameter's own declared vertex TypeName (correct
				// even for arrays and objects whose default value is unset). Fall back to the coarse
				// EAudioParameterType mapping only when neither is available.
				Entry.DataType = (RegistryInput && !RegistryInput->DataType.IsNone())
					? RegistryInput->DataType
					: (!InitValue.TypeName.IsNone()
						? InitValue.TypeName
						: MapAudioParamTypeToMetasoundDataType(InitValue.ParamType));
				return Entry;
			};

			// Pass 2: Sound's surfaced inputs in declared order. Bag type uses the
			// registry's PreferredLiteralType when available (canonical for interface inputs;
			// knows real types like Trigger or WaveAsset regardless of InitValue's coarser
			// EAudioParameterType) and falls back to the FAudioParameter's type otherwise.
			int32 DeclarationOrder = 0;
			for (const FAudioParameter& SoundParam : SoundParams)
			{
				const FName ParamName = SoundParam.ParamName;
				if (ParamName.IsNone())
				{
					++DeclarationOrder;
					continue;
				}

				const FName SanitizedKey = FInstancedPropertyBag::SanitizePropertyName(ParamName);
				if (Result.Contains(SanitizedKey))
				{
					++DeclarationOrder;
					continue;
				}

				const Audio::FParameterInterface::FInput* const* RegistryFound = RegistryByName.Find(ParamName);
				const Audio::FParameterInterface::FInput* RegistryInput = RegistryFound ? *RegistryFound : nullptr;

				const FResolvedBagType BagType = RegistryInput
					? ResolveInterfaceBagType(*RegistryInput)
					: ResolveBagTypeFromDataType(SoundParam.TypeName, SoundParam.ParamType);
				if (!BagType.IsValid())
				{
					++DeclarationOrder;
					continue;
				}

				Result.Add(SanitizedKey, BuildEntry(ParamName, SoundParam, RegistryInput, BagType, DeclarationOrder));
				++DeclarationOrder;
			}

			// Pass 3: interface-registered inputs the Sound's GetAllDefaultParameters didn't
			// surface. Rare in practice (would mean the Sound declares an interface
			// implementation whose runtime input map has gaps) but keeps interface
			// declarations authoritative when the runtime view is incomplete.
			for (const TPair<FName, const Audio::FParameterInterface::FInput*>& Pair : RegistryByName)
			{
				const FName ParamName = Pair.Key;
				const FName SanitizedKey = FInstancedPropertyBag::SanitizePropertyName(ParamName);
				if (Result.Contains(SanitizedKey))
				{
					continue;
				}
				const FResolvedBagType BagType = ResolveInterfaceBagType(*Pair.Value);
				if (!BagType.IsValid())
				{
					continue;
				}
				Result.Add(SanitizedKey, BuildEntry(ParamName, Pair.Value->InitValue, Pair.Value, BagType, DeclarationOrder));
				++DeclarationOrder;
			}

			return Result;
		}

		// A registry data type is an authorable object parameter when it produces a UObject proxy from a
		// non-array asset. Arrays are authored via the container toggle on the base type. The MetaSound
		// parameter pack is excluded as it bundles parameters in an unexposed way rather than representing
		// a single asset value.
		bool IsAuthorableObjectParameterType(const Metasound::Frontend::FDataTypeRegistryInfo& DataTypeInfo)
		{
			return DataTypeInfo.ProxyGeneratorClass != nullptr
				&& DataTypeInfo.ProxyGeneratorClass != UMetasoundParameterPack::StaticClass()
				&& !DataTypeInfo.bIsArrayType
				&& DataTypeInfo.PreferredLiteralType == Metasound::ELiteralType::UObjectProxy;
		}
	} // namespace GeneratorSourceParameterStorePrivate

	bool FGeneratorSourceParameterStore::RemoveStaleParameters(const TMap<FName, FAvailableSourceParameter>& Available)
	{
		// Decide which added parameters survive and whether any metadata changed.
		// Both ParameterInfo and Available are keyed by the bag's sanitized property name,
		// so the survive/drop comparison is a direct sanitized-key lookup.
		TArray<FName> ToRemove;
		TArray<FPropertyBagPropertyDesc> ToRewrite;
		TMap<FName, FSourceParameterInfo> RefreshedInfo;
		RefreshedInfo.Reserve(ParameterInfo.Num());

		const UPropertyBag* BagStruct = Parameters.GetPropertyBagStruct();

#if WITH_EDITORONLY_DATA
		bool bMetadataChanged = false;
#endif // WITH_EDITORONLY_DATA

		for (const TPair<FName, FSourceParameterInfo>& Existing : ParameterInfo)
		{
			if (const FAvailableSourceParameter* Current = Available.Find(Existing.Key))
			{
				// Survives. Always carry the existing entry into the refreshed map so
				// non-editor builds preserve ParameterInfo correctly (the editor-only
				// metadata diff is layered on top in WITH_EDITORONLY_DATA configurations).
				FSourceParameterInfo Info = Existing.Value;
#if WITH_EDITORONLY_DATA
				if (Info.ObjectDataType != Current->Info.ObjectDataType
					|| Info.ParameterGroup != Current->Info.ParameterGroup
					|| Info.SortOrderIndex != Current->Info.SortOrderIndex
					|| !Info.DisplayName.EqualTo(Current->Info.DisplayName)
					|| !Info.Description.EqualTo(Current->Info.Description))
				{
					Info = Current->Info;
					bMetadataChanged = true;
				}
#endif // WITH_EDITORONLY_DATA
				RefreshedInfo.Add(Existing.Key, MoveTemp(Info));

				// Reconcile the stored bag descriptor against the freshly resolved type. A descriptor
				// persisted by an earlier revision can carry a coarser type than the Sound's current
				// vertex declares (ex. an object entry whose element class serialized as UObject),
				// which leaves the asset picker unconstrained. Queue such entries for overwrite; the
				// overwrite migrates the stored value by name, dropping a value incompatible with the
				// corrected type.
				if (BagStruct)
				{
					if (const FPropertyBagPropertyDesc* StoredDesc = BagStruct->FindPropertyDescByName(Existing.Key))
					{
						if (StoredDesc->ValueType != Current->BagDesc.ValueType
							|| StoredDesc->ContainerTypes != Current->BagDesc.ContainerTypes
							|| StoredDesc->ValueTypeObject != Current->BagDesc.ValueTypeObject)
						{
							ToRewrite.Add(Current->BagDesc);
						}
					}
				}
			}
			else
			{
				ToRemove.Add(Existing.Key);
			}
		}

		if (ToRemove.IsEmpty() && ToRewrite.IsEmpty()
#if WITH_EDITORONLY_DATA
			&& !bMetadataChanged
#endif // WITH_EDITORONLY_DATA
		)
		{
			return false;
		}

		// Prune the bag of removed entries. Values for surviving entries are left alone, which is
		// what preserves any user edits across Sound swaps. ToRemove already contains the
		// sanitized bag property names, so they pass through directly.
		if (!ToRemove.IsEmpty())
		{
			Parameters.RemovePropertiesByName(ToRemove);
		}

		// Repair entries whose type drifted from the Sound's current declaration. Overwrite keeps
		// each property's identity and migrates values by name for the unaffected entries.
		if (!ToRewrite.IsEmpty())
		{
			Parameters.AddProperties(ToRewrite, /*bOverwrite=*/true);
		}

		ParameterInfo = MoveTemp(RefreshedInfo);
		return true;
	}

#if WITH_EDITOR
	TMap<FName, TArray<FAvailableSourceParameter>> FGeneratorSourceParameterStore::GetAvailableParameters(const USoundBase* Sound) const
	{
		using namespace GeneratorSourceParameterStorePrivate;

		TMap<FName, TArray<FAvailableSourceParameter>> Result;

		const TMap<FName, FAvailableSourceParameter> Available = CollectAvailableParameters(Sound);
		const TMap<FName, FSourceParameterInfo>& AlreadyAdded = GetParameterInfo();

		for (const TPair<FName, FAvailableSourceParameter>& Pair : Available)
		{
			if (!AlreadyAdded.Contains(Pair.Key))
			{
				Result.FindOrAdd(Pair.Value.Info.ParameterGroup).Add(Pair.Value);
			}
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

	bool FGeneratorSourceParameterStore::RemoveStaleParameters(const USoundBase* Sound)
	{
		using namespace GeneratorSourceParameterStorePrivate;

		return RemoveStaleParameters(CollectAvailableParameters(Sound));
	}

	void FGeneratorSourceParameterStore::RepopulateInterfaceParameterMetadata(const USoundBase* Sound)
	{
		using namespace GeneratorSourceParameterStorePrivate;

		// ParameterName persists in serialized data, so this pass refreshes the transient
		// metadata fields (DisplayName / Description / SortOrderIndex / ParameterGroup) and
		// re-resolves ObjectDataType against the Sound's current interface surface.
		const TMap<FName, FAvailableSourceParameter> Available = CollectAvailableParameters(Sound);

		TMap<FName, FSourceParameterInfo> Refreshed = GetParameterInfo();
		for (TPair<FName, FSourceParameterInfo>& Pair : Refreshed)
		{
			if (const FAvailableSourceParameter* Match = Available.Find(Pair.Key))
			{
				Pair.Value.ObjectDataType = Match->Info.ObjectDataType;
				Pair.Value.ParameterGroup = Match->Info.ParameterGroup;
				Pair.Value.DisplayName = Match->Info.DisplayName;
				Pair.Value.Description = Match->Info.Description;
				Pair.Value.SortOrderIndex = Match->Info.SortOrderIndex;
			}
		}

		SetParameterInfo(MoveTemp(Refreshed));
	}

	bool FGeneratorSourceParameterStore::ResolveDefaultValue(const USoundBase* Sound, FName ParamName, FAudioParameter& OutValue)
	{
		using namespace GeneratorSourceParameterStorePrivate;

		if (ParamName.IsNone())
		{
			return false;
		}

		// 1. Sound asset's live defaults. For MetaSounds, GetAllDefaultParameters returns the
		// graph-input default literals - this lets the MetaSound override the built-in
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
		auto ParamMatchesName = [&OutValue, ParamName](const FAudioParameter& Param)
		{
			if (Param.ParamName == ParamName)
			{
				OutValue = Param;
				return true;
			}

			return false;
		};

		const TArray<FAudioParameter>& DefaultSignature = GetDefaultGeneratorSourceSignature();
		return DefaultSignature.ContainsByPredicate(ParamMatchesName);
	}

	TMap<FName, TArray<FAvailableSourceParameter>> FGeneratorSourceContext::GetAvailableParameters() const
	{
		return SourceParameters.GetAvailableParameters(Sound);
	}

	bool FGeneratorSourceContext::RemoveStaleParameters()
	{
		return SourceParameters.RemoveStaleParameters(Sound);
	}

	void FGeneratorSourceContext::RepopulateInterfaceParameterMetadata()
	{
		SourceParameters.RepopulateInterfaceParameterMetadata(Sound);
	}

	bool FGeneratorSourceContext::ResolveDefaultValue(FName ParamName, FAudioParameter& OutValue) const
	{
		return FGeneratorSourceParameterStore::ResolveDefaultValue(Sound, ParamName, OutValue);
	}

	const FSourceParameterInfo* FGeneratorSourceParameterStore::FindParameterInfo(FName SanitizedBagName) const
	{
		return ParameterInfo.Find(SanitizedBagName);
	}
#endif // WITH_EDITOR

	const FInstancedPropertyBag& FGeneratorSourceParameterStore::GetConstParameters() const
	{
		return Parameters;
	}

#if WITH_EDITOR
	bool FGeneratorSourceParameterStore::AddCustomParameter(FName Name, EPropertyBagPropertyType Type, EPropertyBagContainerType Container, const UObject* ValueTypeObject, FName ObjectDataType)
	{
		if (Name.IsNone() || Type == EPropertyBagPropertyType::None)
		{
			return false;
		}

		const FName SanitizedName = FInstancedPropertyBag::SanitizePropertyName(Name);

		// Refuse a name already in the store rather than replacing it. AddParameter's replace semantics
		// exist for the Sound-driven type reconcile, where dropping a value incompatible with a corrected
		// type is the point; applying them to a hand-authored add would silently discard an authored value
		// and retype the entry.
		if (ParameterInfo.Contains(SanitizedName))
		{
			return false;
		}

		const FPropertyBagPropertyDesc Desc = (Container == EPropertyBagContainerType::Array)
			? FPropertyBagPropertyDesc(SanitizedName, EPropertyBagContainerType::Array, Type, ValueTypeObject)
			: FPropertyBagPropertyDesc(SanitizedName, Type, ValueTypeObject);

		// No ParameterGroup: custom parameters render as flat top-level rows, not under a group header.
		FSourceParameterInfo Info;
		Info.ParameterName = Name;
		Info.ObjectDataType = ObjectDataType;
		Info.DisplayName = FText::FromName(Name);

		// The property bag zero-initializes the entry on add, so a default-constructed FAudioParameter
		// leaves the value at its type's zero (0, false, empty string/array, null object).
		return AddParameter(Name, Info, Desc, FAudioParameter());
	}

	bool FGeneratorSourceParameterStore::AddParameter(FName ParamName, const FSourceParameterInfo& Info, const FPropertyBagPropertyDesc& Desc, const FAudioParameter& DefaultValue)
	{
		using namespace GeneratorSourceParameterStorePrivate;

		if (ParamName.IsNone() || Desc.Name.IsNone() || Desc.ValueType == EPropertyBagPropertyType::None)
		{
			return false;
		}

		// ParameterInfo and the bag are both keyed by the descriptor's sanitized name. Drop any existing
		// entry under this key first so a re-added name fully adopts the new descriptor (type, container,
		// object class) rather than retaining the prior property in place.
		if (ParameterInfo.Contains(Desc.Name))
		{
			Parameters.RemovePropertyByName(Desc.Name);
			ParameterInfo.Remove(Desc.Name);
		}

		TArray<FPropertyBagPropertyDesc> SingleDesc;
		SingleDesc.Add(Desc);
		Parameters.AddProperties(SingleDesc);

		SetDefaultValue(Desc.Name, DefaultValue, Parameters);

		// Stamp ParameterName onto the stored info so the runtime path can recover the
		// Sound asset parameter name from a sanitized bag descriptor at any time.
		FSourceParameterInfo StoredInfo = Info;
		StoredInfo.ParameterName = ParamName;
		ParameterInfo.Add(Desc.Name, MoveTemp(StoredInfo));
		return true;
	}

	TMap<FName, TArray<FAvailableSourceParameter>> FGeneratorSourceParameterStore::GetBuiltInAvailableParameters() const
	{
		using namespace GeneratorSourceParameterStorePrivate;

		TMap<FName, TArray<FAvailableSourceParameter>> Result;

		const TMap<FName, FAvailableSourceParameter> Available = CollectAvailableParameters(nullptr);
		for (const TPair<FName, FAvailableSourceParameter>& Pair : Available)
		{
			if (!ParameterInfo.Contains(Pair.Key))
			{
				Result.FindOrAdd(Pair.Value.Info.ParameterGroup).Add(Pair.Value);
			}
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

	TArray<FSubsonicObjectParameterType> FGeneratorSourceParameterStore::GetObjectParameterTypes()
	{
		using namespace GeneratorSourceParameterStorePrivate;
		using namespace Metasound::Frontend;

		TArray<FSubsonicObjectParameterType> Result;
		IDataTypeRegistry::Get().IterateDataTypeInfo([&Result](const FDataTypeRegistryInfo& Info)
		{
			if (!IsAuthorableObjectParameterType(Info))
			{
				return;
			}

			FSubsonicObjectParameterType Type;
			Type.DataType = Info.DataTypeName;
			Type.ValueClass = Info.ProxyGeneratorClass;
			Type.DisplayName = Info.DataTypeDisplayText.IsEmpty()
				? FText::FromName(Info.DataTypeName)
				: Info.DataTypeDisplayText;
			Result.Add(MoveTemp(Type));
		});

		Result.Sort([](const FSubsonicObjectParameterType& Left, const FSubsonicObjectParameterType& Right)
		{
			return Left.DataType.LexicalLess(Right.DataType);
		});
		return Result;
	}

	FInstancedPropertyBag& FGeneratorSourceParameterStore::GetParameters()
	{
		return Parameters;
	}

	FName FGeneratorSourceParameterStore::GetParametersPropertyName()
	{
		return GET_MEMBER_NAME_CHECKED(FGeneratorSourceParameterStore, Parameters);
	}

	bool FGeneratorSourceParameterStore::IsBuiltInParameterName(FName Name)
	{
		using namespace GeneratorSourceParameterStorePrivate;

		if (Name.IsNone())
		{
			return false;
		}

		auto MatchesName = [Name](const FAudioParameter& Param)
		{
			return Param.ParamName == Name;
		};
		return GetDefaultGeneratorSourceSignature().ContainsByPredicate(MatchesName);
	}

	bool FGeneratorSourceParameterStore::IsExplicitObjectDataType(FName ObjectDataType)
	{
		using namespace Metasound::Frontend;

		FDataTypeRegistryInfo Info;
		return !ObjectDataType.IsNone()
			&& IDataTypeRegistry::Get().GetDataTypeInfo(ObjectDataType, Info)
			&& Info.ProxyGeneratorClass != nullptr
			&& Info.bIsExplicit;
	}

	bool FGeneratorSourceParameterStore::IsObjectParameterClassSupported(const UClass* Candidate)
	{
		using namespace GeneratorSourceParameterStorePrivate;
		using namespace Metasound::Frontend;

		if (Candidate)
		{
			FDataTypeRegistryInfo Info;
			return IDataTypeRegistry::Get().GetDataTypeInfo(const_cast<UClass*>(Candidate), Info)
				&& IsAuthorableObjectParameterType(Info);
		}

		return false;
	}

	bool FGeneratorSourceParameterStore::RemoveParameter(FName SanitizedBagName)
	{
		if (ParameterInfo.Contains(SanitizedBagName))
		{
			Parameters.RemovePropertyByName(SanitizedBagName);
			ParameterInfo.Remove(SanitizedBagName);
			return true;
		}

		return false;
	}
#endif // WITH_EDITOR

	const TMap<FName, FSourceParameterInfo>& FGeneratorSourceParameterStore::GetParameterInfo() const
	{
		return ParameterInfo;
	}

	bool FGeneratorSourceParameterStore::HasParameter(FName SanitizedBagName) const
	{
		const UPropertyBag* BagStruct = Parameters.GetPropertyBagStruct();
		return BagStruct != nullptr && BagStruct->FindPropertyDescByName(SanitizedBagName) != nullptr;
	}

	bool FGeneratorSourceParameterStore::IsEmpty() const
	{
		return Parameters.GetNumPropertiesInBag() == 0;
	}

	void FGeneratorSourceParameterStore::MergeInto(FGeneratorSourceParameterStore& OutStore) const
	{
		if (const UPropertyBag* BagStruct = Parameters.GetPropertyBagStruct())
		{
			if (const TConstArrayView<FPropertyBagPropertyDesc> Descs = BagStruct->GetPropertyDescs(); !Descs.IsEmpty())
			{
				OutStore.Parameters.AddProperties(Descs);
				OutStore.Parameters.CopyMatchingValuesByName(Parameters);

				OutStore.ParameterInfo.Append(ParameterInfo);
			}
		}
	}

	void FGeneratorSourceParameterStore::SetParameterInfo(TMap<FName, FSourceParameterInfo> NewInfo)
	{
		ParameterInfo = MoveTemp(NewInfo);
	}
} // namespace UE::Subsonic
