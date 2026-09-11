// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool;

/// <summary>
/// The AutoRTFM mode that declarations in a module default to when no AUTORTFM_* attribute applies to
/// them. Only meaningful when the AutoRTFM compiler is being used.
/// See Engine/Source/Runtime/AutoRTFM/Documentation/ModuleDefaults.md.
/// </summary>
public enum AutoRTFMMode
{
	/// <summary>
	/// Instrumented, and declarations default to AutoRTFM-enabled, so each one gets a closed variant that
	/// a transaction can call.
	/// </summary>
	Enabled,

	/// <summary>
	/// Declarations default to AutoRTFM-disabled, so calling one from a transaction is a compile error
	/// rather than a runtime failure.
	///
	/// The module is not instrumented, and the default reaches its consumers through an AUTORTFM_DISABLE
	/// attribute injected into the module's *_API define, so it covers the module's exports rather than
	/// everything the module declares.
	/// </summary>
	Disabled,

	/// <summary>
	/// Not instrumented, yet declarations still publish AutoRTFM-enabled, so every call into the module
	/// from a transaction is a latent runtime failure and any AUTORTFM_ENABLE or AUTORTFM_OPEN annotation
	/// in it is silently dead.
	///
	/// Temporary. It is only here so that modules can be moved off it one at a time, and it goes away
	/// once none are left. Use Disabled instead.
	/// </summary>
	Uninstrumented,
}
