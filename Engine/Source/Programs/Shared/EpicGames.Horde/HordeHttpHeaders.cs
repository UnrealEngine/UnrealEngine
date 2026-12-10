// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.Horde
{
	/// <summary>
	/// Names of the HTTP request headers that are specific to Horde
	/// </summary>
	public static class HordeHttpHeaders
	{
		/// <summary>
		/// Names the user that a service account is acting for. The value is the login of an existing Horde user, or an email
		/// address that belongs to exactly one. Only endpoints that document the header honour it, and only for a service account
		/// that holds the matching permission; the service account's own permissions still decide whether the request is allowed.
		/// </summary>
		public const string OnBehalfOf = "X-Horde-On-Behalf-Of";
	}
}
