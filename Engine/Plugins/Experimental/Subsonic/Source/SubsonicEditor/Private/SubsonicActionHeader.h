// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"

class UScriptStruct;

namespace UE::Subsonic::Core
{
	struct FSubsonicEventActionBase;
} // namespace UE::Subsonic::Core


/**
 * Action headers: the sentence an action's row header reads as (see FSubsonicEventActionBase::GetHeaderFormat), split
 * into runs of words and arguments for the editor to lay out. {Type} places the action's type picker; any other
 * argument names a member of the action by its action-relative path, which shows as the member's handle selector or an
 * asset picker (see EArgumentKind). Words take the format's language, so a translation may reorder the arguments.
 */
namespace UE::Subsonic::Editor::ActionHeader
{
	// The argument that places the action's type picker.
	extern const FName TypeArgument;

	// A run of a header: words, or an argument.
	struct FSegment
	{
		// The words, trimmed. Empty for an argument.
		FText Text;

		// TypeArgument, or a member's action-relative path. NAME_None for words.
		FName Argument;
	};

	// What a member argument shows as.
	enum class EArgumentKind : uint8
	{
		// Not a member the header can show.
		None,

		// A handle member (see SubsonicDataStoreHandle.h), shown in its handle selector.
		Handle,

		// An object member, or a set of objects, shown in an asset picker.
		Asset
	};

	// Splits Format into its words and {Argument}s, in order. Words left blank between arguments are dropped, and an
	// unclosed brace reads as words.
	TArray<FSegment> ParseFormat(const FText& Format);

	// The runs of Action's header format, or of "{Type}" when it has none, followed by an argument for each handle member
	// the format leaves out. ActionStruct is Action's struct.
	TArray<FSegment> GetSegments(const UScriptStruct& ActionStruct, const Core::FSubsonicEventActionBase& Action);

	// What the member at Path shows as, in the action of ActionStruct at ActionMemory.
	EArgumentKind GetArgumentKind(const UScriptStruct& ActionStruct, const void* ActionMemory, FName Path);
} // namespace UE::Subsonic::Editor::ActionHeader
