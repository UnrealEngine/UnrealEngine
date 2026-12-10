// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Queries/QueryContextCapabilities/DebugManagement.h"

#include "DataStorage/Debug/Log.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/IConsoleManager.h"
#include "Misc/StringBuilder.h"
#include "Queries/DirectContextEnvironment.h"
#include "TableManager.h"
#include "TypedElementDatabaseEnvironment.h"
#include "UObject/Class.h"

namespace UE::Editor::DataStorage::Queries::Private
{
	/** Writes every debug option on its own line, together with the documentation of what it enables. */
	static void ListDebugOptions(FStringBuilderBase& Output)
	{
		const UEnum* Enum = StaticEnum<EDebugOptions>();
		const int32 Count = Enum->ContainsExistingMax() ? Enum->NumEnums() - 1 : Enum->NumEnums();
		Output << TEXT("Available debug options:");
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (Enum->GetValueByIndex(Index) != 0)
			{
				Output << TEXT("\n    ") << Enum->GetNameStringByIndex(Index) << TEXT(": ")
					<< Enum->GetToolTipTextByIndex(Index).ToString();
			}
		}
	}

	/**
	 * Converts a list of option names, separated by commas or spaces, into flags. Returns false if no names were provided or any name
	 * isn't an option, in which case the available options are logged.
	 */
	static bool ParseDebugOptions(EDebugOptions& Options, const TArray<FString>& Arguments)
	{
		const UEnum* Enum = StaticEnum<EDebugOptions>();
		bool bIsValid = true;
		Options = EDebugOptions::None;
		for (const FString& Argument : Arguments)
		{
			TArray<FString> Names;
			Argument.ParseIntoArray(Names, TEXT(","));
			for (FString& Name : Names)
			{
				Name.TrimStartAndEndInline();
				const int64 Value = Enum->GetValueByNameString(Name);
				if (Value != INDEX_NONE && Value != 0)
				{
					Options |= static_cast<EDebugOptions>(Value);
				}
				else
				{
					UE_LOGF(LogEditorDataStorage, Warning, "'%ls' isn't a debug option.", *Name);
					bIsValid = false;
				}
			}
		}
		// Each valid name sets a flag, so no flags means no names were given, as with no arguments or only commas.
		bIsValid = bIsValid && Options != EDebugOptions::None;
		if (!bIsValid)
		{
			TStringBuilder<1024> AvailableOptions;
			ListDebugOptions(AvailableOptions);
			UE_LOGF(LogEditorDataStorage, Log, "%ls", AvailableOptions.ToString());
		}
		return bIsValid;
	}

	static FAutoConsoleCommand EnableDebugOptionsCommand(
		TEXT("TEDS.Debug.Options.Enable"),
		TEXT("Enables one or more debug options, given as a comma separated list of names. Every enable has to be paired with a ")
		TEXT("TEDS.Debug.Options.Disable. Run without arguments to list the available options."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Arguments)
			{
				EDebugOptions Options;
				if (ParseDebugOptions(Options, Arguments))
				{
					if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
					{
						DataStorage->EnableDebugOptions(Options);
					}
				}
			}));

	static FAutoConsoleCommand DisableDebugOptionsCommand(
		TEXT("TEDS.Debug.Options.Disable"),
		TEXT("Releases one enable of each of the debug options, given as a comma separated list of names. Run without arguments to list ")
		TEXT("the available options."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Arguments)
			{
				EDebugOptions Options;
				if (ParseDebugOptions(Options, Arguments))
				{
					if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
					{
						// Options that aren't enabled are skipped, as disabling them would only trip the check for unbalanced disables.
						EDebugOptions EnabledOptions = EDebugOptions::None;
						const UEnum* Enum = StaticEnum<EDebugOptions>();
						const int32 Count = Enum->ContainsExistingMax() ? Enum->NumEnums() - 1 : Enum->NumEnums();
						for (int32 Index = 0; Index < Count; ++Index)
						{
							const EDebugOptions Option = static_cast<EDebugOptions>(Enum->GetValueByIndex(Index));
							if (Option != EDebugOptions::None && EnumHasAnyFlags(Options, Option))
							{
								if (DataStorage->AreDebugOptionsEnabled(Option))
								{
									EnabledOptions |= Option;
								}
								else
								{
									UE_LOGF(LogEditorDataStorage, Warning, "'%ls' isn't enabled, so there's nothing to disable.",
										*Enum->GetNameStringByIndex(Index));
								}
							}
						}
						DataStorage->DisableDebugOptions(EnabledOptions);
					}
				}
			}));
} // namespace UE::Editor::DataStorage::Queries::Private

namespace UE::Editor::DataStorage::Queries
{
	void FDebugManagementContextCapability::EnableDebugOptions(FDirectContextEnvironment& Environment, EDebugOptions Options)
	{
		FTableManager& TableManager = Environment.GetEnvironment()->GetTableManager();
		if (EnumHasAnyFlags(Options, EDebugOptions::TableMirror))
		{
			TableManager.EnableTableMirroring(true);
		}
		if (EnumHasAnyFlags(Options, EDebugOptions::MemoryTracking))
		{
			TableManager.EnableTableMemoryTracking(true);
		}
	}

	void FDebugManagementContextCapability::DisableDebugOptions(FDirectContextEnvironment& Environment, EDebugOptions Options)
	{
		FTableManager& TableManager = Environment.GetEnvironment()->GetTableManager();
		if (EnumHasAnyFlags(Options, EDebugOptions::TableMirror))
		{
			TableManager.EnableTableMirroring(false);
		}
		if (EnumHasAnyFlags(Options, EDebugOptions::MemoryTracking))
		{
			TableManager.EnableTableMemoryTracking(false);
		}
	}

	bool FDebugManagementContextCapability::AreDebugOptionsEnabled(const FDirectContextEnvironment& Environment, EDebugOptions Options)
	{
		const FTableManager& TableManager = Environment.GetEnvironment()->GetTableManager();
		bool bAreEnabled = true;
		if (EnumHasAnyFlags(Options, EDebugOptions::TableMirror))
		{
			bAreEnabled = bAreEnabled && TableManager.IsTableMirroringEnabled();
		}
		if (EnumHasAnyFlags(Options, EDebugOptions::MemoryTracking))
		{
			bAreEnabled = bAreEnabled && TableManager.IsTableMemoryTrackingEnabled();
		}
		return bAreEnabled;
	}
} // namespace UE::Editor::DataStorage::Queries
