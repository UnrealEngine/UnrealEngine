// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_GAMEPLAY_DEBUGGER_MENU

#include "AsyncFunctionResult/AsyncFunctionResultObject.h"
#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "GameplayDebuggerTypes.h"
#include "Scripting/GameplayDebuggerScriptingTypes.h"
#include "Scripting/GameplayDebuggerSubsystem.h"
#include "UObject/Script.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <type_traits>

class AActor;
class APlayerController;

namespace UE::GameplayDebugger::Test
{
	/**
	 * Calls Target's reflected FunctionName through UObject::ProcessEvent under the default (ForceLocal) FEditorScriptExecutionGuard.
	 * Args fill the parameters in declaration order.
	 * Unfilled parameters stay zero-initialized, not their C++ defaults.
	 * @param Target the object the function is called on, which for a static function is its class default object
	 * @param FunctionName the reflected function, found on Target's class or fatally missing
	 * @param Args one value per leading parameter, each matching that parameter's size
	 * @return a copy of the function's return value
	 */
	template<typename ReturnType, typename... ArgTypes>
	ReturnType CallReflected(UObject& Target, const FName FunctionName, const ArgTypes&... Args)
	{
		UFunction* Function = Target.FindFunctionChecked(FunctionName);
		FStructOnScope Parms(Function);
		uint8* ParmsMemory = Parms.GetStructMemory();

		TFieldIterator<FProperty> ParamIt(Function);
		auto SetNextParam = [&ParamIt, ParmsMemory]<typename ArgType>(const ArgType& Arg)
		{
			checkf(ParamIt && !ParamIt->HasAnyPropertyFlags(CPF_ReturnParm) && ParamIt->GetElementSize() == sizeof(ArgType)
				, TEXT("Argument does not match the next parameter of the reflected function"));
			*ParamIt->ContainerPtrToValuePtr<ArgType>(ParmsMemory) = Arg;
			++ParamIt;
		};
		(SetNextParam(Args), ...);

		const FEditorScriptExecutionGuard ScriptGuard;
		Target.ProcessEvent(Function, ParmsMemory);

		if constexpr (!std::is_void_v<ReturnType>)
		{
			const FProperty* ReturnProperty = Function->GetReturnProperty();
			checkf(ReturnProperty && ReturnProperty->GetElementSize() == sizeof(ReturnType)
				, TEXT("Return type does not match the reflected function's"));
			return *ReturnProperty->ContainerPtrToValuePtr<ReturnType>(ParmsMemory);
		}
	}

	/**
	 * Calls UGameplayDebuggerSubsystem's functions through UObject::ProcessEvent under the default (ForceLocal) FEditorScriptExecutionGuard.
	 * ForceLocal is the stricter policy the subsystem's RPC routing scope exists for (Python uses AllowNetCallspace).
	 */
	class FScriptedSubsystem
	{
	public:
		explicit FScriptedSubsystem(UGameplayDebuggerSubsystem* InSubsystem = nullptr)
			: Subsystem(InSubsystem)
		{
		}

		bool IsValid() const
		{
			return Subsystem.IsValid();
		}

		bool IsAvailable(APlayerController* Player = nullptr) const
		{
			return Call<bool>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, IsAvailable), Player);
		}

		/** The result is rooted by the caller: nothing else keeps a completed result alive. */
		TStrongObjectPtr<UAsyncFunctionResultVoid> SetGameplayDebuggerActive(const bool bActive, APlayerController* Player = nullptr) const
		{
			return TStrongObjectPtr<UAsyncFunctionResultVoid>(
				Call<UAsyncFunctionResultVoid*>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, SetGameplayDebuggerActive), bActive, Player));
		}

		bool IsGameplayDebuggerActive(APlayerController* Player = nullptr) const
		{
			return Call<bool>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, IsGameplayDebuggerActive), Player);
		}

		TStrongObjectPtr<UAsyncFunctionResultVoid> SetDebugActor(AActor* DebugActor, APlayerController* Player = nullptr) const
		{
			return TStrongObjectPtr<UAsyncFunctionResultVoid>(
				Call<UAsyncFunctionResultVoid*>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, SetDebugActor), DebugActor, Player));
		}

		TStrongObjectPtr<UAsyncFunctionResultVoid> SetDebugActorByName(const FName ActorName, APlayerController* Player = nullptr) const
		{
			return TStrongObjectPtr<UAsyncFunctionResultVoid>(
				Call<UAsyncFunctionResultVoid*>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, SetDebugActorByName), ActorName, Player));
		}

		TStrongObjectPtr<UAsyncFunctionResultObject> PickDebugActor(APlayerController* Player = nullptr) const
		{
			return TStrongObjectPtr<UAsyncFunctionResultObject>(
				Call<UAsyncFunctionResultObject*>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, PickDebugActor), Player));
		}

		AActor* GetDebugActor(APlayerController* Player = nullptr) const
		{
			return Call<AActor*>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, GetDebugActor), Player);
		}

		void SetActiveRow(const int32 RowIndex, APlayerController* Player = nullptr) const
		{
			Call<void>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, SetActiveRow), RowIndex, Player);
		}

		TStrongObjectPtr<UAsyncFunctionResultVoid> SendCategoryInput(const FName Category, const FName HandlerName
			, APlayerController* Player = nullptr) const
		{
			return TStrongObjectPtr<UAsyncFunctionResultVoid>(Call<UAsyncFunctionResultVoid*>(
				GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, SendCategoryInput), Category, HandlerName, Player));
		}

		TStrongObjectPtr<UAsyncFunctionResultVoid> SendExtensionInput(const FName ExtensionName, const FName HandlerName
			, APlayerController* Player = nullptr) const
		{
			return TStrongObjectPtr<UAsyncFunctionResultVoid>(Call<UAsyncFunctionResultVoid*>(
				GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, SendExtensionInput), ExtensionName, HandlerName, Player));
		}

		FGameplayDebuggerState GetState(APlayerController* Player = nullptr) const
		{
			return Call<FGameplayDebuggerState>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, GetState), Player);
		}

		TArray<FGameplayDebuggerCategoryState> GetCategories(APlayerController* Player = nullptr) const
		{
			return Call<TArray<FGameplayDebuggerCategoryState>>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, GetCategories), Player);
		}

		TArray<FGameplayDebuggerExtensionDescription> GetExtensions(APlayerController* Player = nullptr) const
		{
			return Call<TArray<FGameplayDebuggerExtensionDescription>>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, GetExtensions), Player);
		}

		TStrongObjectPtr<UAsyncFunctionResultVoid> SetCategoryEnabled(const FName Category, const bool bEnabled, const bool bRemember = false
			, APlayerController* Player = nullptr) const
		{
			return TStrongObjectPtr<UAsyncFunctionResultVoid>(Call<UAsyncFunctionResultVoid*>(
				GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, SetCategoryEnabled), Category, bEnabled, bRemember, Player));
		}

		TArray<FGameplayDebuggerCategorySnapshot> GetCategorySnapshots(const TArray<FName>& Categories, const bool bStripMarkup = true
			, APlayerController* Player = nullptr) const
		{
			return Call<TArray<FGameplayDebuggerCategorySnapshot>>(
				GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, GetCategorySnapshots), Categories, bStripMarkup, Player);
		}

		TArray<FName> GetRememberedCategories() const
		{
			return Call<TArray<FName>>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, GetRememberedCategories));
		}

		void SetRememberedCategories(const TArray<FName>& CategoryNames) const
		{
			Call<void>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerSubsystem, SetRememberedCategories), CategoryNames);
		}

	private:
		template<typename ReturnType, typename... ArgTypes>
		ReturnType Call(const FName FunctionName, const ArgTypes&... Args) const
		{
			UGameplayDebuggerSubsystem* ResolvedSubsystem = Subsystem.Get();
			checkf(ResolvedSubsystem, TEXT("Calling %s on a subsystem that is null or no longer valid"), *FunctionName.ToString());
			return CallReflected<ReturnType>(*ResolvedSubsystem, FunctionName, Args...);
		}

		TWeakObjectPtr<UGameplayDebuggerSubsystem> Subsystem;
	};

	inline TArray<FName> HandlerNames(const TArray<FGameplayDebuggerInputHandlerDescription>& Handlers)
	{
		TArray<FName> Names;
		Names.Reserve(Handlers.Num());
		for (const FGameplayDebuggerInputHandlerDescription& Handler : Handlers)
		{
			Names.Add(Handler.Name);
		}
		return Names;
	}

	template<typename ResultType>
	bool IsCompleteWithoutError(const TStrongObjectPtr<ResultType>& Result)
	{
		return Result.IsValid() && Result->bIsComplete && Result->Error.IsEmpty();
	}

	/** The named value of the category's snapshot State, or empty when the category or the value is missing. */
	inline FString StateValue(const TArray<FGameplayDebuggerCategorySnapshot>& Snapshots, const FName Category, const FName ValueName)
	{
		const FGameplayDebuggerCategorySnapshot* Snapshot = Snapshots.FindByPredicate(
			[Category](const FGameplayDebuggerCategorySnapshot& Candidate) { return Candidate.Category == Category; });
		const FGameplayDebuggerStateValue* Value = Snapshot
			? Snapshot->State.FindByPredicate([ValueName](const FGameplayDebuggerStateValue& Candidate) { return Candidate.Name == ValueName; })
			: nullptr;
		return Value ? Value->Value : FString();
	}
} // namespace UE::GameplayDebugger::Test

#endif // WITH_AUTOMATION_TESTS && WITH_GAMEPLAY_DEBUGGER_MENU
