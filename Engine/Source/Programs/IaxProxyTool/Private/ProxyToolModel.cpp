// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProxyToolModel.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "String/LexFromString.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#	include <winsock2.h>
#	include <ws2tcpip.h>
#include "Windows/HideWindowsPlatformTypes.h"

#include <cstring>

namespace UE::IoStore::ProxyTool
{

////////////////////////////////////////////////////////////////////////////////
template <typename EffectType>
static int32 CountChange(const Proxy::TProxyOverride<EffectType>& Old, const Proxy::TProxyOverride<EffectType>& New)
{
	if (Old.State != New.State)
	{
		return 1;
	}

	/** An effect that is off keeps its values, and Apply is what saves them, so they count too. */
	return (New.State != Proxy::EProxyOverride::Inherit && Old.Value != New.Value) ? 1 : 0;
}

////////////////////////////////////////////////////////////////////////////////
int32 CountRuleChanges(const Proxy::FProxyRule& Old, const Proxy::FProxyRule& New)
{
	return CountChange(Old.Lag, New.Lag)
		+ CountChange(Old.Stall, New.Stall)
		+ CountChange(Old.Bandwidth, New.Bandwidth)
		+ CountChange(Old.Corruption, New.Corruption)
		+ CountChange(Old.Block, New.Block);
}

////////////////////////////////////////////////////////////////////////////////
template <typename EffectType>
static void SetDownloadOnly(Proxy::TProxyOverride<EffectType>& Override)
{
	Override.Value.bDownload = true;
	Override.Value.bUpload = false;
}

////////////////////////////////////////////////////////////////////////////////
const Proxy::FProxyRule& GetDefaultRule()
{
	static const Proxy::FProxyRule DefaultRule = [] ()
	{
		Proxy::FProxyRule Rule;
		SetDownloadOnly(Rule.Lag);
		SetDownloadOnly(Rule.Stall);
		SetDownloadOnly(Rule.Bandwidth);
		SetDownloadOnly(Rule.Corruption);
		return Rule;
	}();

	return DefaultRule;
}

////////////////////////////////////////////////////////////////////////////////
static const Proxy::FProxyRule* FindRule(const TArray<Proxy::FProxyTargetRule>& Rules, const Proxy::FProxyTarget& Target)
{
	for (const Proxy::FProxyTargetRule& TargetRule : Rules)
	{
		if (TargetRule.Target == Target)
		{
			return &TargetRule.Rule;
		}
	}

	return nullptr;
}

////////////////////////////////////////////////////////////////////////////////
static const Proxy::FProxyRule& GetRuleOrEmpty(const TArray<Proxy::FProxyTargetRule>& Rules, const Proxy::FProxyTarget& Target)
{
	const Proxy::FProxyRule* Rule = FindRule(Rules, Target);
	return Rule ? *Rule : GetDefaultRule();
}

////////////////////////////////////////////////////////////////////////////////
FString FormatIp(uint32 NetworkOrderIp)
{
	uint8 Bytes[4];
	std::memcpy(Bytes, &NetworkOrderIp, sizeof(Bytes));
	return FString::Printf(TEXT("%u.%u.%u.%u"), Bytes[0], Bytes[1], Bytes[2], Bytes[3]);
}

////////////////////////////////////////////////////////////////////////////////
FString FormatTarget(const Proxy::FProxyTarget& Target)
{
	return (Target.Kind == Proxy::EProxyTargetKind::AllTraffic) ? FString(TEXT("All traffic")) : FormatIp(Target.Ip);
}

////////////////////////////////////////////////////////////////////////////////
FString FormatBytes(uint64 Bytes)
{
	if (Bytes < 1024)
	{
		return FString::Printf(TEXT("%llu B"), Bytes);
	}

	if (Bytes < (1ull << 20))
	{
		return FString::Printf(TEXT("%.1f KiB"), Bytes / 1024.0);
	}

	if (Bytes < (1ull << 30))
	{
		return FString::Printf(TEXT("%.1f MiB"), Bytes / double(1ull << 20));
	}

	return FString::Printf(TEXT("%.2f GiB"), Bytes / double(1ull << 30));
}

////////////////////////////////////////////////////////////////////////////////
static bool ParseIpv4(const FString& Text, uint32& OutIp)
{
	in_addr Address;
	if (InetPtonW(AF_INET, *Text, &Address) != 1)
	{
		return false;
	}

	std::memcpy(&OutIp, &Address, sizeof(OutIp));
	return true;
}

/**
 * One line per target: Rule=<target>|<lag>|<stall>|<bandwidth>|<corruption>|<block>.
 * Each effect is I (inherit), O:<values> (off) or N:<values> (on). Off keeps its values so turning
 * the effect back on restores them. A bare O, written by older versions, is off with default values.
 */
namespace RuleText
{

////////////////////////////////////////////////////////////////////////////////
template <typename EffectType, typename WriteFunc>
static void AppendOverride(FString& Out, const Proxy::TProxyOverride<EffectType>& Override, WriteFunc&& WriteValue)
{
	Out += TEXT("|");
	switch (Override.State)
	{
	case Proxy::EProxyOverride::Inherit:
		Out += TEXT("I");
		break;

	case Proxy::EProxyOverride::Off:
		Out += TEXT("O:");
		WriteValue(Out, Override.Value);
		break;

	case Proxy::EProxyOverride::On:
		Out += TEXT("N:");
		WriteValue(Out, Override.Value);
		break;
	}
}

////////////////////////////////////////////////////////////////////////////////
static FString Write(const Proxy::FProxyTargetRule& TargetRule)
{
	const Proxy::FProxyTarget& Target = TargetRule.Target;
	FString Out = (Target.Kind == Proxy::EProxyTargetKind::AllTraffic) ? FString(TEXT("All")) : FormatIp(Target.Ip);

	const Proxy::FProxyRule& Rule = TargetRule.Rule;
	AppendOverride(Out, Rule.Lag, [] (FString& Text, const Proxy::FLagEffect& Effect)
	{
		Text += FString::Printf(TEXT("%u"), Effect.DelayMs);
	});
	AppendOverride(Out, Rule.Stall, [] (FString& Text, const Proxy::FStallEffect& Effect)
	{
		Text += FString::Printf(TEXT("%.9g,%u"), Effect.PercentOfTime, Effect.DurationMs);
	});
	AppendOverride(Out, Rule.Bandwidth, [] (FString& Text, const Proxy::FBandwidthEffect& Effect)
	{
		Text += FString::Printf(TEXT("%u"), Effect.KiBPerSecond);
	});
	AppendOverride(Out, Rule.Corruption, [] (FString& Text, const Proxy::FCorruptionEffect& Effect)
	{
		Text += FString::Printf(TEXT("%.9g"), Effect.PercentPerSecond);
	});
	AppendOverride(Out, Rule.Block, [] (FString& Text, const Proxy::FBlockEffect& Effect)
	{
		Text += FString::Printf(TEXT("%u"), static_cast<uint32>(Effect.Mode));
	});

	return Out;
}

////////////////////////////////////////////////////////////////////////////////
/** Values must be numbers. */
template <typename EffectType, typename ReadFunc>
static bool ReadOverride(const FString& Text, int32 ValueCount, Proxy::TProxyOverride<EffectType>& Out, ReadFunc&& ReadValue)
{
	if (Text == TEXT("I"))
	{
		Out.State = Proxy::EProxyOverride::Inherit;
		return true;
	}

	if (Text == TEXT("O"))
	{
		Out.State = Proxy::EProxyOverride::Off;
		return true;
	}

	const bool bOn = Text.StartsWith(TEXT("N:"));
	if (!bOn && !Text.StartsWith(TEXT("O:")))
	{
		return false;
	}

	TArray<FString> Values;
	Text.Mid(2).ParseIntoArray(Values, TEXT(","), false);
	if (Values.Num() != ValueCount)
	{
		return false;
	}

	if (!ReadValue(Values, Out.Value))
	{
		return false;
	}

	Out.State = bOn ? Proxy::EProxyOverride::On : Proxy::EProxyOverride::Off;
	return true;
}

////////////////////////////////////////////////////////////////////////////////
static bool ReadFlag(const FString& Text, bool& bOutValue)
{
	bOutValue = (Text == TEXT("1"));
	return bOutValue || Text == TEXT("0");
}

////////////////////////////////////////////////////////////////////////////////
static bool Read(const FString& Line, Proxy::FProxyTargetRule& OutRule)
{
	TArray<FString> Parts;
	Line.ParseIntoArray(Parts, TEXT("|"), false);
	if (Parts.Num() != 6)
	{
		return false;
	}

	if (Parts[0] != TEXT("All"))
	{
		uint32 Ip = 0;
		if (!ParseIpv4(Parts[0], Ip))
		{
			return false;
		}
		OutRule.Target = Proxy::FProxyTarget::ForIp(Ip);
	}

	Proxy::FProxyRule& Rule = OutRule.Rule;
	return ReadOverride(Parts[1], 1, Rule.Lag, [] (const TArray<FString>& Values, Proxy::FLagEffect& Effect)
		{
			return LexTryParseString(Effect.DelayMs, *Values[0]);
		})
		&& ReadOverride(Parts[2], 2, Rule.Stall, [] (const TArray<FString>& Values, Proxy::FStallEffect& Effect)
		{
			return LexTryParseString(Effect.PercentOfTime, *Values[0]) && LexTryParseString(Effect.DurationMs, *Values[1]);
		})
		&& ReadOverride(Parts[3], 1, Rule.Bandwidth, [] (const TArray<FString>& Values, Proxy::FBandwidthEffect& Effect)
		{
			return LexTryParseString(Effect.KiBPerSecond, *Values[0]);
		})
		&& ReadOverride(Parts[4], 1, Rule.Corruption, [] (const TArray<FString>& Values, Proxy::FCorruptionEffect& Effect)
		{
			return LexTryParseString(Effect.PercentPerSecond, *Values[0]);
		})
		&& ReadOverride(Parts[5], 1, Rule.Block, [] (const TArray<FString>& Values, Proxy::FBlockEffect& Effect)
		{
			bool bRefuse = false;
			if (!ReadFlag(Values[0], bRefuse))
			{
				return false;
			}

			Effect.Mode = bRefuse ? Proxy::EProxyBlockMode::Refuse : Proxy::EProxyBlockMode::BlackHole;
			return true;
		});
}

} // namespace RuleText

////////////////////////////////////////////////////////////////////////////////
static FString GetSettingsPath()
{
	return FPaths::ProjectSavedDir() / TEXT("IaxProxyTool.ini");
}

////////////////////////////////////////////////////////////////////////////////
void FProxyToolModel::LoadSettings()
{
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *GetSettingsPath()))
	{
		return;
	}

	for (const FString& Line : Lines)
	{
		FString Key;
		FString Value;
		if (!Line.Split(TEXT("="), &Key, &Value))
		{
			continue;
		}

		if (Key == TEXT("Port"))
		{
			uint32 Number = 0;
			LexFromString(Number, *Value);
			if (Number > 0 && Number <= MAX_uint16)
			{
				Port = static_cast<uint16>(Number);
			}
		}
		else if (Key == TEXT("AllowLan"))
		{
			bAllowLan = (Value == TEXT("1"));
		}
		else if (Key == TEXT("Rule"))
		{
			Proxy::FProxyTargetRule TargetRule;
			TargetRule.Rule = GetDefaultRule();
			if (!RuleText::Read(Value, TargetRule))
			{
				continue;
			}

			if (FindRule(SavedRules, TargetRule.Target))
			{
				continue;
			}

			if (TargetRule.Target.Kind == Proxy::EProxyTargetKind::AllTraffic)
			{
				PendingRules.Add(TargetRule);
			}
			SavedRules.Add(MoveTemp(TargetRule));
		}
	}
}

////////////////////////////////////////////////////////////////////////////////
void FProxyToolModel::SaveSettings()
{
	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("Port=%u"), Port));
	Lines.Add(FString::Printf(TEXT("AllowLan=%d"), bAllowLan ? 1 : 0));
	for (const Proxy::FProxyTargetRule& TargetRule : AppliedRules)
	{
		Lines.Add(TEXT("Rule=") + RuleText::Write(TargetRule));
	}

	for (const Proxy::FProxyTargetRule& TargetRule : SavedRules)
	{
		if (!FindRule(AppliedRules, TargetRule.Target))
		{
			Lines.Add(TEXT("Rule=") + RuleText::Write(TargetRule));
		}
	}

	/** Writing to a temporary file first keeps the old settings if the write fails part way. */
	const FString SettingsPath = GetSettingsPath();
	const FString TempPath = SettingsPath + TEXT(".tmp");
	bSettingsSaveFailed = !FFileHelper::SaveStringArrayToFile(Lines, *TempPath) || !IFileManager::Get().Move(*SettingsPath, *TempPath);
}

////////////////////////////////////////////////////////////////////////////////
int32 FProxyToolModel::GetOpenConnectionCount() const
{
	return Server.GetSnapshot().Connections.Num();
}

////////////////////////////////////////////////////////////////////////////////
FProxyToolModel::FProxyToolModel() = default;

////////////////////////////////////////////////////////////////////////////////
FProxyToolModel::~FProxyToolModel()
{
	Server.Stop();
}

////////////////////////////////////////////////////////////////////////////////
void FProxyToolModel::Initialize()
{
	LoadSettings();
	RestartProxy();
}

////////////////////////////////////////////////////////////////////////////////
void FProxyToolModel::RestartProxy()
{
	Server.Stop();

	Proxy::FProxyConfig Config;
	Config.Port = Port;
	Config.bAllowLan = bAllowLan;

	const FIoStatus Status = Server.Start(Config);
	bRunning = Status.IsOk();
	StatusText = bRunning
		? FString::Printf(TEXT("Listening on %s:%u"), bAllowLan ? TEXT("0.0.0.0") : TEXT("127.0.0.1"), Port)
		: Status.ToString();
}

////////////////////////////////////////////////////////////////////////////////
void FProxyToolModel::ChangeListenSettings(uint16 InPort, bool bInAllowLan)
{
	const uint16 OldPort = Port;
	const bool bOldAllowLan = bAllowLan;
	Port = InPort;
	bAllowLan = bInAllowLan;
	RestartProxy();

	bListenChangeFailed = !bRunning;
	if (bListenChangeFailed)
	{
		const FString Error = StatusText;
		Port = OldPort;
		bAllowLan = bOldAllowLan;
		RestartProxy();
		StatusText = FString::Printf(TEXT("Could not listen on %s:%u (%s). %s"), bInAllowLan ? TEXT("0.0.0.0") : TEXT("127.0.0.1"), InPort, *Error, *StatusText);
	}

	SaveSettings();
}

////////////////////////////////////////////////////////////////////////////////
FString FProxyToolModel::GetStatusText() const
{
	if (!bSettingsSaveFailed)
	{
		return StatusText;
	}

	return FString::Printf(TEXT("%s. Settings could not be saved to %s"), *StatusText, *FPaths::ConvertRelativePathToFull(GetSettingsPath()));
}

////////////////////////////////////////////////////////////////////////////////
void FProxyToolModel::SetPort(uint16 InPort)
{
	ChangeListenSettings(InPort, bAllowLan);
}

////////////////////////////////////////////////////////////////////////////////
void FProxyToolModel::SetLanAllowed(bool bInAllowLan)
{
	ChangeListenSettings(Port, bInAllowLan);
}

////////////////////////////////////////////////////////////////////////////////
const Proxy::FProxyRule& FProxyToolModel::GetPendingRule(const Proxy::FProxyTarget& Target) const
{
	return GetRuleOrEmpty(PendingRules, Target);
}

////////////////////////////////////////////////////////////////////////////////
const Proxy::FProxyRule& FProxyToolModel::GetAppliedRule(const Proxy::FProxyTarget& Target) const
{
	return GetRuleOrEmpty(AppliedRules, Target);
}

////////////////////////////////////////////////////////////////////////////////
Proxy::FProxyRule& FProxyToolModel::EditPendingRule(const Proxy::FProxyTarget& Target)
{
	for (Proxy::FProxyTargetRule& TargetRule : PendingRules)
	{
		if (TargetRule.Target == Target)
		{
			return TargetRule.Rule;
		}
	}

	Proxy::FProxyTargetRule& NewRule = PendingRules.AddDefaulted_GetRef();
	NewRule.Target = Target;
	NewRule.Rule = GetDefaultRule();
	return NewRule.Rule;
}

////////////////////////////////////////////////////////////////////////////////
bool FProxyToolModel::HasPendingEdits(const Proxy::FProxyTarget& Target) const
{
	return CountRuleChanges(GetAppliedRule(Target), GetPendingRule(Target)) > 0;
}

////////////////////////////////////////////////////////////////////////////////
int32 FProxyToolModel::GetPendingChangeCount() const
{
	int32 ChangeCount = 0;
	for (const Proxy::FProxyTarget& Target : GetRuleTargets())
	{
		ChangeCount += CountRuleChanges(GetAppliedRule(Target), GetPendingRule(Target));
	}

	return ChangeCount;
}

////////////////////////////////////////////////////////////////////////////////
TArray<Proxy::FProxyTarget> FProxyToolModel::GetRuleTargets() const
{
	TArray<Proxy::FProxyTarget> Targets;
	for (const Proxy::FProxyTargetRule& TargetRule : PendingRules)
	{
		Targets.AddUnique(TargetRule.Target);
	}

	for (const Proxy::FProxyTargetRule& TargetRule : AppliedRules)
	{
		Targets.AddUnique(TargetRule.Target);
	}

	return Targets;
}

////////////////////////////////////////////////////////////////////////////////
void FProxyToolModel::Apply()
{
	/** Rules that override nothing are dropped so the set does not grow with every target clicked. */
	PendingRules.RemoveAll([] (const Proxy::FProxyTargetRule& TargetRule)
	{
		return TargetRule.Rule == GetDefaultRule();
	});

	AppliedRules = PendingRules;
	Server.SetRules(AppliedRules);
	ForgetShownSavedRules();
	SaveSettings();
}

////////////////////////////////////////////////////////////////////////////////
void FProxyToolModel::ClearAndApply(const Proxy::FProxyTarget& Target)
{
	auto IsTarget = [&Target] (const Proxy::FProxyTargetRule& TargetRule)
	{
		return TargetRule.Target == Target;
	};

	PendingRules.RemoveAll(IsTarget);
	AppliedRules.RemoveAll(IsTarget);
	SavedRules.RemoveAll(IsTarget);
	Server.SetRules(AppliedRules);
	SaveSettings();
}

////////////////////////////////////////////////////////////////////////////////
void FProxyToolModel::Revert()
{
	PendingRules = AppliedRules;
	ForgetShownSavedRules();
	SaveSettings();
}

////////////////////////////////////////////////////////////////////////////////
void FProxyToolModel::ForgetShownSavedRules()
{
	SavedRules.RemoveAll([this] (const Proxy::FProxyTargetRule& TargetRule)
	{
		return TargetRule.Target.Kind == Proxy::EProxyTargetKind::AllTraffic || SeenIps.Contains(TargetRule.Target.Ip);
	});
}

////////////////////////////////////////////////////////////////////////////////
void FProxyToolModel::Update(TArray<Proxy::FProxyEvent>& OutEvents)
{
	Snapshot = Server.GetSnapshot();
	Server.DrainEvents(OutEvents);

	for (const Proxy::FProxyTargetInfo& Info : Snapshot.Targets)
	{
		bool bAlreadySeen = false;
		SeenIps.Add(Info.Ip, &bAlreadySeen);
		if (bAlreadySeen)
		{
			continue;
		}

		const Proxy::FProxyTarget Target = Proxy::FProxyTarget::ForIp(Info.Ip);
		const Proxy::FProxyRule* SavedRule = FindRule(SavedRules, Target);
		if (SavedRule && !FindRule(PendingRules, Target))
		{
			EditPendingRule(Target) = *SavedRule;
		}
	}
}

} // namespace UE::IoStore::ProxyTool
