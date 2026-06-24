// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/VerseParticleSystemAssetReflection.h"
#include "Assets/VerseLegacyParticleSystemAssetReflection.h"

#include "AssetRegistry/AssetData.h"
#include "Assets/AssetTypes.h"
#include "HAL/IConsoleManager.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "ULangUEUtils.h"
#include "VerseAssetReflection.h"
#include "VerseAssetReflectionInteropData.h"

#include "NiagaraConstants.h"
#include "NiagaraModule.h"
#include "NiagaraSystem.h"
#include "INiagaraVerseReflectionUtilities.h"

#include "VerseParticleReflectionUtils.h"

#define LOCTEXT_NAMESPACE "VerseParticleSystemAssetReflection"

namespace verse::ParticleReflection
{
#if WITH_VERSE_COMPILER

	bool bParticleReflectionEnableReflection = true;
	FAutoConsoleVariableRef CVarParticleReflectionEnableReflection(
		TEXT("Valkyrie.ParticleReflection.EnableReflection"),
		bParticleReflectionEnableReflection,
		TEXT("Reflect parameterized particle systems in asset digest (true/false)")
	);

	bool bUseCommonParticleReflection = false;
	FAutoConsoleVariableRef CVarUseCommonParticleReflection(
		TEXT("Valkyrie.ParticleReflection.UseCommonReflection"),
		bUseCommonParticleReflection,
		TEXT("false = legacy bespoke reflection, true = common reflection path consuming VCE data"),
		ECVF_ReadOnly
	);

	int32 GEnableVerseClassEditorReflection = 0;
	FAutoConsoleVariableRef CVarEnableVerseClassEditorReflection(
		TEXT("Valkyrie.ParticleReflection.EnableVerseClassEditorReflection"),
		GEnableVerseClassEditorReflection,
		TEXT("When enabled we use the VCE data for reflection rather than scanning exposed parameters\n")
		TEXT("0 - Disabled\n")
		TEXT("1 - Enabled (must pass CanHackPublicAccess check)\n")
		TEXT("2 - Enabled always")
	);

	static bool EnableVerseClassEditorReflection(const Verse::AssetReflection::FRootModule* RootModule)
	{
		return GEnableVerseClassEditorReflection == 2 || (GEnableVerseClassEditorReflection == 1 && RootModule && RootModule->CanHackPublicAccess());
	}

	TSharedRef<Verse::AssetReflection::IInstancedAsset> MakeParticleSystemAssetReflection(const FString& AssetTypeName)
	{
		if (bUseCommonParticleReflection)
		{
			return MakeShared<FParticleSystemAssetReflection>(AssetTypeName);
		}
		return MakeShared<FLegacyParticleSystemAssetReflection>(AssetTypeName);
	}

	FParticleSystemAssetReflection::FParticleSystemAssetReflection(const FString& AssetTypeName)
		: IPropertyReflection::InstancedReflection(AssetTypeName)
		, VerseParticleReflectionUtils(MakeShared<FVerseParticleReflectionUtils>())
	{
		RedirectorType = ERedirectorType::ClassAlias;
		bPreloadAsset = true;

#if WITH_EDITOR
		if (INiagaraModule* NiagaraModule = FModuleManager::Get().LoadModulePtr<INiagaraModule>(TEXT("Niagara")))
		{
			NiagaraModule->RegisterVerseReflectionUtilities(VerseParticleReflectionUtils.ToSharedRef());
		}
#endif

		// Runtime value marshalling, independent of the digest path.
		FVerseParticleReflectionUtils::RegisterRuntimeTypeConverters();
	}

	FParticleSystemAssetReflection::~FParticleSystemAssetReflection()
	{
#if WITH_EDITOR
		if (INiagaraModule* NiagaraModule = FModuleManager::Get().GetModulePtr<INiagaraModule>(TEXT("Niagara")))
		{
			NiagaraModule->UnregisterVerseReflectionUtilities(VerseParticleReflectionUtils.ToSharedRef());
		}
#endif
	}

	bool FParticleSystemAssetReflection::IsReflectionEnabledForAssetClass() const
	{
		return bParticleReflectionEnableReflection;
	}

	const FString& FParticleSystemAssetReflection::GetPropertyAssetClass() const
	{
		static const FString ParticleSystemClass = verse::particle_system::StaticClass()->GetName();
		return ParticleSystemClass;
	}

	void FParticleSystemAssetReflection::GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const
	{
		static TArray<FPropertyConversion> Conversions;
		if (Conversions.IsEmpty())
		{
			Conversions.Add({ TEXT("logic"),   "logic",   "logic" });
			Conversions.Add({ TEXT("int"),     "int",     "int" });
			Conversions.Add({ TEXT("float"),   "float",   "float" });
			Conversions.Add({ TEXT("vector2"), "vector2", "(/UnrealEngine.com/Temporary/SpatialMath:)vector2" });
			Conversions.Add({ TEXT("vector3"), "vector3", "(/Verse.org/SpatialMath:)vector3" });
			Conversions.Add({ TEXT("color"),   "color",   "(/Verse.org/Colors:)color" });
		}
		AvailableConversions.Append(Conversions);
	}

	void FParticleSystemAssetReflection::OptionalTypeRemapping(const FInstancedAssetQueryInput& Input, FTypeRemap& OutTypeRemapper) const
	{
		OutTypeRemapper.InheritedAssetType = "particle_system_component";
	}

	uLang::CUTF8String FParticleSystemAssetReflection::GetAssetDependencyString(const uLang::CUTF8String& ObjectPathString) const
	{
		return uLang::CUTF8String("ParticleSystem<override>:particle_system = MakeAsset(particle_system, \"%s\")", *ObjectPathString);
	}

	Verse::AssetReflection::EMakeAssetType FParticleSystemAssetReflection::GetDefaultMakeAssetType(bool bIsSceneGraphEnabled) const
	{
		return bIsSceneGraphEnabled ? EMakeAssetType::AssetSuffix : EMakeAssetType::OriginalName;
	}

	bool FParticleSystemAssetReflection::GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(verse::ParticleReflection::FParticleSystemAssetReflection::GetVersePropertiesFromObjectProperties);

		UNiagaraSystem* NiagaraSystem = Cast<UNiagaraSystem>(Input.AssetData->GetAsset());
		if (NiagaraSystem == nullptr)
		{
			ensureMsgf(false, TEXT("Particle system %s was not able to load for verse reflection."), *Input.AssetData->AssetName.ToString());
			return false;
		}

		UVerseAssetReflectionInteropData* VerseReflectionData = nullptr;
#if WITH_EDITORONLY_DATA
		if (EnableVerseClassEditorReflection(Input.RootModule))
		{
			VerseReflectionData = Cast<UVerseAssetReflectionInteropData>(NiagaraSystem->TypeContainer);
		}
#endif

		if (VerseReflectionData)
		{
			// VCE path: properties + interfaces come from the interop container.
			VerseReflectionData->GetClassInterfaces(Output.InterfaceReferences);

			auto AssetResolver =
				[this, &Input](const FTopLevelAssetPath& AssetPath, const FString& VerseTypeFullPath) -> FString
				{
					const uLang::CUTF8String VerseRef = GetVerseAssetDeclaration(
						Input,
						AssetPath.ToString(),
						FULangConversionUtils::FStringToULangStr(VerseTypeFullPath));
					return FULangConversionUtils::ULangStrToFString(VerseRef);
				};

			VerseReflectionData->GetReflectionProperties(Output, AssetResolver);
		}
		else
		{
			// Fallback: no VCE data, scan exposed user parameters.
			ReflectExposedParameters(NiagaraSystem, Input, Output);
		}

		// Always emit the component, so scene graph deps are required.
		Output.bRequiresSceneGraphDependencies = true;
		return true;
	}

	void FParticleSystemAssetReflection::ReflectExposedParameters(UNiagaraSystem* NiagaraSystem, const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const
	{
		const uLang::CUTF8String AssetName = FULangConversionUtils::FNameToULangStr(Input.AssetData->AssetName);

		TArray<FVerseParticleReflectionUtils::FConvertedVariable> ArrayVariables;

		FNiagaraUserRedirectionParameterStore& UserParameterStore = NiagaraSystem->GetExposedParameters();
		for (FNiagaraVariableBase ExposedVariable : UserParameterStore.ReadParameterVariables())
		{
			ExposedVariable.RemoveRootNamespace(FNiagaraConstants::UserNamespaceString);

			const uLang::CUTF8String VariableString = FULangConversionUtils::FStringToULangStr(ExposedVariable.GetName().ToString());

			TOptional<FText> ErrorMessage = VerseParticleReflectionUtils->IsValidVariable(ExposedVariable, Input.ReservedWords);
			if (ErrorMessage.IsSet())
			{
				const uLang::CUTF8String ErrorString = FULangConversionUtils::FStringToULangStr(ErrorMessage.GetValue().ToString());
				Output.DigestNotes.AppendFormat("\n%s<#> Exposed variable '%s' for particle system '%s' is invalid '%s'.\n", *Input.Indent, *VariableString, *AssetName, *ErrorString);
				continue;
			}

			TOptional<FVerseParticleReflectionUtils::FConvertedVariable> VerseVariable = VerseParticleReflectionUtils->TryConvertVariable(UserParameterStore, ExposedVariable);
			if (!VerseVariable.IsSet())
			{
				Output.DigestNotes.AppendFormat("\n%s<#> Exposed variable '%s' for particle system '%s' failed conversion.\n", *Input.Indent, *VariableString, *AssetName);
				continue;
			}

			// Arrays carry their own element/field accessors, which the shared field path can't emit;
			// collect them and write a class-body block below.
			if (VerseVariable->IsArray())
			{
				ArrayVariables.Emplace(VerseVariable.GetValue());
				continue;
			}

			FVerseProperty& VerseProperty = Output.ParametersFound.AddDefaulted_GetRef();
			VerseProperty.Type        = VerseVariable->GetVerseType();
			VerseProperty.Name        = VerseVariable->GetVerseName();
			VerseProperty.Value       = VerseVariable->GetVerseValue();
			VerseProperty.Category    = VerseVariable->GetVerseCategory();
			VerseProperty.bIsEditable = true;

			VerseVariable->AppendDependencies(Output.ParametersUsingPaths, Output.ParametersDependencyPackages);
		}

		if (ArrayVariables.Num() > 0)
		{
			uLang::CUTF8StringBuilder ArrayBuilder;
			VerseParticleReflectionUtils->WriteCodeForVariables(ArrayBuilder, Output.ParametersUsingPaths, Output.ParametersDependencyPackages, Input.Indent[1], ArrayVariables);
			Output.ClassBodyBlocks.Add(ArrayBuilder.MoveToString());
			// @editable arrays need the simulation deps; do NOT set bRequiresGetterSetterDependencies,
			// which would emit bUsesGetSetters<override> (particle_system_component has no such member).
			Output.bRequiresSimulationDependencies = true;
		}
	}

#endif //WITH_VERSE_COMPILER

} //namespace verse::ParticleReflection

#undef LOCTEXT_NAMESPACE
