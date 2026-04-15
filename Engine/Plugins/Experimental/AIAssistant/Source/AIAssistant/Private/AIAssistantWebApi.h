// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Async/Future.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Misc/DateTime.h"
#include "Misc/Optional.h"
#include "Misc/Variant.h"
#include "Serialization/JsonSerializable.h"
#include "Serialization/JsonSerializerMacros.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/ValueOrError.h"
#include "UObject/StrongObjectPtr.h"

#include "AIAssistantEnum.h"
#include "AIAssistantLog.h"
#include "AIAssistantJsonVariantSerializer.h"
#include "AIAssistantWebJavaScriptDelegateBinder.h"
#include "AIAssistantWebJavaScriptExecutor.h"
#include "AIAssistantWebJavaScriptResultDelegate.h"

namespace UE::AIAssistant
{
	// Interface for a subset of the Epic Developer Assistant API.

	// Role of the message author / source.
	enum class EMessageRole
	{
		Unknown, // Default; used for roles not recognized by this build.
		Agent,
		User,
	};

	#define UE_AI_ASSISTANT_MESSAGE_ROLE_ENUM(X) \
		X(EMessageRole::Unknown, "unknown"), \
		X(EMessageRole::Agent, "agent"), \
		X(EMessageRole::User, "user")

	UE_ENUM_METADATA_DECLARE(EMessageRole, UE_AI_ASSISTANT_MESSAGE_ROLE_ENUM);

	// Type of content added to a message (text and tool calls now, images etc. in future)
	enum class EMessageContentType
	{
		Unknown,      // Default; used for content types not recognized by this build.
		Text,
		ToolCall,
		ToolResponse,
	};

	#define UE_AI_ASSISTANT_MESSAGE_CONTENT_TYPE_ENUM(X) \
		X(EMessageContentType::Unknown, "unknown"), \
		X(EMessageContentType::Text, "text"), \
		X(EMessageContentType::ToolCall, "tool_call"), \
		X(EMessageContentType::ToolResponse, "tool_response")

	UE_ENUM_METADATA_DECLARE(EMessageContentType, UE_AI_ASSISTANT_MESSAGE_CONTENT_TYPE_ENUM);

	// Type of update delivered by OnConversationUpdate callbacks.
	enum class EConversationUpdateType
	{
		Unknown,           // Default; used for update types not recognized by this build.
		MessagesUpdated,   // New messages are available for the conversation.
		GenerationStopped, // The user requested that generation be stopped.
		Complete,          // Generation has finished on the frontend.
	};

	#define UE_AI_ASSISTANT_CONVERSATION_UPDATE_TYPE_ENUM(X) \
		X(EConversationUpdateType::Unknown, "unknown"), \
		X(EConversationUpdateType::MessagesUpdated, "messagesUpdated"), \
		X(EConversationUpdateType::GenerationStopped, "generationStopped"), \
		X(EConversationUpdateType::Complete, "complete")

	UE_ENUM_METADATA_DECLARE(EConversationUpdateType, UE_AI_ASSISTANT_CONVERSATION_UPDATE_TYPE_ENUM);

	// Text message content.
	struct FTextMessageContent : public FJsonSerializable
	{
		// Text message in a conversation.
		FString Text;
		// (Optional) Text format, default is set as markdown.
		TOptional<FString> Format;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("text", Text);
			JSON_SERIALIZE_OPTIONAL("format", Format);
		END_JSON_SERIALIZER
	};

	// Tool call message content.
	struct FToolCallContent : public FJsonSerializable
	{
		// Tool name (e.g., 'agent_status', 'reference').
		FString Name;
		// Tool-specific arguments.
		FString ArgumentsRawJson;
		// UUID for tool calls that expect response.
		TOptional<FString> ToolCallId;
		// Whether agent expects response, default is set to false.
		TOptional<bool> ResponseRequired;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("name", Name);
			JSON_SERIALIZE_RAW_JSON_STRING("arguments", ArgumentsRawJson);
			JSON_SERIALIZE_OPTIONAL("toolCallId", ToolCallId);
			JSON_SERIALIZE_OPTIONAL("responseRequired", ResponseRequired);
		END_JSON_SERIALIZER
	};
	
	// Tool response content.
	struct FToolResponseContent : public FJsonSerializable
	{
		// ID of the tool call this responds to.
		FString ToolCallId;
		// Name of the tool that was called.
		FString Name;
		// Response data from client execution.
		FString ResponseRawJson;
		// Whether execution succeeded. An empty value represents true.
		TOptional<bool> Success;
		// Error details if success=false.
		TOptional<FString> ErrorMessage;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("toolCallId", ToolCallId);
			JSON_SERIALIZE("name", Name);
			JSON_SERIALIZE_RAW_JSON_STRING("response", ResponseRawJson);
			JSON_SERIALIZE_OPTIONAL("success", Success);
			JSON_SERIALIZE_OPTIONAL("errorMessage", ErrorMessage);
		END_JSON_SERIALIZER
	};

	// Placeholder for message content whose type is not recognized by this build.
	struct FUnknownMessageContent : public FJsonSerializable
	{
		BEGIN_JSON_SERIALIZER
		END_JSON_SERIALIZER
	};

	using FMessageContentVariant = TVariant<
		FUnknownMessageContent,
		FTextMessageContent,
		FToolCallContent,
		FToolResponseContent
	>;

	// Content of a message.
	struct FMessageContent : public FJsonSerializable
	{
		// Type of the messageContent field.
		EMessageContentType ContentType = EMessageContentType::Unknown;
		// Content of the message, this can be extended in future to support additional types of content.
		FMessageContentVariant Content;
		// Whether the message is visible to the user.
		bool bVisibleToUser = true;

		BEGIN_JSON_SERIALIZER
			UE_JSON_SERIALIZE_ENUM_VARIANT_BEGIN("contentType", ContentType, "content", Content);
				UE_JSON_SERIALIZE_ENUM_VARIANT(EMessageContentType::Unknown, FUnknownMessageContent);
				UE_JSON_SERIALIZE_ENUM_VARIANT(EMessageContentType::Text, FTextMessageContent);
				UE_JSON_SERIALIZE_ENUM_VARIANT(EMessageContentType::ToolCall, FToolCallContent);
				UE_JSON_SERIALIZE_ENUM_VARIANT(EMessageContentType::ToolResponse, FToolResponseContent);
			UE_JSON_SERIALIZE_ENUM_VARIANT_END();
			JSON_SERIALIZE_WITHDEFAULT("visibleToUser", bVisibleToUser, true);
		END_JSON_SERIALIZER

	};

	// ID of a message, generated by the assistant backend.
	struct FMessageId : public FJsonSerializable
	{
		// Unique ID of an object.
		FString Id;
		// Discriminator of the type.
		FString Type;

		bool operator==(const FMessageId& Other) const
		{
			return Id == Other.Id && Type == Other.Type;
		}

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("id", Id);
			JSON_SERIALIZE("type", Type);
		END_JSON_SERIALIZER
	};

	// Message within a conversation.
	struct FMessage : public FJsonSerializable
	{
		// Populated on the server side and ignore when specified on the client.
		TOptional<FMessageId> MessageId;
		// When the message was created (UTC). This is populated on the server side and ignored when
		// specified on the client side.
		TOptional<FDateTime> Date;
		// Role or source of the message.
		EMessageRole MessageRole = EMessageRole::Unknown;
		// Content of the message.
		TArray<FMessageContent> MessageContent;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE_OPTIONAL_OBJECT_SERIALIZABLE("id", MessageId);
			JSON_SERIALIZE_OPTIONAL("date", Date);
			JSON_SERIALIZE_ENUM("messageRole", MessageRole);
			JSON_SERIALIZE_ARRAY_SERIALIZABLE("messageContent", MessageContent, FMessageContent);
		END_JSON_SERIALIZER
	};

	// ID of a conversation, generated by the assistant backend.
	struct FConversationId : public FJsonSerializable
	{
		// Unique ID of the conversation.
		FString Id;
		FString Type;

		bool operator==(const FConversationId& Other) const
		{
			return Id == Other.Id && Type == Other.Type;
		}

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("id", Id);
			JSON_SERIALIZE("type", Type);
		END_JSON_SERIALIZER
	};

	// Creates a FConversationId from a string ID.
	inline FConversationId MakeConversationId(FString Id)
	{
		FConversationId ConvId;
		ConvId.Id = MoveTemp(Id);
		ConvId.Type = TEXT("ConversationId");
		return ConvId;
	}

	// Metadata used to index and display a conversation.
	struct FConversationDescriptor : public FJsonSerializable {
		// ID of the conversation, this is generated on the server side
		// and ignored if set by the client.
		TOptional<FConversationId> ConversationId;
		// Display name / one-line description of the conversation that
		// is simply used to help a user find it within a flat list of
		// all conversations.
		FString DisplayName;
		// Labels applied to the conversation to make it possible for a user
		// to organize and search for conversations. For example:
		// "epic.favorite" could be reserved for favorites (starred)
		// conversations.
		TArray<FString> Labels;
		// When the conversation was created (UTC milliseconds since 
		// the epoch). This is derived from the first message in the 
		// conversation.
		FDateTime CreatedAt;
		// When the conversation was last updated (UTC milliseconds since 
		// the epoch). This is derived  from the most recent message in the 
		// conversation.
		FDateTime UpdatedAt;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE_OPTIONAL_OBJECT_SERIALIZABLE("conversationId", ConversationId);
			JSON_SERIALIZE("displayName", DisplayName);
			JSON_SERIALIZE_ARRAY("labels", Labels);
			JSON_SERIALIZE("createdAt", CreatedAt);
			JSON_SERIALIZE("updatedAt", UpdatedAt);
		END_JSON_SERIALIZER
	};

	// Conversation.
	struct FConversation : public FJsonSerializable
	{
		// Metadata used to index and display a conversation.
		FConversationDescriptor Descriptor;
		// Messages in the conversation, ordered chronologically.
		TArray<FMessage> Messages;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE_OBJECT_SERIALIZABLE("descriptor", Descriptor);
			JSON_SERIALIZE_ARRAY_SERIALIZABLE("messages", Messages, FMessage);
		END_JSON_SERIALIZER
	};

	// Argument for AddMessageToConversation.
	struct FAddMessageToConversationOptions : public FJsonSerializable
	{
		// ID of the conversation to add the message to.
		// If this is not specified, the message is added to the current conversation.
		TOptional<FConversationId> ConversationId;
		// Message to add to the conversation.
		FMessage Message;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE_OPTIONAL_OBJECT_SERIALIZABLE("conversationId", ConversationId);
			JSON_SERIALIZE_OBJECT_SERIALIZABLE("message", Message);
		END_JSON_SERIALIZER
	};

	// Status indicating how a file was changed.
	enum class EPendingFileStatus
	{
		Added,
		Removed,
		Modified,
		Moved,
	};

	#define UE_AI_ASSISTANT_PENDING_FILE_STATUS_ENUM(X) \
		X(EPendingFileStatus::Added, "added"), \
		X(EPendingFileStatus::Removed, "removed"), \
		X(EPendingFileStatus::Modified, "modified"), \
		X(EPendingFileStatus::Moved, "moved")

	UE_ENUM_METADATA_DECLARE(EPendingFileStatus, UE_AI_ASSISTANT_PENDING_FILE_STATUS_ENUM);

	// Metadata describing a file that has been modified by tool calls.
	struct FPendingFileMetadata : public FJsonSerializable
	{
		// Display name shown to the user (e.g., filename without path).
		FString DisplayName;
		// Full path to the source file.
		FString FullPath;
		// Status indicating how the file was changed.
		EPendingFileStatus Status = EPendingFileStatus::Modified;
		// For moved files, the original path before the move.
		TOptional<FString> OriginalPath;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("displayName", DisplayName);
			JSON_SERIALIZE("fullPath", FullPath);
			JSON_SERIALIZE_ENUM("status", Status);
			JSON_SERIALIZE_OPTIONAL("originalPath", OriginalPath);
		END_JSON_SERIALIZER
	};

	// Argument for UpdatePendingFileList.
	struct FUpdatePendingFileListOptions : public FJsonSerializable
	{
		// ID of the conversation this file list belongs to.
		// If unspecified, the currently active conversation is used.
		TOptional<FConversationId> ConversationId;
		// List of file metadata describing the pending file changes.
		TArray<FPendingFileMetadata> Files;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE_OPTIONAL_OBJECT_SERIALIZABLE("conversationId", ConversationId);
			JSON_SERIALIZE_ARRAY_SERIALIZABLE("files", Files, FPendingFileMetadata);
		END_JSON_SERIALIZER
	};
	
	// Argument for OnPendingFileDecision callback.
	struct FOnPendingFileDecisionOptions : public FJsonSerializable
	{
		// Unique ID of the conversation.
		FConversationId ConversationId;
		bool bAccepted = false;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE_OBJECT_SERIALIZABLE("conversationId", ConversationId);
			JSON_SERIALIZE("accepted", bAccepted);
		END_JSON_SERIALIZER
	};

	// Event delivered to OnConversationUpdate callbacks describing what changed.
	struct FConversationUpdateEvent : public FJsonSerializable
	{
		// Unique ID of the conversation that was updated.
		FConversationId ConversationId;
		// Type of update. Unknown is used for types not recognized by this build.
		EConversationUpdateType UpdateType = EConversationUpdateType::Unknown;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE_OBJECT_SERIALIZABLE("conversationId", ConversationId);
			JSON_SERIALIZE_ENUM("updateType", UpdateType);
		END_JSON_SERIALIZER
	};

	// High level descriptor of the environment is interacting with.
	struct FAgentEnvironmentDescriptor : public FJsonSerializable {
		// Name of the current environment.
		// NOTE: This is a string so that this can be extended without
		// modifying anything in the data path from the assistant client to
		// the backend.
		// Valid values are initially “Web”, “UE”, “UEFN”.
		FString EnvironmentName;
		// If applicable, the version of the environment. For example, given
		// a particular release version of the Unreal Engine this may allow
		// the assistant backend to reference a particular set of
		// documentation.
		FString EnvironmentVersion;
		// JSON dict of arbitrary key-value pairs for development options.
		FString DevOptionsRawJson;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("environmentName", EnvironmentName);
			JSON_SERIALIZE("environmentVersion", EnvironmentVersion);
			JSON_SERIALIZE_RAW_JSON_STRING("devOptions", DevOptionsRawJson);
		END_JSON_SERIALIZER
	};

	struct FAgentEnvironmentSchema : public FJsonSerializable
	{
		// List of JSON schema objects that describe the interfaces
		// available to the web frontend in the current environment.
		// These are interactive modal tools we would expect the agent to 
		// not make use of when responding. For example,
		// create a Verse file from a prior Verse code block response,
		// add to the current UEFN project and open it in VS code.
		// 
		// Note: In JSON this is represented as an array of JSON schema objects,
		// but here we just store the raw JSON string.
		FString FrontendJsonSchemaRawJson;

		// List of JSON schema objects that describe the JSON schema
		// of tools available to the assistant in the current environment.
		// This is described by EDA Tool Calling Architecture
		// 
		// Note: In JSON this is represented as an array of JSON schema objects,
		// but here we just store the raw JSON string.
		FString ToolsetsRawJson;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE_RAW_JSON_STRING("frontendJsonSchema", FrontendJsonSchemaRawJson);
			JSON_SERIALIZE_RAW_JSON_STRING("toolsets", ToolsetsRawJson);
		END_JSON_SERIALIZER
	};

	// Description of the agent's environment.
	struct FAgentEnvironment : public FJsonSerializable
	{
		// Very high level description of the environment.
		FAgentEnvironmentDescriptor Descriptor;
		// Schema of the environment's API.
		TOptional<FAgentEnvironmentSchema> Schema;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE_OBJECT_SERIALIZABLE("descriptor", Descriptor);
			JSON_SERIALIZE_OPTIONAL_OBJECT_SERIALIZABLE("schema", Schema);
		END_JSON_SERIALIZER
	};

	// Permanent storage ID of an agent environment
	// (e.g database generated ID)
	struct FAgentEnvironmentId : public FJsonSerializable
	{
		FString Id;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("id", Id);
		END_JSON_SERIALIZER
	};

	// Hash of an agent environment.
	struct FAgentEnvironmentHash : public FJsonSerializable
	{
		// Name of the hash algorithm. If this is not specified, use SHA256.
		FString Algorithm;
		// Hash of the AgentEnvironment.
		FString Hash;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("algorithm", Algorithm);
			JSON_SERIALIZE("hash", Hash);
		END_JSON_SERIALIZER
	};

	// Handle to an agent environment.
	struct FAgentEnvironmentHandle : public FJsonSerializable
	{
		// ID of the agent environment.
		FAgentEnvironmentId Id;
		// Hash of the environment.
		FAgentEnvironmentHash Hash;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE_OBJECT_SERIALIZABLE("id", Id);
			JSON_SERIALIZE_OBJECT_SERIALIZABLE("hash", Hash);
		END_JSON_SERIALIZER
	};

	// Boolean result.
	struct FWebApiBoolResult : public FJsonSerializable
	{
		bool bValue = false;

		operator bool() const { return bValue; }

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("value", bValue);
		END_JSON_SERIALIZER
	};

	// API to communicate with the web assistant.
	class FWebApi : private IWebJavaScriptDelegateBinder
	{
		friend class FWebApiAccessor;

	public:
		FWebApi(
			IWebJavaScriptExecutor& JavaScriptExecutor,
			IWebJavaScriptDelegateBinder& JavaScriptDelegateBinder,
			FSimpleMulticastDelegate& UnbindDelegate);

		// Prevent copy.
		FWebApi(const FWebApi&) = delete;
		FWebApi& operator=(const FWebApi&) = delete;

		virtual ~FWebApi();

		// Whether the web API is available in the current execution environment.
		TFuture<TValueOrError<FWebApiBoolResult, FString>> IsAvailable();

		// Add a message to a conversation.
		void AddMessageToConversation(const FAddMessageToConversationOptions& Options);

		// Create a new conversation.
		TFuture<TValueOrError<void, FString>> CreateConversation();

		// Get a conversation by ID.
		// If no ID is specified, the current conversation should be returned.
		virtual TFuture<TValueOrError<FConversation, FString>> GetConversation(
			const TOptional<FConversationId>& ConversationId);

		// Add an agent environment for the currently logged in user
		// returning the ID. If a matching environment already exists for the
		// user, this should return the existing environment (i.e upsert).
		TFuture<TValueOrError<FAgentEnvironmentHandle, FString>> AddAgentEnvironment(
			const FAgentEnvironment& AgentEnvironment);

		// Set agent environment for the conversational UI.
		void SetAgentEnvironment(const FAgentEnvironmentId& AgentEnvironmentId);

		// Update the global locale state.
		void UpdateGlobalLocale(const FString& LocaleString);

		// Opaque handle to data needed to unregister an event callback.
		using FEventCallbackHandle = TTuple<FString, FString>;

		using FOnConversationUpdateCallback =
			TFunction<UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus(FConversationUpdateEvent)>;

		// Register for conversation updates. To unregister the callback return
		// EHandlerStatus::Unregister or explicitly call UnregisterOnConversationUpdate.
		TFuture<TValueOrError<FEventCallbackHandle, FString>> RegisterOnConversationUpdate(
			FOnConversationUpdateCallback OnConversationUpdate);

		// Unregister conversation update callback using the CallbackRegistration returned from
		// RegisterOnConversationUpdate.
		void UnregisterOnConversationUpdate(const FEventCallbackHandle& Registration);

		// Update the list of pending files modified by tool calls for a conversation.
		// Called by the C++ backend after each tool call to report which files were modified.
		void UpdatePendingFileList(const FUpdatePendingFileListOptions& Options);

		using FOnPendingFileDecisionCallback = TFunction<void(FOnPendingFileDecisionOptions)>;

		// Register a callback for when the user approves or rejects pending file changes.
		TFuture<TValueOrError<FEventCallbackHandle, FString>> RegisterOnPendingFileDecision(
			FOnPendingFileDecisionCallback OnPendingFileDecision);

		// Unregister pending file decision callback using the handle returned from
		// RegisterOnPendingFileDecision.
		void UnregisterOnPendingFileDecision(const FEventCallbackHandle& Registration);

	protected:
		// Format a function call of a member with result handling.
		FString FormatFunctionCall(
			const TCHAR* InstanceName, const TCHAR* FunctionName,
			const TCHAR* Arguments = TEXT(""), const FString& HandlerId = FString()) const;

		// Format a function callback which calls a given handler ID with a result.
		FString FormatFunctionCallback(const FString& HandlerId) const;

		// Format JavaScript for result and error handler function calls.
		TPair<FString, FString> FormatResultAndErrorHandlers(const FString& HandlerId) const;

		// Execute a javascript function getting the result as a JSON encoded string.
		TFuture<UAIAssistantWebJavaScriptResultDelegate::FResult> ExecuteFunction(
			const TCHAR* InstanceName, const TCHAR* FunctionName,
			const TCHAR* Arguments = TEXT(""));
		
		// Register a callback with Javascript, allowing the given TFunction to be called multiple
		// times from Javascript. This is virtual so that the returned handler ID can be captured
		// in tests.
		virtual FString RegisterCallback(
			TFunction<UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus(
				UAIAssistantWebJavaScriptResultDelegate::FResult)> Callback);

		// Execute a javascript function handling the result with the specified handler.
		// NOTE: This is virtual so tests can capture the function, arguments and handler ID before
		// they're inserted into a script.
		virtual void ExecuteAsyncFunction(
			const TCHAR* InstanceName, const TCHAR* FunctionName, const TCHAR* Arguments,
			const TCHAR* HandlerId);

		// Execute a javascript function converting an argument to JSON.
		template<typename JsonSerializableArgType>
		TFuture<UAIAssistantWebJavaScriptResultDelegate::FResult> ExecuteFunctionWithJsonArgument(
			const TCHAR* InstanceName, const TCHAR* FunctionName,
			const JsonSerializableArgType& Argument)
		{
			return ExecuteFunction(InstanceName, FunctionName, *Argument.ToJson(false));
		}
		
		// Execute a javascript function converting an empty argument to JSON null.
		TFuture<UAIAssistantWebJavaScriptResultDelegate::FResult> ExecuteFunctionWithJsonArgument(
			const TCHAR* InstanceName, const TCHAR* FunctionName,
			std::nullptr_t NullPtr)
		{
			return ExecuteFunction(InstanceName, FunctionName, TEXT("null"));
		}

		// Create a promise and handler for the execution of a JavaScript function that optionally
		// parses a JSON result value.
		template<typename JsonSerializableReturnType>
		TTuple<
			TSharedPtr<TPromise<TValueOrError<JsonSerializableReturnType, FString>>>, 
			TFunction<void(const TFuture<UAIAssistantWebJavaScriptResultDelegate::FResult>&)>>
			CreatePromiseAndHandlerForFunction()
		{
			auto Result =
				MakeShared<TPromise<TValueOrError<JsonSerializableReturnType, FString>>>();
			auto ResultHandler =
				[Result](
					const TFuture<UAIAssistantWebJavaScriptResultDelegate::FResult>&
					ExecutionResultFuture) mutable -> void
				{
					auto ExecutionResult = ExecutionResultFuture.Get();
					const FString& Json = ExecutionResult.Json;
					if (ExecutionResult.bJsonIsError)
					{
						Result->SetValue(MakeError(Json));
					}
					else
					{
						Result->SetValue(ParseJsonIfNotVoid<JsonSerializableReturnType>(Json));
					}
				};
			return MakeTuple(Result, MoveTemp(ResultHandler));
		}

		// Execute a function with no arguments optionally marshalling a return value from JSON or
		// setting an error.
		template<typename JsonSerializableReturnType>
		TFuture<TValueOrError<JsonSerializableReturnType, FString>>
			ExecutionFunctionParseJson(const TCHAR* InstanceName, const TCHAR* FunctionName)
		{
			auto ResultAndHandler = CreatePromiseAndHandlerForFunction<JsonSerializableReturnType>();
			ExecuteFunction(InstanceName, FunctionName).Then(MoveTemp(ResultAndHandler.Value));
			return ResultAndHandler.Key->GetFuture();
		}

		// Execute a function marshalling an argument to JSON and the return value from JSON or
		// setting an error.
		template<typename JsonSerializableReturnType, typename JsonSerializableArgType>
		TFuture<TValueOrError<JsonSerializableReturnType, FString>>
			ExecutionFunctionParseJson(
				const TCHAR* InstanceName,
				const TCHAR* FunctionName,
				const JsonSerializableArgType& Argument)
		{
			auto ResultAndHandler = CreatePromiseAndHandlerForFunction<JsonSerializableReturnType>();
			ExecuteFunctionWithJsonArgument(InstanceName, FunctionName, Argument).Then(
				MoveTemp(ResultAndHandler.Value));
			return ResultAndHandler.Key->GetFuture();
		}

		// Parse a JSON string if JsonSerializableReturnType is not void otherwise return an empty value.
		template<typename JsonSerializableReturnType>
		static TValueOrError<JsonSerializableReturnType, FString> ParseJsonIfNotVoid(const FString& Json)
		{
			JsonSerializableReturnType Parsed;
			if (!Parsed.FromJson(Json))
			{
				return MakeError(FString(TEXT("Failed to parse: ")) + Json);
			}
			return MakeValue(MoveTemp(Parsed));
		}

		// Overload that ignores the supplied JSON string and returns an empty value.
		template<>
		inline TValueOrError<void, FString> ParseJsonIfNotVoid(const FString& UnusedJson)
		{
			return MakeValue();
		}

		// Register a callback for a JavaScript event, parsing the result JSON into
		// OptionsType. InternalCallback returns EHandlerStatus to control whether
		// the callback remains registered.
		template<typename OptionsType>
		TFuture<TValueOrError<FEventCallbackHandle, FString>> RegisterEventCallback(
			const TCHAR* JsFunctionName,
			TFunction<UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus(
				const OptionsType&)> InternalCallback)
		{
			using FResult = UAIAssistantWebJavaScriptResultDelegate::FResult;
			FString HandlerId = RegisterCallback(
				[InternalCallback = MoveTemp(InternalCallback)](FResult Result) {
					OptionsType ParsedOptions;
					if (Result.bJsonIsError || !ParsedOptions.FromJson(Result.Json))
					{
						UE_LOGF(
							LogAIAssistant, Error,
							"Javascript Error running callback: %ls",
							*Result.Json);
						return UAIAssistantWebJavaScriptResultDelegate::
							EHandlerStatus::Unregister;
					}
					return InternalCallback(ParsedOptions);
				});

			TFuture<FResult> Future = ExecuteFunction(
				*WebApiObjectName, JsFunctionName,
				*FormatFunctionCallback(HandlerId));

			TWeakObjectPtr<UAIAssistantWebJavaScriptResultDelegate> WeakDelegate(
				WebJavaScriptResultDelegate.Get());

			return Future.Next(
				[HandlerId, WeakDelegate](const FResult& Result)
					-> TValueOrError<FEventCallbackHandle, FString>
				{
					if (Result.bJsonIsError)
					{
						// The JS registration failed; the handler will never fire.
						// Clean it up to avoid leaking it in the delegate's map.
						if (UAIAssistantWebJavaScriptResultDelegate* Delegate = WeakDelegate.Get())
						{
							Delegate->UnregisterResultHandler(HandlerId);
						}
						return MakeError(Result.Json);
					}
					return MakeValue(FEventCallbackHandle
						{
							HandlerId,
							Result.Json
						});
				});
		}

		// Unregister a previously registered event callback.
		void UnregisterEventCallback(
			const TCHAR* JsFunctionName, const FEventCallbackHandle& Handle);

	private:
		// Call the underlying binder.
		void BindUObject(const FString& Name, UObject* Object, bool bIsPermanent = true) override;

		// Unbind from the underlying binder and remove the reference to
		// WebJavaScriptResultDelegate as it is likely being destroyed.
		void UnbindUObject(const FString& Name, UObject* Object, bool bIsPermanent = true) override;

	protected:
		IWebJavaScriptExecutor& WebJavaScriptExecutor;
		IWebJavaScriptDelegateBinder& WebJavaScriptDelegateBinder;
		TStrongObjectPtr<UAIAssistantWebJavaScriptResultDelegate> WebJavaScriptResultDelegate;

	protected:
		// Fully qualified name of the global object that implements the web API.
		static const FString WebApiObjectName;

		// JavaScript function that determines whether the web API is available.
		static const FString WebApiAvailableFunction;

	private:
		// FString::Format() template that requires:
		// * Function: Fully qualified name of the function to call.
		// * Arguments: String that contains the arguments to pass to the function.
		// * NotifyHandlerOfResult: JavaScript snippet that is called with "result" to handle
		//   the result of the function.
		// * NotifyHandlerOfError: JavaScript snippet that is called with "error" to handle
		//   a function error.
		static const FString FunctionCallFormatTemplate;
		static const FString FunctionCallbackFormatTemplate;

		// JavaScript that converts a variable called "error" into a string or returns the
		// original object.
		static const FString ConvertErrorToString;
	};
}

FORCEINLINE uint32 GetTypeHash(const UE::AIAssistant::FConversationId& Id)
{
	return HashCombine(GetTypeHash(Id.Id), GetTypeHash(Id.Type));
}

FORCEINLINE uint32 GetTypeHash(const UE::AIAssistant::FMessageId& Id)
{
	return HashCombine(GetTypeHash(Id.Id), GetTypeHash(Id.Type));
}
