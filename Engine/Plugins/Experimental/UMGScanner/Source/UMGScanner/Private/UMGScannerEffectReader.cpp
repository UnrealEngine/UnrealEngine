// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGScannerEffectReader.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "HAL/PlatformMemory.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Serialization/Archive.h"
#include "Templates/UniquePtr.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/ObjectPtr.h"
#include "UObject/Script.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

namespace UE::UMGScanner
{
namespace
{
	/** Class's path after the last '/', for example "WBP_Foo.WBP_Foo_C". Empty for a null class. */
	FString GetShortClassPath(const UClass* Class)
	{
		return Class ? FPackageName::GetShortName(Class->GetPathName()) : FString();
	}

	/** Longest argument or target text kept, so one long pure expression can't swamp the answer. */
	constexpr int32 MaxValueLength = 200;

	/** Steps after which no further function is walked, so a deep or wide walk can't swamp the answer. */
	constexpr int32 MaxSteps = 500;

	/** Most flow stacks a statement is walked with. Blueprint graphs reach a statement with one or two. */
	constexpr int32 MaxFlowStacksPerStatement = 8;

	/** Walks bytecode without touching object references, like CoreUObject's private FNullArchive. */
	class FReadOnlyScriptArchive : public FArchive
	{
	public:
		virtual FArchive& operator<<(FObjectPtr& Value) override
		{
			return *this;
		}
	};

	/** One bytecode expression: its opcode, where it starts and ends, and its sub-expressions in bytecode order. */
	struct FScriptExpr
	{
		EExprToken Opcode = EX_Nothing;
		int32 Offset = 0;
		int32 End = 0;
		TArray<int32> Children;
	};

	/**
	 * A function's bytecode as an expression tree. The layout comes from ScriptSerialization.inl, the one the linker loads bytecode with,
	 * so it can't drift from the VM. This class only records where each expression starts and ends, and reads an expression's leading operand.
	 */
	class FScriptTree
	{
	public:
		explicit FScriptTree(const UFunction& Function)
			: Script(Function.Script)
		{
			FReadOnlyScriptArchive Ar;
			int32 iCode = 0;
			while (iCode < Script.Num())
			{
				StatementAt.Add(iCode, Exprs.Num());
				SerializeExpr(iCode, Ar);
			}
		}

		const FScriptExpr& Get(int32 Index) const
		{
			return Exprs[Index];
		}

		/** The top-level statement starting at Offset, or null. Jumps land on statements. */
		const int32* FindStatement(int32 Offset) const
		{
			return StatementAt.Find(Offset);
		}

		/** The operand ByteOffset bytes after Expr's opcode. */
		template <typename T>
		T ReadOperand(const FScriptExpr& Expr, int32 ByteOffset = 0) const
		{
			return FPlatformMemory::ReadUnaligned<T>(&Script[Expr.Offset + 1 + ByteOffset]);
		}

		template <typename T>
		T* ReadPointerOperand(const FScriptExpr& Expr, int32 ByteOffset = 0) const
		{
			return reinterpret_cast<T*>(static_cast<UPTRINT>(ReadOperand<ScriptPointerType>(Expr, ByteOffset)));
		}

		FName ReadNameOperand(const FScriptExpr& Expr) const
		{
			return ScriptNameToName(ReadOperand<FScriptName>(Expr));
		}

		const UObject* ReadObjectOperand(const FScriptExpr& Expr) const
		{
			TObjectPtr<UObject> Object;
			FMemory::Memcpy(&Object, &Script[Expr.Offset + 1], sizeof(ScriptPointerType));
			return Object.Get();
		}

		FString ReadStringOperand(const FScriptExpr& Expr) const
		{
			const uint8* Chars = &Script[Expr.Offset + 1];
			return Expr.Opcode == EX_UnicodeStringConst
				? FString(reinterpret_cast<const UCS2CHAR*>(Chars))
				: FString(reinterpret_cast<const ANSICHAR*>(Chars));
		}

	private:
		// ScriptSerialization.inl reads these members by name: Script, iCode, Ar and GetLinker(), which is null for loaded bytecode.
		void* GetLinker()
		{
			return nullptr;
		}

		EExprToken SerializeExpr(int32& iCode, FArchive& Ar)
		{
			const int32 Index = Exprs.Num();
			FScriptExpr& NewExpr = Exprs.AddDefaulted_GetRef();
			NewExpr.Opcode = static_cast<EExprToken>(Script[iCode]);
			NewExpr.Offset = iCode;
			if (!Open.IsEmpty())
			{
				Exprs[Open.Top()].Children.Add(Index);
			}

			Open.Push(Index);
			const EExprToken Token = SerializeOneExpr(iCode, Ar);
			Open.Pop();
			Exprs[Index].End = iCode;
			return Token;
		}

		EExprToken SerializeOneExpr(int32& iCode, FArchive& Ar)
		{
#define SERIALIZEEXPR_INC
#define SERIALIZEEXPR_AUTO_UNDEF_XFER_MACROS
#include "UObject/ScriptSerialization.inl"
			return Expr;
#undef SERIALIZEEXPR_INC
#undef SERIALIZEEXPR_AUTO_UNDEF_XFER_MACROS
		}

		/** A copy: the serialization macros write back every byte they read. */
		TArray<uint8> Script;
		TArray<FScriptExpr> Exprs;
		TMap<int32, int32> StatementAt;
		TArray<int32> Open;
	};

	bool IsContext(EExprToken Opcode)
	{
		return Opcode == EX_Context || Opcode == EX_Context_FailSilent || Opcode == EX_ClassContext;
	}

	FString TruncateValue(FString Value)
	{
		if (Value.Len() > MaxValueLength)
		{
			Value.LeftInline(MaxValueLength - 3);
			Value += TEXT("...");
		}
		return Value;
	}

	FUMGScannerStepArgument MakeStepArgument(FName Name, FString Value)
	{
		FUMGScannerStepArgument Argument;
		Argument.Name = Name;
		Argument.Value = MoveTemp(Value);
		return Argument;
	}

	FString GetShortObjectPath(const UObject* Object)
	{
		if (!Object)
		{
			return TEXT("None");
		}
		return FPackageName::GetShortName(Object->GetPathName());
	}

	/** A function being walked: its bytecode, the live object it runs on when known, and the text its locals were last set to. */
	struct FFrame
	{
		const FScriptTree& Tree;
		const UObject* Object = nullptr;
		/** The live object's class, else the function's owner: where virtual calls on self are looked up. */
		const UClass* SelfClass = nullptr;
		TMap<FName, FString>& Sources;
		int32 ParentStep = INDEX_NONE;
		int32 Depth = 0;
	};

	/** A variable an expression writes or reads: on self when ObjectExpr is INDEX_NONE. */
	struct FVariableRef
	{
		int32 ObjectExpr = INDEX_NONE;
		const FProperty* Property = nullptr;
		bool bLocal = true;
		/** False when the expression is a struct member or array element of Property, not Property itself. */
		bool bWhole = true;
		/** The struct member written, when the expression is one. */
		const FProperty* Member = nullptr;
	};

	/** A call expression, unwrapped from its context. */
	struct FCallRef
	{
		int32 CallExpr = INDEX_NONE;
		int32 ObjectExpr = INDEX_NONE;
		const UFunction* Function = nullptr;
		FName Name;
		/** A virtual call found on the variable's declared class only: the object it runs on, and so its override, isn't known. */
		bool bDeclaredClassOnly = false;
	};

	class FEffectWalker
	{
	public:
		FEffectWalker(const UObject& InSelf, int32 InMaxDepth)
			: Self(InSelf)
			, MaxDepth(InMaxDepth)
		{
		}

		TArray<FUMGScannerEffectStep> Steps;

		void WalkTop(const FBoundFunction& Bound)
		{
			const UFunction* Function = Bound.Object && !Bound.FunctionName.IsNone() ? Bound.Object->FindFunction(Bound.FunctionName) : nullptr;
			FUMGScannerEffectStep Step;
			Step.Kind = EUMGScannerStepKind::Call;
			Step.Class = GetShortClassPath(Function ? Function->GetOwnerClass() : Bound.Object ? Bound.Object->GetClass() : nullptr);
			Step.Name = Bound.FunctionName;
			if (Bound.Object && Bound.Object != &Self)
			{
				Step.Target = Bound.Object->GetName();
			}
			const int32 StepIndex = AddStep(MoveTemp(Step), INDEX_NONE, 0, false);
			WalkCall(StepIndex, Function, Bound.Object, {});
		}

	private:
		const UObject& Self;
		const int32 MaxDepth;
		TMap<const UFunction*, TUniquePtr<FScriptTree>> Trees;
		TSet<TPair<const UObject*, const UFunction*>> Walked;

		const FScriptTree& GetTree(const UFunction& Function)
		{
			TUniquePtr<FScriptTree>& Tree = Trees.FindOrAdd(&Function);
			if (!Tree)
			{
				Tree = MakeUnique<FScriptTree>(Function);
			}
			return *Tree;
		}

		int32 AddStep(FUMGScannerEffectStep&& Step, int32 ParentStep, int32 Depth, bool bConditional)
		{
			Step.ParentIndex = ParentStep;
			Step.Depth = Depth;
			Step.bConditional = bConditional;
			return Steps.Add(MoveTemp(Step));
		}

		/**
		 * Walks Function's body under the Call step StepIndex, or says why it isn't walked.
		 * Parameters are the texts of the arguments it was called with.
		 */
		void WalkCall(int32 StepIndex, const UFunction* Function, const UObject* Object, TMap<FName, FString> Parameters)
		{
			const int32 Depth = Steps[StepIndex].Depth;
			if (!Function || Function->Script.IsEmpty())
			{
				Steps[StepIndex].NotWalked = EUMGScannerNotWalkedReason::Native;
				return;
			}
			if (MaxDepth >= 0 && Depth > MaxDepth)
			{
				Steps[StepIndex].NotWalked = EUMGScannerNotWalkedReason::MaxDepth;
				return;
			}
			if (Steps.Num() >= MaxSteps)
			{
				Steps[StepIndex].NotWalked = EUMGScannerNotWalkedReason::MaxSteps;
				return;
			}
			const TPair<const UObject*, const UFunction*> Key(Object, Function);
			if (Walked.Contains(Key))
			{
				Steps[StepIndex].NotWalked = EUMGScannerNotWalkedReason::AlreadyWalked;
				return;
			}
			Walked.Add(Key);

			// A call reached through a branch makes everything inside it conditional too.
			const UClass* ObjectClass = Object ? Object->GetClass() : Function->GetOwnerClass();
			FFrame Frame{ GetTree(*Function), Object, ObjectClass, Parameters, StepIndex, Depth + 1 };
			WalkCode(Frame, 0, Steps[StepIndex].bConditional);
		}

		/**
		 * Follows control flow from StartOffset: each path to its end, the fall-through arm of a branch first.
		 * Latent resumes and loops back aren't followed.
		 */
		void WalkCode(const FFrame& Frame, int32 StartOffset, bool bStartConditional)
		{
			struct FPath
			{
				int32 Offset = 0;
				bool bConditional = false;
				TArray<int32> FlowStack;
				/** The locals' texts where the path split off, so one arm's assignments don't show in the other. */
				TMap<FName, FString> Sources;
			};

			TArray<FPath> Pending;
			Pending.Add({ StartOffset, bStartConditional, {}, Frame.Sources });
			// Where the path goes after a pop depends on its flow stack, so a statement is walked once per stack and its steps are added once.
			TMap<int32, TArray<TArray<int32>>> VisitedStacks;
			TSet<int32> Visited;
			while (!Pending.IsEmpty())
			{
				FPath Path = Pending.Pop();
				Frame.Sources = MoveTemp(Path.Sources);
				int32 Offset = Path.Offset;
				while (Offset != INDEX_NONE)
				{
					const int32* ExprIndex = Frame.Tree.FindStatement(Offset);
					TArray<TArray<int32>>& Stacks = VisitedStacks.FindOrAdd(Offset);
					// The cap stops a loop back edge that pushes on every pass.
					if (!ExprIndex || Stacks.Contains(Path.FlowStack) || Stacks.Num() >= MaxFlowStacksPerStatement)
					{
						break;
					}
					Stacks.Add(Path.FlowStack);
					bool bAlreadyVisited = false;
					Visited.Add(Offset, &bAlreadyVisited);

					const FScriptExpr& Statement = Frame.Tree.Get(*ExprIndex);
					int32 Next = Statement.End;
					switch (Statement.Opcode)
					{
					case EX_Jump:
						Next = static_cast<int32>(Frame.Tree.ReadOperand<CodeSkipSizeType>(Statement));
						break;
					case EX_JumpIfNot:
						Pending.Add(
							{ static_cast<int32>(Frame.Tree.ReadOperand<CodeSkipSizeType>(Statement)), true, Path.FlowStack, Frame.Sources });
						Path.bConditional = true;
						break;
					case EX_PushExecutionFlow:
						Path.FlowStack.Push(static_cast<int32>(Frame.Tree.ReadOperand<CodeSkipSizeType>(Statement)));
						break;
					case EX_PopExecutionFlow:
						Next = Path.FlowStack.IsEmpty() ? INDEX_NONE : Path.FlowStack.Pop();
						break;
					case EX_PopExecutionFlowIfNot:
						if (!Path.FlowStack.IsEmpty())
						{
							FPath Popped = Path;
							Popped.Offset = Popped.FlowStack.Pop();
							Popped.bConditional = true;
							Popped.Sources = Frame.Sources;
							Pending.Add(MoveTemp(Popped));
						}
						Path.bConditional = true;
						break;
					case EX_Return:
					case EX_EndOfScript:
					case EX_ComputedJump:
						Next = INDEX_NONE;
						break;
					default:
						if (!bAlreadyVisited)
						{
							VisitStatement(Frame, *ExprIndex, Path.bConditional);
						}
						break;
					}
					Offset = Next;
				}
			}
		}

		void VisitStatement(const FFrame& Frame, int32 ExprIndex, bool bConditional)
		{
			const FScriptExpr& Statement = Frame.Tree.Get(ExprIndex);
			switch (Statement.Opcode)
			{
			case EX_Let:
			case EX_LetObj:
			case EX_LetWeakObjPtr:
			case EX_LetBool:
			case EX_LetDelegate:
			case EX_LetMulticastDelegate:
				if (Statement.Children.Num() == 2)
				{
					VisitAssignment(Frame, DecodeVariable(Frame, Statement.Children[0]), Statement.Children[1], bConditional);
				}
				break;
			case EX_LetValueOnPersistentFrame:
				if (Statement.Children.Num() == 1)
				{
					FVariableRef Variable;
					Variable.Property = Frame.Tree.ReadPointerOperand<FProperty>(Statement);
					VisitAssignment(Frame, Variable, Statement.Children[0], bConditional);
				}
				break;
			case EX_SetArray:
			case EX_SetSet:
			case EX_SetMap:
				if (!Statement.Children.IsEmpty())
				{
					RecordOrSet(Frame, DecodeVariable(Frame, Statement.Children[0]), RenderList(Frame, Statement, 1), bConditional);
				}
				break;
			case EX_CallMulticastDelegate:
				VisitBroadcast(Frame, Statement, bConditional);
				break;
			case EX_BindDelegate:
				if (Statement.Children.Num() == 2)
				{
					FString Bound = Frame.Tree.ReadNameOperand(Statement).ToString();
					if (Frame.Tree.Get(Statement.Children[1]).Opcode != EX_Self)
					{
						Bound += TEXT(" on ") + Render(Frame, Statement.Children[1]);
					}
					const FVariableRef Variable = DecodeVariable(Frame, Statement.Children[0]);
					if (Variable.bLocal)
					{
						RecordLocal(Frame, Variable, MoveTemp(Bound));
					}
					else
					{
						AddVariableStep(Frame, EUMGScannerStepKind::BindDelegate, Variable,
							{ MakeStepArgument("Function", MoveTemp(Bound)) }, bConditional);
					}
				}
				break;
			case EX_AddMulticastDelegate:
			case EX_RemoveMulticastDelegate:
				if (Statement.Children.Num() == 2)
				{
					const EUMGScannerStepKind Kind = Statement.Opcode == EX_AddMulticastDelegate
						? EUMGScannerStepKind::AddDelegate
						: EUMGScannerStepKind::RemoveDelegate;
					AddVariableStep(Frame, Kind, DecodeVariable(Frame, Statement.Children[0]),
						{ MakeStepArgument("Delegate", Render(Frame, Statement.Children[1])) }, bConditional);
				}
				break;
			case EX_ClearMulticastDelegate:
				if (Statement.Children.Num() == 1)
				{
					AddVariableStep(Frame, EUMGScannerStepKind::ClearDelegate, DecodeVariable(Frame, Statement.Children[0]), {}, bConditional);
				}
				break;
			default:
				TryEmitCall(Frame, ExprIndex, bConditional);
				break;
			}
		}

		void VisitAssignment(const FFrame& Frame, const FVariableRef& Variable, int32 ValueExpr, bool bConditional)
		{
			FString Value;
			if (const TOptional<int32> CallStep = TryEmitCall(Frame, ValueExpr, bConditional); CallStep && *CallStep != INDEX_NONE)
			{
				Value = FString::Printf(TEXT("return of step %d"), *CallStep);
			}
			else
			{
				Value = Render(Frame, ValueExpr, Variable.Member ? Variable.Member : Variable.Property);
			}
			RecordOrSet(Frame, Variable, MoveTemp(Value), bConditional);
		}

		void RecordOrSet(const FFrame& Frame, const FVariableRef& Variable, FString Value, bool bConditional)
		{
			if (Variable.bLocal)
			{
				RecordLocal(Frame, Variable, MoveTemp(Value));
				return;
			}
			// The step names the variable, and the argument the struct member written when it is one.
			const FProperty* Written = Variable.Member ? Variable.Member : Variable.Property;
			const FName Name = Written ? Written->GetFName() : NAME_None;
			AddVariableStep(Frame, EUMGScannerStepKind::SetVariable, Variable, { MakeStepArgument(Name, MoveTemp(Value)) }, bConditional);
		}

		void RecordLocal(const FFrame& Frame, const FVariableRef& Variable, FString Value)
		{
			if (!Variable.Property)
			{
				return;
			}
			// A write to one member leaves the rest of the local as it was, so its earlier text no longer describes it.
			if (Variable.bWhole)
			{
				Frame.Sources.Add(Variable.Property->GetFName(), TruncateValue(MoveTemp(Value)));
			}
			else
			{
				Frame.Sources.Remove(Variable.Property->GetFName());
			}
		}

		int32 AddVariableStep(
			const FFrame& Frame,
			EUMGScannerStepKind Kind,
			const FVariableRef& Variable,
			TArray<FUMGScannerStepArgument> Arguments,
			bool bConditional)
		{
			FUMGScannerEffectStep Step;
			Step.Kind = Kind;
			if (Variable.Property)
			{
				Step.Class = GetShortClassPath(Variable.Property->GetOwnerClass());
				Step.Name = Variable.Property->GetFName();
			}
			if (Variable.ObjectExpr != INDEX_NONE)
			{
				Step.Target = Render(Frame, Variable.ObjectExpr);
			}
			Step.Arguments = MoveTemp(Arguments);
			return AddStep(MoveTemp(Step), Frame.ParentStep, Frame.Depth, bConditional);
		}

		void VisitBroadcast(const FFrame& Frame, const FScriptExpr& Statement, bool bConditional)
		{
			// The delegate, then the parameters, then EX_EndFunctionParms.
			if (Statement.Children.Num() < 2)
			{
				return;
			}
			const UFunction* Signature = Cast<UFunction>(Frame.Tree.ReadPointerOperand<UStruct>(Statement));
			const FVariableRef Variable = DecodeVariable(Frame, Statement.Children[0]);
			const TConstArrayView<int32> ArgumentExprs = TConstArrayView<int32>(Statement.Children).Slice(1, Statement.Children.Num() - 2);
			const TArray<FUMGScannerStepArgument> Arguments = RenderArguments(Frame, Signature, ArgumentExprs);
			const int32 StepIndex = AddVariableStep(Frame, EUMGScannerStepKind::Broadcast, Variable, Arguments, bConditional);

			// The listeners are read on the live object, so they are the ones a Broadcast now would run.
			const FMulticastDelegateProperty* DelegateProperty = CastField<FMulticastDelegateProperty>(Variable.Property);
			const UObject* Owner = Variable.bLocal ? nullptr
				: Variable.ObjectExpr == INDEX_NONE ? Frame.Object
				: ReadLiveObject(Frame, Variable.ObjectExpr);
			if (!DelegateProperty || !Owner || !Owner->GetClass()->IsChildOf(DelegateProperty->GetOwnerClass()))
			{
				return;
			}
			const FMulticastScriptDelegate* Delegate =
				DelegateProperty->GetMulticastDelegate(DelegateProperty->ContainerPtrToValuePtr<void>(Owner));
			if (!Delegate)
			{
				return;
			}

			for (const FBoundFunction& Listener : ReadDelegateListeners(*Delegate))
			{
				const UFunction* Function = Listener.Object->FindFunction(Listener.FunctionName);
				// A listener matches the signature by position and type, so its parameters can carry other names.
				FUMGScannerEffectStep Step;
				TMap<FName, FString> Parameters;
				int32 ArgumentIndex = 0;
				for (TFieldIterator<FProperty> Parameter(Function); Parameter && ArgumentIndex < Arguments.Num(); ++Parameter)
				{
					if (Parameter->HasAnyPropertyFlags(CPF_Parm) && !Parameter->HasAnyPropertyFlags(CPF_ReturnParm))
					{
						const FString& Value = Arguments[ArgumentIndex++].Value;
						Parameters.Add(Parameter->GetFName(), Value);
						Step.Arguments.Add(MakeStepArgument(Parameter->GetFName(), Value));
					}
				}
				Step.Kind = EUMGScannerStepKind::Call;
				Step.Class = GetShortClassPath(Function ? Function->GetOwnerClass() : Listener.Object->GetClass());
				Step.Name = Listener.FunctionName;
				if (Listener.Object != Frame.Object)
				{
					Step.Target = Listener.Object->GetName();
				}
				const int32 ListenerStep = AddStep(MoveTemp(Step), StepIndex, Frame.Depth + 1, bConditional);
				WalkCall(ListenerStep, Function, Listener.Object, Parameters);
			}
		}

		/**
		 * Adds a Call step for an impure call expression and walks it. Unset when ExprIndex isn't an impure call. INDEX_NONE when it's
		 * the event stub's jump into the event graph, which is walked in place: the event and its graph are one handler.
		 */
		TOptional<int32> TryEmitCall(const FFrame& Frame, int32 ExprIndex, bool bConditional)
		{
			FCallRef Call;
			if (!DecodeCall(Frame, ExprIndex, Call) || (Call.Function && Call.Function->HasAnyFunctionFlags(FUNC_BlueprintPure)))
			{
				return {};
			}

			const FScriptExpr& CallExpr = Frame.Tree.Get(Call.CallExpr);
			const TConstArrayView<int32> ArgumentExprs = TConstArrayView<int32>(CallExpr.Children).LeftChop(1);
			if (const UBlueprintGeneratedClass* Owner = Call.Function ? Cast<UBlueprintGeneratedClass>(Call.Function->GetOwnerClass()) : nullptr;
				Owner && Owner->UberGraphFunction == Call.Function && ArgumentExprs.Num() == 1
				&& Frame.Tree.Get(ArgumentExprs[0]).Opcode == EX_IntConst)
			{
				const FFrame EventGraph{ GetTree(*Call.Function), Frame.Object, Frame.SelfClass, Frame.Sources, Frame.ParentStep, Frame.Depth };
				WalkCode(EventGraph, Frame.Tree.ReadOperand<int32>(Frame.Tree.Get(ArgumentExprs[0])), bConditional);
				return INDEX_NONE;
			}

			const bool bOnSelf = Call.ObjectExpr == INDEX_NONE || Frame.Tree.Get(Call.ObjectExpr).Opcode == EX_Self;
			FUMGScannerEffectStep Step;
			Step.Kind = EUMGScannerStepKind::Call;
			Step.Class = GetShortClassPath(Call.Function ? Call.Function->GetOwnerClass() : nullptr);
			Step.Name = Call.Name;
			if (!bOnSelf && !(Call.Function && Call.Function->HasAnyFunctionFlags(FUNC_Static)))
			{
				Step.Target = Render(Frame, Call.ObjectExpr);
			}
			Step.Arguments = RenderArguments(Frame, Call.Function, ArgumentExprs);

			TMap<FName, FString> Parameters;
			for (const FUMGScannerStepArgument& Argument : Step.Arguments)
			{
				Parameters.Add(Argument.Name, Argument.Value);
			}
			const int32 StepIndex = AddStep(MoveTemp(Step), Frame.ParentStep, Frame.Depth, bConditional);

			const UObject* Object = bOnSelf ? Frame.Object : ReadLiveObject(Frame, Call.ObjectExpr);
			// A Blueprint subclass can override a native BlueprintEvent, so the declared class's C++ body isn't known to be the one that runs.
			if (Call.bDeclaredClassOnly && !Object && Call.Function
				&& (!Call.Function->Script.IsEmpty() || Call.Function->HasAnyFunctionFlags(FUNC_BlueprintEvent)))
			{
				Steps[StepIndex].NotWalked = EUMGScannerNotWalkedReason::Unresolved;
			}
			else if (!Call.Function && !Call.Name.IsNone())
			{
				Steps[StepIndex].NotWalked = EUMGScannerNotWalkedReason::Unresolved;
			}
			else
			{
				WalkCall(StepIndex, Call.Function, Object, MoveTemp(Parameters));
			}
			RecordOutputs(Frame, Call.Function, ArgumentExprs, StepIndex, bConditional);
			return StepIndex;
		}

		/**
		 * The variables a call's output parameters write now hold what the call put there: a local's earlier text is replaced,
		 * and a write to any other variable is a SetVariable step.
		 */
		void RecordOutputs(const FFrame& Frame, const UFunction* Function, TConstArrayView<int32> ArgumentExprs, int32 StepIndex, bool bConditional)
		{
			int32 Argument = 0;
			for (TFieldIterator<FProperty> Parameter(Function); Function && Parameter && Argument < ArgumentExprs.Num(); ++Parameter)
			{
				if (!Parameter->HasAnyPropertyFlags(CPF_Parm) || Parameter->HasAnyPropertyFlags(CPF_ReturnParm))
				{
					continue;
				}
				const int32 ArgumentExpr = ArgumentExprs[Argument++];
				if (Parameter->HasAnyPropertyFlags(CPF_OutParm) && !Parameter->HasAnyPropertyFlags(CPF_ConstParm))
				{
					const FVariableRef Variable = DecodeVariable(Frame, ArgumentExpr);
					if (Variable.Property)
					{
						RecordOrSet(Frame, Variable, FString::Printf(TEXT("%s of step %d"), *Parameter->GetName(), StepIndex), bConditional);
					}
				}
			}
		}

		bool DecodeCall(const FFrame& Frame, int32 ExprIndex, FCallRef& OutCall) const
		{
			int32 CallIndex = ExprIndex;
			const FScriptExpr& Expr = Frame.Tree.Get(ExprIndex);
			if (IsContext(Expr.Opcode) && Expr.Children.Num() == 2)
			{
				OutCall.ObjectExpr = Expr.Children[0];
				CallIndex = Expr.Children[1];
			}

			const FScriptExpr& Call = Frame.Tree.Get(CallIndex);
			switch (Call.Opcode)
			{
			case EX_FinalFunction:
			case EX_LocalFinalFunction:
			case EX_CallMath:
				OutCall.Function = Cast<UFunction>(Frame.Tree.ReadPointerOperand<UStruct>(Call));
				OutCall.Name = OutCall.Function ? OutCall.Function->GetFName() : NAME_None;
				break;
			case EX_VirtualFunction:
			case EX_LocalVirtualFunction:
				OutCall.Name = Frame.Tree.ReadNameOperand(Call);
				OutCall.Function = FindVirtual(Frame, OutCall.ObjectExpr, OutCall.Name, OutCall.bDeclaredClassOnly);
				break;
			default:
				return false;
			}
			OutCall.CallExpr = CallIndex;
			return true;
		}

		/** The function a virtual call lands on: on the live object's class when it can be read, else on the variable's declared class. */
		const UFunction* FindVirtual(const FFrame& Frame, int32 ObjectExpr, FName Name, bool& bOutDeclaredClassOnly) const
		{
			bOutDeclaredClassOnly = false;
			if (ObjectExpr == INDEX_NONE || Frame.Tree.Get(ObjectExpr).Opcode == EX_Self)
			{
				return Frame.SelfClass ? Frame.SelfClass->FindFunctionByName(Name) : nullptr;
			}
			if (const UObject* Object = ReadLiveObject(Frame, ObjectExpr))
			{
				return Object->FindFunction(Name);
			}
			const FVariableRef Variable = DecodeVariable(Frame, ObjectExpr);
			const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Variable.Property);
			bOutDeclaredClassOnly = true;
			return ObjectProperty && ObjectProperty->PropertyClass ? ObjectProperty->PropertyClass->FindFunctionByName(Name) : nullptr;
		}

		FVariableRef DecodeVariable(const FFrame& Frame, int32 ExprIndex) const
		{
			const FScriptExpr& Expr = Frame.Tree.Get(ExprIndex);
			FVariableRef Variable;
			switch (Expr.Opcode)
			{
			case EX_LocalVariable:
			case EX_LocalOutVariable:
				Variable.Property = Frame.Tree.ReadPointerOperand<FProperty>(Expr);
				break;
			case EX_InstanceVariable:
			case EX_DefaultVariable:
			case EX_ClassSparseDataVariable:
				Variable.Property = Frame.Tree.ReadPointerOperand<FProperty>(Expr);
				Variable.bLocal = false;
				break;
			case EX_Context:
			case EX_Context_FailSilent:
			case EX_ClassContext:
				if (Expr.Children.Num() == 2)
				{
					Variable = DecodeVariable(Frame, Expr.Children[1]);
					if (Frame.Tree.Get(Expr.Children[0]).Opcode != EX_Self)
					{
						Variable.ObjectExpr = Expr.Children[0];
						Variable.bLocal = false;
					}
				}
				break;
			case EX_StructMemberContext:
			case EX_ArrayGetByRef:
				if (!Expr.Children.IsEmpty())
				{
					Variable = DecodeVariable(Frame, Expr.Children[0]);
					Variable.bWhole = false;
					if (Expr.Opcode == EX_StructMemberContext)
					{
						Variable.Member = Frame.Tree.ReadPointerOperand<FProperty>(Expr);
					}
				}
				break;
			default:
				break;
			}
			return Variable;
		}

		/** The object an expression holds now, when it is self, a constant, or an object variable of a live object. */
		const UObject* ReadLiveObject(const FFrame& Frame, int32 ExprIndex) const
		{
			const FScriptExpr& Expr = Frame.Tree.Get(ExprIndex);
			switch (Expr.Opcode)
			{
			case EX_Self:
				return Frame.Object;
			case EX_ObjectConst:
				return Frame.Tree.ReadObjectOperand(Expr);
			case EX_InstanceVariable:
				return ReadObjectVariable(Frame.Object, Frame.Tree.ReadPointerOperand<FProperty>(Expr));
			case EX_Context:
			case EX_Context_FailSilent:
				if (Expr.Children.Num() == 2 && Frame.Tree.Get(Expr.Children[1]).Opcode == EX_InstanceVariable)
				{
					return ReadObjectVariable(ReadLiveObject(Frame, Expr.Children[0]),
						Frame.Tree.ReadPointerOperand<FProperty>(Frame.Tree.Get(Expr.Children[1])));
				}
				return nullptr;
			case EX_InterfaceContext:
			case EX_ObjToInterfaceCast:
				return Expr.Children.IsEmpty() ? nullptr : ReadLiveObject(Frame, Expr.Children[0]);
			default:
				return nullptr;
			}
		}

		static const UObject* ReadObjectVariable(const UObject* Object, const FProperty* Property)
		{
			if (const FInterfaceProperty* InterfaceProperty = CastField<FInterfaceProperty>(Property))
			{
				return Object && Object->GetClass()->IsChildOf(InterfaceProperty->GetOwnerClass())
					? InterfaceProperty->GetPropertyValue_InContainer(Object).GetObject()
					: nullptr;
			}
			const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property);
			if (!Object || !ObjectProperty || !Object->GetClass()->IsChildOf(ObjectProperty->GetOwnerClass()))
			{
				return nullptr;
			}
			return ObjectProperty->GetObjectPropertyValue_InContainer(Object);
		}

		TArray<FUMGScannerStepArgument> RenderArguments(const FFrame& Frame, const UFunction* Function, TConstArrayView<int32> ArgumentExprs)
		{
			TArray<FUMGScannerStepArgument> Arguments;
			TFieldIterator<FProperty> Parameter(Function);
			for (const int32 ArgumentExpr : ArgumentExprs)
			{
				while (Function && Parameter && Parameter->HasAnyPropertyFlags(CPF_ReturnParm))
				{
					++Parameter;
				}
				const FProperty* Property = Function && Parameter && Parameter->HasAnyPropertyFlags(CPF_Parm) ? *Parameter : nullptr;
				Arguments.Add(MakeStepArgument(Property ? Property->GetFName() : NAME_None, Render(Frame, ArgumentExpr, Property)));
				if (Function && Parameter)
				{
					++Parameter;
				}
			}
			return Arguments;
		}

		FString RenderList(const FFrame& Frame, const FScriptExpr& Expr, int32 FirstChild)
		{
			TArray<FString> Items;
			for (int32 Child = FirstChild; Child < Expr.Children.Num() - 1; ++Child)
			{
				Items.Add(Render(Frame, Expr.Children[Child]));
			}
			return TEXT("[") + FString::Join(Items, TEXT(", ")) + TEXT("]");
		}

		static FString RenderInteger(int64 Value, const FProperty* Type)
		{
			const UEnum* Enum = nullptr;
			if (const FByteProperty* ByteProperty = CastField<FByteProperty>(Type))
			{
				Enum = ByteProperty->Enum;
			}
			else if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Type))
			{
				Enum = EnumProperty->GetEnum();
			}
			const FString Name = Enum ? Enum->GetNameStringByValue(Value) : FString();
			return Name.IsEmpty() ? LexToString(Value) : Name;
		}

		/**
		 * An expression as text: a literal as itself, a local as what it was last set to, anything else as a short expression.
		 * Type is the parameter or variable it fills.
		 */
		FString Render(const FFrame& Frame, int32 ExprIndex, const FProperty* Type = nullptr)
		{
			const FScriptTree& Tree = Frame.Tree;
			const FScriptExpr& Expr = Tree.Get(ExprIndex);
			const TArray<int32>& Children = Expr.Children;
			FString Text;
			switch (Expr.Opcode)
			{
			case EX_LocalVariable:
			case EX_LocalOutVariable:
				if (const FProperty* Property = Tree.ReadPointerOperand<FProperty>(Expr))
				{
					if (const FString* Source = Frame.Sources.Find(Property->GetFName()))
					{
						Text = *Source;
					}
					else
					{
						Text = Property->HasAnyPropertyFlags(CPF_Parm) ? Property->GetName() + TEXT(" (parameter)") : Property->GetName();
					}
				}
				break;
			case EX_InstanceVariable:
			case EX_DefaultVariable:
			case EX_ClassSparseDataVariable:
				if (const FProperty* Property = Tree.ReadPointerOperand<FProperty>(Expr))
				{
					Text = Property->GetName();
				}
				break;
			case EX_Self:
				Text = TEXT("self");
				break;
			case EX_NoObject:
			case EX_NoInterface:
				Text = TEXT("None");
				break;
			case EX_True:
				Text = TEXT("true");
				break;
			case EX_False:
				Text = TEXT("false");
				break;
			case EX_IntZero:
				Text = RenderInteger(0, Type);
				break;
			case EX_IntOne:
				Text = RenderInteger(1, Type);
				break;
			case EX_IntConst:
				Text = RenderInteger(Tree.ReadOperand<int32>(Expr), Type);
				break;
			case EX_Int64Const:
				Text = LexToString(Tree.ReadOperand<int64>(Expr));
				break;
			case EX_UInt64Const:
				Text = LexToString(Tree.ReadOperand<uint64>(Expr));
				break;
			case EX_ByteConst:
			case EX_IntConstByte:
				Text = RenderInteger(Tree.ReadOperand<uint8>(Expr), Type);
				break;
			case EX_FloatConst:
				Text = FString::SanitizeFloat(Tree.ReadOperand<float>(Expr));
				break;
			case EX_DoubleConst:
				Text = FString::SanitizeFloat(Tree.ReadOperand<double>(Expr));
				break;
			case EX_StringConst:
			case EX_UnicodeStringConst:
				Text = TEXT("\"") + Tree.ReadStringOperand(Expr) + TEXT("\"");
				break;
			case EX_NameConst:
				Text = Tree.ReadNameOperand(Expr).ToString();
				break;
			case EX_TextConst:
				if (Children.IsEmpty())
				{
					Text = TEXT("\"\"");
				}
				else
				{
					// A localized text serializes its source string first, then its key and namespace.
					// A string table entry serializes its table id, then its key.
					const bool bStringTableEntry =
						static_cast<EBlueprintTextLiteralType>(Tree.ReadOperand<uint8>(Expr)) == EBlueprintTextLiteralType::StringTableEntry;
					Text = Render(Frame, bStringTableEntry ? Children.Last() : Children[0]);
				}
				break;
			case EX_ObjectConst:
				Text = GetShortObjectPath(Tree.ReadObjectOperand(Expr));
				break;
			case EX_SoftObjectConst:
			case EX_FieldPathConst:
			case EX_InterfaceContext:
			case EX_Cast:
			case EX_ObjToInterfaceCast:
			case EX_CrossInterfaceCast:
			case EX_InterfaceToObjCast:
				Text = Children.IsEmpty() ? FString() : Render(Frame, Children[0], Type);
				break;
			case EX_VectorConst:
				Text = FString::Printf(TEXT("(X=%s,Y=%s,Z=%s)"),
					*FString::SanitizeFloat(Tree.ReadOperand<double>(Expr, 0)),
					*FString::SanitizeFloat(Tree.ReadOperand<double>(Expr, 8)),
					*FString::SanitizeFloat(Tree.ReadOperand<double>(Expr, 16)));
				break;
			case EX_RotationConst:
				Text = FString::Printf(TEXT("(Pitch=%s,Yaw=%s,Roll=%s)"),
					*FString::SanitizeFloat(Tree.ReadOperand<double>(Expr, 0)),
					*FString::SanitizeFloat(Tree.ReadOperand<double>(Expr, 8)),
					*FString::SanitizeFloat(Tree.ReadOperand<double>(Expr, 16)));
				break;
			case EX_Vector3fConst:
				Text = FString::Printf(TEXT("(X=%s,Y=%s,Z=%s)"),
					*FString::SanitizeFloat(Tree.ReadOperand<float>(Expr, 0)),
					*FString::SanitizeFloat(Tree.ReadOperand<float>(Expr, 4)),
					*FString::SanitizeFloat(Tree.ReadOperand<float>(Expr, 8)));
				break;
			case EX_TransformConst:
				Text = TEXT("Transform");
				break;
			case EX_StructConst:
				{
					const UScriptStruct* Struct = Tree.ReadPointerOperand<UScriptStruct>(Expr);
					const FString List = RenderList(Frame, Expr, 0);
					Text = (Struct ? Struct->GetName() : FString()) + TEXT("(") + List.Mid(1, List.Len() - 2) + TEXT(")");
				}
				break;
			case EX_ArrayConst:
			case EX_SetConst:
			case EX_MapConst:
				Text = RenderList(Frame, Expr, 0);
				break;
			case EX_BitFieldConst:
				Text = Tree.ReadOperand<uint8>(Expr, sizeof(ScriptPointerType)) ? TEXT("true") : TEXT("false");
				break;
			case EX_Context:
			case EX_Context_FailSilent:
			case EX_ClassContext:
				if (Children.Num() == 2)
				{
					// A static call goes through its class's default object, which says nothing the function's name doesn't.
					FCallRef Call;
					const bool bStaticCall =
						DecodeCall(Frame, ExprIndex, Call) && Call.Function && Call.Function->HasAnyFunctionFlags(FUNC_Static);
					const FString Inner = Render(Frame, Children[1], Type);
					Text = bStaticCall || Tree.Get(Children[0]).Opcode == EX_Self ? Inner : Render(Frame, Children[0]) + TEXT(".") + Inner;
				}
				break;
			case EX_FinalFunction:
			case EX_LocalFinalFunction:
			case EX_CallMath:
			case EX_VirtualFunction:
			case EX_LocalVirtualFunction:
				{
					FCallRef Call;
					DecodeCall(Frame, ExprIndex, Call);
					TArray<FString> Values;
					const TConstArrayView<int32> ArgumentExprs = TConstArrayView<int32>(Children).LeftChop(1);
					for (const FUMGScannerStepArgument& Argument : RenderArguments(Frame, Call.Function, ArgumentExprs))
					{
						Values.Add(Argument.Value);
					}
					Text = Call.Name.ToString() + TEXT("(") + FString::Join(Values, TEXT(", ")) + TEXT(")");
				}
				break;
			case EX_StructMemberContext:
				if (!Children.IsEmpty())
				{
					const FProperty* Member = Tree.ReadPointerOperand<FProperty>(Expr);
					Text = Render(Frame, Children[0]) + TEXT(".") + (Member ? Member->GetName() : FString());
				}
				break;
			case EX_DynamicCast:
			case EX_MetaCast:
				if (!Children.IsEmpty())
				{
					const UClass* Class = Tree.ReadPointerOperand<UClass>(Expr);
					Text = FString::Printf(TEXT("Cast<%s>(%s)"), Class ? *Class->GetName() : TEXT(""), *Render(Frame, Children[0]));
				}
				break;
			case EX_ArrayGetByRef:
				if (Children.Num() == 2)
				{
					Text = Render(Frame, Children[0]) + TEXT("[") + Render(Frame, Children[1]) + TEXT("]");
				}
				break;
			case EX_SwitchValue:
				Text = Children.IsEmpty() ? FString() : TEXT("switch(") + Render(Frame, Children[0]) + TEXT(")");
				break;
			case EX_InstanceDelegate:
				Text = Tree.ReadNameOperand(Expr).ToString();
				break;
			default:
				Text = FString::Printf(TEXT("<0x%02X>"), static_cast<uint8>(Expr.Opcode));
				break;
			}
			return TruncateValue(MoveTemp(Text));
		}
	};
}

FUMGScannerEffectList ReadEffects(const UObject& Self, TConstArrayView<FBoundFunction> Functions, int32 MaxDepth)
{
	FEffectWalker Walker(Self, MaxDepth);
	for (const FBoundFunction& Function : Functions)
	{
		Walker.WalkTop(Function);
	}

	FUMGScannerEffectList Effects;
	Effects.Steps = MoveTemp(Walker.Steps);
	return Effects;
}
}
