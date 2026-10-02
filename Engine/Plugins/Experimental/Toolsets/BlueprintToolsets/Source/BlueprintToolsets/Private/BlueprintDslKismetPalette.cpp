// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintDslKismetPalette.h"

#include "BlueprintDslShared.h"

#include "BlueprintActionDatabase.h"
#include "BlueprintActionFilter.h"
#include "BlueprintBoundEventNodeSpawner.h"
#include "BlueprintDelegateNodeSpawner.h"
#include "BlueprintEventNodeSpawner.h"
#include "BlueprintFieldNodeSpawner.h"
#include "BlueprintFunctionNodeSpawner.h"
#include "BlueprintNodeSpawner.h"
#include "BlueprintTypePromotion.h"
#include "BlueprintVariableNodeSpawner.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node_ActorBoundEvent.h"
#include "BlueprintDslOps.h"
#include "K2Node_BaseAsyncTask.h"
#include "K2Node_BaseMCDelegate.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CallParentFunction.h"
#include "K2Node_CastByteToEnum.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_Composite.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_DynamicCast.h"
#include "K2Node_EnumLiteral.h"
#include "K2Node_Event.h"
#include "K2Node_EventNodeInterface.h"
#include "K2Node_ForEachElementInEnum.h"
#include "K2Node_GetClassDefaults.h"
#include "K2Node_GetNumEnumEntries.h"
#include "K2Node_GetSubsystem.h"
#include "Subsystems/Subsystem.h"
#include "K2Node_MacroInstance.h"
#include "K2Node_PromotableOperator.h"
#include "K2Node_StructOperation.h"
#include "K2Node_Switch.h"
#include "K2Node_SwitchEnum.h"
#include "K2Node_Variable.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace UE::GraphDsl::Kismet
{
	FString NodeTypeId(const FText& Category, const FText& Name)
	{
		// Source (English) strings keep type ids identical in every editor language.
		return FString::Printf(TEXT("%s|%s"),
			*Category.BuildSourceString().Replace(TEXT(" "), TEXT("")),
			*Name.BuildSourceString().Replace(TEXT(" "), TEXT("")));
	}

	void HandleNodeSpawned(UBlueprint* Blueprint, UK2Node* Node)
	{
		if (Node->GetSchema()->MarkBlueprintDirtyFromNewNode(Blueprint, Node))
		{
			return;
		}
		if (Node->NodeCausesStructuralBlueprintChange())
		{
			FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
		}
		else
		{
			FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
		}
	}

	namespace
	{
		/** Factory bindings (function -> non-call spawners, name-sorted), cached: the build is a
		 *  linear scan of the whole registry and raise consults it once per async node. The
		 *  database's own entry-updated/removed delegates invalidate the cache exactly. */
		TOptional<TMap<FObjectKey, TArray<TWeakObjectPtr<UBlueprintNodeSpawner>>>> GFactoryBindings;

		const TArray<TWeakObjectPtr<UBlueprintNodeSpawner>>* FactoryBindings(const UFunction* Function)
		{
			if (!Function)
			{
				return nullptr;
			}
			FBlueprintActionDatabase& Database = FBlueprintActionDatabase::Get();
			if (!GFactoryBindings.IsSet())
			{
				static FBlueprintActionDatabase* SubscribedTo = nullptr;
				if (SubscribedTo != &Database)
				{
					SubscribedTo = &Database;
					// Factory spawners live under their function's owning class; asset churn is noise.
					const auto Invalidate = [](UObject* Subject) { if (Cast<UClass>(Subject)) { GFactoryBindings.Reset(); } };
					Database.OnEntryUpdated().AddSPLambda(UE::GraphDsl::BlueprintDsl::EngineSubscriptionOwner(), Invalidate);
					Database.OnEntryRemoved().AddSPLambda(UE::GraphDsl::BlueprintDsl::EngineSubscriptionOwner(), Invalidate);
				}
				GFactoryBindings.Emplace();
				const FBlueprintActionDatabase::FActionRegistry& Registry = Database.GetAllActions();
				for (auto It(Registry.CreateConstIterator()); It; ++It)
				{
					for (UBlueprintNodeSpawner* Spawner : It->Value)
					{
						const UBlueprintFunctionNodeSpawner* FnSpawner = Cast<UBlueprintFunctionNodeSpawner>(Spawner);
						if (!FnSpawner || !FnSpawner->GetFunction() || !Spawner->NodeClass
							|| Spawner->NodeClass->IsChildOf(UK2Node_CallFunction::StaticClass()))
						{
							continue;
						}
						GFactoryBindings->FindOrAdd(FObjectKey(FnSpawner->GetFunction())).Add(Spawner);
					}
				}
				for (TPair<FObjectKey, TArray<TWeakObjectPtr<UBlueprintNodeSpawner>>>& Pair : *GFactoryBindings)
				{
					Pair.Value.Sort(
						[](const TWeakObjectPtr<UBlueprintNodeSpawner>& A, const TWeakObjectPtr<UBlueprintNodeSpawner>& B)
						{
							return GetNameSafe(A.Get() ? A->NodeClass.Get() : nullptr)
								< GetNameSafe(B.Get() ? B->NodeClass.Get() : nullptr);
						});
				}
			}
			return GFactoryBindings->Find(FObjectKey(Function));
		}
	}

	UBlueprintNodeSpawner* FindFactorySpawner(const UFunction* Function, const UClass* NodeClass)
	{
		const TArray<TWeakObjectPtr<UBlueprintNodeSpawner>>* Bindings = FactoryBindings(Function);
		if (!Bindings || Bindings->IsEmpty())
		{
			return nullptr;
		}
		if (!NodeClass)
		{
			return (*Bindings)[0].Get();
		}
		for (const TWeakObjectPtr<UBlueprintNodeSpawner>& Spawner : *Bindings)
		{
			if (Spawner.IsValid() && Spawner->NodeClass == NodeClass)
			{
				return Spawner.Get();
			}
		}
		return nullptr;
	}

	int32 FactorySpawnerCount(const UFunction* Function)
	{
		const TArray<TWeakObjectPtr<UBlueprintNodeSpawner>>* Bindings = FactoryBindings(Function);
		return Bindings ? Bindings->Num() : 0;
	}

	namespace
	{
		FBlueprintActionFilter MakeActionFilter(UEdGraph* Graph, UBlueprint* Blueprint)
		{
			FBlueprintActionFilter Filter;
			Filter.Context.Graphs.Add(Graph);
			Filter.Context.Blueprints.Add(Blueprint);
			return Filter;
		}

		// The class a read would have named for this one, so both directions normalize alike.
		const UClass* AuthoritativeOrSelf(const UClass* Class)
		{
			const UClass* Authoritative = Class ? Class->GetAuthoritativeClass() : nullptr;
			return Authoritative ? Authoritative : Class;
		}

		// Whether this Blueprint's own chain resolves the owner (the "self" spelling).
		bool OwnerIsSelf(const UClass* Owner, UBlueprint* Blueprint)
		{
			const UClass* OwnerAuth = AuthoritativeOrSelf(Owner);
			const UClass* Skeleton = Blueprint ? Blueprint->SkeletonGeneratedClass.Get() : nullptr;
			const UClass* Generated = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
			return Owner != nullptr
				&& ((Skeleton && (Skeleton->IsChildOf(Owner) || Skeleton->IsChildOf(OwnerAuth)))
					|| (Generated && Generated->IsChildOf(OwnerAuth)));
		}

		/** The reference spelling for a class member: "self.Member" when this Blueprint's chain
		 *  owns it, "Owner.Member" otherwise. Interface members always spell the interface: an
		 *  interface is not in the implementer's super chain, and the interface is the truthful
		 *  declarer either way. */
		FString MemberSpelling(const UClass* Owner, const FString& Member, UBlueprint* Blueprint)
		{
			const UClass* Authoritative = AuthoritativeOrSelf(Owner);
			const FString Spelled = OwnerIsSelf(Owner, Blueprint)
				? FString(BlueprintDsl::SelfMemberOwner)
				: (Authoritative ? BlueprintDsl::TypeSpelling(*Authoritative) : FString());
			return Spelled + TEXT(".") + Member;
		}

		/** A macro's identity is its graph inside its library or Blueprint: "self" for this
		 *  Blueprint's own macros, else the library's /Package/Asset path (a macro library
		 *  generates no class, so the asset itself is the owner). */
		FString MacroSpelling(const UEdGraph& MacroGraph, UBlueprint* Blueprint)
		{
			const UBlueprint* Owner = Cast<UBlueprint>(MacroGraph.GetOuter());
			if (Owner && Owner == Blueprint)
			{
				return BlueprintDsl::SelfMemberPrefix + MacroGraph.GetName();
			}
			const FString Package = Owner ? Owner->GetOutermost()->GetName() : FString();
			int32 SlashIndex = INDEX_NONE;
			const FString ShortName = Package.FindLastChar(TEXT('/'), SlashIndex)
				? Package.Mid(SlashIndex + 1) : Package;
			const FString Spelled = (Owner && Owner->GetName() != ShortName)
				? Package + TEXT(".") + Owner->GetName() : Package;
			return Spelled + TEXT(".") + MacroGraph.GetName();
		}

		// Strips the spaces NameToDisplayString inserts, like every other id.
		FString StrippedDisplayName(const UFunction& Function)
		{
			FString Display = Function.GetDisplayNameText().BuildSourceString();
			Display.ReplaceInline(TEXT(" "), TEXT(""), ESearchCase::CaseSensitive);
			return Display;
		}

		/** Functions spell their display name, except when the reference grammar cannot carry it or
		 *  another function on the scope lowering resolves against would capture it - by its exact
		 *  name (MakeLiteralDouble displays as Make Literal Float while MakeLiteralFloat exists) or
		 *  by sharing the display. Only the exact name resolves those deterministically. */
		FString FunctionSpelling(const UFunction& Function, UBlueprint* Blueprint)
		{
			const FString Display = StrippedDisplayName(Function);
			if (Display == Function.GetName())
			{
				return Display;
			}
			int32 CharIndex = INDEX_NONE;
			if (Display.IsEmpty() || Display.FindChar(TEXT('.'), CharIndex)
				|| Display.FindChar(TEXT('|'), CharIndex) || Display.FindChar(TEXT('`'), CharIndex))
			{
				return Function.GetName();
			}
			// A self spelling resolves on the skeleton chain, not the declaring owner's.
			UClass* Scope = Function.GetOwnerClass();
			if (Blueprint && OwnerIsSelf(Scope, Blueprint))
			{
				Scope = Blueprint->SkeletonGeneratedClass ? Blueprint->SkeletonGeneratedClass : Blueprint->GeneratedClass;
			}
			if (!Scope)
			{
				return Function.GetName();
			}
			// A property or dispatcher whose exact name is the display would capture the reference.
			bool bCollides = FindFProperty<FProperty>(Scope, FName(*Display)) != nullptr;
			const UFunction* ByName = Scope->FindFunctionByName(FName(*Display));
			bCollides |= ByName != nullptr && ByName->GetFName() != Function.GetFName();
			// Lowering resolves displays over the chain and its interfaces; the same set decides here.
			if (!bCollides)
			{
				BlueprintDsl::ForEachMemberFunction(Scope,
					[&bCollides, &Function, &Display](UFunction& Candidate)
					{
						bCollides |= Candidate.GetFName() != Function.GetFName()
							&& StrippedDisplayName(Candidate) == Display;
					});
			}
			return bCollides ? Function.GetName() : Display;
		}

		// The delegate-op node classes that spell member references.
		bool IsMemberDelegateNodeClass(const FString& NodeClassName)
		{
			using namespace BlueprintDsl;
			for (const TCHAR* DelegateClass : { CallDelegateClassName, AddDelegateClassName,
				AssignDelegateClassName, RemoveDelegateClassName, ClearDelegateClassName })
			{
				if (NodeClassName.Equals(DelegateClass, ESearchCase::CaseSensitive))
				{
					return true;
				}
			}
			return false;
		}

		/** Whether an action's node is spelled as a reference (a class member, a macro graph, a
		 *  struct type under the make/break/setmembers verbs, a cast target class) and therefore
		 *  has no palette id: it neither lists nor creates by category and name. Operator spawners
		 *  are not: their nodes are written as operator shorthand. Message and AssignDelegate
		 *  spawners are: the message and add verbs over the reference ask for those node kinds. */
		/** Actions whose nodes create only through entry heads (input events, enhanced input,
		 *  component bound events): no palette id creates them, and listing every key, axis,
		 *  and action as a separate id would only add noise, so they stay unlisted too. */
		bool IsEntryHeadAction(const UBlueprintNodeSpawner* NodeSpawner)
		{
			if (NodeSpawner->IsA<UBlueprintBoundEventNodeSpawner>())
			{
				return NodeSpawner->NodeClass
					&& NodeSpawner->NodeClass->IsChildOf(UK2Node_ComponentBoundEvent::StaticClass());
			}
			return NodeSpawner->NodeClass && (BlueprintDsl::IsInputEventNodeClass(NodeSpawner->NodeClass)
				|| NodeSpawner->NodeClass->GetName().Equals(BlueprintDsl::EnhancedInputActionClassName, ESearchCase::CaseSensitive));
		}

		/** A bare-| id: uncreatable by design, which routes the read to the unresolved refusal
		 *  instead of a palette id that would read silently and fail only at write. */
		FString UnresolvedMarker(const UEdGraphNode* Node)
		{
			return TEXT("|") + Node->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString();
		}

		/** One row per node class whose identity is a type reference under a verb or head.
		 *  FromNode spells a live node for reads; FromSpawner spells an unspawned action for the
		 *  listing, so the two directions cannot drift apart. An empty spelling falls through to
		 *  the palette machinery (its id stays listed and creatable); a null FromSpawner means
		 *  the class never lists (its enums already list through the enum-switch spawners) and
		 *  its spawners never create by palette id. Ordered: a class matches its FIRST row, so
		 *  the enum switch precedes the generic switch row. */
		struct FBpTypeRefRow
		{
			UClass* (*NodeClass)();
			FString (*FromNode)(UEdGraphNode& Node);
			FString (*FromSpawner)(const UBlueprintNodeSpawner& Spawner);
		};

		FString FieldSpawnerSpelling(const UBlueprintNodeSpawner& Spawner)
		{
			const UBlueprintFieldNodeSpawner* FieldSpawner = Cast<UBlueprintFieldNodeSpawner>(&Spawner);
			const UObject* Field = FieldSpawner ? FieldSpawner->GetField().ToUObject() : nullptr;
			return Field ? BlueprintDsl::TypeSpelling(*Field) : FString();
		}

		static const FBpTypeRefRow GTypeRefRows[] = {
			{ &UK2Node_StructOperation::StaticClass,
				[](UEdGraphNode& Node) -> FString
				{
					// Only the verb-spelled struct ops; other struct classes keep palette ids.
					const UK2Node_StructOperation& StructOp = static_cast<UK2Node_StructOperation&>(Node);
					return StructOp.StructType
						&& BlueprintDsl::StatementVerbForNodeClass(Node.GetClass()->GetName()) != nullptr
						? BlueprintDsl::TypeSpelling(*StructOp.StructType) : FString();
				},
				&FieldSpawnerSpelling },
			{ &UK2Node_DynamicCast::StaticClass,
				[](UEdGraphNode& Node) -> FString
				{
					const UClass* TargetType = static_cast<UK2Node_DynamicCast&>(Node).TargetType;
					return TargetType
						? BlueprintDsl::TypeSpelling(*TargetType->GetAuthoritativeClass()) : FString();
				},
				[](const UBlueprintNodeSpawner& Spawner) -> FString
				{
					const UK2Node_DynamicCast* Template = Cast<UK2Node_DynamicCast>(Spawner.GetTemplateNode());
					const UClass* TargetType = Template ? Template->TargetType.Get() : nullptr;
					return TargetType
						? BlueprintDsl::TypeSpelling(*TargetType->GetAuthoritativeClass()) : FString();
				} },
			{ &UK2Node_SwitchEnum::StaticClass,
				[](UEdGraphNode& Node) -> FString
				{
					const UEnum* Enum = static_cast<UK2Node_SwitchEnum&>(Node).GetEnum();
					return Enum ? BlueprintDsl::TypeSpelling(*Enum) : FString();
				},
				&FieldSpawnerSpelling },
			/** Typed switches (gameplay tags and kin) spell their selection type while it is
			 *  unique to one class; empty keeps the per-class palette id working end to end. */
			{ &UK2Node_Switch::StaticClass,
				[](UEdGraphNode& Node) { return BlueprintDsl::SwitchTypeSpelling(&Node); },
				[](const UBlueprintNodeSpawner& Spawner)
				{
					return BlueprintDsl::SwitchTypeSpelling(Spawner.GetTemplateNode());
				} },
			/** The safe byte-to-enum cast spells its enum under the cast verb. The unsafe
			 *  variant exists only as a compiler intermediate and has no spelling, so it takes
			 *  the bare-| marker, which the read refuses as unresolved. */
			{ &UK2Node_CastByteToEnum::StaticClass,
				[](UEdGraphNode& Node) -> FString
				{
					const UK2Node_CastByteToEnum& ByteCast = static_cast<UK2Node_CastByteToEnum&>(Node);
					return ByteCast.Enum && ByteCast.bSafe
						? BlueprintDsl::TypeSpelling(*ByteCast.Enum) : UnresolvedMarker(&Node);
				},
				nullptr },
			{ &UK2Node_EnumLiteral::StaticClass,
				[](UEdGraphNode& Node) -> FString
				{
					const UEnum* Enum = static_cast<UK2Node_EnumLiteral&>(Node).Enum;
					return Enum ? BlueprintDsl::TypeSpelling(*Enum) : UnresolvedMarker(&Node);
				},
				nullptr },
			{ &UK2Node_GetNumEnumEntries::StaticClass,
				[](UEdGraphNode& Node) -> FString
				{
					const UEnum* Enum = static_cast<UK2Node_GetNumEnumEntries&>(Node).Enum;
					return Enum ? BlueprintDsl::TypeSpelling(*Enum) : UnresolvedMarker(&Node);
				},
				nullptr },
			{ &UK2Node_ForEachElementInEnum::StaticClass,
				[](UEdGraphNode& Node) -> FString
				{
					const UEnum* Enum = static_cast<UK2Node_ForEachElementInEnum&>(Node).Enum;
					return Enum ? BlueprintDsl::TypeSpelling(*Enum) : UnresolvedMarker(&Node);
				},
				nullptr },
			/** The subsystem getters spell the class that types their result pin (a configured
			 *  node has no Class pin); the verb table maps each node class to its verb, and lower
			 *  picks the node class back from the subsystem's base. Never listed: the registry
			 *  only knows subsystem classes that happened to be loaded when it scanned. */
			{ &UK2Node_GetSubsystem::StaticClass,
				[](UEdGraphNode& Node) -> FString
				{
					const UEdGraphPin* Result = static_cast<UK2Node_GetSubsystem&>(Node).GetResultPin();
					const UClass* Class = Result ? Cast<UClass>(Result->PinType.PinSubCategoryObject.Get()) : nullptr;
					return Class && Class != USubsystem::StaticClass()
						? BlueprintDsl::TypeSpelling(*Class->GetAuthoritativeClass()) : UnresolvedMarker(&Node);
				},
				nullptr },
			// The class pin is the node's identity; the defaults verb restores the node.
			{ &UK2Node_GetClassDefaults::StaticClass,
				[](UEdGraphNode& Node) -> FString
				{
					const UClass* InputClass = static_cast<UK2Node_GetClassDefaults&>(Node).GetInputClass();
					return InputClass
						? BlueprintDsl::TypeSpelling(*InputClass->GetAuthoritativeClass())
						: UnresolvedMarker(&Node);
				},
				nullptr },
		};

		const FBpTypeRefRow* TypeRefRowFor(const UClass* NodeClass)
		{
			for (const FBpTypeRefRow& Row : GTypeRefRows)
			{
				if (NodeClass && NodeClass->IsChildOf(Row.NodeClass()))
				{
					return &Row;
				}
			}
			return nullptr;
		}

		/** The node-token cache: every class the registry backs with a plain class-keyed spawner
		 *  (exactly UBlueprintNodeSpawner, no customize delegate, spawning the key class itself)
		 *  spells and creates as "|" plus its class name minus the K2Node_ prefix. Classes the
		 *  type-reference rows or the entry machinery cover keep their own spellings; a short
		 *  name two modules both bear spells neither class. The database's entry delegates
		 *  invalidate the cache exactly. */
		struct FBpNodeTokenCache
		{
			TMap<FObjectKey, FString> TokenByClass;
			// Keyed by lowercased token, so creation case-corrects like the listing does.
			TMap<FString, TWeakObjectPtr<UClass>> ClassByLowerToken;
		};
		TOptional<FBpNodeTokenCache> GNodeTokens;

		const FBpNodeTokenCache& NodeTokens()
		{
			FBlueprintActionDatabase& Database = FBlueprintActionDatabase::Get();
			if (!GNodeTokens.IsSet())
			{
				static FBlueprintActionDatabase* SubscribedTo = nullptr;
				if (SubscribedTo != &Database)
				{
					SubscribedTo = &Database;
					// Asset-keyed churn (every in-editor blueprint edit) never touches class rows.
					const auto Invalidate = [](UObject* Subject) { if (Cast<UClass>(Subject)) { GNodeTokens.Reset(); } };
					Database.OnEntryUpdated().AddSPLambda(UE::GraphDsl::BlueprintDsl::EngineSubscriptionOwner(), Invalidate);
					Database.OnEntryRemoved().AddSPLambda(UE::GraphDsl::BlueprintDsl::EngineSubscriptionOwner(), Invalidate);
				}
				GNodeTokens.Emplace();
				TMap<FString, TArray<UClass*>> ClassesByToken;
				const FBlueprintActionDatabase::FActionRegistry& Registry = Database.GetAllActions();
				for (auto It(Registry.CreateConstIterator()); It; ++It)
				{
					UClass* KeyClass = Cast<UClass>(It->Key.ResolveObjectPtr());
					/** Event-spawning classes (the editor's own marker) are entries, never tokens;
					 *  composite-derived nodes (math expressions) carry a bound graph the token
					 *  cannot recreate, and reads dissolve them anyway. */
					if (!KeyClass || !KeyClass->GetName().StartsWith(TEXT("K2Node_"), ESearchCase::CaseSensitive)
						|| KeyClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
						|| KeyClass->ImplementsInterface(UK2Node_EventNodeInterface::StaticClass())
						|| KeyClass->IsChildOf(UK2Node_Composite::StaticClass()))
					{
						continue;
					}
					for (const UBlueprintNodeSpawner* Spawner : It->Value)
					{
						if (!Spawner || Spawner->GetClass() != UBlueprintNodeSpawner::StaticClass()
							|| Spawner->NodeClass != KeyClass || Spawner->CustomizeNodeDelegate.IsBound())
						{
							continue;
						}
						/** A type-reference row that claims the spawner owns the identity (the verb
						 *  or head spells it); a row that declines (an alias switch, whose spelling
						 *  comes up empty) leaves the class to the token rule. */
						if (const FBpTypeRefRow* Row = TypeRefRowFor(KeyClass);
							Row && (!Row->FromSpawner || !Row->FromSpawner(*Spawner).IsEmpty()))
						{
							continue;
						}
						ClassesByToken.FindOrAdd(TEXT("|") + KeyClass->GetName().Mid(7)).AddUnique(KeyClass);
						break;
					}
				}
				for (const TPair<FString, TArray<UClass*>>& Pair : ClassesByToken)
				{
					if (Pair.Value.Num() == 1)
					{
						GNodeTokens->TokenByClass.Add(FObjectKey(Pair.Value[0]), Pair.Key);
						GNodeTokens->ClassByLowerToken.Add(Pair.Key.ToLower(), Pair.Value[0]);
					}
				}
			}
			return GNodeTokens.GetValue();
		}

		const FString* NodeTokenForClass(const UClass* NodeClass)
		{
			return NodeClass ? NodeTokens().TokenByClass.Find(FObjectKey(NodeClass)) : nullptr;
		}

		UClass* ClassForNodeToken(const FString& TypeId)
		{
			const TWeakObjectPtr<UClass>* Found = NodeTokens().ClassByLowerToken.Find(TypeId.ToLower());
			return Found ? Found->Get() : nullptr;
		}

		bool IsMemberAction(const UBlueprintNodeSpawner* NodeSpawner)
		{
			if (IsEntryHeadAction(NodeSpawner))
			{
				return true;
			}
			/** A type-reference row's node is a head or verb over its type. A row without a
			 *  listing side never creates by palette id; a row whose listing spelling comes up
			 *  empty (an ambiguous typed switch) keeps its per-class palette id working end to
			 *  end. */
			if (const FBpTypeRefRow* Row = TypeRefRowFor(NodeSpawner->NodeClass))
			{
				return !Row->FromSpawner || !Row->FromSpawner(*NodeSpawner).IsEmpty();
			}
			if (const UBlueprintFunctionNodeSpawner* FnSpawner = Cast<UBlueprintFunctionNodeSpawner>(NodeSpawner))
			{
				return !(FnSpawner->NodeClass
					&& FnSpawner->NodeClass->IsChildOf(UK2Node_PromotableOperator::StaticClass()));
			}
			if (NodeSpawner->IsA<UBlueprintVariableNodeSpawner>())
			{
				return true;
			}
			// Macro spawners spell graph references, so their palette ids neither list nor create.
			if (NodeSpawner->NodeClass && NodeSpawner->NodeClass->IsChildOf(UK2Node_MacroInstance::StaticClass()))
			{
				return true;
			}
			/** Event actions use entry heads except actor-bound events, whose component and
			 *  dispatcher identity remains in the action id. */
			if (NodeSpawner->IsA<UBlueprintEventNodeSpawner>())
			{
				return !NodeSpawner->IsA<UBlueprintBoundEventNodeSpawner>();
			}
			return NodeSpawner->IsA<UBlueprintDelegateNodeSpawner>() && NodeSpawner->NodeClass
				&& IsMemberDelegateNodeClass(NodeSpawner->NodeClass->GetName());
		}

		/** The listing spelling for one action: members list as references, everything else by its
		 *  palette category and name. */
		FString ActionTypeId(UBlueprint* Blueprint, const UBlueprintNodeSpawner* NodeSpawner,
			const FBlueprintActionFilter& Filter, FBlueprintActionInfo& Action)
		{
			// Entry-head actions have no palette id; an empty id keeps them out of the listing.
			if (IsEntryHeadAction(NodeSpawner))
			{
				return FString();
			}
			// Token-backed node kinds list their class token, never a menu-derived id.
			if (const FString* Token = NodeTokenForClass(NodeSpawner->NodeClass))
			{
				return *Token;
			}
			/** Type-reference rows: a row without a listing side lists nothing (its enums already
			 *  list through the enum-switch spawners); a listing spelling that comes up empty (an
			 *  ambiguous typed switch) falls through to the per-class palette id, which stays
			 *  creatable. */
			if (const FBpTypeRefRow* Row = TypeRefRowFor(NodeSpawner->NodeClass))
			{
				if (!Row->FromSpawner)
				{
					return FString();
				}
				const FString Spelling = Row->FromSpawner(*NodeSpawner);
				if (!Spelling.IsEmpty())
				{
					return Spelling;
				}
			}
			if (const UBlueprintFunctionNodeSpawner* FnSpawner = Cast<UBlueprintFunctionNodeSpawner>(NodeSpawner))
			{
				// A promotable-operator spawner is keyed by operation, not by one function.
				const UFunction* Function = FnSpawner->NodeClass
					&& FnSpawner->NodeClass->IsChildOf(UK2Node_PromotableOperator::StaticClass())
					? nullptr : FnSpawner->GetFunction();
				if (Function && Function->GetOwnerClass())
				{
					return MemberSpelling(Function->GetOwnerClass(), FunctionSpelling(*Function, Blueprint), Blueprint);
				}
			}
			else if (const UBlueprintDelegateNodeSpawner* DelegateSpawner = Cast<UBlueprintDelegateNodeSpawner>(NodeSpawner))
			{
				const FMulticastDelegateProperty* Property = DelegateSpawner->GetDelegateProperty();
				if (Property && Property->GetOwnerClass() && NodeSpawner->NodeClass
					&& IsMemberDelegateNodeClass(NodeSpawner->NodeClass->GetName()))
				{
					return MemberSpelling(Property->GetOwnerClass(), Property->GetName(), Blueprint);
				}
			}
			else if (NodeSpawner->NodeClass && NodeSpawner->NodeClass->IsChildOf(UK2Node_MacroInstance::StaticClass()))
			{
				// The registry keys a macro spawner by its owning asset; the template node has the graph.
				if (const UK2Node_MacroInstance* Template = Cast<UK2Node_MacroInstance>(NodeSpawner->GetTemplateNode()))
				{
					if (const UEdGraph* MacroGraph = Template->GetMacroGraph())
					{
						return MacroSpelling(*MacroGraph, Blueprint);
					}
				}
			}
			else if (const UBlueprintEventNodeSpawner* EventSpawner = !NodeSpawner->IsA<UBlueprintBoundEventNodeSpawner>()
				? Cast<UBlueprintEventNodeSpawner>(NodeSpawner) : nullptr)
			{
				/** Override events list the implemented function's reference for (event ...) heads. A
				 *  custom-named registration (a cue tag) spells through :!signature and lists no id. */
				const UFunction* Function = EventSpawner->GetEventFunction();
				if (!Function)
				{
					return FString();
				}
				if (Function->GetOwnerClass())
				{
					return MemberSpelling(Function->GetOwnerClass(), FunctionSpelling(*Function, Blueprint), Blueprint);
				}
			}
			else if (const UBlueprintVariableNodeSpawner* VarSpawner = Cast<UBlueprintVariableNodeSpawner>(NodeSpawner))
			{
				if (const FProperty* Property = VarSpawner->GetVarProperty())
				{
					if (VarSpawner->IsLocalVariable())
					{
						// One spelling for get and set; the (set ...) verb picks the writer.
						return BlueprintDsl::LocalMemberPrefix + Property->GetName();
					}
					if (Property->GetOwnerClass())
					{
						return MemberSpelling(Property->GetOwnerClass(), Property->GetName(), Blueprint);
					}
				}
			}
			const FBlueprintActionUiSpec UiSpec = NodeSpawner->GetUiSpec(Filter.Context, Action.GetBindings());
			return NodeTypeId(UiSpec.Category, UiSpec.MenuName);
		}

		/** A Blueprint created or duplicated this session may not be in the action database yet:
		 *  registration rides an asset-registry event delivered on tick, and a commandlet never ticks.
		 *  Without its own entry, the Blueprint's functions resolve to another asset's actions. */
		void EnsureOwnActionsRegistered(UBlueprint* Blueprint)
		{
			if (!Blueprint)
			{
				return;
			}
			FBlueprintActionDatabase& ActionDatabase = FBlueprintActionDatabase::Get();
			if (!ActionDatabase.GetAllActions().Find(FObjectKey(Blueprint)))
			{
				ActionDatabase.RefreshAssetActions(Blueprint);
			}
		}
	}

	namespace
	{
	/** Runs Visit over every live action in the registry, with the filter for this graph. Own-action
	 *  registration mutates the registry, so it happens before the iterator exists; dead entries are
	 *  queued for removal like the palette UI does. A true return from Visit stops the walk. Filtering
	 *  stays with the caller: the sites order their cheap tests against IsFiltered differently. */
	void ForEachRegistryAction(UEdGraph* Graph, UBlueprint* Blueprint,
		TFunctionRef<bool(FBlueprintActionFilter& Filter, UObject* ActionObject, UBlueprintNodeSpawner* NodeSpawner)> Visit)
	{
		EnsureOwnActionsRegistered(Blueprint);
		FBlueprintActionFilter Filter = MakeActionFilter(Graph, Blueprint);
		FBlueprintActionDatabase& ActionDatabase = FBlueprintActionDatabase::Get();
		const FBlueprintActionDatabase::FActionRegistry& ActionRegistry = ActionDatabase.GetAllActions();
		for (auto Iterator(ActionRegistry.CreateConstIterator()); Iterator; ++Iterator)
		{
			UObject* ActionObject = Iterator->Key.ResolveObjectPtr();
			if (!ActionObject)
			{
				ActionDatabase.DeferredRemoveEntry(Iterator->Key);
				continue;
			}
			for (const TObjectPtr<UBlueprintNodeSpawner>& Registered : Iterator->Value)
			{
				if (Registered.Get() != nullptr && Visit(Filter, ActionObject, Registered.Get()))
				{
					return;
				}
			}
		}
	}
	}

	void ListAvailableNodeTypes(UEdGraph* Graph, UBlueprint* Blueprint, TArray<FString>& Out)
	{
		TSet<FString> Seen;
		ForEachRegistryAction(Graph, Blueprint,
			[Blueprint, &Out, &Seen](FBlueprintActionFilter& Filter, UObject* ActionObject, UBlueprintNodeSpawner* NodeSpawner)
		{
			FBlueprintActionInfo BlueprintAction(ActionObject, NodeSpawner);
			if (Filter.IsFiltered(BlueprintAction))
			{
				return false;
			}
			FString TypeId = ActionTypeId(Blueprint, NodeSpawner, Filter, BlueprintAction);
			if (TypeId.IsEmpty())
			{
				// Entry-head actions (input events, bound events) list no palette id.
				return false;
			}
			// One variable's get and set actions share a reference spelling; list each id once.
			bool bAlreadyListed = false;
			Seen.Add(TypeId, &bAlreadyListed);
			if (!bAlreadyListed)
			{
				Out.Add(MoveTemp(TypeId));
			}
			return false;
		});
	}

	UBlueprintNodeSpawner* FindSignatureEventSpawner(UEdGraph* Graph, UBlueprint* Blueprint,
		const UFunction* Function, const FString& EventName)
	{
		if (!Graph || !Function || EventName.IsEmpty())
		{
			return nullptr;
		}
		const FName WantedName(*EventName);
		const UClass* WantedOwner = AuthoritativeOrSelf(Function->GetOwnerClass());
		UBlueprintNodeSpawner* Found = nullptr;
		ForEachRegistryAction(Graph, Blueprint,
			[&](FBlueprintActionFilter& Filter, UObject* ActionObject, UBlueprintNodeSpawner* NodeSpawner)
		{
			const UBlueprintEventNodeSpawner* EventSpawner = Cast<UBlueprintEventNodeSpawner>(NodeSpawner);
			/** Only a custom-named event action can name a handler: an action built from a
			 *  function alone spawns that function's override, whose name is the function's.
			 *  Plain custom events carry no borrowed signature. */
			if (!EventSpawner || !EventSpawner->IsForCustomEvent() || !NodeSpawner->NodeClass
				|| !NodeSpawner->NodeClass->IsChildOf(UK2Node_Event::StaticClass())
				|| NodeSpawner->NodeClass->IsChildOf(UK2Node_CustomEvent::StaticClass()))
			{
				return false;
			}
			/** The template node carries the registration's identity: the name it configures
			 *  and the signature its node class references. */
			const UK2Node_Event* Template = Cast<UK2Node_Event>(NodeSpawner->GetTemplateNode());
			const UFunction* Signature = Template ? Template->FindEventSignatureFunction() : nullptr;
			if (!Signature || Template->CustomFunctionName != WantedName
				|| Signature->GetFName() != Function->GetFName()
				|| AuthoritativeOrSelf(Signature->GetOwnerClass()) != WantedOwner)
			{
				return false;
			}
			FBlueprintActionInfo BlueprintAction(ActionObject, NodeSpawner);
			// A filtered action does not belong in this graph; the caller spawns plainly instead.
			if (!Filter.IsFiltered(BlueprintAction))
			{
				Found = NodeSpawner;
			}
			return Found != nullptr;
		});
		return Found;
	}

	UEdGraphNode* CreateFromTypeId(UEdGraph* Graph, UBlueprint* Blueprint, const FString& TypeId,
		FVector2D Location)
	{
		/**
		 * Node tokens name their class directly: spawn it through the same plain spawner shape
		 * the registry's own entry for the class holds. The graph-compatibility check stands in
		 * for the action filter the registry path applies (a return node refuses event graphs,
		 * for example).
		 */
		if (UClass* TokenClass = ClassForNodeToken(TypeId))
		{
			const UK2Node* TemplateNode = Cast<UK2Node>(TokenClass->GetDefaultObject());
			if (!Graph || !TemplateNode || !TemplateNode->IsCompatibleWithGraph(Graph))
			{
				return nullptr;
			}
			UEdGraphNode* Spawned =
				UBlueprintNodeSpawner::Create(TokenClass)->Invoke(Graph, IBlueprintNodeBinder::FBindingSet(), Location);
			if (UK2Node* K2Node = Cast<UK2Node>(Spawned))
			{
				HandleNodeSpawned(Blueprint, K2Node);
			}
			return Spawned;
		}

		UEdGraphNode* Created = nullptr;
		ForEachRegistryAction(Graph, Blueprint,
			[&](FBlueprintActionFilter& Filter, UObject* ActionObject, UBlueprintNodeSpawner* NodeSpawner)
		{
			/** Members create through their reference spelling only, never a palette id;
			 *  token-backed classes create through their token only (handled above); entry-head
			 *  actions create through their entry spellings, and skipping them here keeps the
			 *  delisted ids uncreatable too. */
			if (IsMemberAction(NodeSpawner) || NodeTokenForClass(NodeSpawner->NodeClass)
				|| IsEntryHeadAction(NodeSpawner))
			{
				return false;
			}
			FBlueprintActionInfo BlueprintAction(ActionObject, NodeSpawner);
			if (Filter.IsFiltered(BlueprintAction))
			{
				return false;
			}
			const FBlueprintActionUiSpec UiSpec =
				NodeSpawner->GetUiSpec(Filter.Context, BlueprintAction.GetBindings());
			if (!TypeId.Equals(NodeTypeId(UiSpec.Category, UiSpec.MenuName), ESearchCase::CaseSensitive))
			{
				return false;
			}
			UEdGraphNode* SpawnedNode = NodeSpawner->Invoke(Graph, BlueprintAction.GetBindings(), Location);
			if (UK2Node* K2Node = Cast<UK2Node>(SpawnedNode))
			{
				HandleNodeSpawned(Blueprint, K2Node);
			}
			Created = SpawnedNode;
			return Created != nullptr;
		});
		return Created;
	}

	FString FunctionTypeId(const UFunction& Function, UBlueprint* Blueprint)
	{
		return MemberSpelling(Function.GetOwnerClass(), FunctionSpelling(Function, Blueprint), Blueprint);
	}

	FString CreationNameForNode(UEdGraph* Graph, UBlueprint* Blueprint, UEdGraphNode* Node)
	{
		if (!Node)
		{
			return FString();
		}
		// Token-backed node kinds spell their class token; identity is the class itself.
		if (const FString* Token = NodeTokenForClass(Node->GetClass()))
		{
			return *Token;
		}

		/** Members always spell references: identity comes from the owner and the name, never from
		 *  palette registration. Variables spell theirs before reaching this function. An
		 *  unresolved reference falls through to the palette machinery below. */
		if (Blueprint != nullptr)
		{
			if (const UK2Node_CallFunction* CallNode = Cast<UK2Node_CallFunction>(Node))
			{
				// Message nodes spell the same reference; the message verb restores the node kind.
				if (const UFunction* Function = CallNode->GetTargetFunction())
				{
					// A parent call names the nearest ancestor implementation.
					return Node->IsA<UK2Node_CallParentFunction>()
						? BlueprintDsl::ParentMemberPrefix + FunctionSpelling(*Function, Blueprint)
						: MemberSpelling(Function->GetOwnerClass(), FunctionSpelling(*Function, Blueprint), Blueprint);
				}
			}
			else if (IsMemberDelegateNodeClass(Node->GetClass()->GetName()))
			{
				if (const FProperty* Property = CastChecked<UK2Node_BaseMCDelegate>(Node)->GetProperty())
				{
					return MemberSpelling(Property->GetOwnerClass(), Property->GetName(), Blueprint);
				}
			}
			else if (const UK2Node_MacroInstance* MacroNode = Cast<UK2Node_MacroInstance>(Node))
			{
				if (const UEdGraph* MacroGraph = MacroNode->GetMacroGraph())
				{
					return MacroSpelling(*MacroGraph, Blueprint);
				}
			}
			else if (const UK2Node_BaseAsyncTask* AsyncNode = Cast<UK2Node_BaseAsyncTask>(Node))
			{
				/** An async task node's identity is its factory function. Spell the reference only
				 *  when the registry binds that factory to this exact node class and to no other,
				 *  so creation reproduces the same node: the reference cannot carry the class, and
				 *  a factory bound to two node kinds would list one spelling and create either. */
				if (const UFunction* Factory = AsyncNode->GetFactoryFunction())
				{
					if (Factory->GetOwnerClass() && FactorySpawnerCount(Factory) == 1
						&& FindFactorySpawner(Factory, Node->GetClass()))
					{
						return MemberSpelling(Factory->GetOwnerClass(), FunctionSpelling(*Factory, Blueprint), Blueprint);
					}
				}
			}
			else if (const FBpTypeRefRow* Row = TypeRefRowFor(Node->GetClass()))
			{
				/** Type-reference rows spell the node's identity type; the verb or head restores
				 *  the node kind. Empty falls through to the palette machinery: an alias-headed or
				 *  ambiguous switch, or a struct class without a verb. */
				const FString Spelling = Row->FromNode(*Node);
				if (!Spelling.IsEmpty())
				{
					return Spelling;
				}
			}
			else if (const UK2Node_ComponentBoundEvent* BoundEventNode = Cast<UK2Node_ComponentBoundEvent>(Node))
			{
				/** A bound event spells its component property and the delegate it binds; the
				 *  (event ...) entry head restores it. A broken binding (stale component or
				 *  delegate name) no longer names real members and takes the title fallback. */
				const UClass* SelfClass = Blueprint->SkeletonGeneratedClass
					? Blueprint->SkeletonGeneratedClass.Get() : Blueprint->GeneratedClass.Get();
				if (BoundEventNode->GetTargetDelegateProperty() && SelfClass
					&& FindFProperty<FObjectProperty>(SelfClass, BoundEventNode->ComponentPropertyName))
				{
					return FString::Printf(TEXT("%s.%s.%s"), BlueprintDsl::SelfMemberOwner,
						*BoundEventNode->ComponentPropertyName.ToString(),
						*BoundEventNode->DelegatePropertyName.ToString());
				}
			}
			// Input event entries spell the node kind and its identity value from the family table.
			else if (const FString InputId = BlueprintDsl::InputEventTypeIdForNode(Node); !InputId.IsEmpty())
			{
				return InputId;
			}
			else if (Node->GetClass()->GetName().Equals(BlueprintDsl::EnhancedInputActionClassName, ESearchCase::CaseSensitive))
			{
				// The class lives in the EnhancedInput plugin; identity reads through reflection.
				if (const FObjectPropertyBase* ActionProperty =
					FindFProperty<FObjectPropertyBase>(Node->GetClass(), TEXT("InputAction")))
				{
					if (const UObject* Action = ActionProperty->GetObjectPropertyValue_InContainer(Node))
					{
						return BlueprintDsl::EventPrefix + BlueprintDsl::MemberOwnerSpelling(Action->GetPathName());
					}
				}
			}
			else if (!Node->IsA<UK2Node_CustomEvent>() && !Node->IsA<UK2Node_ActorBoundEvent>())
			{
				// Override events use the implemented function reference as their entry label.
				if (const UK2Node_Event* OverrideEventNode = Cast<UK2Node_Event>(Node))
				{
					if (const UFunction* Signature = OverrideEventNode->FindEventSignatureFunction())
					{
						if (Signature->GetOwnerClass())
						{
							const FString Spelling = MemberSpelling(Signature->GetOwnerClass(),
								FunctionSpelling(*Signature, Blueprint), Blueprint);
							/** A handler carries its own function name while its pins come from the
							 *  referenced function (a gameplay cue tag over BlueprintCustomHandler).
							 *  Both parts ride in the id; the entry head prints the name as its
							 *  label and the reference as :!signature. */
							const FName OwnName = OverrideEventNode->CustomFunctionName;
							return !OwnName.IsNone() && OwnName != Signature->GetFName()
								? BlueprintDsl::SignatureEventTypeId(Spelling, OwnName.ToString())
								: Spelling;
						}
					}
				}
			}
		}

		// Registration mutates the registry, so it has to happen before any lookup into it.
		EnsureOwnActionsRegistered(Blueprint);
		FBlueprintActionFilter Filter = MakeActionFilter(Graph, Blueprint);

		/**
		 * Use a single-line list title if no unique menu spawner matches. FullTitle may append
		 * a multiline "Target is X" subtitle, which cannot produce a recreatable type id.
		 */
		auto TitleCategoryFallback = [Node]() -> FString
		{
			const UK2Node* K2Node = Cast<UK2Node>(Node);
			const FText Category = K2Node ? K2Node->GetMenuCategory() : FText::GetEmpty();
			return NodeTypeId(Category, Node->GetNodeTitle(ENodeTitleType::ListView));
		};

		/**
		 * Promotable operators share one spawner per operator name across all typed variants
		 * (Add_VectorVector, Add_IntInt, ...), registered under the first variant's key only;
		 * look the spawner up by operation name instead.
		 */
		if (const UK2Node_PromotableOperator* OpNode = Cast<UK2Node_PromotableOperator>(Node))
		{
			if (UBlueprintFunctionNodeSpawner* Spawner = FTypePromotion::GetOperatorSpawner(OpNode->GetOperationName()))
			{
				FBlueprintActionInfo Info(Spawner->GetFunction(), Spawner);
				if (!Filter.IsFiltered(Info))
				{
					const FBlueprintActionUiSpec UiSpec = Spawner->GetUiSpec(Filter.Context, Info.GetBindings());
					return NodeTypeId(UiSpec.Category, UiSpec.MenuName);
				}
			}
			return TitleCategoryFallback();
		}

		/** Only unresolved calls and variables reach past the member spelling; the registry cannot
		 *  name them better than their title. */
		if (Cast<UK2Node_CallFunction>(Node) || Cast<UK2Node_Variable>(Node))
		{
			return TitleCategoryFallback();
		}
		UObject* LookupKey = nullptr;
		if (const UK2Node_BaseMCDelegate* DelegateNode = Cast<UK2Node_BaseMCDelegate>(Node))
		{
			// Delegate ops (Add/Remove/Clear/Call/Assign) register under the owning class.
			if (FProperty* DelegateProp = DelegateNode->GetProperty())
			{
				LookupKey = DelegateProp->GetOwnerClass();
			}
		}
		/** A component bound event with a live binding returned its member chain above; a broken
		 *  one names nothing the registry can key on, so it takes the title fallback. */
		else if (Node->IsA<UK2Node_ComponentBoundEvent>())
		{
		}
		// Actor-bound events register under the delegate property's owner.
		else if (const UK2Node_ActorBoundEvent* ActorBoundEventNode = Cast<UK2Node_ActorBoundEvent>(Node))
		{
			if (FMulticastDelegateProperty* DelegateProp = ActorBoundEventNode->GetTargetDelegateProperty())
			{
				LookupKey = DelegateProp->GetOwnerClass();
			}
		}
		else if (UK2Node_Event* EventNode = Cast<UK2Node_Event>(Node))
		{
			LookupKey = EventNode->FindEventSignatureFunction();
		}
		else if (const UK2Node_StructOperation* StructNode = Cast<UK2Node_StructOperation>(Node))
		{
			LookupKey = StructNode->StructType;
		}
		else
		{
			// Simple nodes (Branch, Sequence, casts, ...) register under their own class.
			LookupKey = Node->GetClass();
		}

		if (!LookupKey)
		{
			return TitleCategoryFallback();
		}

		const FBlueprintActionDatabase::FActionRegistry& ActionRegistry =
			FBlueprintActionDatabase::Get().GetAllActions();
		const FBlueprintActionDatabase::FActionList* ActionList = ActionRegistry.Find(FObjectKey(LookupKey));
		if (!ActionList)
		{
			return TitleCategoryFallback();
		}

		FString Result;
		for (const UBlueprintNodeSpawner* NodeSpawner : *ActionList)
		{
			if (NodeSpawner->NodeClass != Node->GetClass())
			{
				continue;
			}

			/**
			 * A class key may hold several spawners of the same NodeClass (one per delegate
			 * property, variable, or member function); match the one represented by this node.
			 */
			if (const UBlueprintDelegateNodeSpawner* DelegateSpawner = Cast<UBlueprintDelegateNodeSpawner>(NodeSpawner))
			{
				const UK2Node_BaseMCDelegate* DelegateNode = CastChecked<UK2Node_BaseMCDelegate>(Node);
				if (DelegateSpawner->GetDelegateProperty() != CastField<FMulticastDelegateProperty>(DelegateNode->GetProperty()))
				{
					continue;
				}
			}
			else if (const UBlueprintBoundEventNodeSpawner* BoundSpawner = Cast<UBlueprintBoundEventNodeSpawner>(NodeSpawner))
			{
				// Only actor bound events reach the registry; component bound events spell their member chain.
				const UK2Node_ActorBoundEvent* ActorBoundNode = Cast<UK2Node_ActorBoundEvent>(Node);
				if (!ActorBoundNode || BoundSpawner->GetEventDelegate() != ActorBoundNode->GetTargetDelegateProperty())
				{
					continue;
				}
			}
			FBlueprintActionInfo BlueprintAction(LookupKey, NodeSpawner);
			if (Filter.IsFiltered(BlueprintAction))
			{
				continue;
			}

			const FBlueprintActionUiSpec UiSpec = NodeSpawner->GetUiSpec(Filter.Context, BlueprintAction.GetBindings());
			FString Candidate = NodeTypeId(UiSpec.Category, UiSpec.MenuName);
			if (Result.IsEmpty())
			{
				Result = MoveTemp(Candidate);
			}
			else if (Result != Candidate)
			{
				/**
				 * Several distinct type ids under one key (e.g. input nodes registered under
				 * the class key): the title/category fallback is unique per entry.
				 */
				return TitleCategoryFallback();
			}
		}

		return Result.IsEmpty() ? TitleCategoryFallback() : Result;
	}

	// The palette cache

	namespace Palette
	{
		namespace
		{
			constexpr const TCHAR* EngineMacrosPath = TEXT("/Engine/EditorBlueprintResources/StandardMacros");

			struct FCacheEntry
			{
				int64 Fingerprint = 0;
				TArray<FString> TypeIds;
			};

			// Path keys avoid retaining graphs; structure signatures invalidate stale entries.
			TMap<FString, FCacheEntry> GGraphTypeIds;
			TOptional<TMap<FString, FString>> GMacros;

			// Prevents temporary palette probes from dirtying the asset.
			struct FPreservePackageDirty
			{
				UPackage* Package = nullptr;
				bool bWasDirty = false;
				explicit FPreservePackageDirty(const UBlueprint* Blueprint)
				{
					if (Blueprint)
					{
						Package = Blueprint->GetOutermost();
						bWasDirty = Package && Package->IsDirty();
					}
				}
				~FPreservePackageDirty()
				{
					if (Package)
					{
						Package->SetDirtyFlag(bWasDirty);
					}
				}
			};
		}

		const TMap<FString, FString>& GetMacros(UEdGraph* Graph, UBlueprint* Blueprint)
		{
			if (GMacros.IsSet())
			{
				return GMacros.GetValue();
			}
			GMacros.Emplace();
			/**
			 * Build the table by temporarily spawning each standard macro. Deriving the id from
			 * the resulting node guarantees that cached ids match live instances.
			 */
			UBlueprint* MacrosAsset = Cast<UBlueprint>(
				StaticLoadObject(UBlueprint::StaticClass(), nullptr, EngineMacrosPath));
			if (!MacrosAsset)
			{
				return GMacros.GetValue();
			}
			FPreservePackageDirty DirtyGuard(Blueprint);
			TArray<UEdGraph*> MacroGraphs;
			MacrosAsset->GetAllGraphs(MacroGraphs);
			for (UEdGraph* MacroGraph : MacroGraphs)
			{
				if (!MacroGraph || MacroGraph->HasAnyFlags(RF_Transient))
				{
					continue;
				}
				UBlueprintNodeSpawner* Spawner = UBlueprintNodeSpawner::Create(UK2Node_MacroInstance::StaticClass());
				Spawner->CustomizeNodeDelegate = UBlueprintNodeSpawner::FCustomizeNodeDelegate::CreateLambda(
					[MacroGraph](UEdGraphNode* NewNode, bool bIsTemplateNode)
					{
						CastChecked<UK2Node_MacroInstance>(NewNode)->SetMacroGraph(MacroGraph);
					});
				UK2Node_MacroInstance* Probe = Cast<UK2Node_MacroInstance>(Spawner->Invoke(Graph, {}, FVector2D::ZeroVector));
				if (!Probe)
				{
					continue;
				}
				GMacros->Add(CreationNameForNode(Graph, Blueprint, Probe), MacroGraph->GetPathName());
				FBlueprintEditorUtils::RemoveNode(Blueprint, Probe, /*bDontRecompile*/ true);
			}
			return GMacros.GetValue();
		}

		/** Hashes the structure that determines available actions: Blueprint ancestor signatures,
		 *  the first native ancestor, skeleton fields, and graph names. Ancestor signatures catch
		 *  relinks; graph names cover macros that are not reflected as fields. */
		int64 StructureSignature(const UBlueprint* Blueprint)
		{
			if (!Blueprint || !Blueprint->SkeletonGeneratedClass)
			{
				return 0;
			}
			const UClass* SkeletonClass = Blueprint->SkeletonGeneratedClass;
			uint32 Signature = 0;
			for (const UClass* Ancestor = Blueprint->ParentClass; Ancestor; Ancestor = Ancestor->GetSuperClass())
			{
				if (const UBlueprint* AncestorBlueprint = UBlueprint::GetBlueprintFromClass(Ancestor))
				{
					Signature = HashCombineFast(Signature, AncestorBlueprint->CrcLastCompiledSignature);
				}
				else
				{
					Signature = HashCombineFast(Signature, GetTypeHash(GetPathNameSafe(Ancestor)));
					break;
				}
			}
			for (TFieldIterator<FProperty> PropIt(SkeletonClass, EFieldIteratorFlags::ExcludeSuper); PropIt; ++PropIt)
			{
				Signature = HashCombineFast(Signature, GetTypeHash(PropIt->GetFName()));
			}
			for (TFieldIterator<UFunction> FuncIt(SkeletonClass, EFieldIteratorFlags::ExcludeSuper); FuncIt; ++FuncIt)
			{
				Signature = HashCombineFast(Signature, GetTypeHash(FuncIt->GetFName()));
			}
			TArray<UEdGraph*> Graphs;
			Blueprint->GetAllGraphs(Graphs);
			for (const UEdGraph* BlueprintGraph : Graphs)
			{
				if (BlueprintGraph && !BlueprintGraph->HasAnyFlags(RF_Transient))
				{
					Signature = HashCombineFast(Signature, GetTypeHash(BlueprintGraph->GetFName()));
				}
			}
			return static_cast<int64>(Signature);
		}

		const TArray<FString>& GetTypeIds(UEdGraph* Graph, UBlueprint* Blueprint)
		{
			const FString GraphKey = Graph->GetPathName();
			const int64 Fingerprint = StructureSignature(Blueprint);
			if (const FCacheEntry* Entry = GGraphTypeIds.Find(GraphKey))
			{
				if (Entry->Fingerprint == Fingerprint)
				{
					return Entry->TypeIds;
				}
				/**
				 * A structural change affects every graph of the Blueprint (a new variable
				 * adds getter/setter actions to all of them): drop them all.
				 */
				const FString BlueprintPathPrefix = Blueprint->GetPathName();
				for (auto It = GGraphTypeIds.CreateIterator(); It; ++It)
				{
					if (It.Key().StartsWith(BlueprintPathPrefix))
					{
						It.RemoveCurrent();
					}
				}
			}
			FCacheEntry Entry;
			Entry.Fingerprint = Fingerprint;
			{
				FPreservePackageDirty DirtyGuard(Blueprint);
				ListAvailableNodeTypes(Graph, Blueprint, Entry.TypeIds);
				// The palette lists loaded macro libraries' actions under the same reference spelling.
				for (const TPair<FString, FString>& Macro : GetMacros(Graph, Blueprint))
				{
					Entry.TypeIds.AddUnique(Macro.Key);
				}
			}
			return GGraphTypeIds.Add(GraphKey, MoveTemp(Entry)).TypeIds;
		}

		FString Canonicalize(UEdGraph* Graph, UBlueprint* Blueprint, const FString& TypeId)
		{
			for (const TPair<FString, FString>& Macro : GetMacros(Graph, Blueprint))
			{
				if (Macro.Key.Equals(TypeId, ESearchCase::IgnoreCase))
				{
					return Macro.Key;
				}
			}
			for (const FString& Candidate : GetTypeIds(Graph, Blueprint))
			{
				if (Candidate.Equals(TypeId, ESearchCase::IgnoreCase))
				{
					return Candidate;
				}
			}
			return TypeId;
		}

		void Filter(UEdGraph* Graph, UBlueprint* Blueprint, const FString& TypeIdFilter, TArray<FString>& Out)
		{
			for (const FString& Candidate : GetTypeIds(Graph, Blueprint))
			{
				if (Candidate.Contains(TypeIdFilter, ESearchCase::IgnoreCase))
				{
					Out.Add(Candidate);
				}
			}
		}
	}
}
