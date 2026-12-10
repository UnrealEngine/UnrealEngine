// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataDrivenCVars/DataDrivenCVars.h"
#include "Engine/Engine.h"
#include "HAL/ConsoleManager.h"
#include "Logging/StructuredLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataDrivenCVars)

DEFINE_LOG_CATEGORY_STATIC(LogDataDrivenCVars, Log, All);

const FString& FDataDrivenConsoleVariable::GetToolTip() const
{
#if DATADRIVENCVAR_WITH_TOOLTIPS
	return ToolTip;
#else
	static FString Empty;
	return Empty;
#endif
}

void UDataDrivenConsoleVariableSettings::OnDataDrivenChange(IConsoleVariable* CVar)
{
	if (UDataDrivenCVarEngineSubsystem* Subsystem = GEngine ? GEngine->GetEngineSubsystem<UDataDrivenCVarEngineSubsystem>() : nullptr)
	{
		Subsystem->OnDataDrivenCVarDelegate.Broadcast(IConsoleManager::Get().FindConsoleObjectName(CVar));
	}
}

FName UDataDrivenConsoleVariableSettings::GetCategoryName() const
{
	return FName("Engine");
}

void UDataDrivenConsoleVariableSettings::BeginDestroy()
{
	Super::BeginDestroy();

	if (!RegisteredCVars.IsEmpty())
	{
		IConsoleManager& ConsoleManager = IConsoleManager::Get();
		for (const FName& RegisteredCVar : RegisteredCVars)
		{
			ConsoleManager.UnregisterConsoleObject(*RegisteredCVar.ToString(), false);
		}

		RegisteredCVars.Empty();
	}
}

void UDataDrivenConsoleVariableSettings::PostInitProperties()
{
	Super::PostInitProperties();
	RegisterCVars();
}

void UDataDrivenConsoleVariableSettings::PostReloadConfig(FProperty* PropertyThatWasLoaded)
{
	Super::PostReloadConfig(PropertyThatWasLoaded);
	RegisterCVars();
}

#if WITH_EDITOR
void UDataDrivenConsoleVariableSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	RegisterCVars();
}
#endif // #if WITH_EDITOR

void UDataDrivenConsoleVariableSettings::RegisterCVars()
{
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		// Only work with the default copy
		return;
	}

	IConsoleManager& ConsoleManager = IConsoleManager::Get();

	TSet<FName> BackupCVars = MoveTemp(RegisteredCVars);
	RegisteredCVars.Empty(CVarsArray.Num());

	for (FDataDrivenConsoleVariable& CVar : CVarsArray)
	{
		if (CVar.Name.IsNone())
		{
			UE_LOGFMT(LogDataDrivenCVars, Verbose, "DataDrivenCvar missing name: Tooltip({Tooltip}), Type({Type})", CVar.GetToolTip(), UEnum::GetValueAsName(CVar.Type));
			continue;
		}

		const FString CVarNameString = CVar.Name.ToString();
		const bool bWasRegistered = BackupCVars.Remove(CVar.Name) > 0;

		// Check for previous registration and if it can be reused
		IConsoleVariable* ConsoleVariable = ConsoleManager.FindConsoleVariable(*CVarNameString);

		if (ConsoleVariable)
		{
			if (!bWasRegistered)
			{
				if (RegisteredCVars.Contains(CVar.Name))
				{
					UE_LOGFMT(LogDataDrivenCVars, Log, "DataDrivenCvar ({Name}) already exists. Ignoring", CVar.Name);
				}
				else
				{
					UE_LOGFMT(LogDataDrivenCVars, Log, "CVar ({Name}) already exists. Ignoring", CVar.Name);
				}
				continue;
			}

			const bool bIsSameType =
				CVar.Type == FDataDrivenCVarType::CVarFloat ? ConsoleVariable->IsVariableFloat() :
				CVar.Type == FDataDrivenCVarType::CVarInt ? ConsoleVariable->IsVariableInt() :
				ConsoleVariable->IsVariableBool();

			if (bIsSameType)
			{
				// Don't call set if the value didn't change, there's no internal check so this could fire the callback
				// hundreds of times in row for nothing
				auto TrySetCVar = [ConsoleVariable](const FString& NewValue)
				{
					// GetDefaultValue converts to FString, but we'll take the temporary hit over calling the callback for each one since that can lead into unknown
					// amounts of BP callbacks. Set would already have converted to a string so there's no extra cost there.
					if (ConsoleVariable->GetDefaultValue() != NewValue)
					{
						ConsoleVariable->Set(*NewValue, ECVF_SetByConstructor);
					}
				};

				// Refresh default value
				switch (CVar.Type)
				{
					case FDataDrivenCVarType::CVarBool: TrySetCVar(CVar.DefaultValueBool ? TEXT("1") : TEXT("0")); break;
					case FDataDrivenCVarType::CVarInt: TrySetCVar(*FString::Printf(TEXT("%d"), CVar.DefaultValueInt)); break;
					case FDataDrivenCVarType::CVarFloat: TrySetCVar(*FString::Printf(TEXT("%g"), CVar.DefaultValueFloat)); break;
				}

				ConsoleVariable->SetHelp(*CVar.GetToolTip());
			}
			else
			{
				if (RegisteredCVars.Contains(CVar.Name))
				{
					UE_LOGFMT(LogDataDrivenCVars, Verbose, "Type mismatch, replacing duplicate DataDrivenCvar ({Name})", CVar.Name);
				}
				else
				{
					UE_LOGFMT(LogDataDrivenCVars, Verbose, "Type mismatch, replacing with DataDrivenCvar ({Name})", CVar.Name);
				}
				
				// If anything changed unregister it now so we can re-register it with the correct data
				ConsoleManager.UnregisterConsoleObject(*CVarNameString, false);
				ConsoleVariable = nullptr;
			}
		}

		// Register it it didn't already exist
		if (!ConsoleVariable)
		{
			if (CVar.Type == FDataDrivenCVarType::CVarInt)
			{
				ConsoleVariable = ConsoleManager.RegisterConsoleVariable(*CVarNameString, CVar.DefaultValueInt, *CVar.GetToolTip(), ECVF_Scalability);
			}
			else if (CVar.Type == FDataDrivenCVarType::CVarBool)
			{
				ConsoleVariable = ConsoleManager.RegisterConsoleVariable(*CVarNameString, CVar.DefaultValueBool, *CVar.GetToolTip(), ECVF_Scalability);
			}
			else
			{
				ConsoleVariable = ConsoleManager.RegisterConsoleVariable(*CVarNameString, CVar.DefaultValueFloat, *CVar.GetToolTip(), ECVF_Scalability);
			}

			ConsoleVariable->SetOnChangedCallback(FConsoleVariableDelegate::CreateStatic(UDataDrivenConsoleVariableSettings::OnDataDrivenChange));
		}

		RegisteredCVars.Add(CVar.Name);
	}

	// Cleanup any unused cvars
	for (const FName& RegisteredCVar : BackupCVars)
	{
		ConsoleManager.UnregisterConsoleObject(*RegisteredCVar.ToString(), false);
	}
}
