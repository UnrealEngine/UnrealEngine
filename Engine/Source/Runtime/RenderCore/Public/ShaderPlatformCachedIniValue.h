// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "RHIShaderPlatform.h"
#include "RHIStrings.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "EnabledPreviewPlatformInfo.h"

#include <atomic>
#include <type_traits>

RENDERCORE_API EShaderPlatform GetEditorShaderPlatform(EShaderPlatform ShaderPlatform);

namespace UE::ShaderPlatformCachedIniValue::Private
{
	/** Returns the console variable with the given name, or null. Does not run while another thread registers a placeholder. */
	RENDERCORE_API IConsoleVariable* FindCVar(const TCHAR* CVarName);

	/**
	 * Returns the console variable with the given name, calling RegisterPlaceholder to create it when none is registered.
	 * Callers on different threads asking for the same name all get the same variable, and RegisterPlaceholder runs at most once for it.
	 */
	RENDERCORE_API IConsoleVariable* FindOrRegisterPlaceholderCVar(const TCHAR* CVarName, TFunctionRef<IConsoleVariable*()> RegisterPlaceholder);

	/**
	 * Returns the console variable a cached ini value reads, looking it up by name on first use.
	 * Safe to call from several threads at once. Returns null when no variable with that name is registered.
	 */
	inline IConsoleVariable* ResolveCVar(std::atomic<IConsoleVariable*>& CVar, const TCHAR* CVarName)
	{
		IConsoleVariable* ResolvedCVar = CVar.load(std::memory_order_acquire);
		if (ResolvedCVar == nullptr)
		{
			ResolvedCVar = FindCVar(CVarName);
			if (ResolvedCVar != nullptr)
			{
				CVar.store(ResolvedCVar, std::memory_order_release);
			}
		}
		return ResolvedCVar;
	}

	/** As ResolveCVar, but registers a read-only placeholder of the given type when no variable with that name exists. */
	template<typename Type>
	IConsoleVariable* ResolveOrRegisterPlaceholderCVar(std::atomic<IConsoleVariable*>& CVar, const TCHAR* CVarName)
	{
		IConsoleVariable* ResolvedCVar = CVar.load(std::memory_order_acquire);
		if (ResolvedCVar == nullptr)
		{
			ResolvedCVar = FindOrRegisterPlaceholderCVar(CVarName, [CVarName]() -> IConsoleVariable*
			{
				return IConsoleManager::Get().RegisterConsoleVariable(CVarName, Type(), TEXT(""), ECVF_ReadOnly);
			});
			CVar.store(ResolvedCVar, std::memory_order_release);
		}
		return ResolvedCVar;
	}
}

template<typename Type>
struct FShaderPlatformCachedIniValue
{
	FShaderPlatformCachedIniValue(const TCHAR* InCVarName)
		: CVarName(InCVarName)
		, CVar(nullptr)
	{
	}

	FShaderPlatformCachedIniValue(IConsoleVariable* InCVar)
		: CVar(InCVar)
	{
	}

	Type Get(EShaderPlatform ShaderPlatform)
	{
		Type Value{};

		const EShaderPlatform ActualShaderPlatform = GetEditorShaderPlatform(ShaderPlatform);

		IConsoleVariable* ResolvedCVar = UE::ShaderPlatformCachedIniValue::Private::ResolveCVar(CVar, *CVarName);

		const bool bIsCurrentShaderPlatform = ActualShaderPlatform == GMaxRHIShaderPlatform;
		FName IniPlatformName = bIsCurrentShaderPlatform ? FName() : ShaderPlatformToPlatformName(ActualShaderPlatform);

		// if we are looking up our own platform, just use the current value, however
		// ShaderPlatformToPlatformName can return the wrong platform than expected - for instance, LinuxArm64 Vulkan will return Linux
		// so instead of hitting an asser below, we detect that the request SP is the current SP, and use the CVar value that is set currently
		if (bIsCurrentShaderPlatform || IniPlatformName == FPlatformProperties::IniPlatformName())
		{
			// The Renderer is not linked on a dedicated server or in a target without Engine, so its cvars may never be registered; fall back to the default, which is safe as these cvars are shader-related.
			if (ResolvedCVar == nullptr)
			{
				checkf(!WITH_ENGINE || FPlatformProperties::IsServerOnly(), TEXT("Failed to find CVar %s when getting current value for FShaderPlatformCachedIniValue"), *CVarName);
				return Value;
			}

			ResolvedCVar->GetValue(Value);
			return Value;
		}

#if ALLOW_OTHER_PLATFORM_CONFIG
		// Read generation before resolving, so a clear racing with this call leaves the slot stale rather than wrongly current.
		const uint32 Generation = ConsoleVariablePlatformMapping::GetOtherPlatformCVarGeneration();
		std::atomic<uint64>* CacheSlot = nullptr;
		if constexpr (bCacheOtherPlatformValues)
		{
			if (ShaderPlatform < SP_NumPlatforms)
			{
				CacheSlot = &OtherPlatformValues[ShaderPlatform];
				// An all-zero entry is empty, which keeps an untouched slot a miss even if the generation ever wraps to zero.
				const uint64 Packed = CacheSlot->load(std::memory_order_acquire);
				if (Packed != 0 && uint32(Packed >> 32) == Generation)
				{
					return UnpackOtherPlatformValue(Packed);
				}
			}
		}

		// this could be a cvar that only exists on the target platform so create a dummy one if needed
		ResolvedCVar = UE::ShaderPlatformCachedIniValue::Private::ResolveOrRegisterPlaceholderCVar<Type>(CVar, *CVarName);

		// Use the preview mode device profile instead of deriving the profile name from platform name when ShaderPlatform is chosen for preview
		FString DeviceProfileName;
		{
			FEnabledPreviewPlatformInfo EnabledPreviewPlatformInfo;
			if (FDataDrivenShaderPlatformInfo::GetIsPreviewPlatform(ShaderPlatform)
				&& GetEnabledPreviewPlatformInfo(EnabledPreviewPlatformInfo)
				&& EnabledPreviewPlatformInfo.ShaderPlatform == ShaderPlatform)
			{
				DeviceProfileName = EnabledPreviewPlatformInfo.DeviceProfileName.ToString();
			}
		}

		// now get the value from the platform that makes sense for this shader platform
		TSharedPtr<IConsoleVariable> OtherPlatformVar = ResolvedCVar->GetPlatformValueVariable(IniPlatformName, DeviceProfileName);
		ensureMsgf(OtherPlatformVar.IsValid(), TEXT("Failed to get another platform's version of a cvar (possible name: '%s'). It is probably an esoteric subclass that needs to implement GetPlatformValueVariable."), *CVarName);
		if (OtherPlatformVar.IsValid())
		{
			OtherPlatformVar->GetValue(Value);

			if (CacheSlot)
			{
				CacheSlot->store(PackOtherPlatformValue(Generation, Value), std::memory_order_release);
			}
		}
		else
		{
			// Get this platform's value, even tho it could be wrong. 
			// Not cached because host CVar changes do not bump the generation.
			ResolvedCVar->GetValue(Value);
		}
#else
		checkf(IniPlatformName == FName(FPlatformProperties::IniPlatformName()), TEXT("FShaderPlatformCachedIniValue can only look up the current platform when ALLOW_OTHER_PLATFORM_CONFIG is false"));
#endif
		return Value;
	}

private:
#if ALLOW_OTHER_PLATFORM_CONFIG
	// Generation and value share one atomic word, so a reader never pairs one writer's value with another's generation.
	static constexpr bool bCacheOtherPlatformValues = std::is_trivially_copyable_v<Type> && sizeof(Type) <= sizeof(uint32);

	static uint64 PackOtherPlatformValue(uint32 Generation, const Type& Value)
	{
		uint32 Bits = 0;
		if constexpr (bCacheOtherPlatformValues)
		{
			FMemory::Memcpy(&Bits, &Value, sizeof(Type));
		}
		return (uint64(Generation) << 32) | Bits;
	}

	static Type UnpackOtherPlatformValue(uint64 Packed)
	{
		Type Value{};
		if constexpr (bCacheOtherPlatformValues)
		{
			const uint32 Bits = uint32(Packed);
			FMemory::Memcpy(&Value, &Bits, sizeof(Type));
		}
		return Value;
	}

	// One packed generation and value per shader platform, zero-initialized.Types that cannot be cached carry no storage.
	struct FNoOtherPlatformValues {};
	std::conditional_t<bCacheOtherPlatformValues, std::atomic<uint64>[SP_NumPlatforms], FNoOtherPlatformValues> OtherPlatformValues = {};
#endif

	FString CVarName;
	std::atomic<IConsoleVariable*> CVar;
};

/**
 * Caches a CVar value per target platform.
 * Use this instead of FShaderPlatformCachedIniValue when a setting must be identical across all shader platforms that share a target platform.
 * For example, a feature that affects both shader compilation AND mesh or texture format.
 * Under the hood this is almost the same as FShaderPlatformCachedIniValue but exposes the extra Get() by platform name.
 *
 * Usage from shader code:
 *   static FTargetPlatformCachedIniValue<bool> MyFeature(TEXT("r.MyFeature"));
 *   bool bEnabled = MyFeature.Get(ShaderPlatform);
 *
 * Usage from mesh cook code:
 *   bool bEnabled = MyFeature.Get(FName(TargetPlatform->IniPlatformName()));
 */
template<typename Type>
struct FTargetPlatformCachedIniValue
{
	FTargetPlatformCachedIniValue(TCHAR const* InCVarName)
		: CVarName(InCVarName)
		, CVar(nullptr)
	{
	}

	FTargetPlatformCachedIniValue(IConsoleVariable* InCVar)
		: CVar(InCVar)
	{
	}

	/** Look up by shader platform. Shader platforms on the same target should return the same value. */
	Type Get(EShaderPlatform ShaderPlatform)
	{
		const EShaderPlatform EditorShaderPlatform = GetEditorShaderPlatform(ShaderPlatform);
		const FName IniPlatformName = ShaderPlatformToPlatformName(EditorShaderPlatform);
		// ShaderPlatformToPlatformName can return the wrong name for GMaxRHIShaderPlatform (e.g. LinuxArm64 → Linux), so treat that SP as current.
		const bool bIsCurrentPlatform = IniPlatformName == FName(FPlatformProperties::IniPlatformName()) || EditorShaderPlatform == GMaxRHIShaderPlatform;
		return GetByIniPlatformName(IniPlatformName, bIsCurrentPlatform);
	}

	/** Look up by IniPlatformName directly. Can use FName(TargetPlatform->IniPlatformName()). */
	Type Get(FName IniPlatformName)
	{
		const bool bIsCurrentPlatform = IniPlatformName == FName(FPlatformProperties::IniPlatformName());
		return GetByIniPlatformName(IniPlatformName, bIsCurrentPlatform);
	}

private:
	Type GetByIniPlatformName(FName IniPlatformName, bool bIsCurrentPlatform)
	{
		Type Value{};

		IConsoleVariable* ResolvedCVar = UE::ShaderPlatformCachedIniValue::Private::ResolveCVar(CVar, *CVarName);

		if (bIsCurrentPlatform)
		{
			// As in FShaderPlatformCachedIniValue: the cvar's module is not linked on a dedicated server or in a target without Engine.
			if (ResolvedCVar == nullptr)
			{
				checkf(!WITH_ENGINE || FPlatformProperties::IsServerOnly(), TEXT("Failed to find CVar %s when getting current value for FTargetPlatformCachedIniValue"), *CVarName);
				return Value;
			}

			ResolvedCVar->GetValue(Value);
			return Value;
		}

#if ALLOW_OTHER_PLATFORM_CONFIG
		// CVar may only exist on the target platform. Create a dummy to hang the platform value on
		ResolvedCVar = UE::ShaderPlatformCachedIniValue::Private::ResolveOrRegisterPlaceholderCVar<Type>(CVar, *CVarName);

		TSharedPtr<IConsoleVariable> OtherPlatformVar = ResolvedCVar->GetPlatformValueVariable(IniPlatformName);
		ensureMsgf(OtherPlatformVar.IsValid(), TEXT("Failed to get another platform's version of CVar '%s' for platform '%s'. The CVar subclass may need to implement GetPlatformValueVariable."), *CVarName, *IniPlatformName.ToString());
		if (OtherPlatformVar.IsValid())
		{
			OtherPlatformVar->GetValue(Value);
		}
		else
		{
			ResolvedCVar->GetValue(Value);
		}
#else
		checkf(IniPlatformName == FName(FPlatformProperties::IniPlatformName()), TEXT("FTargetPlatformCachedIniValue can only look up the current platform when ALLOW_OTHER_PLATFORM_CONFIG is false"));
#endif
		return Value;
	}

	FString CVarName;
	std::atomic<IConsoleVariable*> CVar;
};
