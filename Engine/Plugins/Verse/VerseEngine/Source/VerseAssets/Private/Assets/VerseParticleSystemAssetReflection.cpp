// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/VerseParticleSystemAssetReflection.h"

#include "Colors/VerseColor.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInterface.h"
#include "SpatialMath/Vector2.h"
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
	enum class EDigestGenerationMode
	{
		None,
		Assets,
		Components,
		ComponentsAndAssets,

		MinValue = None,
		MaxValue = ComponentsAndAssets,
	};

	int32 GDigestGenerationMode = (int32)EDigestGenerationMode::ComponentsAndAssets;
	FAutoConsoleVariableRef CVarDigestGenerationMode(
		TEXT("Valkyrie.ParticleReflection.DigestGenerationMode"),
		GDigestGenerationMode,
		TEXT("How we should generate the digest for particle systems\n")
		TEXT("0 = Disabled\n")
		TEXT("1 = Reflect as particle_system (no parameters)\n")
		TEXT("2 = Reflect as particle_system_compoonent (with parameters)\n")
		TEXT("3 = Reflect as particle_system (no parameters) and particle_system_compoonent (with parameters), component will be post-fixed with _component\n"),
		ECVF_ReadOnly
	);

	static EDigestGenerationMode GetDigestGenerationMode()
	{
		return FMath::Clamp(EDigestGenerationMode(GDigestGenerationMode), EDigestGenerationMode::MinValue, EDigestGenerationMode::MaxValue);
	}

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

	void CopyVerseVector2ToNiagara(const void* FromPointer, void* ToPointer)
	{
		verse::vector2 FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const FVector2f ToValue = FVector2f(verse::SpatialMath::ToFVector2D(FromValue));
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

	void CopyNiagaraToVerseVector2(const void* FromPointer, void* ToPointer)
	{
		FVector2f FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const verse::vector2 ToValue = verse::SpatialMath::ToVector2(FVector2D(FromValue));
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

	void CopyVerseVector3ToNiagara(const void* FromPointer, void* ToPointer)
	{
		verse::vector3 FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const FVector3f ToValue = FVector3f(verse::SpatialMath::ToFVector(FromValue));
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

	void CopyNiagaraToVerseVector3(const void* FromPointer, void* ToPointer)
	{
		FVector3f FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const verse::vector3 ToValue = verse::SpatialMath::FromFVector(FVector(FromValue));
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

	void CopyVerseVVector3ToNiagara(const void* FromPointer, void* ToPointer)
	{
		FVVector3 FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const FVector3f ToValue = FVector3f(VerseSpatialMath::ToFVector(FromValue));
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

	void CopyNiagaraToVerseVVector3(const void* FromPointer, void* ToPointer)
	{
		FVector3f FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const FVVector3 ToValue = VerseSpatialMath::FromFVector(FVector(FromValue));
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

	void CopyVerseColorToNiagara(const void* FromPointer, void* ToPointer)
	{
		verse::color FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const FLinearColor ToValue = verse::Colors::ToFLinearColor(FromValue);
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

	void CopyNiagaraToVerseColor(const void* FromPointer, void* ToPointer)
	{
		FLinearColor FromValue;
		FMemory::Memcpy(&FromValue, FromPointer, sizeof(FromValue));

		const verse::color ToValue = verse::Colors::ToColor(FromValue);
		FMemory::Memcpy(ToPointer, &ToValue, sizeof(ToValue));
	}

} //namespace ParticleSystemAssetReflectionPrivate

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FParticleSystemAssetReflection::FParticleSystemAssetReflection(const FString& AssetTypeName)
	: Verse::AssetReflection::FInstancedAssetImpl(AssetTypeName)
	, VerseParticleReflectionUtils(MakeShared<FVerseParticleReflectionUtils>())
{
	using namespace ParticleSystemAssetReflectionPrivate;

	bCanReflectWithoutSceneGraph = FVerseParticleReflectionUtils::ForceEnableReflection();

#if WITH_EDITOR
	if (GetDigestGenerationMode() != EDigestGenerationMode::None)
	{
		if (INiagaraModule* NiagaraModule = FModuleManager::Get().LoadModulePtr<INiagaraModule>(TEXT("Niagara")))
		{
			NiagaraModule->RegisterVerseReflectionUtilities(VerseParticleReflectionUtils.ToSharedRef());
		}
	}
#endif

	FNiagaraRuntimeTypeUtilities::RegisterStructTypeConverter<verse::vector2>(FNiagaraRuntimeTypeUtilities::FTypeConverter(FNiagaraTypeDefinition::GetVec2Def(), CopyVerseVector2ToNiagara, CopyNiagaraToVerseVector2));
	FNiagaraRuntimeTypeUtilities::RegisterStructTypeConverter<verse::vector3>(FNiagaraRuntimeTypeUtilities::FTypeConverter(FNiagaraTypeDefinition::GetVec3Def(), CopyVerseVector3ToNiagara, CopyNiagaraToVerseVector3));
	FNiagaraRuntimeTypeUtilities::RegisterStructTypeConverter<FVVector3>(FNiagaraRuntimeTypeUtilities::FTypeConverter(FNiagaraTypeDefinition::GetVec3Def(), CopyVerseVVector3ToNiagara, CopyNiagaraToVerseVVector3));
	FNiagaraRuntimeTypeUtilities::RegisterStructTypeConverter<verse::color>(FNiagaraRuntimeTypeUtilities::FTypeConverter(FNiagaraTypeDefinition::GetColorDef(), CopyVerseColorToNiagara, CopyNiagaraToVerseColor));
}

FParticleSystemAssetReflection::~FParticleSystemAssetReflection()
{
	using namespace ParticleSystemAssetReflectionPrivate;

	// Note: not unregistering as they are stale at this point
	//FNiagaraRuntimeTypeUtilities::UnregisterStructTypeConverter<verse::vector2>();
	//FNiagaraRuntimeTypeUtilities::UnregisterStructTypeConverter<verse::vector3>();
	//FNiagaraRuntimeTypeUtilities::UnregisterStructTypeConverter<FVVector3>();
	//FNiagaraRuntimeTypeUtilities::UnregisterStructTypeConverter<verse::color>();

#if WITH_EDITOR
	if (GetDigestGenerationMode() != EDigestGenerationMode::None)
	{
		if (INiagaraModule* NiagaraModule = FModuleManager::Get().GetModulePtr<INiagaraModule>(TEXT("Niagara")))
		{
			NiagaraModule->UnregisterVerseReflectionUtilities(VerseParticleReflectionUtils.ToSharedRef());
		}
	}
#endif
}

bool FParticleSystemAssetReflection::CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const
{
	using namespace ParticleSystemAssetReflectionPrivate;

	if (GetDigestGenerationMode() == EDigestGenerationMode::None)
	{
		return false;
	}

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

void FParticleSystemAssetReflection::ReflectInstancedAsset(FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input, const FDefinition& AssetDefinition, const FDefinition& ComponentDefinition) const
{
	using namespace ParticleSystemAssetReflectionPrivate;

	// Early out if we do not allow particle systems reflection
	const EDigestGenerationMode DigestGenerationMode = GetDigestGenerationMode();
	if (DigestGenerationMode == EDigestGenerationMode::None)
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(verse::FParticleSystemAssetReflection::ReflectInstancedAsset);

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

	if (DigestGenerationMode == EDigestGenerationMode::Components || DigestGenerationMode == EDigestGenerationMode::ComponentsAndAssets)
	{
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
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	// Code generation
	uLang::CUTF8StringBuilder ClassStringBuilder;

	const uLang::CUTF8String ClassAccessSpecifier = Input.GetAccessSpecifier();

	// Do we generate an 'asset' per particle system?
	if (DigestGenerationMode == EDigestGenerationMode::Assets || DigestGenerationMode == EDigestGenerationMode::ComponentsAndAssets)
	{
		// Generate the internal asset this is what particle_system will reference
		//		AssetName<epic_internal>:particle_system = MakeAsset(particle_system, "/SomePath/To/Asset.Asset")
		ClassStringBuilder.AppendFormat(
			"%s%s:particle_system := MakeAsset(particle_system, \"%s\")\n",
			*Input.Indent,
			AssetDefinition.GetNameAndAccessAsString(Input).AsCString(),
			TCHAR_TO_UTF8(*Input.Asset.GetObjectPathString())
		);
	}

	// Do we generate 'components'
	if (DigestGenerationMode == EDigestGenerationMode::Components || DigestGenerationMode == EDigestGenerationMode::ComponentsAndAssets)
	{
		AssetSceneGraphDependencies(Output);

		const FPropertyInterfaceHelper PropertyInterfaceHelper(NiagaraSystem, Output);

		// Build the component class definition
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
	}

	Output.Manifest.Append(ClassStringBuilder);
}

void FParticleSystemAssetReflection::QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const
{
	using namespace ParticleSystemAssetReflectionPrivate;

	TRACE_CPUPROFILER_EVENT_SCOPE(verse::FParticleSystemAssetReflection::QueryInstancedAsset);

	// Early out if we do not allow particle systems reflection
	const EDigestGenerationMode DigestGenerationMode = GetDigestGenerationMode();
	if (DigestGenerationMode == EDigestGenerationMode::None)
	{
		Output.AddMakeAssetFragment(Input);
		return;
	}

	FDefinition AssetDefinition;
	FDefinition ComponentDefinition;
	if (DigestGenerationMode == EDigestGenerationMode::Assets || DigestGenerationMode == EDigestGenerationMode::ComponentsAndAssets)
	{
		AssetDefinition = FDefinition{ .Name = Input.Asset.GetAssetName(ESuffix::Asset), .AccessLevel = Input.Asset.GetAccessLevel() };
	}
	if (DigestGenerationMode == EDigestGenerationMode::Components || DigestGenerationMode == EDigestGenerationMode::ComponentsAndAssets)
	{
		ComponentDefinition = FDefinition{ .Name = Input.Asset.GetAssetName(ESuffix::None), .AccessLevel = Input.Asset.GetAccessLevel() };
	}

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

Verse::AssetReflection::ERedirectorType FParticleSystemAssetReflection::GetRedirectorType() const
{
	using namespace ParticleSystemAssetReflectionPrivate;

	const EDigestGenerationMode DigestGenerationMode = GetDigestGenerationMode();
	switch (DigestGenerationMode)
	{
	case EDigestGenerationMode::Components:
	case EDigestGenerationMode::ComponentsAndAssets:
		return ERedirectorType::ClassAlias;
	default:
		return ERedirectorType::None;
	}
}
#endif //WITH_VERSE_COMPILER

} //namespace verse::ParticleReflection

#undef LOCTEXT_NAMESPACE
