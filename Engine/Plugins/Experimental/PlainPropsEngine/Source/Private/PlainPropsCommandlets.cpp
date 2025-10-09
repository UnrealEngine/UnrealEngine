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

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(BindAllTypes);
		SchemaBindAllTypes(Mode);
		CustomBindEngineTypes(Mode);
		CustomBindAnimationTypes(Mode);
		CustomBindNiagaraTypes(Mode);
	}

	// Default roundtrip options
	ERoundtrip Options = ERoundtrip::PP | ERoundtrip::UPS | ERoundtrip::TPS;

	// Parse package option and if found always load PP with either one of TPS or UPS as a base
	bool bPackages = Params.Find("-package") != INDEX_NONE;
	if (bPackages)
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
	if (bPackages)
	{
		RoundtripViaPackages(Objects, Options);
	}
	else
	{ 
		RoundtripViaBatch(Objects, Options);
	}
	
	TRACE_CPUPROFILER_EVENT_FLUSH();
	FPlatformMisc::RequestExit(true, TEXT("TestPlainProps"));
	UE_LOGFMT(LogPlainPropsEngine, Display, "Done!");
	return 0;
}
