// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChooserTypes.h"
#include "Misc/Guid.h"
#include "UAFAnimChooser.h"

class FArchive;
class FOutputDevice;
class UObject;
class UScriptStruct;

namespace UE::UAF::Chooser::Private
{

// Custom version for UAFChooser package data.
struct FChooserCustomVersion
{
	enum Type
	{
		BeforeCustomVersionWasAdded = 0,

		// Chooser player, proxy player and chooser graph factory data store EvaluationFrequencyMode instead of EvaluationFrequency.
		AddedEvaluationFrequencyMode,

		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1
	};

	static const FGuid GUID;
};

// Converts a UAF evaluation frequency to the Chooser plugin evaluation frequency.
// Auto and OnCreate both convert to OnBecomeRelevant.
EChooserEvaluationFrequency ConvertToLegacyEvaluationFrequency(EUAFChooserEvaluationFrequency EvaluationFrequency);

// Records the UAFChooser custom version on a package save.
// PostLoadEvaluationFrequency needs the version to tell an omitted legacy default apart from an omitted Auto.
void UseChooserCustomVersion(FArchive& Ar);

// Imports Struct from text through reflection, without its native ImportTextItem.
// Moves Buffer past the imported text, or sets it to null when the import fails.
// A native ImportTextItem returns true after calling this, so reflection does not import the same text a second time.
void ImportStructText(const UScriptStruct& Struct, void* StructMemory, const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);

#if WITH_EDITORONLY_DATA
// Call from Serialize, before tagged properties load.
// A legacy package omits the legacy property when it matches the default that the struct memory was seeded from.
// The seeded mode carries that default, so this copies it into the legacy property before the tags overwrite it.
void PreLoadEvaluationFrequency(FArchive& Ar, EUAFChooserEvaluationFrequency SeededMode, EChooserEvaluationFrequency& OutLegacy);

// Call from PostSerialize.
// Converts the legacy property into the mode when the archive loads a package saved before the UAFChooser custom version.
void PostLoadEvaluationFrequency(const FArchive& Ar, EChooserEvaluationFrequency Legacy, EUAFChooserEvaluationFrequency& OutMode);

// ImportStructText that also converts a legacy EvaluationFrequency named in the text.
// Text carries no custom version, so the legacy property's presence marks older text.
// Newer text never names the legacy property, because deprecated properties are not exported.
// Older text can omit it when a delta export matched the default, and the mode then keeps its imported value.
void ImportStructTextWithLegacyEvaluationFrequency(const UScriptStruct& Struct, void* StructMemory, const TCHAR*& Buffer, int32 PortFlags,
	UObject* Parent, FOutputDevice* ErrorText, EUAFChooserEvaluationFrequency& InOutMode, EChooserEvaluationFrequency& InOutLegacy);
#endif

}
