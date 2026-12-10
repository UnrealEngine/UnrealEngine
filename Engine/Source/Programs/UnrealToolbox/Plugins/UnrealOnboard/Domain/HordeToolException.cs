// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>Classifies Horde failures. Unavailable includes connection failures and request timeouts.</summary>
enum HordeToolFailureKind { Failure, AuthenticationRequired, AuthorizationDenied, Unavailable, MissingTool }

/// <summary>Horde provisioning failure translated into a journey requirement. Legacy constructors use Failure.</summary>
class HordeToolException : Exception
{
	public HordeToolFailureKind Kind { get; }

	public HordeToolException(string message) : this(HordeToolFailureKind.Failure, message) { }
	public HordeToolException(string message, Exception innerException) : this(HordeToolFailureKind.Failure, message, innerException) { }

	public HordeToolException(HordeToolFailureKind kind, string message) : base(message) => Kind = kind;
	public HordeToolException(HordeToolFailureKind kind, string message, Exception innerException) : base(message, innerException) => Kind = kind;
}
