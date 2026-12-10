// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Jupiter.Common;
using Microsoft.Extensions.Options;

namespace Jupiter.Implementation
{
	/// <summary>Shared admission and dispatch eligibility, including the cleanup service's default policy.</summary>
	public sealed class LastAccessPolicy
	{
		private readonly IOptionsMonitor<UnrealCloudDDCSettings> _settings;
		private readonly IOptionsMonitor<GCSettings> _gcSettings;
		private readonly INamespacePolicyResolver _policies;

		public LastAccessPolicy(IOptionsMonitor<UnrealCloudDDCSettings> settings, IOptionsMonitor<GCSettings> gcSettings, INamespacePolicyResolver policies)
		{
			_settings = settings;
			_gcSettings = gcSettings;
			_policies = policies;
		}

		public bool ShouldTrack(NamespaceId ns)
		{
			if (!_settings.CurrentValue.EnableLastAccessTracking)
			{
				return false;
			}

			try
			{
				NamespacePolicy policy = _policies.GetPoliciesForNs(ns);
				return policy.LastAccessTracking && (policy.GcMethod ?? _gcSettings.CurrentValue.DefaultGCPolicy) == NamespacePolicy.StoragePoolGCMethod.LastAccess;
			}
			catch (NamespaceNotFoundException)
			{
				return false;
			}
		}
	}
}
