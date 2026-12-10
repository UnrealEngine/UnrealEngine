// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
This is based on the protocol described by:
//Engine//Restricted//NotForLicensees//Source//Programs//Solaris//VSCodeExtension//VerseWorkflowProtocol.md

Make sure any changes to this file are documented in VerseWorkflowProtocol.md and update:
//Engine//Restricted//NotForLicensees//Source//Programs//Solaris//VSCodeExtension//Source//src/verse_workflow_client//protocol.ts to match.

Furthermore, any additional types added to this file should have their respective FromJSON functions added to VerseWorkflowServerModule.cpp
*/

#pragma once

#include "HAL/Platform.h"
#include "uLang/Common/Misc/Optional.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/JSON/JSON.h"

namespace VerseWorkflowProtocol
{
// ---- Base Protocol  ------------------------------------------------------------------------------------------------
enum class EMessageType : int32
{
	Notification,
	Request,
	Response
};

enum class EBuildState : int32
{
	Success = 0,
	Warnings = 1,
	Errors = 2,
	Building = 3,
	NoBuild = 4
};

enum class EPushChangesMode : int32
{
	Inactive = 0,
	NoChanges = 1,
	VerseOnly = 2,
	Full = 3
};

struct BaseMessage
{
	/**
	 * The command to execute (or which was executed for responses).
	 */
	uLang::CUTF8String Command;

	/**
	 * Message Type: Defines whether this is a notification, request, or response.
	 */
	EMessageType Type;

	/**
	 * Sequence number of the message. The `seq` for the first message sent by a client is 1,
	 * and each subsequent message is 1 greater than the previous message sent by that actor.
	 * `seq` can be used to order requests, responses, and events, and to associate requests with their corresponding responses.
	 */
	int32_t Seq;
};

struct Message : BaseMessage
{
	/**
	 * The parameters for the command.
	 */
	uLang::JSONValue ParamsJSON;
};

struct Response : BaseMessage
{
	/**
	 * The result, null if an error occured.
	 */
	uLang::JSONValue* ResultJSON = nullptr;

	/**
	 * An error, should only exist if result is null.
	 */
	uLang::JSONValue* ErrorJSON = nullptr;
};

// ---- parameters & results ------------------------------------------------------------------------------------------

/**
 * Dummy empty struct used for messages without parameters
 */
struct SNoParams {};

// focusEditor
using SFocusEditorParams = SNoParams;

// compileProject
using SCompileProjectParams = SNoParams;

// logMessage
enum class ESeverity : uint8_t
{
	/**
	 * An error message.
	 */
	Error = 1,
	/**
	 * A warning message.
	 */
	Warning = 2,
	/**
	 * An information message.
	 */
	Info = 3,
	/**
	 * A log message.
	 */
	Log = 4
};

struct SLogMessageParams
{
	/**
	 * The actual message.
	 */
	uLang::CUTF8String Message;

	/**
	 * The message Severity.
	 */
	ESeverity Type;
};

// extensionVersionInfo (server -> client, sent on connect)
struct SExtensionVersionInfoParams
{
	/**
	 * Absolute path to the Verse.vsix shipped with this UEFN editor.
	 */
	uLang::CUTF8String VsixPath;

	/**
	 * Version (Identity/@Version from extension.vsixmanifest) that the extension is expected to be at.
	 */
	uLang::CUTF8String ExpectedVersion;
};

// (jcotton) Keep this example for reference until we have a real ResponseHandler
// struct SExampleResponseHandlerResult
//{
//	uLang::CUTF8String ResultString;
//};

// using SExampleResponseHandlerError = uLang::CUTF8String;

} // namespace VerseWorkflowProtocol