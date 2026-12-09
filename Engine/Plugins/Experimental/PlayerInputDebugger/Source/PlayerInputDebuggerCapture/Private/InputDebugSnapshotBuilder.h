// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayerInputDebuggerMessages.h"

#include "GameFramework/InputSettings.h"

class APlayerController;
enum class EInputDeviceConnectionState : uint8;

/**
 * Stateless builders that poll engine/Enhanced Input/CommonUI state for the
 * targeted player controller and produce the serializable snapshot messages.
 * The logic mirrors what the editor debugger tabs used to poll per-frame.
 */
namespace UE::PlayerInputDebugger
{
	/** All player controllers across Game and PIE worlds. */
	void BuildPlayerControllerList(TArray<FInputDebugPlayerControllerInfo>& OutControllers);

	/**
	 * Resolves a capture-side player controller handle back to the live object.
	 * INDEX_NONE resolves to the first locally controlled player controller.
	 */
	APlayerController* ResolvePlayerController(int32 PlayerControllerId);

	void BuildEnhancedInputSnapshot(APlayerController* PC, FPlayerInputDebuggerEnhancedInputSnapshot& OutSnapshot);
	void BuildGlobalSnapshot(APlayerController* PC, FPlayerInputDebuggerGlobalSnapshot& OutSnapshot);

	/** Fills the platform-level fields (mapping policy, available hardware identifiers). */
	void FillDeviceSnapshotPlatformInfo(FPlayerInputDebuggerDeviceSnapshot& OutSnapshot);

	/**
	 * Hardware device identifiers usable as simulated descriptors: every
	 * platform's devices in the editor, the current platform's devices in
	 * cooked builds (the cross-platform list is editor-only data).
	 */
	TArray<FHardwareDeviceIdentifier> GetKnownHardwareDeviceIdentifiers();

	EInputDebugHardwareDeviceType ConvertHardwareDeviceType(EHardwareDevicePrimaryType Type);
	EInputDebugDeviceConnectionState ConvertConnectionState(EInputDeviceConnectionState State);

	/** Change-detection hashes used to suppress redundant snapshot sends. */
	uint32 HashEnhancedInputSnapshot(const FPlayerInputDebuggerEnhancedInputSnapshot& Snapshot);
	uint32 HashGlobalSnapshot(const FPlayerInputDebuggerGlobalSnapshot& Snapshot);
}
