// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/VerseParticleSystemAssetReflection.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Algo/Sort.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"
#if WITH_EDITOR
#include "IAssetTools.h"
#endif
#include "Assets/AssetTypes.h"
#include "Assets/VersePropertyReflectionCache.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "ULangUEUtils.h"
#include "VerseAssetReflection.h"
#include "VerseAssetReflectionInteropData.h"

#include "INiagaraVerseReflectionUtilities.h"
#include "NiagaraConstants.h"
#include "NiagaraModule.h"
#include "NiagaraParameterDefinitionsSubscriber.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemEmitterState.h"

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

	int32 GEnableVerseClassEditorReflection = 1;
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

	static bool bUseParticleReflectionCache = true;
	FAutoConsoleVariableRef CVarUseParticleReflectionCache(
		TEXT("Verse.ParticleReflection.UseReflectionCache"),
		bUseParticleReflectionCache,
		TEXT("If true, what is reflected from particle systems is cached in the derived data cache, ")
		TEXT("and an asset with a valid entry is not loaded for asset reflection.")
	);

	// The class-body line that marks the particle_system_component generated for NiagaraSystem as looping: omitted only when
	// Niagara proves the system is a finite one-shot, so systems whose completion cannot be proven are not dropped at first sight.
	uLang::CUTF8String GetLoopsOverrideString(const UNiagaraSystem& NiagaraSystem)
	{
		return NiagaraSystem.GetPlaybackType() != ENiagaraSystemPlaybackType::OneShot
			? uLang::CUTF8String("LoopsInternal<override>:logic = true")
			: uLang::CUTF8String();
	}

	/** Niagara links systems to these by parameter name on load, without saved references. */
	static TConstArrayView<FTopLevelAssetPath> GetParameterDefinitionsClasses()
	{
		static const TArray<FTopLevelAssetPath> Classes = { FTopLevelAssetPath(TEXT("/Script/NiagaraEditor"), TEXT("NiagaraParameterDefinitions")) };
		return Classes;
	}

#if WITH_EDITORONLY_DATA
	// Name-matched against an earlier set of definitions: Niagara doesn't match loaded systems again when the set changes.
	static TSet<FName> GSystemsMatchedEarlier;
	static bool GHasDefinitionsToLoad = true;
	static TOptional<uint32> GLoadableDefinitionsHash;
	// Kept loaded so the set Niagara matches against can't shrink through garbage collection, and released when the registry
	// removes them, as when their content is unmounted.
	static TArray<TStrongObjectPtr<UObject>> GLoadedDefinitions;
	static FDelegateHandle GOnAssetsAddedHandle;
	static FDelegateHandle GOnAssetsRemovedHandle;
	static FDelegateHandle GOnAssetRenamedHandle;

	static void AddLoadedSystemsMatchedEarlier()
	{
		for (TObjectIterator<UNiagaraSystem> It; It; ++It)
		{
			GSystemsMatchedEarlier.Add(It->GetPackage()->GetFName());
		}
	}

	static bool IsParameterDefinitions(const FAssetData& Asset)
	{
		return GetParameterDefinitionsClasses().Contains(Asset.AssetClassPath);
	}

	static void OnDefinitionsChanged()
	{
		// Systems not name-matched yet will be, against the new set.
		if (INiagaraParameterDefinitionsSubscriber::GetNameMatchState() != ENiagaraParameterDefinitionNameMatchState::NotStarted)
		{
			AddLoadedSystemsMatchedEarlier();
		}
		GHasDefinitionsToLoad = true;
		GLoadableDefinitionsHash.Reset();
	}

	static void OnRegistryAssetsAdded(TConstArrayView<FAssetData> Assets)
	{
		if (Algo::AnyOf(Assets, &IsParameterDefinitions))
		{
			OnDefinitionsChanged();
		}
	}

	static void OnRegistryAssetsRemoved(TConstArrayView<FAssetData> Assets)
	{
		if (!Algo::AnyOf(Assets, &IsParameterDefinitions))
		{
			return;
		}
		GLoadedDefinitions.RemoveAll([Assets](const TStrongObjectPtr<UObject>& Definition)
			{
				return !Definition || Algo::AnyOf(Assets, [&Definition](const FAssetData& Asset) { return Asset.GetSoftObjectPath() == FSoftObjectPath(Definition.Get()); });
			});
		OnDefinitionsChanged();
	}

	// A rename changes the set's package names without adding or removing an asset.
	static void OnRegistryAssetRenamed(const FAssetData& Asset, const FString& OldObjectPath)
	{
		if (IsParameterDefinitions(Asset))
		{
			OnDefinitionsChanged();
		}
	}

	// Called at module startup, so a definition added before the cache's first query is seen. A registry that isn't up yet
	// gets the handlers on that query.
	static void RegisterDefinitionsHandlers()
	{
		IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		if (GOnAssetsAddedHandle.IsValid() || !AssetRegistry)
		{
			return;
		}
		GOnAssetsAddedHandle = AssetRegistry->OnAssetsAdded().AddStatic(&OnRegistryAssetsAdded);
		GOnAssetsRemovedHandle = AssetRegistry->OnAssetsRemoved().AddStatic(&OnRegistryAssetsRemoved);
		GOnAssetRenamedHandle = AssetRegistry->OnAssetRenamed().AddStatic(&OnRegistryAssetRenamed);
	}

	// Same filters as FNiagaraEditorModule::LoadAllParameterDefinitions.
	static bool IsLoadableDefinition(const FAssetData& Definition)
	{
		if (!Definition.IsUAsset())
		{
			return false;
		}
#if WITH_EDITOR
		if (!IAssetTools::Get().IsAssetVisible(Definition, true))
		{
			return false;
		}
#endif
		return Definition.IsAssetLoaded() || FPackageName::GetPackageMountPoint(Definition.PackageName.ToString()) != NAME_None;
	}

	static TArray<FAssetData> GetLoadableDefinitions(const IAssetRegistry& AssetRegistry)
	{
		FARFilter Filter;
		Filter.ClassPaths.Append(GetParameterDefinitionsClasses());
		TArray<FAssetData> Definitions;
		AssetRegistry.GetAssets(Filter, Definitions);
		Definitions.RemoveAll([](const FAssetData& Definition) { return !IsLoadableDefinition(Definition); });
		Algo::SortBy(Definitions, &FAssetData::PackageName, FNameLexicalLess());
		return Definitions;
	}

	// The global dependency hash covers every registered definitions asset; this is the set Niagara can match against. A change
	// to the visibility rules within a process isn't seen.
	static uint32 GetLoadableDefinitionsHash(const IAssetRegistry& AssetRegistry)
	{
		if (!GLoadableDefinitionsHash)
		{
			uint32 Hash = 0;
			for (const FAssetData& Definition : GetLoadableDefinitions(AssetRegistry))
			{
				Hash = HashCombine(Hash, FCrc::StrCrc32(*Definition.PackageName.ToString()));
			}
			GLoadableDefinitionsHash = Hash;
		}
		return *GLoadableDefinitionsHash;
	}

	// Loads every definitions asset not yet loaded, as Niagara does where it loads them all, and keeps them loaded. Definitions
	// added to the registry later, as by a mount, are loaded on the next query, as is one that failed to load.
	static void LoadParameterDefinitions(const IAssetRegistry& AssetRegistry)
	{
		// Matched against whichever definitions were loaded, possibly not all.
		AddLoadedSystemsMatchedEarlier();
		bool bLoadedAll = true;
		TArray<TStrongObjectPtr<UObject>> LoadedDefinitions;
		for (const FAssetData& Definition : GetLoadableDefinitions(AssetRegistry))
		{
			if (UObject* LoadedDefinition = Definition.GetAsset())
			{
				LoadedDefinitions.Emplace(LoadedDefinition);
			}
			else
			{
				bLoadedAll = false;
			}
		}
		GLoadedDefinitions = MoveTemp(LoadedDefinitions);
		GHasDefinitionsToLoad = !bLoadedAll;
	}
#endif

	/** What goes into a Niagara system's key, or nothing when the system can't be keyed. */
	static TOptional<uint32> GetParticleSystemKeyState(const FAssetData& AssetData)
	{
#if WITH_EDITORONLY_DATA
		// Matches Niagara's IsFullLoadPending. Elsewhere Niagara name-matches against whichever definitions are loaded, so
		// the cache loads them all, before the systems it reflects, and keeps them loaded for the rest of the process.
		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
		RegisterDefinitionsHandlers();
		const bool bNiagaraLoadsAllDefinitions = GIsEditor && (!IsRunningCommandlet() || IsRunningCookCommandlet() || AssetRegistry.IsSearchAllAssets());
		if (!bNiagaraLoadsAllDefinitions && GHasDefinitionsToLoad)
		{
			LoadParameterDefinitions(AssetRegistry);
			// A definition that failed to load leaves the set Niagara matches against short of the one the key names.
			if (GHasDefinitionsToLoad)
			{
				return {};
			}
		}
		// A debug setting that leaves every compile without bytecode. CanCacheReflection only keeps such output from being
		// stored, so a stored entry mustn't be replayed either.
		static const IConsoleVariable* ForceCompileToFail = IConsoleManager::Get().FindConsoleVariable(TEXT("fx.ForceNiagaraCompileToFail"));
		if (ForceCompileToFail && ForceCompileToFail->GetInt() > 0)
		{
			return {};
		}

		// Before name matching starts, as in a cook's Verse build, every system has only the definitions it subscribes to, and
		// once it is complete they have them all. Partway, which systems have been name-matched depends on load order.
		const ENiagaraParameterDefinitionNameMatchState NameMatchState = INiagaraParameterDefinitionsSubscriber::GetNameMatchState();
		if (NameMatchState == ENiagaraParameterDefinitionNameMatchState::Partial || GSystemsMatchedEarlier.Contains(AssetData.PackageName))
		{
			return {};
		}
		// Compiling for edit changes the compile without dirtying the package.
		const UNiagaraSystem* LoadedSystem = Cast<UNiagaraSystem>(AssetData.FastGetAsset(/*bLoad*/ false));
		if (LoadedSystem && LoadedSystem->GetCompileForEdit())
		{
			return {};
		}
		return HashCombine(static_cast<uint32>(NameMatchState), GetLoadableDefinitionsHash(AssetRegistry));
#else
		return 0u;
#endif
	}

	void StartupParticleSystemKeyState()
	{
#if WITH_EDITORONLY_DATA
		RegisterDefinitionsHandlers();
#endif
	}

	void ShutdownParticleSystemKeyState()
	{
#if WITH_EDITORONLY_DATA
		// The registry may already be gone at shutdown.
		if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
		{
			AssetRegistry->OnAssetsAdded().Remove(GOnAssetsAddedHandle);
			AssetRegistry->OnAssetsRemoved().Remove(GOnAssetsRemovedHandle);
			AssetRegistry->OnAssetRenamed().Remove(GOnAssetRenamedHandle);
		}
		GOnAssetsAddedHandle.Reset();
		GOnAssetsRemovedHandle.Reset();
		GOnAssetRenamedHandle.Reset();
		GLoadedDefinitions.Empty();
#endif
	}

	static OutputCache::FReflectionCacheController& GetParticleSystemReflectionCache()
	{
		// Change the GUID when an unchanged Niagara system would reflect different properties: which user parameters are
		// emitted, their Verse names, types, defaults, categories or setters, or the properties and interfaces from VCE data.
		static OutputCache::FReflectionCacheController Controller(
			FGuid(0x3B7D49A2, 0x81C446E0, 0x9521FD68, 0x4E0C7B19),
			UNiagaraSystem::StaticClass()->GetClassPathName(),
			/*bRecursiveClasses*/ false,
			bUseParticleReflectionCache,
			TEXT("Particle system"),
			TEXT("ParticleSystem"),
			TArray<FTopLevelAssetPath>(GetParameterDefinitionsClasses()),
			&GetParticleSystemKeyState);
		return Controller;
	}

	bool CanReflectParticleSystemWithoutSceneGraph()
	{
		return FVerseParticleReflectionUtils::ForceEnableReflection();
	}

	FParticleSystemAssetReflection::FParticleSystemAssetReflection(const FString& AssetTypeName)
		: IPropertyReflection::InstancedReflection(AssetTypeName)
		, VerseParticleReflectionUtils(MakeShared<FVerseParticleReflectionUtils>())
	{
		bPreloadAsset = true;
		bCanReflectWithoutSceneGraph = FVerseParticleReflectionUtils::ForceEnableReflection();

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

	bool FParticleSystemAssetReflection::BeginAssetQuery(const FInstancedAssetQueryInput& Input) const
	{
		// A stored entry skips the preload: its hit replays a compiled system's output (see ReflectFragment), and an entry
		// rejected later loads synchronously.
		return GetParticleSystemReflectionCache().BeginAssetQuery(Input, GetReflectionConfigHash(), bPreloadAsset);
	}

	OutputCache::FReflectionCacheController* FParticleSystemAssetReflection::GetReflectionCache() const
	{
		return &GetParticleSystemReflectionCache();
	}

	uint32 FParticleSystemAssetReflection::GetReflectionConfigHash() const
	{
		// Values other than 1 and 2 behave like 0, so they share its entries.
		const uint32 ClassEditorReflection = GEnableVerseClassEditorReflection == 1 || GEnableVerseClassEditorReflection == 2 ? static_cast<uint32>(GEnableVerseClassEditorReflection) : 0u;
		const uint32 ParticleConfigBits =
			(bParticleReflectionEnableReflection ? 1u << 0 : 0u) |
			(ClassEditorReflection << 1);
		return HashCombine(HashCombine(InstancedReflection::GetReflectionConfigHash(), ParticleConfigBits), FVerseParticleReflectionUtils::GetReflectionConfigHash());
	}

	bool FParticleSystemAssetReflection::IsReflectionEnabledForAssetClass() const
	{
		return bParticleReflectionEnableReflection;
	}

	bool FParticleSystemAssetReflection::CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const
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

	const FString& FParticleSystemAssetReflection::GetPropertyAssetClass() const
	{
		return GetAssetTypeName();
	}

	void FParticleSystemAssetReflection::GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const
	{
		static TArray<FPropertyConversion> Conversions;
		if (Conversions.IsEmpty())
		{
			Conversions.Add({ TEXT("logic"),   "logic",   "logic",                                    "SetVariableBool" });
			Conversions.Add({ TEXT("int"),     "int",     "int",                                      "SetVariableInt32" });
			Conversions.Add({ TEXT("float"),   "float",   "float",                                    "SetVariableFloat" });
			Conversions.Add({ TEXT("vector2"), "vector2", "(/UnrealEngine.com/Temporary/UI:)vector2", "SetVariableVec2",  {"X", "Y"},                  "float", "0.0" });
			Conversions.Add({ TEXT("vector3"), "vector3", "(/Verse.org/SpatialMath:)vector3",         "SetVariableVec3",  {"Left", "Up", "Forward"},   "float", "0.0" });
			Conversions.Add({ TEXT("color"),   "color",   "(/Verse.org/Colors:)color",                "SetVariableColor", {"R", "G", "B"},             "float", "0.0" });
			for (FPropertyConversion& Conversion : Conversions)
			{
				Conversion.bSetterTakesNotifyArg = true;
			}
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
		return GetParticleSystemReflectionCache().GetVersePropertiesFromObjectProperties(Input,
			[this, &Input, &Output]()
			{
				return GetVersePropertiesUncached(Input, Output);
			});
	}

	EReflectionResult FParticleSystemAssetReflection::GetVersePropertiesUncached(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(verse::ParticleReflection::FParticleSystemAssetReflection::GetVersePropertiesFromObjectProperties);

		UNiagaraSystem* NiagaraSystem = Cast<UNiagaraSystem>(Input.AssetData->GetAsset());
		if (NiagaraSystem == nullptr)
		{
			ensureMsgf(false, TEXT("Particle system %s was not able to load for verse reflection."), *Input.AssetData->AssetName.ToString());
			return EReflectionResult::Failed;
		}
		NiagaraSystem->EnsureFullyLoaded();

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
			// The field type names come from Verse types that may not be loaded yet, so a cached class checks them again.
			TArray<FTopLevelAssetPath> VerseTypePaths;
			VerseReflectionData->GetReferencedVerseTypes(VerseTypePaths);
			OutputCache::RecordVerseTypeLookups(VerseTypePaths);
		}
		else
		{
			// Fallback: no VCE data, scan exposed user parameters.
			FVerseParticleReflectionUtils::WaitForCompile(*NiagaraSystem);
			ReflectExposedParameters(NiagaraSystem, Input, Output);
		}

		const uLang::CUTF8String LoopsOverrideString = GetLoopsOverrideString(*NiagaraSystem);
		if (LoopsOverrideString.IsFilled())
		{
			Output.ClassBodyBlocks.Add(uLang::CUTF8String("%s%s\n", *Input.Indent[1], *LoopsOverrideString));
		}

		// Always emit the component, so scene graph deps are required.
		Output.bRequiresSceneGraphDependencies = true;
		return !VerseReflectionData && !FVerseParticleReflectionUtils::CanCacheReflection(*NiagaraSystem)
			? EReflectionResult::PropertiesNotCached
			: EReflectionResult::Properties;
	}

	void FParticleSystemAssetReflection::ReflectExposedParameters(UNiagaraSystem* NiagaraSystem, const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const
	{
		const uLang::CUTF8String AssetName = FULangConversionUtils::FNameToULangStr(Input.AssetData->AssetName);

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

			FVerseProperty& VerseProperty = Output.ParametersFound.AddDefaulted_GetRef();
			VerseProperty.Type        = VerseVariable->GetVerseType();
			VerseProperty.Name        = VerseVariable->GetVerseName();
			VerseProperty.Value       = VerseVariable->GetVerseValue();
			VerseProperty.Category    = VerseVariable->GetVerseCategory();
			VerseProperty.bIsEditable = true;

			if (VerseVariable->IsArray())
			{
				VerseProperty.bIsArray              = true;
				VerseProperty.SetterCall            = VerseVariable->GetVerseSetterNativeFunction();
				VerseProperty.bSetterTakesNotifyArg = true;
				VerseProperty.FieldInfo             = FOptionalSubstringReflection(VerseVariable->GetFieldMemberNames(), VerseVariable->GetFieldType(), VerseVariable->GetFieldDefaultValue());
			}

			VerseVariable->AppendDependencies(Output.ParametersUsingPaths, Output.ParametersDependencyPackages);
		}
	}

#endif //WITH_VERSE_COMPILER

} //namespace verse::ParticleReflection

#undef LOCTEXT_NAMESPACE
