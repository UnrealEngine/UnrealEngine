// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CoreMinimal.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

class FDNA3Image;
class FDNA3ImageBulkData;
class ITargetPlatform;
class UDNA3Asset;
namespace UE::Cook
{
	struct FCookDependencyContext;
}

struct DNA3MODULE_API FDNA3AssetTestSeam
{
	// Asset hands out Image from here on, as an image its initialization loaded and validated.
	static void HandOut(UDNA3Asset& Asset, const TSharedRef<FDNA3Image>& Image);
	// A cook's validation of Asset's whole image, run whether or not an earlier one validated it, and its refusal: empty
	// where it passed.
	static const FString& ValidateForCook(UDNA3Asset& Asset);
	// What Asset keeps of its image's bulk data: of no bytes beside a whole image.
	static TSharedRef<const FDNA3ImageBulkData> GetBulkData(const UDNA3Asset& Asset);
	// The layout Asset keeps for the editor's save in progress: none outside one.
	static TSharedPtr<const FDNA3ImageBulkData> GetSavedLayout(const UDNA3Asset& Asset);
	// The layout the last cook's PreSave of Asset for Target made: none where it made none.
	static TSharedPtr<const FDNA3ImageBulkData> GetCookedLayout(const UDNA3Asset& Asset, const ITargetPlatform* Target);
	static TArray<FString> GetCookKeyInputs(const UDNA3Asset& Asset, const ITargetPlatform* Target);
	// The registered function of the cooked-content dependency a cook of Asset for Target, never null, records, run into
	// Context over the recorded arguments.
	static void HashCookedContentDependency(const UDNA3Asset& Asset, const ITargetPlatform* Target, UE::Cook::FCookDependencyContext& Context);
	static FString GetCookKey(const TArray<FString>& Inputs);
	// The bytes of the image BulkData holds, read whole and validated by an editor's initialization on an asset of the
	// transient package, whatever a.RigLogic5.StreamInEditor says; none, with the initialization's error line, where it
	// hands out no image.
	static TOptional<TArray<uint8>> ReadWhole(const TSharedRef<const FDNA3ImageBulkData>& BulkData);
	// The image a game's initialization hands out of BulkData, streamed, behind the load handed its first inline range,
	// GateUnitExtents and the fetch of its inline units, on an asset of the transient package whatever
	// a.RigLogic5.StreamInEditor says; none, with the initialization's error line, where it hands out none.
	static TSharedPtr<const FDNA3Image> LoadStreamed(const TSharedRef<const FDNA3ImageBulkData>& BulkData);
	// Asset's payload Payload held from here on to a file of Length bytes, as a load whose read handle gave that length;
	// below zero: as one whose handle gave none. Payload is never INDEX_NONE.
	static void HoldToFileLength(UDNA3Asset& Asset, int32 Payload, int64 Length);
};

#endif
