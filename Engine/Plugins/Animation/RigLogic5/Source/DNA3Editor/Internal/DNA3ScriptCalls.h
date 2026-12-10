// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DNA3ScriptResult.h"

class FDNA3ImportDialogModel;
class UDNA3Asset;
class UObject;
struct FDNA3ImportSource;

// What every scripted call of the plugin's editor subsystems shares: its refusal, the folder permission reads and the
// readiness of the object it is given.
namespace UE::DNA3Editor::Private
{
	// The one refusal of a call: the result, raised as a script error where the call raises it.
	DNA3EDITOR_API FDNA3ScriptResult Refuse(EDNA3ScriptStatus Status, const FString& Message, bool bRaise);

	DNA3EDITOR_API FDNA3ScriptResult OffTheGameThread();

	// Whether the asset's package passes the folder permission list a script reads through.
	DNA3EDITOR_API bool IsReadable(const UObject& Asset);

	// Whether the object's package passes the writable folder permission list a script writes through.
	DNA3EDITOR_API bool IsWritable(const UObject& Object);

	// The Content Browser's path for an object or package path; the path as given where no Content Browser data runs.
	DNA3EDITOR_API FString VirtualPathOf(const FString& InternalPath);

	// Ok, or the raised refusal of a call over Object: InvalidArgument for none, NotPermitted outside the folders a
	// script reads.
	DNA3EDITOR_API FDNA3ScriptResult PermittedOf(const UObject* Object);

	// PermittedOf, then the asset's own state ahead of a read of its image, AssetNotLoaded or NoImage raised as bRaise
	// says: Ok where the image may be locked.
	FDNA3ScriptResult ReadinessOf(const UDNA3Asset* Asset, bool bRaise);

	// Ok, or the refusal an import of Source under Model's ticks meets: FileNotRead or ValidationRefused for the source,
	// NothingSelected or CoordinateSystemRefused for the ticks. Report: the source's validation.
	FDNA3ScriptResult VerdictOf(const FDNA3ImportSource& Source, const FDNA3ImportDialogModel& Model);
}
