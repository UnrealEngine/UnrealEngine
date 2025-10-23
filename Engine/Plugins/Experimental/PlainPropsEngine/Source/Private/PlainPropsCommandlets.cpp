// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlainPropsCommandlets.h"
#include "PlainPropsEngineBindings.h"
#include "PlainPropsRoundtripTest.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/AsciiSet.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

UTestPlainPropsCommandlet::UTestPlainPropsCommandlet(const FObjectInitializer& Init)
: Super(Init)
{}

// Slow FName based IsChildOf implementation that avoids additional dependencies
static bool IsChildOf(const UStruct* Struct, FName Base)
{
	for (const UStruct* It : Struct->GetSuperStructIterator())
	{
		if (It->GetFName() == Base)
		{
			return true;
		}
	}
	return false;
}

// Temporary maintained filter to ignore diffs reported by RoundtripViaLinkerBatch
// that currently relies on IsIdentical property comparisons of loaded objects.
// This will be replaced with a more robust and scalable approach that also captures custom bound data.
static bool IgnoreLinkerDiff(const void* A, const void* B, const FProperty* Property)
{
	const static FName GameplayEffectVersion{"GameplayEffectVersion"};
	const static FName GraphGuid{"GraphGuid"};
	const static FName LandscapeLayerInfoObject{"LandscapeLayerInfoObject"};
	const static FName LayerUsageDebugColor{"LayerUsageDebugColor"};
	const static FName NiagaraParameterDefinitionsBase{"NiagaraParameterDefinitionsBase"};
	const static FName NodeGuid{"NodeGuid"};
	const static FName OptimusDeformer{"OptimusDeformer"};
	const static FName Status{"Status"};
	const static FName UniqueId{"UniqueId"};


	const static TSet<FName> MissingStructBindings
	{
		"InstancedStruct",			// FInstancedStruct in CoreUObject
		"MovieSceneFrameRange",		// FMovieSceneFrameRange in MovieScene,
									// requires Math bindings for TRange<T> and TRangeBound<T>
		"ShaderValueTypeHandle",	// FShaderValueTypeHandle in ComputeFramework
		"Spline",					// FSpline in Engine,
									// requires GeometryCore binding for TMultiSpline
	};

	const uint64 CastFlags = Property->GetCastFlags();
	const FName PropertyName = Property->GetFName();
	const UStruct* OwnerStruct = Property->GetOwnerStruct();

	// 1. Silence diffs for known missing custom bindings for custom serialized structs.
	// These exceptions should be removed one by one as we implement these custom bindings.

	if (CastFlags & CASTCLASS_FTextProperty) // FText is tricky to bind non-intrusively
	{
		return true;
	}
	else if (const FStructProperty* StructProp = CastField<FStructProperty>(Property))
	{
		// check missing bindings for struct properties
		FName StructName = StructProp->Struct->GetFName();
		if (MissingStructBindings.Contains(StructName))
		{
			return true;
		}
		else if (StructName == GameplayEffectVersion)
		{
			// FGameplayEffectVersion::Identical always return false to disable UE delta serialization,
			// don't report this as a diff when the data is actually identical
			return FMemory::Memcmp(A, B, StructProp->Struct->GetCppStructOps()->GetSize()) == 0;
		}
	}
	else if (const FMapProperty* MapProp = CastField<FMapProperty>(Property))
	{
		// check missing bindings for struct properties inside map properties
		if (const FStructProperty* KeyProp = CastField<FStructProperty>(MapProp->GetKeyProperty()))
		{
			if (MissingStructBindings.Contains(KeyProp->Struct->GetFName()))
			{
				return true;
			}
		}
		if (const FStructProperty* ValueProp = CastField<FStructProperty>(MapProp->GetValueProperty()))
		{
			if (MissingStructBindings.Contains(ValueProp->Struct->GetFName()))
			{
				return true;
			}
		}
	}
	else if (OwnerStruct->GetFName() == OptimusDeformer)
	{
		// Symptom from the missing FText binding.
		// UOptimusNode::PostLoad() calls UOptimusNode_CustomComputeKernel::PostLoadNodeSpecificData()
		// which is doing SetDisplayName()/UOptimusNodeGraph::Notify()/Deformer->MarkModified()
		// that sets status based on a modified FText
		return PropertyName == Status;
	}

	// 2. Ignore diffs for runtime mutated properties, e.g. properties were
	// generation is non-deterministic, session uniqueness is enforced, generation is dependent on path name, etc

	if (PropertyName == GraphGuid)
	{
		// UEdGraph::PostInitProperties() calls FGuid::NewGuid();
		return IsChildOf(OwnerStruct, "EdGraph");
	}
	else if (PropertyName == NodeGuid)
	{
		// UEdGraphNode::CreateDeterministicGuid() calls FGuid::NewDeterministicGuid(GetPathName());
		return IsChildOf(OwnerStruct, "EdGraphNode");
	}
	else if (PropertyName == LayerUsageDebugColor)
	{
		// ULandscapeLayerInfoObject constructor is calls GenerateLayerUsageDebugColor() that depends on GetPathName()
		return OwnerStruct->GetFName() == LandscapeLayerInfoObject;
	}
	else if (OwnerStruct->GetFName() == NiagaraParameterDefinitionsBase)
	{
		// UNiagaraParameterDefinitions::PostLoad() is doing FNiagaraEditorModule::EnsureReservedDefinitionUnique() to force a new unique id
		return PropertyName == UniqueId;
	}

	return false;
};

int32 UTestPlainPropsCommandlet::Main(const FString& Params)
{
	using namespace PlainProps;
	using namespace PlainProps::UE;

	TArray<UObject*> Objects;
	if (int32 LoadIdx = Params.Find("-load="); LoadIdx != INDEX_NONE)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(LoadAssets);
		// E.g.
		// -load=/BRRoot/BRRoot.BRRoot,/Game/Maps/FrontEnd
		// -load=maps
		// -load=all

		const TCHAR* It = &Params[LoadIdx + 6];
		FStringView AssetString(It, FAsciiSet::FindFirstOrEnd(It, FAsciiSet(" ")) - It);
		UE_LOGFMT(LogPlainPropsEngine, Display, "Loading {AssetString}...", AssetString);

		const bool bLoadMaps = AssetString == TEXT("maps");
		if (bLoadMaps || AssetString == TEXT("all"))
		{
			UE_LOGFMT(LogPlainPropsEngine, Display, "Loading asset registry...");
			FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(AssetRegistryConstants::ModuleName);
			AssetRegistryModule.Get().SearchAllAssets(true);

			TArray<FAssetData> Assets;

			if (bLoadMaps)
			{
				// find all .umaps in asset registry
				UE_LOGFMT(LogPlainPropsEngine, Display, "Gathering all maps...");
				AssetRegistryModule.Get().GetAssetsByClass(FTopLevelAssetPath("/Script/Engine", "World"), /* out */ Assets, true);
				UE_LOGFMT(LogPlainPropsEngine, Display, "Loading all {Assets} maps...", Assets.Num());
			}
			else
			{
				// find all .uassets and .umaps in asset registry
				UE_LOGFMT(LogPlainPropsEngine, Display, "Gathering all assets...");
				AssetRegistryModule.Get().GetAllAssets(Assets, true);
				UE_LOGFMT(LogPlainPropsEngine, Display, "Loading all {Assets} assets...", Assets.Num());
			}

			for (FAssetData& Map : Assets)
			{
				FSoftObjectPath AssetPath = Map.GetSoftObjectPath();
				AssetPath.LoadAsync({});
			}
		}
		else
		{
			int32 CommaIndex;
			while (AssetString.FindChar(',', CommaIndex))
			{
				FSoftObjectPath AssetPath(AssetString.Left(CommaIndex)); 
				UObject* Object = AssetPath.TryLoad();
				check(Object);
				Objects.Add(Object);
				AssetString.RightChopInline(CommaIndex + 1);
			}

			FSoftObjectPath AssetPath(AssetString);
			UObject* Object = AssetPath.TryLoad();
			check(Object);
			Objects.Add(Object);
		}
	}

	UE_LOGFMT(LogPlainPropsEngine, Display, "FlushAsyncLoading ...");
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(LoadAssets);
		FlushAsyncLoading();
	}
	UE_LOGFMT(LogPlainPropsEngine, Display, "Starting test...");

	UE_LOGFMT(LogPlainPropsEngine, Display, "Binding types to PlainProps schemas...");
	
	EBindMode Mode = EBindMode::All;
	if (Params.Find("-bind=source") != INDEX_NONE)
	{
		Mode = EBindMode::Source;
	}
	else if (Params.Find("-bind=runtime") != INDEX_NONE)
	{
		Mode = EBindMode::Runtime;
	}

	EBatchType BatchType = EBatchType::Plain;
	if (Params.Find("-batch=linker") != INDEX_NONE)
	{
		BatchType = EBatchType::Linker;
	}

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(BindAllTypes);
		SchemaBindAllTypes(Mode, BatchType);
		CustomBindEngineTypes(Mode);
		CustomBindAnimationTypes(Mode);
		CustomBindNiagaraTypes(Mode);
	}

	// Default roundtrip options
	ERoundtrip Options = ERoundtrip::PP | ERoundtrip::UPS | ERoundtrip::TPS;

	// For linker batches always load PP with either one of TPS or UPS as a base
	if (BatchType == EBatchType::Linker)
	{
		Options = (Params.Find("-ups") != INDEX_NONE) ?
			ERoundtrip::PP | ERoundtrip::UPS :
			ERoundtrip::PP | ERoundtrip::TPS;
	}

	// Parse roundtrip options
	if (Params.Find("-pp") != INDEX_NONE)
	{
		Options = ERoundtrip::PP | ERoundtrip::TextMemory;
	}
	else if (Params.Find("-text") != INDEX_NONE)
	{
		Options = ERoundtrip::TextMemory | ERoundtrip::TextStable;
	}

	// Roundtrip
	if (BatchType == EBatchType::Linker)
	{
		RoundtripViaLinkerBatch(Objects, Options, IgnoreLinkerDiff);
	}
	else
	{ 
		RoundtripViaPlainBatch(Objects, Options);
	}
	
	TRACE_CPUPROFILER_EVENT_FLUSH();
	FPlatformMisc::RequestExit(true, TEXT("TestPlainProps"));
	UE_LOGFMT(LogPlainPropsEngine, Display, "Done!");
	return 0;
}
