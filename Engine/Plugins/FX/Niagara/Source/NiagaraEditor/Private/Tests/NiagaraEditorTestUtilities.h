// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Delegates/Delegate.h"
#include "Editor/TransBuffer.h"
#include "Internationalization/Text.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectBase.h"

#include <type_traits>

class FNiagaraSystemViewModel;
class UNiagaraEmitter;
class UNiagaraNodeFunctionCall;
class UNiagaraNodeOutput;
class UNiagaraScript;
class UNiagaraSystem;
class UTransactor;
struct FNiagaraVariable;
enum class ENiagaraScriptUsage : uint8;

namespace FNiagaraEditorTestUtilities
{
	UNiagaraEmitter* CreateEmptyTestEmitter();

	UNiagaraSystem* CreateTestSystemForEmitter(UNiagaraEmitter* Emitter);

	TSharedRef<FNiagaraSystemViewModel> CreateTestSystemViewModelForEmitter(UNiagaraEmitter* Emitter);

	UNiagaraEmitter* LoadEmitter(FString AssetPath);

	/**
	 * Routes editor transactions into a private buffer for the lifetime of the scope so tests can count and undo their own edits
	 * without touching the editor's undo history. Fixture construction records into this buffer too, so tests call Reset once their
	 * setup is complete. Undo and Redo go through GEditor so the same post-undo notifications run as for an editor undo.
	 */
	class FScopedTestTransactionBuffer
	{
	public:
		FScopedTestTransactionBuffer();
		~FScopedTestTransactionBuffer();

		FScopedTestTransactionBuffer(const FScopedTestTransactionBuffer&) = delete;
		FScopedTestTransactionBuffer& operator=(const FScopedTestTransactionBuffer&) = delete;

		int32 GetQueueLength() const;

		/** Empty when QueueIndex does not name a recorded transaction. */
		FText GetUndoTitle(int32 QueueIndex) const;

		bool Undo();
		bool Redo();

		/** Drops every recorded transaction, typically the ones fixture setup produced. */
		void Reset();

	private:
		TStrongObjectPtr<UTransactor> OriginalTransactor;
		TStrongObjectPtr<UTransBuffer> Transactions;
	};

	/** True while an editor transaction is open, which is where operations must broadcast their notifications. */
	bool IsEditorTransactionActive();

	/** A transient system holding one empty standard emitter; OutEmitterHandleId names its handle, or is invalid when the add failed. */
	UNiagaraSystem* CreateTestSystemWithEmitter(FGuid& OutEmitterHandleId);

	/** System script usages resolve in the system script graph; every other usage resolves in the graph of the handle's selected emitter version. */
	UNiagaraNodeOutput* FindTestOutputNode(UNiagaraSystem& System, const FGuid& EmitterHandleId, ENiagaraScriptUsage Usage, FGuid UsageId = FGuid());

	/** For fixture setup only: a raw graph insertion without the follow-up an editor module add performs. */
	UNiagaraNodeFunctionCall* AddTestModule(UNiagaraNodeOutput& OutputNode, UNiagaraScript& ModuleScript, int32 Index = INDEX_NONE);

	/**
	 * A transient module script for particle stacks, built like a procedurally created new module asset, with the placeholder input and particle
	 * write replaced by Inputs. Each input must carry the Module namespace; names are used as given, so an input without it is not a
	 * module input. Each input is copied into a Local.Module value of the same name, so the module writes no particle, emitter or system attributes.
	 */
	UNiagaraScript* CreateTestModuleScript(const TArray<FNiagaraVariable>& Inputs);

	namespace DelegateCounterPrivate
	{
		template<typename SignatureType>
		struct TDelegateSignatureTag
		{
			using Type = SignatureType;
		};

		/** Matches every multicast delegate and event type, including DECLARE_EVENT classes that derive from TMulticastDelegate. */
		template<typename... ParamTypes, typename UserPolicy>
		TDelegateSignatureTag<void(ParamTypes...)> DeduceMulticastSignature(const TMulticastDelegate<void(ParamTypes...), UserPolicy>&);

		template<typename ValueType>
		struct TRecordedDelegateValue
		{
			using Type = ValueType;

			static Type Record(const ValueType& Value)
			{
				return Value;
			}
		};

		template<typename ElementType, typename SizeType>
		struct TRecordedDelegateValue<TArrayView<ElementType, SizeType>>
		{
			using Type = TArray<std::remove_const_t<ElementType>>;

			static Type Record(TArrayView<ElementType, SizeType> Value)
			{
				return Type(Value.GetData(), Value.Num());
			}
		};

		/** The argument types must be complete where the counter is used. */
		template<typename ParamType>
		struct TRecordedDelegateArgument
		{
			using FValueType = std::remove_cv_t<std::remove_reference_t<ParamType>>;
			static constexpr bool bRecordAsPointer = std::is_lvalue_reference_v<ParamType> && std::is_base_of_v<UObjectBase, FValueType>;
			using Type = std::conditional_t<bRecordAsPointer, std::remove_reference_t<ParamType>*, typename TRecordedDelegateValue<FValueType>::Type>;

			static Type Record(ParamType Argument)
			{
				if constexpr (bRecordAsPointer)
				{
					return &Argument;
				}
				else
				{
					return TRecordedDelegateValue<FValueType>::Record(Argument);
				}
			}
		};

		template<typename DelegateType, typename SignatureType>
		struct TScopedDelegateCounterBase;

		template<typename DelegateType, typename... ParamTypes>
		struct TScopedDelegateCounterBase<DelegateType, void(ParamTypes...)>
		{
			using FArguments = TTuple<typename TRecordedDelegateArgument<ParamTypes>::Type...>;

			explicit TScopedDelegateCounterBase(DelegateType& InDelegate)
				: Delegate(InDelegate)
			{
				Handle = Delegate.AddLambda([this](ParamTypes... Arguments)
				{
					++Count;
					if (IsEditorTransactionActive())
					{
						++CountInsideTransaction;
					}
					LastArguments.Emplace(TRecordedDelegateArgument<ParamTypes>::Record(Arguments)...);
				});
			}

			~TScopedDelegateCounterBase()
			{
				Delegate.Remove(Handle);
			}

			TScopedDelegateCounterBase(const TScopedDelegateCounterBase&) = delete;
			TScopedDelegateCounterBase& operator=(const TScopedDelegateCounterBase&) = delete;

			void Reset()
			{
				Count = 0;
				CountInsideTransaction = 0;
				LastArguments.Reset();
			}

			int32 Count = 0;

			/** Calls made while an editor transaction was open. */
			int32 CountInsideTransaction = 0;

			/** Unset until the first call. */
			TOptional<FArguments> LastArguments;

		private:
			DelegateType& Delegate;
			FDelegateHandle Handle;
		};
	}

	/**
	 * Counts broadcasts of a multicast delegate for the lifetime of the scope and records the last arguments as a TTuple.
	 * Array views are copied into owning arrays; other arguments are copied by value. UObject references are recorded as
	 * non-owning pointers, not GC roots. Raw pointers and other views borrow storage that must outlive inspection.
	 * The delegate must outlive the counter, which holds for the function-local statics operation notifications use.
	 */
	template<typename DelegateType>
	struct TScopedDelegateCounter : public DelegateCounterPrivate::TScopedDelegateCounterBase<DelegateType, typename decltype(DelegateCounterPrivate::DeduceMulticastSignature(DeclVal<const DelegateType&>()))::Type>
	{
		using Super = DelegateCounterPrivate::TScopedDelegateCounterBase<DelegateType, typename decltype(DelegateCounterPrivate::DeduceMulticastSignature(DeclVal<const DelegateType&>()))::Type>;

		explicit TScopedDelegateCounter(DelegateType& InDelegate)
			: Super(InDelegate)
		{
		}
	};
}

#define ASSERT_TRUE(Expression, FailMessage) \
	if (!(Expression)) \
	{ \
		AddError(FString::Printf(TEXT("ASSERT_TRUE Failed - Message: %s  Expression: %s"), FailMessage, TEXT(#Expression))); \
		return false; \
	}

#define ASSERT_FALSE(Expression, FailMessage) \
	if ((Expression)) \
	{ \
		AddError(FString::Printf(TEXT("ASSERT_FALSE Failed - Message: %s  Expression: %s"), FailMessage, TEXT(#Expression))); \
		return false; \
	}
