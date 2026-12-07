// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Logging/LogVerbosity.h"

#include "DNA3AssetFactory.h"

class FFeedbackContext;
class UPackage;

// The steps UDNA3AssetFactory and FDNA3LegacyDNAConverter share.
namespace UE::DNA3Editor::Private
{
	// One more name with how often it occurred, on a list that reads "A x2, B x1".
	DNA3EDITOR_API void ListCounted(FString& List, const FString& Name, int32 Num);
	// The package Name names beside Beside, transient where Beside is; one an abandoned conversion left
	// as garbage is taken up again.
	DNA3EDITOR_API UPackage* PackageBeside(const UPackage& Beside, const FString& Name);
	// An import's Error or Warning line where a person sees it: Warn (GWarn where null), which logs it under
	// LogDNA3Editor, and the AssetTools message log, behind a token of Asset where one is named.
	DNA3EDITOR_API void LogImportLine(FFeedbackContext* Warn, ELogVerbosity::Type Verbosity, const FString& Line, const UObject* Asset = nullptr);
	DNA3EDITOR_API void Refuse(FDNA3ImportSource& Source, double ReadStart, const FString& Line, FFeedbackContext* Warn);
	// FDNA3Image::Import of the bytes a source was read or converted to.
	DNA3EDITOR_API void ImportAsRead(FDNA3ImportSource& Source, TArray<uint8>&& ImageBytes, double ReadStart, FFeedbackContext* Warn);
}
