// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace HordeServer.Authentication
{
	/// <summary>
	/// A service account from an external issuer, and the user who answers for it
	/// </summary>
	public class ExternalAccountConfig
	{
		/// <summary>
		/// The account, as an external subject in the form "{prefix}:{subject}" (see <see cref="ExternalIssuerConfig.SubjectPrefix"/>)
		/// </summary>
		public string Subject { get; set; } = String.Empty;

		/// <summary>
		/// Login of the Horde user who owns the account. A job that the account starts without naming a user is recorded as
		/// started by the owner, through the account; the account's own permissions still decide what it may start. If no user
		/// has this login, the job is recorded as started by the account and a warning is logged.
		/// </summary>
		public string Owner { get; set; } = String.Empty;
	}
}
