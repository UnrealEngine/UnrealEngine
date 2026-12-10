// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicSourceParameterEdits.h"

#include "AudioParameter.h"
#include "Sound/SoundWave.h"
#include "SubsonicGeneratorSourceParameterStore.h"

#define LOCTEXT_NAMESPACE "SubsonicSourceParameterEdits"

namespace UE::Subsonic::Editor::SourceParameterEdits
{
	TSet<FName> ParseHiddenParameterNames(const FString& HiddenMetadata)
	{
		TSet<FName> Hidden;
		TArray<FString> HiddenNames;
		HiddenMetadata.ParseIntoArray(HiddenNames, TEXT(","));
		Hidden.Reserve(HiddenNames.Num());
		for (const FString& HiddenName : HiddenNames)
		{
			Hidden.Add(FName(*HiddenName.TrimStartAndEnd()));
		}
		return Hidden;
	}

	TMap<FName, TArray<FAvailableSourceParameter>> GetCandidates(const FGeneratorSourceParameterStore& Store, const FStoreSound& Sound, const TSet<FName>& Hidden)
	{
		TMap<FName, TArray<FAvailableSourceParameter>> Available = Sound.bIsContextStore
			? Store.GetAvailableParameters(Sound.Sound)
			: Store.GetBuiltInAvailableParameters();
		return FilterHidden(MoveTemp(Available), Hidden);
	}

	TMap<FName, TArray<FAvailableSourceParameter>> FilterHidden(TMap<FName, TArray<FAvailableSourceParameter>> Available, const TSet<FName>& Hidden)
	{
		if (Hidden.IsEmpty())
		{
			return Available;
		}

		for (TMap<FName, TArray<FAvailableSourceParameter>>::TIterator GroupIt = Available.CreateIterator(); GroupIt; ++GroupIt)
		{
			GroupIt->Value.RemoveAll([&Hidden](const FAvailableSourceParameter& Candidate)
			{
				return Hidden.Contains(Candidate.Info.ParameterName);
			});

			if (GroupIt->Value.IsEmpty())
			{
				GroupIt.RemoveCurrent();
			}
		}
		return Available;
	}

	bool SetParameter(FGeneratorSourceParameterStore& Store, const FStoreSound& Sound, FName ParamName)
	{
		// Every candidate, hidden ones included; the caller refuses a hidden one.
		const TMap<FName, TArray<FAvailableSourceParameter>> Available = GetCandidates(Store, Sound, TSet<FName>());
		const FAvailableSourceParameter* Found = nullptr;
		for (const TPair<FName, TArray<FAvailableSourceParameter>>& Pair : Available)
		{
			Found = Pair.Value.FindByPredicate([ParamName](const FAvailableSourceParameter& Entry) { return Entry.Info.ParameterName == ParamName; });
			if (Found)
			{
				break;
			}
		}

		if (!Found)
		{
			return false;
		}

		// A context store prefers the sound's live default, and falls back to the candidate's, which a bare store always takes.
		FAudioParameter DefaultValue;
		const bool bResolved = Sound.bIsContextStore && FGeneratorSourceParameterStore::ResolveDefaultValue(Sound.Sound, ParamName, DefaultValue);
		if (!bResolved)
		{
			DefaultValue = Found->InitValue;
		}
		return Store.AddParameter(ParamName, Found->Info, Found->BagDesc, DefaultValue);
	}

	TConstArrayView<EPropertyBagPropertyType> GetCustomScalarTypes()
	{
		static const EPropertyBagPropertyType CustomScalarTypes[] =
		{
			EPropertyBagPropertyType::Float,
			EPropertyBagPropertyType::Int32,
			EPropertyBagPropertyType::Bool,
			EPropertyBagPropertyType::String
		};
		return CustomScalarTypes;
	}

	FText GetCustomParameterNameError(const FGeneratorSourceParameterStore& Store, const FString& Text, const TSet<FName>& Hidden)
	{
		const FString Trimmed = Text.TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			return FText::GetEmpty();
		}

		// FName folds "None" to NAME_None, which every downstream guard reads as "no name supplied", so the
		// add would refuse it with no visible reason.
		const FName ParamName(*Trimmed);
		if (ParamName.IsNone())
		{
			return FText::Format(LOCTEXT("CustomNameReserved", "'{0}' is a reserved name and cannot be used for a parameter."), FText::FromString(Trimmed));
		}

		// A name the owning property withholds is off-limits to the free-form flow as well. Filtering only
		// the candidate menu would leave "HiddenSourceParameters" advisory: the same parameter could be
		// authored by hand and would reach the sound identically at runtime.
		if (Hidden.Contains(ParamName))
		{
			return FText::Format(LOCTEXT("CustomNameHidden", "'{0}' is not available on this action."), FText::FromName(ParamName));
		}

		// Built-ins carry group, sort-order, and description metadata the free-form flow cannot supply, so
		// authoring one by hand would produce a mis-grouped duplicate of a parameter the list already offers.
		if (FGeneratorSourceParameterStore::IsBuiltInParameterName(ParamName))
		{
			return FText::Format(LOCTEXT("CustomNameBuiltIn", "'{0}' is a built-in parameter. Add it from the parameter list instead."), FText::FromName(ParamName));
		}

		const FName SanitizedName = FInstancedPropertyBag::SanitizePropertyName(ParamName);
		if (Store.FindParameterInfo(SanitizedName) != nullptr)
		{
			return FText::Format(LOCTEXT("CustomNameInUse", "'{0}' is already set. Remove it first to change its type."), FText::FromName(ParamName));
		}
		return FText::GetEmpty();
	}

	bool AddCustomParameter(FGeneratorSourceParameterStore& Store, FName ParamName, EPropertyBagPropertyType Type, EPropertyBagContainerType Container, const UObject* ValueTypeObject, FName ObjectDataType)
	{
		return Store.AddCustomParameter(ParamName, Type, Container, ValueTypeObject, ObjectDataType);
	}

	bool RemoveParameter(FGeneratorSourceParameterStore& Store, FName SanitizedBagName)
	{
		return Store.RemoveParameter(SanitizedBagName);
	}
} // namespace UE::Subsonic::Editor::SourceParameterEdits

#undef LOCTEXT_NAMESPACE
