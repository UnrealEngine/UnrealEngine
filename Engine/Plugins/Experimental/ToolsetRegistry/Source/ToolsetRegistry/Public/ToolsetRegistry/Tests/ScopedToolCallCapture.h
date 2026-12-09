// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AnalyticsEventAttribute.h"
#include "HAL/IConsoleManager.h"
#include "Templates/UnrealTemplate.h"
#include "ToolsetRegistry/ToolsetRegistryAnalytics.h"

namespace UE::ToolsetRegistry::Tests
{
	class FScopedAnalyticsVariableOverride : FNoncopyable
	{
	public:
		explicit FScopedAnalyticsVariableOverride(IConsoleVariable& Variable)
			: Variable(Variable), bWasEnabled(Variable.GetBool()), bConsolePriority((Variable.GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole)
		{
			SetEnabled(true);
		}

		~FScopedAnalyticsVariableOverride()
		{
			if (bConsolePriority)
			{
				SetEnabled(bWasEnabled);
			}
			else
			{
				Variable.Unset(ECVF_SetByTemp, OverrideTag);
			}
		}

		void SetEnabled(bool bEnabled)
		{
			if (bConsolePriority)
			{
				Variable.ReplaceCurrentPriorityAndTag(bEnabled, ECVF_SetByConsole, ECVF_SetByConsole);
			}
			else
			{
				Variable.Set(bEnabled, ECVF_SetByTemp, OverrideTag);
			}
		}

		bool WasEnabled() const { return bWasEnabled; }

	private:
		IConsoleVariable& Variable;
		const bool bWasEnabled;
		const bool bConsolePriority;
		const FName OverrideTag{TEXT("ToolsetRegistryAnalyticsTest")};
	};

	class FScopedToolCallAnalyticsOverride : FNoncopyable
	{
	public:
		explicit FScopedToolCallAnalyticsOverride(IConsoleVariable& Variable)
			: Registry(Variable), Legacy(*IConsoleManager::Get().FindConsoleVariable(TEXT("ModelContextProtocol.EnableAnalytics")))
		{
		}

		bool WasEnabled() const { return Registry.WasEnabled() && Legacy.WasEnabled(); }
		void SetEnabled(bool bEnabled) { Registry.SetEnabled(bEnabled); }
		void SetLegacyEnabled(bool bEnabled) { Legacy.SetEnabled(bEnabled); }

	private:
		FScopedAnalyticsVariableOverride Registry;
		FScopedAnalyticsVariableOverride Legacy;
	};

	class FScopedToolCallCapture : FNoncopyable
	{
	public:
		FScopedToolCallCapture(FStringView ToolsetName, bool bForwardOtherEvents, Analytics::FRecordEvent Capture, TFunction<bool()> CanRecord = {})
		{
			PreviousCanRecord = Analytics::SetCanRecordEvent([this, CapturedName = FString(ToolsetName), bForwardOtherEvents, CanRecord = MoveTemp(CanRecord)](FStringView Name)
			{
				if (Name.Equals(CapturedName, ESearchCase::CaseSensitive))
				{
					return !CanRecord || CanRecord();
				}
				return bForwardOtherEvents && (!PreviousCanRecord || PreviousCanRecord(Name));
			});
			const FString ToolsetHash = LexToString(Analytics::HashIdentifier(ToolsetName));
			PreviousCallback = Analytics::SetRecordEvent([this, ToolsetHash, bForwardOtherEvents, Capture = MoveTemp(Capture)](const FString& Name, const TArray<FAnalyticsEventAttribute>& Attributes)
			{
				const FAnalyticsEventAttribute* NameHash = Attributes.FindByPredicate([](const FAnalyticsEventAttribute& Attribute) { return Attribute.GetName() == TEXT("ToolsetNameHash"); });
				if (NameHash && NameHash->GetValue() == ToolsetHash)
				{
					Capture(Name, Attributes);
				}
				else if (bForwardOtherEvents && PreviousCallback)
				{
					PreviousCallback(Name, Attributes);
				}
			});
		}

		~FScopedToolCallCapture()
		{
			Analytics::SetRecordEvent(MoveTemp(PreviousCallback));
			Analytics::SetCanRecordEvent(MoveTemp(PreviousCanRecord));
		}

	private:
		Analytics::FRecordEvent PreviousCallback;
		Analytics::FCanRecordEvent PreviousCanRecord;
	};
}

#endif
