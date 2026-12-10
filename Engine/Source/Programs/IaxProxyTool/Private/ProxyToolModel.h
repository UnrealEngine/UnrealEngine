// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "IoStoreProxy/ProxyServer.h"

namespace UE::IoStore::ProxyTool
{

namespace Proxy = UE::IoStore::Proxy;

/** Number of effects that differ. Values count unless the effect inherits. */
int32 CountRuleChanges(const Proxy::FProxyRule& Old, const Proxy::FProxyRule& New);

/**
 * The rule a new target starts from. The tool applies every effect to download only, so a 100 ms lag makes each
 * request about 100 ms slower.
 */
const Proxy::FProxyRule& GetDefaultRule();

/**
 * Owns the proxy, its listen settings and the rule set. Rule edits stay pending in the
 * model until Apply, which hands the whole set to the proxy at once.
 */
class FProxyToolModel
{
public:
	FProxyToolModel();
	~FProxyToolModel();

	/**
	 * Loads the saved settings and starts the proxy. Saved rules load as pending edits, so launching never changes
	 * traffic. A saved IP rule stays hidden until the proxy first sees a connection to that IP. Saved rules stay in the
	 * settings file until they are applied or reverted.
	 */
	void Initialize();

	bool IsRunning() const
	{
		return bRunning;
	}

	/** "Listening on ..." or the reason the proxy could not start, and a warning when the settings could not be saved. */
	FString GetStatusText() const;

	/** The proxy is not listening, a listen change was refused, or the settings could not be saved. */
	bool HasStatusProblem() const
	{
		return !bRunning || bListenChangeFailed || bSettingsSaveFailed;
	}

	uint16 GetPort() const
	{
		return Port;
	}

	/**
	 * Restarts the proxy on InPort. When it cannot listen there it goes back to the old port, and the status text says
	 * why. Applied rules are kept.
	 */
	void SetPort(uint16 InPort);

	bool IsLanAllowed() const
	{
		return bAllowLan;
	}

	/** Restarts the proxy so the listen address changes. Goes back to the old setting when the restart fails, as SetPort does. */
	void SetLanAllowed(bool bInAllowLan);

	const Proxy::FProxyRule& GetPendingRule(const Proxy::FProxyTarget& Target) const;
	const Proxy::FProxyRule& GetAppliedRule(const Proxy::FProxyTarget& Target) const;
	Proxy::FProxyRule& EditPendingRule(const Proxy::FProxyTarget& Target);

	bool HasPendingEdits(const Proxy::FProxyTarget& Target) const;
	int32 GetPendingChangeCount() const;

	/** Every target that has a pending or applied rule. */
	TArray<Proxy::FProxyTarget> GetRuleTargets() const;

	void Apply();

	/** Discards every pending edit. Saved rules shown as pending edits are dropped from the settings file. */
	void Revert();

	/** Clears Target's rule, pending and applied, and hands the result to the proxy. Other targets' pending edits stay pending. */
	void ClearAndApply(const Proxy::FProxyTarget& Target);

	/** Refreshes the snapshot, appends the events since the last call and shows the saved rules of newly seen IPs. */
	void Update(TArray<Proxy::FProxyEvent>& OutEvents);

	const Proxy::FProxySnapshot& GetSnapshot() const
	{
		return Snapshot;
	}

	/** Asks the proxy directly, since the snapshot can be up to one update old. */
	int32 GetOpenConnectionCount() const;

private:
	void LoadSettings();
	void SaveSettings();

	/** Restarts the listener with the current port and LAN setting. Applied rules are kept. */
	void RestartProxy();

	/** Saves the new settings only once the proxy is listening with them. */
	void ChangeListenSettings(uint16 InPort, bool bInAllowLan);

	/** Drops the saved rules that have been shown as pending edits, so Apply or Revert replaces them. */
	void ForgetShownSavedRules();

	Proxy::FProxyServer Server;
	Proxy::FProxySnapshot Snapshot;
	TArray<Proxy::FProxyTargetRule> AppliedRules;
	TArray<Proxy::FProxyTargetRule> PendingRules;

	/**
	 * Rules loaded from the settings file that have not been applied or reverted yet. Saved again with the applied
	 * rules, so changing the port does not lose them. The All traffic rule is copied into PendingRules at load, an IP
	 * rule when its IP is first seen.
	 */
	TArray<Proxy::FProxyTargetRule> SavedRules;

	/** Destination IPs seen since launch. Kept across proxy restarts so a saved rule is shown only once. */
	TSet<uint32> SeenIps;

	FString StatusText;
	uint16 Port = 24930;
	bool bAllowLan = false;
	bool bRunning = false;
	bool bListenChangeFailed = false;
	bool bSettingsSaveFailed = false;
};

FString FormatIp(uint32 NetworkOrderIp);
FString FormatTarget(const Proxy::FProxyTarget& Target);
FString FormatBytes(uint64 Bytes);

} // namespace UE::IoStore::ProxyTool
