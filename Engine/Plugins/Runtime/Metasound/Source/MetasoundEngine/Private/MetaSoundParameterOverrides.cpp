// Copyright Epic Games, Inc. All Rights Reserved.
#include "MetaSoundParameterOverrides.h"

#include "ActiveSound.h"
#include "Async/TaskGraphInterfaces.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioParameter.h"
#include "AudioThread.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "IAudioParameterTransmitter.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundParameterTransmitter.h"
#include "MetasoundSource.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DefaultValueHelper.h"
#include "Misc/ScopeRWLock.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaSoundParameterOverrides)

DEFINE_LOG_CATEGORY_STATIC(LogMetaSoundParameterOverride, Log, All);

namespace Metasound::ParameterOverride
{
	static bool ParseSetCommandArgs(const TArray<FString>& InArgs, FMetaSoundParameterOverride& OutRecord)
	{
		if (InArgs.Num() != 3)
		{
			return false;
		}

		OutRecord.Asset = InArgs[0];
		OutRecord.Input = FName(*InArgs[1]);
		OutRecord.Value = InArgs[2];
		return true;
	}

	// Parses the authored asset string into a path. Accepts /Game/Path/MSS_Name.MSS_Name and the
	// /Game/Path/MSS_Name shorthand, which TrySetPath leaves with no asset name.
	static bool TryParseAssetPath(const FString& InAsset, FTopLevelAssetPath& OutPath, FString& OutError)
	{
		if (InAsset.IsEmpty())
		{
			OutError = TEXT("Record has empty Asset");
			return false;
		}

		if (InAsset.Contains(TEXT("*")) || InAsset.Contains(TEXT("?")))
		{
			OutError = FString::Printf(TEXT("'%ls' uses wildcard syntax, which is not supported; name one asset path"), *InAsset);
			return false;
		}

		// Both conditions that send TrySetPath down its ExportText branch, which answers a short name with an
		// ensure. Records are applied at subsystem init, so a stale short name in an ini would assert on every
		// startup rather than logging the typo.
		if (!InAsset.StartsWith(TEXT("/"), ESearchCase::CaseSensitive) || InAsset.EndsWith(TEXT("'"), ESearchCase::CaseSensitive))
		{
			OutError = FString::Printf(TEXT("'%ls' is not an asset path; expected /Game/Path/MSS_Name"), *InAsset);
			return false;
		}

		if (!OutPath.TrySetPath(InAsset))
		{
			OutError = FString::Printf(TEXT("'%ls' is not an asset path; expected /Game/Path/MSS_Name"), *InAsset);
			return false;
		}

		if (!OutPath.GetAssetName().IsNone())
		{
			return true;
		}

		// The shorthand names only the package. An asset is named for its package's leaf, so complete it
		// rather than making every record repeat the name.
		FString LeafName;
		if (!OutPath.GetPackageName().ToString().Split(TEXT("/"), nullptr, &LeafName, ESearchCase::CaseSensitive, ESearchDir::FromEnd) || LeafName.IsEmpty())
		{
			OutError = FString::Printf(TEXT("'%ls' names no asset"), *InAsset);
			OutPath.Reset();
			return false;
		}

		OutPath = FTopLevelAssetPath(OutPath.GetPackageName(), FName(*LeafName));
		return true;
	}

	static bool ValidateOverride(const FMetaSoundParameterOverride& InOverride, FTopLevelAssetPath& OutAssetPath, FString& OutError)
	{
		if (!TryParseAssetPath(InOverride.Asset, OutAssetPath, OutError))
		{
			return false;
		}
		if (InOverride.Input.IsNone())
		{
			OutError = TEXT("Record has empty Input");
			return false;
		}
		return true;
	}

	static bool ShouldReapplyForChangedSections(const TSet<FString>& InSectionNames)
	{
		// Only re-apply when a hotfix touched our own section. Derived from the class so a rename cannot
		// silently break the match.
		const FString OurSection = UMetaSoundParameterOverrides::StaticClass()->GetPathName();
		return InSectionNames.Contains(OurSection);
	}

	// The loaded source at InAssetPath, or null when it is not loaded.
	static UMetaSoundSource* FindLoadedSource(const FTopLevelAssetPath& InAssetPath)
	{
		if (!InAssetPath.IsValid())
		{
			return nullptr;
		}

		UMetaSoundSource* Source = FindObject<UMetaSoundSource>(InAssetPath);
		return IsValid(Source) ? Source : nullptr;
	}

	static bool ValidateValueAgainstSource(const UMetaSoundSource& InSource, const FMetaSoundParameterOverride& InOverride, FString& OutError)
	{
		EAudioParameterType InputParamType = EAudioParameterType::None;
		if (!InSource.TryGetRuntimeInputType(InOverride.Input, InputParamType))
		{
			// only validate against inputs the source explicitly names.
			return true;
		}

		FAudioParameter ResolvedParameter;
		return UMetaSoundParameterOverrides::TryResolveOverrideValue(InOverride.Input, InOverride.Value, InputParamType, ResolvedParameter, OutError);
	}

	static void PushGraphInputToLiveInstances(const UMetaSoundSource& InSource, const FAudioParameter& InParameter)
	{
		FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
		if (DeviceManager == nullptr)
		{
			return;
		}

		const UMetaSoundSource* SourcePtr = &InSource;
		const FAudioParameter ParameterCopy = InParameter;
		DeviceManager->IterateOverAllDevices([SourcePtr, ParameterCopy](Audio::FDeviceId DeviceId, FAudioDevice*)
		{
			// Capture the id, not the device. RunCommandOnAudioThread batches when called from the game
			// thread, and IterateOverAllDevices drops its FAudioDeviceHandle as soon as this returns, so
			// re-resolve on the audio thread and hold a handle for the duration of the work.
			FAudioThread::RunCommandOnAudioThread([DeviceId, SourcePtr, ParameterCopy]()
			{
				FAudioDeviceManager* Manager = FAudioDeviceManager::Get();
				if (Manager == nullptr)
				{
					return;
				}

				FAudioDeviceHandle DeviceHandle = Manager->GetAudioDevice(DeviceId);
				if (!DeviceHandle.IsValid())
				{
					return;
				}

				for (FActiveSound* ActiveSound : DeviceHandle->GetActiveSounds())
				{
					// Only push to active instances of this exact source.
					if (ActiveSound == nullptr || ActiveSound->GetSound() != SourcePtr)
					{
						continue;
					}

					if (Metasound::FMetaSoundParameterTransmitter* Transmitter = static_cast<Metasound::FMetaSoundParameterTransmitter*>(ActiveSound->GetTransmitter()))
					{
						TArray<FAudioParameter> ParametersToSet;
						ParametersToSet.Add(ParameterCopy);
						Transmitter->SetParameters(MoveTemp(ParametersToSet));
					}
				}
			});
		});
	}

	// Fetches the override store owned by the MetaSound builder subsystem; null if unavailable.
	static UMetaSoundParameterOverrides* GetOverrides()
	{
		UMetaSoundBuilderSubsystem* Builder = UMetaSoundBuilderSubsystem::Get();
		return Builder ? Builder->GetParameterOverrides() : nullptr;
	}

	FAutoConsoleCommand GMetaSoundAddDefaultOverrideCommand(
		TEXT("au.MetaSound.AddDefaultOverride"),
		TEXT("Records a MetaSound graph-input override that seeds FUTURE plays (does not affect already-playing instances). Usage: au.MetaSound.AddDefaultOverride <AssetPath> <Input> <Value>, where AssetPath is /Game/Path/MSS_Name or /Game/Path/MSS_Name.MSS_Name. Quote names with spaces, e.g. au.MetaSound.AddDefaultOverride /Game/Audio/MSS_MyMetaSound \"LPF.Cutoff Frequency\" 500.\n"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			FMetaSoundParameterOverride Record;
			if (!ParseSetCommandArgs(Args, Record))
			{
				UE_LOGF(LogMetaSoundParameterOverride, Warning, "au.MetaSound.AddDefaultOverride: expected 3 args (Asset Input Value), got %d", Args.Num());
				return;
			}
			UMetaSoundParameterOverrides* Overrides = GetOverrides();
			if (Overrides == nullptr)
			{
				UE_LOGF(LogMetaSoundParameterOverride, Warning, "au.MetaSound.AddDefaultOverride: parameter overrides unavailable");
				return;
			}
			FString AddError;
			if (!Overrides->AddDefaultOverride(Record, AddError))
			{
				UE_LOGF(LogMetaSoundParameterOverride, Warning, "au.MetaSound.AddDefaultOverride: failed for '%ls': %ls", *Record.Asset, *AddError);
			}
		})
	);

	FAutoConsoleCommand GMetaSoundRemoveDefaultOverrideCommand(
		TEXT("au.MetaSound.RemoveDefaultOverride"),
		TEXT("Removes a recorded MetaSound parameter override whatever its origin. Future plays get the authored default. Does NOT change already-playing instances, and does NOT reload config.\n"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (Args.Num() != 2)
			{
				UE_LOGF(LogMetaSoundParameterOverride, Warning, "au.MetaSound.RemoveDefaultOverride: expected 2 args (Asset Input), got %d", Args.Num());
				return;
			}
			UMetaSoundParameterOverrides* Overrides = GetOverrides();
			if (Overrides == nullptr)
			{
				UE_LOGF(LogMetaSoundParameterOverride, Warning, "au.MetaSound.RemoveDefaultOverride: parameter overrides unavailable");
				return;
			}
			FString RemoveError;
			if (!Overrides->RemoveDefaultOverride(Args[0], FName(*Args[1]), RemoveError))
			{
				UE_LOGF(LogMetaSoundParameterOverride, Warning, "au.MetaSound.RemoveDefaultOverride: %ls", *RemoveError);
			}
		})
	);

	FAutoConsoleCommand GMetaSoundSetInputParameterCommand(
		TEXT("au.MetaSound.SetInputParameter"),
		TEXT("Live-sets an input parameter on currently-playing instance(s) of a MetaSound; NOT recorded, reverts on next play. Usage: au.MetaSound.SetInputParameter <AssetPath> <Input> <Value>, where AssetPath is /Game/Path/MSS_Name or /Game/Path/MSS_Name.MSS_Name.\n"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			FMetaSoundParameterOverride Record;
			if (!ParseSetCommandArgs(Args, Record))
			{
				UE_LOGF(LogMetaSoundParameterOverride, Warning, "au.MetaSound.SetInputParameter: expected 3 args (Asset Input Value), got %d", Args.Num());
				return;
			}
			UMetaSoundParameterOverrides* Overrides = GetOverrides();
			if (Overrides == nullptr)
			{
				UE_LOGF(LogMetaSoundParameterOverride, Warning, "au.MetaSound.SetInputParameter: parameter overrides unavailable");
				return;
			}
			FString SetError;
			if (!Overrides->SetInputParameterLive(Record, SetError))
			{
				UE_LOGF(LogMetaSoundParameterOverride, Warning, "au.MetaSound.SetInputParameter: failed for '%ls': %ls", *Record.Asset, *SetError);
			}
		})
	);

	FAutoConsoleCommand GMetaSoundPrintDefaultOverridesCommand(
		TEXT("au.MetaSound.PrintDefaultOverrides"),
		TEXT("Logs every recorded MetaSound parameter override, grouped by asset, with the value in force and whether it came from config or a console command. Read-only.\n"),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			UMetaSoundParameterOverrides* Overrides = GetOverrides();
			if (Overrides == nullptr)
			{
				UE_LOGF(LogMetaSoundParameterOverride, Warning, "au.MetaSound.PrintDefaultOverrides: parameter overrides unavailable");
				return;
			}
			Overrides->LogRecordedOverrides();
		})
	);

	FAutoConsoleCommand GMetaSoundApplyConfigOverridesCommand(
		TEXT("au.MetaSound.ApplyConfigOverrides"),
		TEXT("Reloads MetaSound parameter overrides from config ([/Script/MetasoundEngine.MetaSoundParameterOverrides]) and records them (seed-only). Replaces what config contributed: entries dropped from config stop applying. Console-set values outrank config and are left standing.\n"),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			UMetaSoundParameterOverrides* Overrides = GetOverrides();
			if (Overrides == nullptr)
			{
				UE_LOGF(LogMetaSoundParameterOverride, Warning, "au.MetaSound.ApplyConfigOverrides: parameter overrides unavailable");
				return;
			}
			Overrides->ReloadAndApplyConfigOverrides();
		})
	);
}

void UMetaSoundParameterOverrides::Initialize()
{
	ConfigSectionsChangedHandle = FCoreDelegates::TSOnConfigSectionsChanged().AddUObject(
		this, &UMetaSoundParameterOverrides::OnConfigSectionsChanged);

	// Apply config overrides at init so a project can bake them into DefaultGame.ini with no hotfix
	// pipeline. Hotfixes then add to them.
	ReloadAndApplyConfigOverrides();
}

void UMetaSoundParameterOverrides::Shutdown()
{
	FCoreDelegates::TSOnConfigSectionsChanged().Remove(ConfigSectionsChangedHandle);
	ConfigSectionsChangedHandle.Reset();
}

void UMetaSoundParameterOverrides::OnConfigSectionsChanged(const FString& IniFilename, const TSet<FString>& SectionNames)
{
	if (!Metasound::ParameterOverride::ShouldReapplyForChangedSections(SectionNames))
	{
		return;
	}

	// The apply path is game thread only; see the check()s in ReloadAndApplyConfigOverrides and
	// AddDefaultOverride. The hotfix pipeline broadcasts on the game thread today, but marshal in case
	// that changes.
	if (!IsInGameThread())
	{
		AsyncTask(ENamedThreads::GameThread, [this]() { OnConfigSectionsChanged_GameThread(); });
		return;
	}
	OnConfigSectionsChanged_GameThread();
}

void UMetaSoundParameterOverrides::OnConfigSectionsChanged_GameThread()
{
	ReloadAndApplyConfigOverrides();
}

void UMetaSoundParameterOverrides::ReloadAndApplyConfigOverrides()
{
	check(IsInGameThread());
	ReloadConfig();
	// Counts what config holds, not what survives validation; ReplaceConfigOverrides warns per bad record.
	UE_LOGF(LogMetaSoundParameterOverride, Log, "Reloaded config; %d MetaSound parameter override record(s) in config", Overrides.Num());
	ReplaceConfigOverrides(Overrides);
}

void UMetaSoundParameterOverrides::GetRawOverridesForSource(const FTopLevelAssetPath& InAssetPath, TMap<FName, FString>& OutRaw) const
{
	OutRaw.Reset();
	if (!bHasAnyOverrides.load(std::memory_order_relaxed) || !InAssetPath.IsValid())
	{
		return;
	}

	FReadScopeLock ReadLock(RecordedOverridesLock);

	// Config first, then console over the top
	if (const TMap<FName, FString>* ConfigForAsset = ConfigOverrides.Find(InAssetPath))
	{
		OutRaw = *ConfigForAsset;
	}
	if (const TMap<FName, FString>* ConsoleForAsset = ConsoleOverrides.Find(InAssetPath))
	{
		OutRaw.Append(*ConsoleForAsset);
	}
}

bool UMetaSoundParameterOverrides::TryResolveOverrideValue(
	FName InInputName,
	const FString& InRawValue,
	EAudioParameterType InParamType,
	FAudioParameter& OutParameter,
	FString& OutError)
{
	// Transmittability is deliberately NOT checked here. It is checked at seed time against the input map
	// actually in play, which is the map that matters; duplicating it here would reject records that the
	// live-set path accepts.
	//
	// Object and ObjectArray fall through to the default case: a resolved parameter is stored in the
	// non-reflected FRuntimeInputData, which GC does not visit, so a TObjectPtr held there would dangle.
	switch (InParamType)
	{
	case EAudioParameterType::Float:
	{
		float ParsedFloat = 0.0f;
		if (!LexTryParseString(ParsedFloat, *InRawValue))
		{
			OutError = FString::Printf(TEXT("'%ls' not a float"), *InRawValue);
			return false;
		}
		OutParameter = FAudioParameter(InInputName, ParsedFloat);
		return true;
	}
	case EAudioParameterType::Integer:
	{
		int32 ParsedInt = 0;
		if (!LexTryParseString(ParsedInt, *InRawValue))
		{
			OutError = FString::Printf(TEXT("'%ls' not an int"), *InRawValue);
			return false;
		}
		OutParameter = FAudioParameter(InInputName, ParsedInt);
		return true;
	}
	case EAudioParameterType::Boolean:
	{
		bool ParsedBool = false;
		if (!FDefaultValueHelper::ParseBool(InRawValue, ParsedBool))
		{
			OutError = FString::Printf(TEXT("'%ls' not a bool"), *InRawValue);
			return false;
		}
		OutParameter = FAudioParameter(InInputName, ParsedBool);
		return true;
	}
	case EAudioParameterType::String:
		OutParameter = FAudioParameter(InInputName, InRawValue);
		return true;
	default:
		OutError = FString::Printf(TEXT("Graph input '%ls' type not supported for parameter override"), *InInputName.ToString());
		return false;
	}
}

void UMetaSoundParameterOverrides::RepublishLoadedSource(const FTopLevelAssetPath& InAssetPath) const
{
	UMetaSoundSource* Source = Metasound::ParameterOverride::FindLoadedSource(InAssetPath);
	if (Source == nullptr)
	{
		return;
	}

	// An empty result is meaningful, not a reason to skip: it is how removing an asset's last record gets the
	// authored defaults back into the map.
	TMap<FName, FString> RawForSource;
	GetRawOverridesForSource(InAssetPath, RawForSource);
	Source->RebuildRuntimeInputMap(RawForSource);
}

bool UMetaSoundParameterOverrides::RecordConsoleOverride(const FMetaSoundParameterOverride& InOverride, FTopLevelAssetPath& OutAssetPath, FString& OutError)
{
	check(IsInGameThread());

	if (!Metasound::ParameterOverride::ValidateOverride(InOverride, OutAssetPath, OutError))
	{
		return false;
	}

	// If the source is already loaded, we can validate against it directly rather than recording an invalid override
	if (const UMetaSoundSource* Source = Metasound::ParameterOverride::FindLoadedSource(OutAssetPath))
	{
		if (!Metasound::ParameterOverride::ValidateValueAgainstSource(*Source, InOverride, OutError))
		{
			return false;
		}
	}

	FWriteScopeLock WriteLock(RecordedOverridesLock);
	ConsoleOverrides.FindOrAdd(OutAssetPath).Add(InOverride.Input, InOverride.Value);
	bHasAnyOverrides.store(true, std::memory_order_relaxed);
	return true;
}

bool UMetaSoundParameterOverrides::AddDefaultOverride(const FMetaSoundParameterOverride& InOverride, FString& OutError)
{
	FTopLevelAssetPath AssetPath;
	if (!RecordConsoleOverride(InOverride, AssetPath, OutError))
	{
		return false;
	}

	RepublishLoadedSource(AssetPath);
	return true;
}

bool UMetaSoundParameterOverrides::RemoveDefaultOverride(const FString& InAsset, FName InInput, FString& OutError)
{
	check(IsInGameThread());

	FTopLevelAssetPath AssetPath;
	if (!Metasound::ParameterOverride::TryParseAssetPath(InAsset, AssetPath, OutError))
	{
		return false;
	}
	if (InInput.IsNone())
	{
		OutError = TEXT("Remove requires an Input");
		return false;
	}

	{
		FWriteScopeLock WriteLock(RecordedOverridesLock);

		auto RemoveFrom = [&AssetPath, InInput](TMap<FTopLevelAssetPath, TMap<FName, FString>>& InPlane)
		{
			TMap<FName, FString>* PerInput = InPlane.Find(AssetPath);
			if (PerInput == nullptr || PerInput->Remove(InInput) == 0)
			{
				return false;
			}
			if (PerInput->IsEmpty())
			{
				InPlane.Remove(AssetPath);
			}
			return true;
		};

		// Both run; short-circuiting would leave the console value standing when config also had one.
		const bool bRemovedConfig = RemoveFrom(ConfigOverrides);
		const bool bRemovedConsole = RemoveFrom(ConsoleOverrides);
		if (!bRemovedConfig && !bRemovedConsole)
		{
			OutError = FString::Printf(TEXT("No recorded override for input '%ls' on '%ls'"), *InInput.ToString(), *AssetPath.ToString());
			return false;
		}
		bHasAnyOverrides.store(!ConfigOverrides.IsEmpty() || !ConsoleOverrides.IsEmpty(), std::memory_order_relaxed);
	}

	RepublishLoadedSource(AssetPath);
	return true;
}

void UMetaSoundParameterOverrides::ReplaceConfigOverrides(TConstArrayView<FMetaSoundParameterOverride> InOverrides)
{
	check(IsInGameThread());

	TArray<TPair<FTopLevelAssetPath, const FMetaSoundParameterOverride*>> ValidRecords;
	ValidRecords.Reserve(InOverrides.Num());
	for (const FMetaSoundParameterOverride& Override : InOverrides)
	{
		FTopLevelAssetPath AssetPath;
		FString ValidateError;
		if (Metasound::ParameterOverride::ValidateOverride(Override, AssetPath, ValidateError))
		{
			ValidRecords.Emplace(AssetPath, &Override);
			continue;
		}

		UE_LOGF(LogMetaSoundParameterOverride, Warning, "MetaSound parameter override skipped: input '%ls' = '%ls' on '%ls': %ls",
			*Override.Input.ToString(), *Override.Value, *Override.Asset, *ValidateError);
	}

	TSet<FTopLevelAssetPath> TouchedAssets;
	{
		FWriteScopeLock WriteLock(RecordedOverridesLock);

		ConfigOverrides.GetKeys(TouchedAssets);
		ConfigOverrides.Reset();

		// Among config records the last one wins. InOverrides is the merged config array
		for (const TPair<FTopLevelAssetPath, const FMetaSoundParameterOverride*>& Valid : ValidRecords)
		{
			ConfigOverrides.FindOrAdd(Valid.Key).Add(Valid.Value->Input, Valid.Value->Value);
			TouchedAssets.Add(Valid.Key);
		}

		bHasAnyOverrides.store(!ConfigOverrides.IsEmpty() || !ConsoleOverrides.IsEmpty(), std::memory_order_relaxed);
	}

	for (const FTopLevelAssetPath& AssetPath : TouchedAssets)
	{
		RepublishLoadedSource(AssetPath);
	}
}

void UMetaSoundParameterOverrides::LogRecordedOverrides() const
{
	FReadScopeLock ReadLock(RecordedOverridesLock);

	if (ConfigOverrides.IsEmpty() && ConsoleOverrides.IsEmpty())
	{
		UE_LOGF(LogMetaSoundParameterOverride, Display, "No MetaSound parameter overrides recorded");
		return;
	}

	TSet<FTopLevelAssetPath> AllAssets;
	ConfigOverrides.GetKeys(AllAssets);

	TSet<FTopLevelAssetPath> ConsoleAssets;
	ConsoleOverrides.GetKeys(ConsoleAssets);

	AllAssets.Append(ConsoleAssets);

	for (const FTopLevelAssetPath& AssetPath : AllAssets)
	{
		UE_LOGF(LogMetaSoundParameterOverride, Display, "%ls", *AssetPath.ToString());

		const TMap<FName, FString>* ConsoleForAsset = ConsoleOverrides.Find(AssetPath);

		if (const TMap<FName, FString>* ConfigForAsset = ConfigOverrides.Find(AssetPath))
		{
			for (const TPair<FName, FString>& InputPair : *ConfigForAsset)
			{
				const bool bShadowed = ConsoleForAsset && ConsoleForAsset->Contains(InputPair.Key);
				UE_LOGF(LogMetaSoundParameterOverride, Display, "  %ls = %ls  (config%ls)",
					*InputPair.Key.ToString(), *InputPair.Value,
					bShadowed ? TEXT(", overridden by console") : TEXT(""));
			}
		}

		if (ConsoleForAsset != nullptr)
		{
			for (const TPair<FName, FString>& InputPair : *ConsoleForAsset)
			{
				UE_LOGF(LogMetaSoundParameterOverride, Display, "  %ls = %ls  (console)",
					*InputPair.Key.ToString(), *InputPair.Value);
			}
		}
	}
}

bool UMetaSoundParameterOverrides::SetInputParameterLive(const FMetaSoundParameterOverride& InOverride, FString& OutError)
{
	check(IsInGameThread());

	if (InOverride.Input.IsNone())
	{
		OutError = TEXT("Record has empty Input");
		return false;
	}

	FTopLevelAssetPath AssetPath;
	if (!Metasound::ParameterOverride::TryParseAssetPath(InOverride.Asset, AssetPath, OutError))
	{
		return false;
	}

	UMetaSoundSource* Source = Metasound::ParameterOverride::FindLoadedSource(AssetPath);
	if (Source == nullptr)
	{
		OutError = FString::Printf(TEXT("MetaSound source '%ls' not found (loaded)"), *AssetPath.ToString());
		return false;
	}

	EAudioParameterType InputParamType = EAudioParameterType::None;
	if (!Source->TryGetRuntimeInputType(InOverride.Input, InputParamType))
	{
		OutError = FString::Printf(TEXT("Graph input '%ls' not found (or not transmittable) on '%ls'"),
			*InOverride.Input.ToString(), *AssetPath.ToString());
		return false;
	}

	FAudioParameter LiveParameter;
	if (!TryResolveOverrideValue(InOverride.Input, InOverride.Value, InputParamType, LiveParameter, OutError))
	{
		return false;
	}
	Metasound::ParameterOverride::PushGraphInputToLiveInstances(*Source, LiveParameter);
	return true;
}
