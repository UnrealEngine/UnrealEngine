// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

class FJsonObject;
struct FAssetData;
struct FRigModuleSettings;
enum class EControlRigType : uint8;

/** What the Control Rig knowledge bases read off the asset registry, shared so they agree on which assets exist. */
namespace UE::ControlRigKnowledgeBase::Assets
{
	/** Every asset the registry knows whose class implements a Control Rig asset interface, except those IsMarkedInvalid. */
	TArray<FAssetData> GetControlRigAssets();

	/** True when one of the asset's variant tags marks it invalid, such as "Outdated": hidden as the module browser hides it. */
	bool IsMarkedInvalid(const FAssetData& InAssetData);

	/** Unset for an asset that is not a Control Rig; an untagged one is an independent rig. */
	TOptional<EControlRigType> ReadControlRigType(const FAssetData& InAssetData);

	/** "modular-rig", "rig-module" or "independent-rig". */
	const TCHAR* RigTypeName(EControlRigType InType);

	/** The settings a rig module's RigModuleSettings tag holds; false when the tag is absent or does not parse. */
	bool ReadRigModuleSettings(const FAssetData& InAssetData, FRigModuleSettings& OutSettings);

	/** Splits InText at any of InDelimiters and adds each trimmed, non-empty part in lower case. */
	void AddLowerCaseTags(const FString& InText, const FString& InDelimiters, TArray<FString>& OutTags);

	FString JsonObjectToString(const TSharedRef<FJsonObject>& InObject);
}
