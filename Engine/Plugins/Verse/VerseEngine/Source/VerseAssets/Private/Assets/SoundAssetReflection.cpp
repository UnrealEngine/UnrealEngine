// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/SoundAssetReflection.h"

#include "Assets/AssetTypes.h"
#include "AudioParameter.h"
#include "HAL/IConsoleManager.h"
#include "MetasoundGlobals.h"
#include "MetasoundSource.h"
#include "Sound/SoundBase.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "ULangUEUtils.h"
#include "VerseAssetsConfig.h"
#include "VerseAssetReflection.h"

namespace verse::SoundReflection
{
#if WITH_VERSE_COMPILER
	
	bool bEnableVerseSoundAssetReflectionForAllAssets = true;
	FAutoConsoleVariableRef CVarEnableVerseSoundsAssetReflection(
		TEXT("Valkyrie.EnableVerseSoundAssetReflectionForAllAssets"),
		bEnableVerseSoundAssetReflectionForAllAssets,
		TEXT("Reflect MetaSounds and SoundWaves in the asset digest? (true/false)")
	);
	
	struct FSoundVerseParameter
	{
		FAudioParameter 		AudioParameter;
		uLang::CUTF8String		VerseName;
		uLang::CUTF8String		VerseAccessSpecifier;
		uLang::CUTF8String		VerseValue;
		uLang::CUTF8String		VerseType;
		uLang::CUTF8String		VerseUsingPath;
		uLang::CUTF8String		VersePackagePath;
		bool bIsTrigger = false;
	};
	
	////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	// Misc helper functions (should be shared)

	static FString CleanupVersePath(const FString& InWaveAssetPath, const FString& InWaveAssetName, const FString& InThisAssetPath)
	{
		check(InWaveAssetPath.IsEmpty() == false);
		check(InWaveAssetName.IsEmpty() == false);
		check(InThisAssetPath.IsEmpty() == false);
		
		FString WaveAssetPath = InWaveAssetPath
			.Replace(TEXT("/unrealengine.com"), TEXT(""))
			.Replace(TEXT("/"), TEXT("."));

		FString ThisAssetPath = InThisAssetPath.Replace(TEXT("/"), TEXT("."));

		TArray<FString> WaveAssetPathArray;
		TArray<FString> ThisAssetPathArray;

		WaveAssetPath.ParseIntoArray(WaveAssetPathArray, TEXT("."));
		ThisAssetPath.ParseIntoArray(ThisAssetPathArray, TEXT("."));		

		const int32 NumElementsInWaveAssetPath = WaveAssetPathArray.Num();
		
		int32 i = 0;
		while (i < NumElementsInWaveAssetPath && (WaveAssetPathArray[i] == ThisAssetPathArray[i]))
		{
			++i;
		}

		FString OutString;
 		for (; i < NumElementsInWaveAssetPath - 1; ++i)
		{
			OutString.Append(WaveAssetPathArray[i]);
			if (i < NumElementsInWaveAssetPath - 2)
			{
				OutString.Append(TEXT("."));
			}
		}

		return OutString;
	}
	
	static uLang::CUTF8String GenerateSoundWaveDefaultValue(UObject* InSoundWave, const FString& InThisAssetPath)
	{
		static uLang::CUTF8String WaveAssetDefaultValue = "sound_wave {}";

		if (nullptr == InSoundWave)
		{
			return uLang::CUTF8String("%s # no sound_wave provided", *WaveAssetDefaultValue);
		}

		const FString SoundWaveAssetName = InSoundWave->GetName();
		const FString WaveAssetVersePath = *InSoundWave->GetVersePath();

		// [FORT-815100]
		// note: this is current commented out as a speculative fix. Instead of attempting
		//          to re-use an existing digest entry, just use MakeAsset(...) for now.
		//          (instead of it being a fallback)
		// if (WaveAssetVersePath.IsEmpty())
		// {
			FString ObjPath = InSoundWave->GetPathName();
			if (ObjPath.IsEmpty() == false)
			{
				return uLang::CUTF8String("MakeAsset(sound_wave, \"%s\")", *FULangConversionUtils::FStringToULangStr(*ObjPath));
			}
			
			return uLang::CUTF8String("%s # could not resolve verse path for sound \"%s\"",
				*WaveAssetDefaultValue,
				*FULangConversionUtils::FStringToULangStr(*SoundWaveAssetName)
				);
		// }
		//
		// const FString WaveAssetPath = CleanupVersePath(WaveAssetVersePath, SoundWaveAssetName, InThisAssetPath);
		// uLang::CUTF8String DefaultWaveAssetPath = FULangConversionUtils::FStringToULangStr(*WaveAssetPath);
		//
		// return uLang::CUTF8String("%s_asset", *FULangConversionUtils::FStringToULangStr(*DefaultWaveAssetPath));
	}

	// todo: is this needed?
	static void AddEditableDependencies(Verse::AssetReflection::FInstancedAssetReflectionOutput& Output)
	{
		Output.UsingPaths.FindOrAdd("/Verse.org/Simulation");
		Output.DependencyPackages.FindOrAdd("VerseSimulationMetadata/VerseSimulationMetadata");
	}

	static void AssetSceneGraphDependencies(Verse::AssetReflection::FInstancedAssetReflectionOutput& Output)
	{
		Output.UsingPaths.FindOrAdd("/Verse.org/SceneGraph");
		Output.DependencyPackages.FindOrAdd("EntityFramework/Component");
	}

	static void AddReplicationDependencies(Verse::AssetReflection::FInstancedAssetReflectionOutput& Output)
	{
		Output.UsingPaths.FindOrAdd("/Verse.org/Temporary/EpicGamesRestricted/Network");
		Output.DependencyPackages.FindOrAdd("EpicGamesEngineRestricted/EpicGamesEngineRestricted");
	}
	
	////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

	static TOptional<FSoundVerseParameter> TryConvertVariable(const FAudioParameter& InParameter, const Verse::AssetReflection::FInstancedAssetReflectionInput& Input)
	{
		TOptional<FSoundVerseParameter> OutVariable;
		const uLang::CUTF8String VerseName = FULangConversionUtils::FNameToULangStr(InParameter.ParamName);
		const uLang::CUTF8String VerseAccessSpecifier = "<public>";

		EAudioParameterType InputType = InParameter.ParamType;
	
		switch (InParameter.ParamType)
		{
			case EAudioParameterType::Boolean:
				OutVariable = FSoundVerseParameter
					{
						InParameter,
						VerseName,
						VerseAccessSpecifier,
						InParameter.BoolParam ? "true" : "false",
						"logic",
						"",
						""
					};
				break;
			
			case EAudioParameterType::Integer:
				if (InParameter.TypeName.ToString().StartsWith("Enum:"))
				{
					break; // enums are not currently supported
				}
			
				OutVariable = FSoundVerseParameter
					{
						InParameter,
						VerseName,
						VerseAccessSpecifier,
						uLang::CUTF8String("%d", InParameter.IntParam),
						"int",
						"",
						""
					};
				break;
			
			case EAudioParameterType::Float:
				OutVariable = FSoundVerseParameter
					{
						InParameter,
						VerseName,
						VerseAccessSpecifier,
						uLang::CUTF8String("%f", InParameter.FloatParam),
						"float",
						"",
						""
					};
				break;
		
		case EAudioParameterType::Trigger:
			OutVariable = FSoundVerseParameter
				{
					InParameter,
					VerseName,
					"<private>",
					"",
					"int",
					"",
					"",
					true
				};
			break;
			
			case EAudioParameterType::Object:
				if (InParameter.TypeName == "WaveAsset")
				{
					USoundWave* SoundWavePtr = Cast<USoundWave>(InParameter.ObjectParam.Get());
					const uLang::CUTF8String WaveAssetDefaultValue = GenerateSoundWaveDefaultValue(SoundWavePtr, Input.Asset.GetObjectPathString());
					
					OutVariable = FSoundVerseParameter
						{
							InParameter,
							VerseName,
							VerseAccessSpecifier,
							WaveAssetDefaultValue,
							"sound_wave",
							"",
							""
						};
					
 					break;
				}
				break;
			
			case EAudioParameterType::BooleanArray:
				{
					uLang::CUTF8StringBuilder DefaulBoolsStringBuilder("array:");
					for (const bool& entry : InParameter.ArrayBoolParam)
					{
						DefaulBoolsStringBuilder.AppendFormat("\n%s%s",
							*Input.Indent[2],
							entry? "true" : "false");
					}
				
					OutVariable = FSoundVerseParameter
					{
						InParameter,
						VerseName,
						VerseAccessSpecifier,
						DefaulBoolsStringBuilder.ToStringView(),
						"[]logic",
						"",
						""
					};
				}
				break;
			
			case EAudioParameterType::IntegerArray:
				{
					uLang::CUTF8StringBuilder DefaulBoolsStringBuilder("array:");
					for (const int32& entry : InParameter.ArrayIntParam)
					{
						DefaulBoolsStringBuilder.AppendFormat("\n%s%i",
							*Input.Indent[2],
							entry);
					}
				
					OutVariable = FSoundVerseParameter
					{
						InParameter,
						VerseName,
						VerseAccessSpecifier,
						DefaulBoolsStringBuilder.ToStringView(),
						"[]int",
						"",
						""
					};
				}
				break;
			
			case EAudioParameterType::FloatArray:
				{
					uLang::CUTF8StringBuilder DefaultFloatArrayStringBuilder("array:");
					for (const float& entry : InParameter.ArrayFloatParam)
					{
						DefaultFloatArrayStringBuilder.AppendFormat("\n%s%f",
							*Input.Indent[2],
							entry);
					}
				
					OutVariable = FSoundVerseParameter
					{
						InParameter,
						VerseName,
						VerseAccessSpecifier,
						DefaultFloatArrayStringBuilder.ToStringView(),
						"[]float",
						"",
						""
					};
				}
				break;
			
			case EAudioParameterType::ObjectArray:
				if (InParameter.TypeName == "WaveAsset:Array")
				{
					uLang::CUTF8StringBuilder DefaultWaveArrayStringBuilder;
					
					// build list of sound assets
					DefaultWaveArrayStringBuilder.Append("array:");

					// fill in the default values for the array
					for (int32 i = 0; i < InParameter.ArrayObjectParam.Num(); ++i)
					{
						const bool bIsLastArg = i == (InParameter.ArrayObjectParam.Num() - 1);
						const TObjectPtr<UObject>& WaveAsset = InParameter.ArrayObjectParam[i];
						const uLang::CUTF8String WaveArrayEntry = GenerateSoundWaveDefaultValue(WaveAsset.Get(), Input.Asset.GetObjectPathString());
						
						DefaultWaveArrayStringBuilder.AppendFormat("\n%s%s",
							*Input.Indent[2],
							*WaveArrayEntry
						);
					}
					
					OutVariable = FSoundVerseParameter
					{
						InParameter,
						VerseName,
						VerseAccessSpecifier,
						 DefaultWaveArrayStringBuilder.ToStringView(),
						"[]sound_wave",
						"",
						"",
						false,
					};
				}
				break;
			default:
				return OutVariable;
		}
		
		return OutVariable;
	}

	static const TSet<uLang::CUTF8String>& GetMetaSoundReservedWords()
	{
		static const TSet<uLang::CUTF8String> MetaSoundReservedWords =
		{
			// playable interface
			"Play",
			"AutoPlay",
			"Pause",
			"Stop",
			"GetDuration",
			"GetOnFinishedEvent",
			"GetOnStoppedEvent",
			"GetOnPlayedEvent",
			"GetOnPausedEvent",

			// enableable interface
			"Enable",
			"Enabled",
			"Disable",
			"IsEnabled",

			// component interface
			"Entity",
			"OnInitialized",
			"OnUninitializing",
			"OnAddedToScene",
			"OnRemovingFromScene",
			"OnBeginSimulation",
			"OnEndSimulation",
			"OnInitializingInternal",
			"OnUninitializingInternal",
			"OnAddedToSceneInternal",
			"OnRemovingFromSceneInternal",
			"OnBeginSimulationInternal",
			"OnEndSimulationInternal",
			"IsInitialized",
			"IsInScene",
			"IsSimulating",
			"TickEvents",
			"GetTickEvents",
			"SetTickEvents",
			"OnReceive",
			"GetDiagnostic",

			// sound component
			"InternalMetaSoundAssetPath",
			"LoopsInternal",
			"OnPropertyChangedFromVerse",
			"bWantsImplementation",
			"StartCounter",
			"PlayingInternal",
			"StartCountInternal",
			"LastPlayServerTimeInternal",
			"OnRep_StartCounter",
			"OnRep_Sound",
			"OnRep_Enabled",

			// by-name predicted setter (typed facades are SetPredicts<Name>)
			"SetPredicts",
		};

		return MetaSoundReservedWords;
	}

	static TArray<FSoundVerseParameter> GetExposedVariables(Verse::AssetReflection::FInstancedAssetReflectionOutput& Output, const Verse::AssetReflection::FInstancedAssetReflectionInput& Input, UMetaSoundSource* MetaSoundAsset)
	{
		const TSet<uLang::CUTF8String>& MetaSoundReservedWords = GetMetaSoundReservedWords();

		// Iterate over all the exposed parameters looking for loose Verse variables to add
		TArray<FSoundVerseParameter>	ExposedVariables;
		TArray<FSoundVerseParameter>	DuplicateVariables;
		TArray<FSoundVerseParameter>	InvalidNameVariables;
		TArray<FSoundVerseParameter>	ReservedWordVariables;
		TArray<FSoundVerseParameter>	FailedConversionVariables;
		TArray<FSoundVerseParameter>	PageOverriddenVariables;

		TArray<UMetaSoundSource::FRuntimeInput> SoundInputs = MetaSoundAsset->GatherVerseParameters();

		// Sort the parameters to make sure the order is stable
		SoundInputs.Sort([](const UMetaSoundSource::FRuntimeInput& Lhs, const UMetaSoundSource::FRuntimeInput& Rhs)
			{
				return Lhs.DefaultParameter.ParamName.Compare(Rhs.DefaultParameter.ParamName) < 0;
			}
		);

		for (const UMetaSoundSource::FRuntimeInput& RuntimeInput : SoundInputs)
		{
			const FAudioParameter& Parameter = RuntimeInput.DefaultParameter;
			TOptional<FSoundVerseParameter> VerseVariable = TryConvertVariable(Parameter, Input);

			// Failed to convert?
			if (!VerseVariable.IsSet())
			{
				continue;
			}

			const FString ParamNameString = *VerseVariable->AudioParameter.ParamName.ToString();

			// Variable already exists?
			if (ExposedVariables.ContainsByPredicate([&VerseVariable](const FSoundVerseParameter& Other) { return VerseVariable->VerseName == Other.VerseName; }))
			{
				DuplicateVariables.Emplace(VerseVariable.GetValue());
			}
			// Badly named variable?
			else if (!UE::Core::FVersePath::IsValidIdent(*ParamNameString)
				|| ParamNameString.StartsWith("___")) // reserved for triggers
			{
				InvalidNameVariables.Emplace(VerseVariable.GetValue());
			}
			// Reserved word?
			else if (Input.ReservedWords.Contains(VerseVariable->VerseName) || MetaSoundReservedWords.Contains(VerseVariable->VerseName))
			{
				ReservedWordVariables.Emplace(VerseVariable.GetValue());
			}
#if WITH_EDITORONLY_DATA
			// parameter has a page override
			else if(RuntimeInput.bIsPaged)
			{
				PageOverriddenVariables.Emplace(VerseVariable.GetValue());
			}
#endif // #if WITH_EDITORONLY_DATA
			// success!
			else
			{
				ExposedVariables.Emplace(VerseVariable.GetValue());
			}
		}

		// log warnings (as comments) in the digest for our list of InvalidNameVariables
		uLang::CUTF8StringBuilder FailedVariablesStringBulder;
		const uLang::CUTF8String AssetName = FULangConversionUtils::FNameToULangStr(Input.Asset.Data.AssetName);

		if (!DuplicateVariables.IsEmpty())
		{
			FailedVariablesStringBulder.AppendFormat("\n%s# The following variables were omitted for [%s] because they were a duplicate entry:\n",
				*Input.Indent,
				*AssetName
			);

			for (const FSoundVerseParameter& Param : DuplicateVariables)
			{
				FailedVariablesStringBulder.AppendFormat("%s#  * %s\n", *Input.Indent, *Param.VerseName);
			}
		}

		if (!InvalidNameVariables.IsEmpty())
		{
			FailedVariablesStringBulder.AppendFormat("\n%s# The following variables were omitted for [%s] because they were invalid Verse names:\n",
				*Input.Indent,
				*AssetName
			);

			for (const FSoundVerseParameter& Param : InvalidNameVariables)
			{
				if (Param.VerseName.ToStringView().Contains("."))
				{
					FailedVariablesStringBulder.AppendFormat("%s#  - %s (note: metasound interfaces are not yet supported)\n", *Input.Indent, *Param.VerseName);
				}
				else if (Param.VerseName.ToStringView().Contains(" "))
				{
					FailedVariablesStringBulder.AppendFormat("%s#  - %s (note: spaces are not valid Verse)\n", *Input.Indent, *Param.VerseName);
				}
				else
				{
					FailedVariablesStringBulder.AppendFormat("%s#  - %s\n", *Input.Indent, *Param.VerseName);
				}
			}
		}

		if (!ReservedWordVariables.IsEmpty())
		{
			FailedVariablesStringBulder.AppendFormat("\n%s# The following variables were omitted for [%s] because they are reserved words:\n",
				*Input.Indent,
				*AssetName
			);

			for (const FSoundVerseParameter& Param : ReservedWordVariables)
			{
				FailedVariablesStringBulder.AppendFormat("%s#  - %s\n", *Input.Indent, *Param.VerseName);
			}
		}

		if (!FailedVariablesStringBulder.IsEmpty())
		{
			Output.Manifest.Append(FailedVariablesStringBulder);
		}

		if (!PageOverriddenVariables.IsEmpty())
		{
			FailedVariablesStringBulder.AppendFormat("\n%s# The following variables were omitted for [%s] because the default values are overriden by MetaSound Pages):\n",
				*Input.Indent,
				*AssetName
			);
		}

		return ExposedVariables;
	}

	static void BuildDigestForMetaSound(Verse::AssetReflection::FInstancedAssetReflectionOutput& Output, const Verse::AssetReflection::FInstancedAssetReflectionInput& Input, const Verse::AssetReflection::FDefinition& Definition)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(verse::SoundAssetReflection::BuildDigestForMetaSound);

		// For redirected types, this load will probably fail
		UMetaSoundSource* MetaSoundAsset = Input.Asset.LoadObject<UMetaSoundSource>();
		if (MetaSoundAsset == nullptr)
		{
			return;
		}

#if WITH_EDITORONLY_DATA
		if (!Metasound::CanEverExecuteGraph())
		{
			using namespace Metasound::Frontend;
			// If we are not able to execute the metasound, avoid overhead of preparing
			// the MetaSound for execution.
			FMetaSoundAssetCookOptions CookOptions{ .bStripUnusedPages = true, .PagesToTarget = TArray<FGuid>({DefaultPageID}), .PageOrder = TArray<FGuid>({DefaultPageID}) };
			MetaSoundAsset->UpdateAndRegisterForSerialization(CookOptions);
		}
		else
#endif // WITH_EDITORONLY_DATA
		{
			MetaSoundAsset->InitResources();
		}

		TArray<FSoundVerseParameter> ExposedVariables = GetExposedVariables(Output, Input, MetaSoundAsset);

		// Build the digest class
		uLang::CUTF8StringBuilder ClassStringBuilder;
		
		uLang::CUTF8StringBuilder OnInitializedStringBuilder;
		bool bImplementsOnInitialized = false;
		OnInitializedStringBuilder.AppendFormat("%sOnInitialized<override>():void=\n%s(super:)OnInitialized()\n",
			*Input.Indent[1],
			*Input.Indent[2]
			);

		uLang::CUTF8StringBuilder OnUninitializingStringBuilder;
		bool bImplementsOnUninitializing = false;
		OnUninitializingStringBuilder.AppendFormat("%sOnUninitializing<override>():void=\n%s(super:)OnUninitializing()\n",
			*Input.Indent[1],
			*Input.Indent[2]
	);

		const uLang::CUTF8String FullPath = Input.GetFullPath();

		AssetSceneGraphDependencies(Output);

		// Build the asset component class definition
		{
			// For some projects, force <public> on the identifier regardless of the <epic_internal> metasound
			// base type, which would otherwise dominate via CombineAccessLevels and produce a scoped identifier
			// even for explicitly Public assets. CanHackPublicAccess gates this to those projects only.
			// QueryInstancedAsset uses GetAccessLevelNoInternal() so Definition.AccessLevel is already Scoped
			// for non-gated projects, preserving the pre-existing behavior there.
			const uLang::CUTF8String IdentifierAccess =
				(Input.RootModule && Input.RootModule->CanHackPublicAccess())
				? Input.GetAccessSpecifier(Verse::AssetReflection::EAccessLevel::Public)
				: Input.GetAccessSpecifier(Definition.AccessLevel);

			ClassStringBuilder.AppendFormat(
				"\n%s%s%s := class<final><public>(sound_component):\n",
				*Input.Indent,
				TCHAR_TO_UTF8(*Definition.Name),
				*IdentifierAccess
			);

			// exposed names, for detecting facade collisions below
			TSet<FString> ExposedVerseNames;
			ExposedVerseNames.Reserve(ExposedVariables.Num());
			for (const FSoundVerseParameter& ExposedVariable : ExposedVariables)
			{
				ExposedVerseNames.Emplace(UTF8_TO_TCHAR(*ExposedVariable.VerseName));
			}

			// generate variable asset code
			for (const FSoundVerseParameter& ExposedVariable : ExposedVariables)
				{
					if (ExposedVariable.bIsTrigger == false)
					{
						ClassStringBuilder.AppendFormat("%s@editable\n", *Input.Indent[1]);
						
						ClassStringBuilder.AppendFormat("%s@replicated(\"RepNotify=___PropertyInterface_On_%s_Changed\")\n", *Input.Indent[1], *ExposedVariable.VerseName);
						ClassStringBuilder.AppendFormat("%svar %s%s:%s = %s\n\n",
							*Input.Indent[1],
							*ExposedVariable.VerseName,
							*ExposedVariable.VerseAccessSpecifier,
							*ExposedVariable.VerseType,
							*ExposedVariable.VerseValue
						);

						// Typed predicted-setter facade over by-name SetPredicts. Scalar, internal only.
						if (Input.bProjectRequiresInternalAPI
							&& (ExposedVariable.VerseType == "float"
								|| ExposedVariable.VerseType == "int"
								|| ExposedVariable.VerseType == "logic"))
						{
							// Guard against a sibling variable named like this facade's method
							// (SetPredicts<Name>) or its parameter (New<Name>); either would make the
							// digest fail to compile. Skip the facade; by-name SetPredicts still works.
							const FString FacadeMethod = FString::Printf(TEXT("SetPredicts%s"), UTF8_TO_TCHAR(*ExposedVariable.VerseName));
							const FString FacadeParam = FString::Printf(TEXT("New%s"), UTF8_TO_TCHAR(*ExposedVariable.VerseName));

							if (ExposedVerseNames.Contains(FacadeMethod) || ExposedVerseNames.Contains(FacadeParam))
							{
								ClassStringBuilder.AppendFormat("%s# SetPredicts%s facade omitted: name collides with another exposed variable\n\n",
									*Input.Indent[1],
									*ExposedVariable.VerseName
								);
							}
							else
							{
								ClassStringBuilder.AppendFormat("%sSetPredicts%s<epic_internal>(New%s:%s)<predicts><transacts>:void = SetPredicts(\"%s\", New%s)\n\n",
									*Input.Indent[1],
									*ExposedVariable.VerseName,
									*ExposedVariable.VerseName,
									*ExposedVariable.VerseType,
									*ExposedVariable.VerseName,
									*ExposedVariable.VerseName
								);
							}
						}
					}
					else // bIsTrigger == true
					{
						Output.DependencyPackages.FindOrAdd("EntityFramework/Entity");

						ClassStringBuilder.AppendFormat("%s@replicated(\"RepNotify=___PropertyInterface_On____%s_Changed\")\n", *Input.Indent[1], *ExposedVariable.VerseName);
						ClassStringBuilder.AppendFormat("%svar ___%s%s:%s = 0\n\n",
							*Input.Indent[1],		
							*ExposedVariable.VerseName,
							*ExposedVariable.VerseAccessSpecifier,
							*ExposedVariable.VerseType
						);

						ClassStringBuilder.AppendFormat("%s%s<epic_internal>()<transacts>:void = set ___%s += 1\n\n",
							*Input.Indent[1],		
							*ExposedVariable.VerseName,
							*ExposedVariable.VerseName
						);
					}

					if (!ExposedVariable.VerseUsingPath.IsEmpty())
					{
						Output.UsingPaths.FindOrAdd(ExposedVariable.VerseUsingPath);
					}
					
					if (!ExposedVariable.VersePackagePath.IsEmpty())
					{
						Output.DependencyPackages.FindOrAdd(ExposedVariable.VersePackagePath);
					}	
				}
			
			// Add dependencies for @editable / @replicated
			if (ExposedVariables.Num() > 0)
			{
				AddReplicationDependencies(Output);
				AddEditableDependencies(Output);
			}
		}

		Output.Manifest.Append("\n");
		Output.Manifest.Append(ClassStringBuilder);
		
		if (bImplementsOnInitialized)
		{
			Output.Manifest.Append(OnInitializedStringBuilder);
		}
		
		if (bImplementsOnUninitializing)
		{
			Output.Manifest.Append(OnUninitializingStringBuilder);
		}
		
		// add internal asset path 
		Output.Manifest.AppendFormat(
			"%sInternalMetaSoundAssetPath<override>:metasound = MakeAsset(metasound, \"%s\")\n",
			*Input.Indent[1],
			TCHAR_TO_UTF8(*Input.Asset.GetObjectPathString())
		);

		// A dedicated server never loads the sound, so the class carries whether it loops for the component to read there.
		if (MetaSoundAsset->IsLooping())
		{
			Output.Manifest.AppendFormat("%sLoopsInternal<override>:logic = true\n", *Input.Indent[1]);
		}

		Output.Manifest.Append("\n");

	}

	static void BuildDigestForSoundWave(Verse::AssetReflection::FInstancedAssetReflectionOutput& Output, const Verse::AssetReflection::FInstancedAssetReflectionInput& Input, const Verse::AssetReflection::FDefinition& Definition)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(verse::SoundAssetReflection::BuildDigestForSoundWave);

		uLang::CUTF8StringBuilder ClassStringBuilder;

		AssetSceneGraphDependencies(Output);

		// Build the asset class definition
		{
			ClassStringBuilder.AppendFormat(	
				"%s%s%s:sound_wave = MakeAsset(sound_wave, \"%s\")\n",
				*Input.Indent,
				TCHAR_TO_UTF8(*Definition.Name),
				//*Input.GetAccessSpecifier(Definition.AccessLevel),
				*Input.GetAccessSpecifier(Verse::AssetReflection::EAccessLevel::Public), // The existing code does this wrong...
				TCHAR_TO_UTF8(*Input.Asset.GetObjectPathString())
			);
		}

		Output.Manifest.Append(ClassStringBuilder);
	}
	
	////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

	InstancedReflection::InstancedReflection(const FString& AssetTypeName)
		: Verse::AssetReflection::FInstancedAssetImpl(AssetTypeName)
	{
		if (AssetTypeName == TEXT("Assets_metasound"))
		{
			SoundType = ESoundType::Metasound;
		}
		else if (AssetTypeName == TEXT("Assets_sound_wave"))
		{
			SoundType = ESoundType::SoundWave;
		}
		else
		{
			checkNoEntry();
		}
	}


	void InstancedReflection::QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(verse::SoundAssetReflection::QueryInstancedAsset);

		switch (SoundType)
		{
		case ESoundType::Metasound:
		{
			Output.PreloadAsset(Input.Asset.Data);
			Output.AddFragment(
				FDefinition{ .Name = Input.Asset.GetAssetName(ESuffix::None), .AccessLevel = Input.Asset.GetAccessLevelNoInternal() },
				[](FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input)
				{
					check(Input.Definitions.Num() == 1);
					const FDefinition& Definition = Input.Definitions[0];
					BuildDigestForMetaSound(Output, Input, Definition);
				});
			break;
		}

		case ESoundType::SoundWave:
		{
			// Build the digest class
			Output.AddFragment(
				FDefinition{ .Name = Input.Asset.GetAssetName(ESuffix::Asset), .AccessLevel = Input.Asset.GetAccessLevel() },
				[](FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input)
				{
					check(Input.Definitions.Num() == 1);
					const FDefinition& Definition = Input.Definitions[0];
					BuildDigestForSoundWave(Output, Input, Definition);
				});
			break;
		}

		default:
			checkNoEntry();
		}
	}

	bool InstancedReflection::CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const
	{
		static const FString SoundWaveAssetClass = verse::sound_wave::StaticClass()->GetName();
		static const FString MetaSoundAssetClass = verse::metasound::StaticClass()->GetName();

		// todo: see if this asset opts-in to parameterization
		if (!bEnableVerseSoundAssetReflectionForAllAssets)
		{
			return false;
		}
		
		if (Input.bProjectRequiresInternalAPI)
		{
			return true;
		}
		
		switch (SoundType)
		{
		case ESoundType::Metasound:
			if (const FVerseAssetConfig* MetasoundFoundConfig = Input.AssetsConfig.GetAssetConfig(MetaSoundAssetClass))
			{
				if (MetasoundFoundConfig->IsAssetAvailableAtUploadedFNVersion(Input.VerseUploadedAtFNVersion))
				{
					return true;
				}
			}
			break;

		case ESoundType::SoundWave:
			if (const FVerseAssetConfig* SoundWaveFoundConfig = Input.AssetsConfig.GetAssetConfig(SoundWaveAssetClass))
			{
				if (SoundWaveFoundConfig->IsAssetAvailableAtUploadedFNVersion(Input.VerseUploadedAtFNVersion))
				{
					return true;
				}
			}
			break;

		default:
			checkNoEntry();
		}

		return false;
	}

	void InstancedReflection::AddRedirectorFragments(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const
	{
		switch (SoundType)
		{
		case ESoundType::Metasound:
			Output.AddRedirectorAliasFragment();
			break;
		case ESoundType::SoundWave:
			Output.AddAssetRedirectorAliasFragment();
			break;
		default:
			checkNoEntry();
		}
	}
#endif // #if WITH_VERSE_COMPILER
} //namespace verse::SoundReflection
