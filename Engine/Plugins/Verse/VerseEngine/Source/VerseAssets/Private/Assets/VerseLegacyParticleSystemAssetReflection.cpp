// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/VerseLegacyParticleSystemAssetReflection.h"

#include "Colors/VerseColor.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInterface.h"
#include "SpatialMath/Vector2_Deprecated.h"
#include "SpatialMath/Vector3.h"
#include "SpatialMath/Vector3_Deprecated.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Parser/ReservedSymbols.h"
#include "ULangUEUtils.h"
#include "VerseVM/VVMNames.h"
#include "VerseAssetsConfig.h"
#include "VerseAssetReflection.h"

#include "NiagaraConstants.h"
#include "NiagaraConstants.h"
#include "NiagaraSystem.h"
#include "NiagaraModule.h"
#include "NiagaraDataInterfaceArrayInt.h"
#include "NiagaraDataInterfaceArrayFloat.h"
#include "NiagaraRuntimeTypeUtilities.h"
#include "DataInterface/NiagaraDataInterfacePropertyInterface.h"
#include "INiagaraVerseReflectionUtilities.h"

#include "VerseParticleReflectionUtils.h"

#define LOCTEXT_NAMESPACE "VerseParticleSystemAssetReflection"

namespace verse::ParticleReflection
{
#if WITH_VERSE_COMPILER
namespace ParticleSystemAssetReflectionPrivate
{
	////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	// Misc helper functions (should be shared)
	static uLang::CUTF8String IndentString(int32 IndentAmount)
	{
		return TCHAR_TO_UTF8(*FString::ChrN(IndentAmount * 4, ' '));
	}

	static void AddReplicationDependencies(Verse::AssetReflection::FInstancedAssetReflectionOutput& Output)
	{
		Output.UsingPaths.FindOrAdd("/Verse.org/Temporary/EpicGamesRestricted/Network");
		Output.DependencyPackages.FindOrAdd("EpicGamesEngineRestricted/EpicGamesEngineRestricted");
	}

	static void AddParameterCollectionDependencies(Verse::AssetReflection::FInstancedAssetReflectionOutput& Output)
	{
		Output.UsingPaths.FindOrAdd("/Verse.org/ParameterCollections");
		Output.DependencyPackages.FindOrAdd("VerseEngine/VerseParameterCollections");
	}

	static void AddAssetSceneGraphDependencies(Verse::AssetReflection::FInstancedAssetReflectionOutput& Output)
	{
		Output.UsingPaths.FindOrAdd("/Verse.org/Simulation");
		Output.DependencyPackages.FindOrAdd("VerseSimulationMetadata/VerseSimulationMetadata");
	}

	static void AssetSceneGraphDependencies(Verse::AssetReflection::FInstancedAssetReflectionOutput& Output)
	{
		Output.UsingPaths.FindOrAdd("/Verse.org/SceneGraph");
		Output.DependencyPackages.FindOrAdd("EntityFramework/Component");
	}

	static void AddGetterSetterDependencies(Verse::AssetReflection::FInstancedAssetReflectionOutput& Output)
	{
		Output.UsingPaths.FindOrAdd("/Verse.org/Native");
		Output.DependencyPackages.FindOrAdd("Verse/Verse");
	}

	struct FPropertyInterfaceHelper
	{
		struct FInterfaceReference
		{
			FName	Name;
			FName	Path;
			FName	Package;

			TArray<FNiagaraVariableBase> UsedVariables;
		};

		explicit FPropertyInterfaceHelper(UNiagaraSystem* NiagaraSystem, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output)
		{
			ClassInheritanceString.Append("particle_system_component");

			FNiagaraUserRedirectionParameterStore& UserParameterStore = NiagaraSystem->GetExposedParameters();
			for (UNiagaraDataInterface* DataInterface : UserParameterStore.GetDataInterfaces())
			{
				UNiagaraDataInterfacePropertyInterface* PropertyInterfaceDI = Cast<UNiagaraDataInterfacePropertyInterface>(DataInterface);
				if (PropertyInterfaceDI == nullptr || PropertyInterfaceDI->HasValidReference() == false)
				{
					continue;
				}

				FInterfaceReference& Interface = FindOrAddInterface(PropertyInterfaceDI, Output);
				for (const FNiagaraVariableBase& Variable : PropertyInterfaceDI->FindUsedVariables(NiagaraSystem))
				{
					Interface.UsedVariables.AddUnique(Variable);
				}
			}

		}

		void WriteInterfaceVariables(uLang::CUTF8StringBuilder& ClassStringBuilder, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output, const Verse::FIndent& Indent, const TSharedPtr<FVerseParticleReflectionUtils>& VerseParticleReflectionUtils) const
		{
			for (const FInterfaceReference& InterfaceReference : Interfaces)
			{
				if (InterfaceReference.UsedVariables.Num() == 0)
				{
					continue;
				}

				TArray<FVerseParticleReflectionUtils::FConvertedVariable> InterfaceVariables;
				for (const FNiagaraVariableBase& Variable : InterfaceReference.UsedVariables)
				{
					//-TODO: We don't support these currently
					if (Variable.IsDataInterface() || Variable.IsUObject())
					{
						continue;
					}

					TOptional<FVerseParticleReflectionUtils::FConvertedVariable> ConvertedVariable = VerseParticleReflectionUtils->TryConvertVariable(FNiagaraVariable(Variable));
					if (ConvertedVariable.IsSet())
					{
						InterfaceVariables.Emplace(ConvertedVariable.GetValue());
					}
				}

				if (InterfaceVariables.Num() == 0)
				{
					continue;
				}

				TSharedRef<FVerseParticleReflectionUtils::FVersePackageInfo> InterfacePackageInfo = MakeShared<FVerseParticleReflectionUtils::FVersePackageInfo>();
				InterfacePackageInfo->VerseUsingPath	= uLang::CUTF8String("%s/%s", *FULangConversionUtils::FNameToULangStr(InterfaceReference.Path), *FULangConversionUtils::FNameToULangStr(InterfaceReference.Name));
				InterfacePackageInfo->VersePackagePath	= FULangConversionUtils::FNameToULangStr(InterfaceReference.Package);

				VerseParticleReflectionUtils->WriteCodeForInterfaceVariables(ClassStringBuilder, Output, Indent, InterfaceVariables, InterfacePackageInfo);
			}
		}

		const uLang::CUTF8StringBuilder& GetClassInheritanceString() const { return ClassInheritanceString; }

	protected:
		FInterfaceReference& FindOrAddInterface(const UNiagaraDataInterfacePropertyInterface* PropertyInterfaceDI, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output)
		{
			for ( FInterfaceReference& Interface : Interfaces )
			{
				if (Interface.Name == PropertyInterfaceDI->InterfaceName &&
					Interface.Path == PropertyInterfaceDI->InterfacePath &&
					Interface.Package == PropertyInterfaceDI->InterfacePackage)
				{
					return Interface;
				}
			}

			FInterfaceReference& NewInterface = Interfaces.AddDefaulted_GetRef();
			NewInterface.Name = PropertyInterfaceDI->InterfaceName;
			NewInterface.Path = PropertyInterfaceDI->InterfacePath;
			NewInterface.Package = PropertyInterfaceDI->InterfacePackage;

			const uLang::CUTF8String InterfaceName = FULangConversionUtils::FNameToULangStr(NewInterface.Name);
			const uLang::CUTF8String InterfaceVersePath = NewInterface.Path.IsNone() ? uLang::CUTF8String() : FULangConversionUtils::FNameToULangStr(NewInterface.Path);
			const uLang::CUTF8String InterfaceDependencyPackage = NewInterface.Package.IsNone() ? uLang::CUTF8String() : FULangConversionUtils::FNameToULangStr(NewInterface.Package);
			ClassInheritanceString.AppendFormat(", (%s:)%s", *InterfaceVersePath, *InterfaceName);

			if (InterfaceDependencyPackage.IsFilled())
			{
				Output.UsingPaths.FindOrAdd(InterfaceVersePath);
				Output.DependencyPackages.FindOrAdd(InterfaceDependencyPackage);
			}

			return NewInterface;
		}

	protected:
		TArray<FInterfaceReference>	Interfaces;
		uLang::CUTF8StringBuilder	ClassInheritanceString;
	};

} //namespace ParticleSystemAssetReflectionPrivate

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FLegacyParticleSystemAssetReflection::FLegacyParticleSystemAssetReflection(const FString& AssetTypeName)
	: Verse::AssetReflection::FInstancedAssetImpl(AssetTypeName)
	, VerseParticleReflectionUtils(MakeShared<FVerseParticleReflectionUtils>())
{
	bCanReflectWithoutSceneGraph = FVerseParticleReflectionUtils::ForceEnableReflection();

#if WITH_EDITOR
	if (INiagaraModule* NiagaraModule = FModuleManager::Get().LoadModulePtr<INiagaraModule>(TEXT("Niagara")))
	{
		NiagaraModule->RegisterVerseReflectionUtilities(VerseParticleReflectionUtils.ToSharedRef());
	}
#endif

	FVerseParticleReflectionUtils::RegisterRuntimeTypeConverters();
}

FLegacyParticleSystemAssetReflection::~FLegacyParticleSystemAssetReflection()
{
#if WITH_EDITOR
	if (INiagaraModule* NiagaraModule = FModuleManager::Get().GetModulePtr<INiagaraModule>(TEXT("Niagara")))
	{
		NiagaraModule->UnregisterVerseReflectionUtilities(VerseParticleReflectionUtils.ToSharedRef());
	}
#endif
}

bool FLegacyParticleSystemAssetReflection::CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const
{
	if (Input.bProjectRequiresInternalAPI)
	{
		return true;
	}

	if (const FVerseAssetConfig* FoundConfig = Input.AssetsConfig.GetAssetConfig(GetAssetTypeName()))
	{
		return FoundConfig->IsAssetAvailableAtUploadedFNVersion(Input.VerseUploadedAtFNVersion);
	}

	return false;
}

void FLegacyParticleSystemAssetReflection::ReflectInstancedAsset(FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input, const FDefinition& AssetDefinition, const FDefinition& ComponentDefinition) const
{
	using namespace ParticleSystemAssetReflectionPrivate;

	TRACE_CPUPROFILER_EVENT_SCOPE(verse::FLegacyParticleSystemAssetReflection::ReflectInstancedAsset);

	// Load / find the Niagara System
	UNiagaraSystem* NiagaraSystem = Input.Asset.LoadObjectChecked<UNiagaraSystem>(TEXT("NiagaraSystem"));
	if (NiagaraSystem == nullptr)
	{
		return;
	}

	const uLang::CUTF8String AssetName = FULangConversionUtils::FNameToULangStr(Input.Asset.Data.AssetName);

	////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	// Get list of exposed variables
	TArray<FVerseParticleReflectionUtils::FConvertedVariable> LooseVariables;

	FNiagaraUserRedirectionParameterStore& UserParameterStore = NiagaraSystem->GetExposedParameters();
	for (FNiagaraVariableBase ExposedVariable : UserParameterStore.ReadParameterVariables())
	{
		ExposedVariable.RemoveRootNamespace(FNiagaraConstants::UserNamespaceString);

		TOptional<FText> ErrorMessage = VerseParticleReflectionUtils->IsValidVariable(ExposedVariable, Input.ReservedWords);
		if (ErrorMessage.IsSet())
		{
			const uLang::CUTF8String VariableString = FULangConversionUtils::FStringToULangStr(ExposedVariable.GetName().ToString());
			const uLang::CUTF8String ErrorString = FULangConversionUtils::FStringToULangStr(ErrorMessage.GetValue().ToString());
			Output.DigestNotes.AppendFormat("\n%s<#> Exposed variable '%s' for particle system '%s' is invalid '%s'.\n", *Input.Indent, *VariableString, *AssetName, *ErrorString);
			continue;
		}

		TOptional<FVerseParticleReflectionUtils::FConvertedVariable> VerseVariable = VerseParticleReflectionUtils->TryConvertVariable(NiagaraSystem->GetExposedParameters(), ExposedVariable);
		if (VerseVariable.IsSet())
		{
		//-TODO: Add more to this list when we have them
		//		 Verse has Public / Internal / Protected / Private / Scoped + epic internal (see AccessLevel.h)
		//		 We will want to consider a construction only idea which is <private> <public>
		//#if WITH_EDITORONLY_DATA
		//	switch (ParameterAccessLevel)
		//	{
		//		case ENiagaraParameterAccessLevel::Public: VerseVariable->VerseAccessSpecifier = "<public>"; break;
		//	}
		//#endif
			LooseVariables.Emplace(VerseVariable.GetValue());
		}
		else
		{
			const uLang::CUTF8String VariableString = FULangConversionUtils::FStringToULangStr(ExposedVariable.GetName().ToString());
			Output.DigestNotes.AppendFormat("\n%s<#> Exposed variable '%s' for particle system '%s' failed conversion.\n", *Input.Indent, *VariableString, *AssetName);
		}
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	// Code generation
	uLang::CUTF8StringBuilder ClassStringBuilder;

	const uLang::CUTF8String ClassAccessSpecifier = Input.GetAccessSpecifier();

	// Generate the internal asset this is what particle_system will reference
	//		AssetName<epic_internal>:particle_system = MakeAsset(particle_system, "/SomePath/To/Asset.Asset")
	ClassStringBuilder.AppendFormat(
		"%s%s:particle_system := MakeAsset(particle_system, \"%s\")\n",
		*Input.Indent,
		AssetDefinition.GetNameAndAccessAsString(Input).AsCString(),
		TCHAR_TO_UTF8(*Input.Asset.GetObjectPathString())
	);

	// Build the component class definition
	AssetSceneGraphDependencies(Output);

	const FPropertyInterfaceHelper PropertyInterfaceHelper(NiagaraSystem, Output);

	ClassStringBuilder.AppendFormat(
		"%s%s := class<public>(%s):\n",
		*Input.Indent,
		ComponentDefinition.GetNameAndAccessAsString(Input).AsCString(),
		*PropertyInterfaceHelper.GetClassInheritanceString()
	);

	ClassStringBuilder.AppendFormat(
		"%sParticleSystem<override>:particle_system = MakeAsset(particle_system, \"%s\")\n",
		*Input.Indent[1],
		TCHAR_TO_UTF8(*Input.Asset.GetObjectPathString())
	);

	VerseParticleReflectionUtils->WriteCodeForVariables(ClassStringBuilder, Output, Input.Indent[1], LooseVariables);

	PropertyInterfaceHelper.WriteInterfaceVariables(ClassStringBuilder, Output, Input.Indent[1], VerseParticleReflectionUtils);

	// Add dependencies for @editable / @replicated
	if (LooseVariables.Num() > 0)
	{
		ClassStringBuilder.Append("\n");
		AddReplicationDependencies(Output);
		AddAssetSceneGraphDependencies(Output);
	}
	AddGetterSetterDependencies(Output);

	Output.Manifest.Append(ClassStringBuilder);
}

void FLegacyParticleSystemAssetReflection::QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(verse::FLegacyParticleSystemAssetReflection::QueryInstancedAsset);

	FDefinition AssetDefinition{ .Name = Input.Asset.GetAssetName(ESuffix::Asset), .AccessLevel = Input.Asset.GetAccessLevel() };
	FDefinition ComponentDefinition{ .Name = Input.Asset.GetAssetName(ESuffix::None), .AccessLevel = Input.Asset.GetAccessLevel() };

	Output.PreloadAsset(Input.Asset.Data);
	Output.AddFragment(
		{
			MoveTemp(AssetDefinition),
			MoveTemp(ComponentDefinition)
		},
		[this](FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input)
		{
			check(Input.Definitions.Num() == 2);
			const FDefinition& AssetDefinition = Input.Definitions[0];
			const FDefinition& ComponentDefinition = Input.Definitions[1];
			ReflectInstancedAsset(Output, Input, AssetDefinition, ComponentDefinition);
		}
	);
}

Verse::AssetReflection::ERedirectorType FLegacyParticleSystemAssetReflection::GetRedirectorType() const
{
	return ERedirectorType::ClassAlias;
}
#endif //WITH_VERSE_COMPILER

} //namespace verse::ParticleReflection

#undef LOCTEXT_NAMESPACE
