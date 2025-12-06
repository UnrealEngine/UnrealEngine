// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Async/Future.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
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
		Agent,
		User,
	};

	#define UE_AI_ASSISTANT_MESSAGE_ROLE_ENUM(X) \
		X(EMessageRole::Agent, "agent"), \
		X(EMessageRole::User, "user")

	UE_ENUM_METADATA_DECLARE(EMessageRole, UE_AI_ASSISTANT_MESSAGE_ROLE_ENUM);

	// Type of content added to a message (text and tool calls now, images etc. in future)
	enum class EMessageContentType
	{
		Text,
		ToolCall,
		ToolResponse,
	};

	#define UE_AI_ASSISTANT_MESSAGE_CONTENT_TYPE_ENUM(X) \
		X(EMessageContentType::Text, "text"), \
		X(EMessageContentType::ToolCall, "tool_call"), \
		X(EMessageContentType::ToolResponse, "tool_response")

	UE_ENUM_METADATA_DECLARE(EMessageContentType, UE_AI_ASSISTANT_MESSAGE_CONTENT_TYPE_ENUM);

	// Text message content.
	struct FTextMessageContent : public FJsonSerializable
	{
		// Text message in a conversation.
		FString Text;
		// (Optional) Text format, default is set as markdown.
		TOptional<FString> Format;

		bool operator==(const FTextMessageContent& Other) const {
			static const FString Markdown = TEXT("markdown");

			const FString& ThisFormat = Format.IsSet() ? Format.GetValue() : Markdown;
			const FString& OtherFormat = Other.Format.IsSet() ? Other.Format.GetValue() : Markdown;

			return Text == Other.Text && ThisFormat == OtherFormat;
		}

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
		FString JsonArguments;
		// UUID for tool calls that expect response.
		TOptional<FString> ToolCallId;
		// Whether agent expects response, default is set to false.
		TOptional<bool> ResponseRequired;

		bool operator==(const FToolCallContent& Other) const {
			return Name == Other.Name
				&& JsonArguments == Other.JsonArguments
				&& ToolCallId == Other.ToolCallId
				&& ResponseRequired == Other.ResponseRequired;
		};

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("name", Name);
			JSON_SERIALIZE("arguments", JsonArguments);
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
		FString JsonResponse;
		// Whether execution succeeded. An empty value represents true.
		TOptional<bool> Success;
		// Error details if success=false.
		TOptional<FString> ErrorMessage;

		bool operator==(const FToolResponseContent& Other) const {
			bool SuccessValue = !Success.IsSet() || *Success;
			bool OtherSuccessValue = !Other.Success.IsSet() || *Other.Success;

			return ToolCallId == Other.ToolCallId
				&& Name == Other.Name
				&& JsonResponse == Other.JsonResponse
				&& SuccessValue == OtherSuccessValue
				&& ErrorMessage == Other.ErrorMessage;
		};

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("toolCallId", ToolCallId);
			JSON_SERIALIZE("name", Name);
			JSON_SERIALIZE("response", JsonResponse);
			JSON_SERIALIZE_OPTIONAL("success", Success);
			JSON_SERIALIZE_OPTIONAL("errorMessage", ErrorMessage);
		END_JSON_SERIALIZER
	};

	using FMessageContentVariant = TVariant<
		FTextMessageContent,
		FToolCallContent,
		FToolResponseContent
	>;

	// Content of a message.
	struct FMessageContent : public FJsonSerializable
	{
		// Type of the messageContent field.
		EMessageContentType ContentType;
		// Content of the message, this can be extended in future to support additional types of content.
		FMessageContentVariant Content;
		// Whether the message is visible to the user.
		bool bVisibleToUser = true;

		bool operator==(const FMessageContent& Other) const
		{
			return (
				ContentType == Other.ContentType
				&& bVisibleToUser == Other.bVisibleToUser
				&& Visit(
					[&](const auto& Value, const auto& Other)
					{
						if constexpr (std::is_same_v<decltype(Value), decltype(Other)>)
						{
							return Value == Other;
						}
						else
						{
							return false;
						}
					}, Content, Other.Content));
		}

		BEGIN_JSON_SERIALIZER
			UE_JSON_SERIALIZE_ENUM_VARIANT_BEGIN("contentType", ContentType, "content", Content);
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
		EMessageRole MessageRole;
		// Content of the message.
		TArray<FMessageContent> MessageContent;

		bool operator==(const FMessage& Other) const
		{
			return MessageId == Other.MessageId
				&& Date == Other.Date
				&& MessageRole == Other.MessageRole
				&& MessageContent == Other.MessageContent;
		}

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

		bool operator==(const FConversationDescriptor& Other) const
		{
			return ConversationId == Other.ConversationId
				&& DisplayName == Other.DisplayName
				&& Labels == Other.Labels
				&& CreatedAt == Other.CreatedAt
				&& UpdatedAt == Other.UpdatedAt;
		}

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

		bool operator==(const FConversation& Other) const
		{
			return Descriptor == Other.Descriptor && Messages == Other.Messages;
		}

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

		bool operator==(const FAddMessageToConversationOptions& Other) const
		{
			return ConversationId == Other.ConversationId && Message == Other.Message;
		}

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE_OPTIONAL_OBJECT_SERIALIZABLE("conversationId", ConversationId);
			JSON_SERIALIZE_OBJECT_SERIALIZABLE("message", Message);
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

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("environmentName", EnvironmentName);
			JSON_SERIALIZE("environmentVersion", EnvironmentVersion);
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
		FWebApi(IWebJavaScriptExecutor& JavaScriptExecutor,
				IWebJavaScriptDelegateBinder& JavaScriptDelegateBinder);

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

		// Opaque handle to data needed to unregister conversation update callback.
		using FConversationUpdateHandle = TTuple<FString, FString>;

		// Register for conversation updates. Return true to unregister, or explicitly call
		// UnregisterOnConversationUpdate.
		TFuture<TValueOrError<FConversationUpdateHandle, FString>> RegisterOnConversationUpdate(
			TFunction<bool(FConversationId)> OnConversationUpdate);

		// Unregister conversation update callback using the CallbackRegistration returned from
		// RegisterOnConversationUpdate.
		void UnregisterOnConversationUpdate(const FConversationUpdateHandle& Registration);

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
			TFunction<bool(UAIAssistantWebJavaScriptResultDelegate::FResult)> Callback);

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
