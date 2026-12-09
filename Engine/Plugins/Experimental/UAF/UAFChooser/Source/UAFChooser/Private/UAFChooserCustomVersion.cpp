// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAFChooserCustomVersion.h"

#include "AnimNode/UAFChooserPlayerNodeBase.h"
#include "Serialization/Archive.h"
#include "Serialization/CustomVersion.h"
#include "UObject/Class.h"
#include "UObject/ObjectMacros.h"

namespace UE::UAF::Chooser::Private
{

const FGuid FChooserCustomVersion::GUID(0x526A7B2D, 0xB9ED4641, 0x978D6680, 0xC296F37E);
FCustomVersionRegistration GRegisterChooserCustomVersion(FChooserCustomVersion::GUID, FChooserCustomVersion::LatestVersion, TEXT("UAFChooser"));

EChooserEvaluationFrequency ConvertToLegacyEvaluationFrequency(EUAFChooserEvaluationFrequency EvaluationFrequency)
{
	switch (EvaluationFrequency)
	{
	case EUAFChooserEvaluationFrequency::OnUpdate:
		return EChooserEvaluationFrequency::OnUpdate;
	case EUAFChooserEvaluationFrequency::OnLoop:
		return EChooserEvaluationFrequency::OnLoop;
	case EUAFChooserEvaluationFrequency::Auto:
	case EUAFChooserEvaluationFrequency::OnCreate:
		break;
	}
	return EChooserEvaluationFrequency::OnBecomeRelevant;
}

void UseChooserCustomVersion(FArchive& Ar)
{
	// Only package saves are read back through a linker that checks the version.
	if (Ar.IsPersistent())
	{
		Ar.UsingCustomVersion(FChooserCustomVersion::GUID);
	}
}

void ImportStructText(const UScriptStruct& Struct, void* StructMemory, const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	constexpr bool bAllowNativeOverride = false;
	Buffer = Struct.ImportText(Buffer, StructMemory, Parent, PortFlags, ErrorText, Struct.GetName(), bAllowNativeOverride);
}

#if WITH_EDITORONLY_DATA
namespace
{
	// Only package loads carry a trustworthy custom version.
	// Duplication, transaction and network archives report no custom version or the current one, and their data is already current.
	bool IsLegacyPackageLoad(const FArchive& Ar)
	{
		return Ar.IsLoading() && Ar.IsPersistent() && !Ar.HasAnyPortFlags(PPF_Duplicate)
			&& Ar.CustomVer(FChooserCustomVersion::GUID) < FChooserCustomVersion::AddedEvaluationFrequencyMode;
	}
}

void PreLoadEvaluationFrequency(FArchive& Ar, EUAFChooserEvaluationFrequency SeededMode, EChooserEvaluationFrequency& OutLegacy)
{
	if (IsLegacyPackageLoad(Ar))
	{
		OutLegacy = ConvertToLegacyEvaluationFrequency(SeededMode);
	}
}

void PostLoadEvaluationFrequency(const FArchive& Ar, EChooserEvaluationFrequency Legacy, EUAFChooserEvaluationFrequency& OutMode)
{
	if (IsLegacyPackageLoad(Ar))
	{
		OutMode = ConvertLegacyEvaluationFrequency(Legacy);
	}
}

void ImportStructTextWithLegacyEvaluationFrequency(const UScriptStruct& Struct, void* StructMemory, const TCHAR*& Buffer, int32 PortFlags,
	UObject* Parent, FOutputDevice* ErrorText, EUAFChooserEvaluationFrequency& InOutMode, EChooserEvaluationFrequency& InOutLegacy)
{
	// No enum entry holds this value, so the legacy property still holds it after an import that did not name the property.
	const EChooserEvaluationFrequency NotImported = static_cast<EChooserEvaluationFrequency>(-1);
	InOutLegacy = NotImported;

	// Text import skips deprecated properties unless asked, and older text stores the frequency in one.
	ImportStructText(Struct, StructMemory, Buffer, PortFlags | PPF_UseDeprecatedProperties, Parent, ErrorText);
	if (Buffer != nullptr && InOutLegacy != NotImported)
	{
		InOutMode = ConvertLegacyEvaluationFrequency(InOutLegacy);
	}

	InOutLegacy = EChooserEvaluationFrequency::OnBecomeRelevant;
}
#endif

}
