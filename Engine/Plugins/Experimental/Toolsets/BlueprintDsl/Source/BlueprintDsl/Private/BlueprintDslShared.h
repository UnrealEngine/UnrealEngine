// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BlueprintDslErrorCodes.h"
#include "BlueprintDslOps.h"
#include "GraphDsl/DslCommentHeader.h"
#include "GraphDsl/DslForm.h"
#include "GraphDsl/DslFormArgs.h"
#include "GraphDsl/DslMetaKeywords.h"
#include "GraphDsl/GraphDslLowerKit.h"

namespace UE::GraphDsl::BlueprintDsl
{
	/** The ':!' keywords this dialect owns. The core's keywords (:!pos, :!pinned) stay reachable
	 *  through this namespace. */
	namespace Meta
	{
		using namespace UE::GraphDsl::Meta;

		inline constexpr const TCHAR* EventToken = TEXT(":!event");
		inline constexpr const TCHAR* LabelToken = TEXT(":!label");
		inline constexpr const TCHAR* TypeToken = TEXT(":!type");
		inline constexpr const TCHAR* ValueTypeToken = TEXT(":!valuetype");
		inline constexpr const TCHAR* SignatureToken = TEXT(":!signature");
		inline constexpr const TCHAR* ViaToken = TEXT(":!via");

		TConstArrayView<FDslMetaKeywordDesc> Keywords();

		void AppendEvent(TArray<FDslForm>& Items, const FString& EventName);

		void AppendLabel(TArray<FDslForm>& Items, const FString& Label);

		// Appends the exec input a statement or goto enters when it is not the node's first one.
		void AppendVia(TArray<FDslForm>& Items, const FString& PinName);

		/** Appends the terminal (element) type a wildcard container node resolved to, so the type
		 * survives in text instead of following from the order the connections are replayed in. */
		void AppendTerminalType(TArray<FDslForm>& Items, const FString& TypeText);

		void AppendValueTerminalType(TArray<FDslForm>& Items, const FString& TypeText);

		/** Appends the reference to the function whose parameters an entry borrows, for an entry that
		 *  carries its own name (a handler named after the event it answers). */
		void AppendSignature(TArray<FDslForm>& Items, const FString& Spelling);
	}

	inline constexpr const TCHAR* ExecType = TEXT("Exec");
	inline constexpr const TCHAR* EventPrefix = TEXT("AddEvent|");
	inline constexpr const TCHAR* CustomEventPrefix = TEXT("AddEvent|Custom|");
	/** Custom events label themselves with their bare name; the marker survives only on a name
	 *  that would read as another entry kind (see NeedsCustomEventMarker). */
	inline constexpr const TCHAR* CustomEventMarker = TEXT("Custom|");
	/** Input event entries: the id names the node kind and its key, action, or axis, as in
	 *  Key|F5 or InputAxis|MoveForward (touch input has no identity value). */
	inline constexpr const TCHAR* InputKeyEventPrefix = TEXT("AddEvent|Key|");
	inline constexpr const TCHAR* InputActionEventPrefix = TEXT("AddEvent|InputAction|");
	inline constexpr const TCHAR* InputAxisEventPrefix = TEXT("AddEvent|InputAxis|");
	inline constexpr const TCHAR* InputAxisKeyEventPrefix = TEXT("AddEvent|InputAxisKey|");
	inline constexpr const TCHAR* InputVectorAxisEventPrefix = TEXT("AddEvent|InputVectorAxis|");
	inline constexpr const TCHAR* InputTouchEventType = TEXT("AddEvent|InputTouch");
	/** A handler event carries its own function name while its pins come from another function's
	 *  parameters (a gameplay cue tag handling GameplayCueInterface.BlueprintCustomHandler). Its
	 *  id holds both parts as AddEvent|Signature|<Owner.Member>|<Name>; the DSL label is <Name>
	 *  and the borrowed function travels beside it as the entry head's :!signature. The id is
	 *  internal: no other AddEvent| shape starts with a Signature| segment, because an event name
	 *  containing '|' keeps the Custom| marker. */
	inline constexpr const TCHAR* SignatureEventPrefix = TEXT("AddEvent|Signature|");

	FString SignatureEventTypeId(const FString& Spelling, const FString& Name);

	bool SplitSignatureEventId(const FString& TypeId, FString& OutSpelling, FString& OutName);
	/** Node tokens: '|' plus the node class name minus its K2Node_ prefix. The rule is general:
	 *  any node class the action registry backs with a plain class-keyed spawner spells and
	 *  creates through its token, so neither side touches menu strings. The constants below
	 *  name the tokens the dialect itself consumes (classification, lowering, fakes); the
	 *  registry-derived cache in the Kismet palette covers every qualifying class. */
	inline constexpr const TCHAR* ReturnNodeType = TEXT("|FunctionResult");
	inline constexpr const TCHAR* RerouteNodeType = TEXT("|Knot");
	inline constexpr const TCHAR* OutputDelegatePin = TEXT("OutputDelegate");

	inline constexpr const TCHAR* BranchType = TEXT("|IfThenElse");
	// Loop macros use their standard-library graph references.
	inline constexpr const TCHAR* ForLoopType = TEXT("/Engine/EditorBlueprintResources/StandardMacros.ForLoop");
	inline constexpr const TCHAR* ForEachLoopType = TEXT("/Engine/EditorBlueprintResources/StandardMacros.ForEachLoop");
	inline constexpr const TCHAR* WhileLoopType = TEXT("/Engine/EditorBlueprintResources/StandardMacros.WhileLoop");
	inline constexpr const TCHAR* SelectNodeType = TEXT("|Select");
	inline constexpr const TCHAR* SequenceType = TEXT("|ExecutionSequence");
	inline constexpr const TCHAR* MultiGateType = TEXT("|MultiGate");
	inline constexpr const TCHAR* MakeArrayType = TEXT("|MakeArray");
	inline constexpr const TCHAR* MakeSetType = TEXT("|MakeSet");
	inline constexpr const TCHAR* MakeMapType = TEXT("|MakeMap");
	inline constexpr const TCHAR* CreateDelegateType = TEXT("|CreateDelegate");
	inline constexpr const TCHAR* SwitchIntType = TEXT("|SwitchInteger");
	inline constexpr const TCHAR* SwitchStringType = TEXT("|SwitchString");
	inline constexpr const TCHAR* SwitchNameType = TEXT("|SwitchName");
	inline constexpr const TCHAR* SelfRefType = TEXT("|Self");
	inline constexpr const TCHAR* ForLoopBreakType = TEXT("/Engine/EditorBlueprintResources/StandardMacros.ForLoopWithBreak");
	inline constexpr const TCHAR* ForEachBreakType = TEXT("/Engine/EditorBlueprintResources/StandardMacros.ForEachLoopWithBreak");
	inline constexpr const TCHAR* NotBooleanType = TEXT("KismetMathLibrary.NOTBoolean");

	inline constexpr const TCHAR* PinThen = TEXT("then");
	inline constexpr const TCHAR* PinElse = TEXT("else");
	inline constexpr const TCHAR* PinLoopBody = TEXT("LoopBody");
	inline constexpr const TCHAR* PinCompleted = TEXT("Completed");
	inline constexpr const TCHAR* PinCondition = TEXT("Condition");
	inline constexpr const TCHAR* PinFirstIndex = TEXT("FirstIndex");
	inline constexpr const TCHAR* PinLastIndex = TEXT("LastIndex");
	inline constexpr const TCHAR* PinIndex = TEXT("Index");
	inline constexpr const TCHAR* PinArray = TEXT("Array");
	inline constexpr const TCHAR* PinArrayElement = TEXT("Array Element");
	inline constexpr const TCHAR* PinArrayIndex = TEXT("Array Index");

	/** Timelines and add-component nodes have no palette action. Their DSL heads identify
	 *  existing nodes, cleanup preserves them, and a missing match is an authoring error. */

	inline constexpr const TCHAR* TimelineClassName = TEXT("K2Node_Timeline");
	inline constexpr const TCHAR* AddComponentClassName = TEXT("K2Node_AddComponent");
	inline constexpr const TCHAR* SetFieldsInStructClassName = TEXT("K2Node_SetFieldsInStruct");

	inline constexpr const TCHAR* MakeArrayClassName = TEXT("K2Node_MakeArray");
	inline constexpr const TCHAR* MakeSetClassName = TEXT("K2Node_MakeSet");
	inline constexpr const TCHAR* MakeMapClassName = TEXT("K2Node_MakeMap");

	/** The container a Make node builds, or None for any other node. These three nodes take their
	 *  element type from the first connection they receive, which is what :!type has to override. */
	EBpContainerKind MakeContainerKindOfClass(const FString& NodeClass);

	/** True when a Make Map input pin holds a value rather than a key. Its inputs alternate
	 *  Key 0, Value 0, Key 1, ...; the engine assigns those names, so the name identifies the half
	 *  even for a pin split into members. */
	bool IsMapValuePinName(const FString& PinName);

	/** The terminal type a bare literal spells on a wildcard container pin (a quoted literal is a
	 *  String, a whole number an Integer, a decimal a double-precision Float, true/false a
	 *  Boolean), or null for a kind that spells none. Lowering types a literal-only half from
	 *  this; a read writes :!type on an unwired half exactly when no literal spells its type. */
	const TCHAR* LiteralTerminalType(EDslFormKind Kind);
	bool LiteralSpellsTerminalType(const FString& TypeText);

	/** Member-reference heads. "self.Member" names a member of this Blueprint's own chain and
	 *  resolves against the skeleton; "Owner.Member" names another class's member, where Owner is
	 *  a native class name (globally unique) or a /Package/Asset path for a Blueprint class. The
	 *  final '.' separates owner from member, so a member name may not contain one. Functions
	 *  spell their display name with spaces stripped; variables and dispatchers their exact
	 *  FName. Member references resolve on the named class directly, never through the palette. */
	inline constexpr const TCHAR* SelfMemberOwner = TEXT("self");
	inline constexpr const TCHAR* SelfMemberPrefix = TEXT("self.");
	/** "parent.Name" calls the nearest ancestor implementation, equivalent to Super::Name() in C++.
	 *  The function name follows self-member spelling. */
	inline constexpr const TCHAR* ParentMemberPrefix = TEXT("parent.");

	/** "local.Name" names a variable of the enclosing function graph (or, read-only, one of its
	 *  parameters); the exact name, no accessor prefix. Writes use the (set ...) statement verb. */
	inline constexpr const TCHAR* LocalMemberOwner = TEXT("local");
	inline constexpr const TCHAR* LocalMemberPrefix = TEXT("local.");

	bool IsMemberReferenceId(const FString& TypeId);

	bool SplitMemberReferenceId(const FString& TypeId, FString& OutOwner, FString& OutMember);

	/** The owner spelling for a class object path: a native /Script path spells its short class
	 *  name, a Blueprint class path spells its /Package/Asset (the _C object dropped). */
	FString MemberOwnerSpelling(const FString& ClassPath);

	/** The reference spelling for a live type object (class, struct, or enum). Like
	 *  MemberOwnerSpelling, except a native type whose short name another native type of the
	 *  same kind also bears keeps its full /Script/Module path, which resolution accepts and
	 *  the bare name refuses. */
	FString TypeSpelling(const UObject& Type);

	/** Native short names more than one native type of Kind's exact object kind bears (Kind is
	 *  UClass, UScriptStruct, or UEnum staticclass). Built once: native types cannot appear
	 *  after module load. */
	const TSet<FString>& DuplicatedNativeNames(const UClass& Kind);

	/** Owns this module's bindings on engine delegates. Bind with AddSPLambda so
	 *  RemoveEngineSubscriptions can unbind them all before the module unloads. */
	struct FEngineSubscriptionOwner : TSharedFromThis<FEngineSubscriptionOwner>
	{
	};
	const FEngineSubscriptionOwner* EngineSubscriptionOwner();
	void RemoveEngineSubscriptions();

	/** Visits every function a member reference on Scope can resolve: the class chain and each
	 *  chain class's implemented interfaces. Raise and lower share this so the display-collision
	 *  universe is identical on both sides. */
	void ForEachMemberFunction(const UClass* Scope, TFunctionRef<void(UFunction&)> Visit);

	/** The direct parent of each comment box, INDEX_NONE for a root. A registered box's parent
	 *  is the smallest registered set strictly containing its own (equal sizes break by path
	 *  name); a box with no registration takes the smallest strictly larger rectangle enclosing
	 *  its own. Raise and layout share this so a read nests boxes the way the write registered
	 *  them, whatever the rectangles came out as. */
	TArray<int32> CommentBoxParents(TConstArrayView<UEdGraphNode*> Boxes,
		TConstArrayView<TSet<const UEdGraphNode*>> Registered, TConstArrayView<FIntRect> Rects);

	inline constexpr const TCHAR* CallFunctionClassName = TEXT("K2Node_CallFunction");
	inline constexpr const TCHAR* MessageClassName = TEXT("K2Node_Message");
	inline constexpr const TCHAR* CallDelegateClassName = TEXT("K2Node_CallDelegate");
	inline constexpr const TCHAR* AddDelegateClassName = TEXT("K2Node_AddDelegate");
	inline constexpr const TCHAR* AssignDelegateClassName = TEXT("K2Node_AssignDelegate");
	inline constexpr const TCHAR* RemoveDelegateClassName = TEXT("K2Node_RemoveDelegate");
	inline constexpr const TCHAR* ClearDelegateClassName = TEXT("K2Node_ClearDelegate");
	inline constexpr const TCHAR* VariableGetClassName = TEXT("K2Node_VariableGet");
	inline constexpr const TCHAR* VariableSetClassName = TEXT("K2Node_VariableSet");
	inline constexpr const TCHAR* MakeStructClassName = TEXT("K2Node_MakeStruct");
	inline constexpr const TCHAR* BreakStructClassName = TEXT("K2Node_BreakStruct");
	inline constexpr const TCHAR* DynamicCastClassName = TEXT("K2Node_DynamicCast");
	inline constexpr const TCHAR* ClassDynamicCastClassName = TEXT("K2Node_ClassDynamicCast");
	inline constexpr const TCHAR* CastByteToEnumClassName = TEXT("K2Node_CastByteToEnum");
	inline constexpr const TCHAR* EnumLiteralClassName = TEXT("K2Node_EnumLiteral");
	inline constexpr const TCHAR* GetNumEnumEntriesClassName = TEXT("K2Node_GetNumEnumEntries");
	inline constexpr const TCHAR* ForEachElementInEnumClassName = TEXT("K2Node_ForEachElementInEnum");
	inline constexpr const TCHAR* GetClassDefaultsClassName = TEXT("K2Node_GetClassDefaults");
	inline constexpr const TCHAR* GetSubsystemClassName = TEXT("K2Node_GetSubsystem");
	inline constexpr const TCHAR* GetSubsystemFromPCClassName = TEXT("K2Node_GetSubsystemFromPC");
	inline constexpr const TCHAR* GetEngineSubsystemClassName = TEXT("K2Node_GetEngineSubsystem");
	inline constexpr const TCHAR* GetEditorSubsystemClassName = TEXT("K2Node_GetEditorSubsystem");
	inline constexpr const TCHAR* InputKeyClassName = TEXT("K2Node_InputKey");
	inline constexpr const TCHAR* InputActionClassName = TEXT("K2Node_InputAction");
	inline constexpr const TCHAR* InputAxisEventClassName = TEXT("K2Node_InputAxisEvent");
	inline constexpr const TCHAR* InputAxisKeyEventClassName = TEXT("K2Node_InputAxisKeyEvent");
	inline constexpr const TCHAR* InputVectorAxisEventClassName = TEXT("K2Node_InputVectorAxisEvent");
	inline constexpr const TCHAR* InputTouchClassName = TEXT("K2Node_InputTouch");
	/** Enhanced input's node class lives in the EnhancedInput plugin; this module reads and
	 *  creates it through the action registry and reflection, never a link dependency. */
	inline constexpr const TCHAR* EnhancedInputActionClassName = TEXT("K2Node_EnhancedInputAction");
	inline constexpr const TCHAR* InputActionAssetClassName = TEXT("InputAction");

	/** The verb wrapping a member-op, struct-op, or cast node ("add"/"remove"/"clear" for the
	 *  delegate ops, "set" for a variable write, "message" for an interface message call,
	 *  "make"/"break"/"setmembers" over a struct type, "cast"/"castclass" over a class), or null
	 *  for node classes that print as plain calls. The wrap applies in statement and expression
	 *  positions alike. AssignDelegate is an AddDelegate with an editor convenience fused on, so
	 *  it prints "add" and lowers back as a plain AddDelegate. */
	const TCHAR* StatementVerbForNodeClass(const FString& NodeClass);

	const EBpMemberOpKind* MemberVerbKind(const FString& Head);

	const TCHAR* MemberOpVerb(EBpMemberOpKind Kind);

	// The member-op kind a node class lowers and re-reads through; CallOrGet for plain calls.
	EBpMemberOpKind MemberOpKindForNodeClass(const FString& NodeClass);
	inline constexpr const TCHAR* TimelineAnchorPrefix = TEXT("Timeline|");
	inline constexpr const TCHAR* AddComponentAnchorPrefix = TEXT("AddComponent|");
	inline constexpr const TCHAR* TemplateNamePinName = TEXT("TemplateName");

	enum class EBpAnchorKind : uint8
	{
		None,
		Timeline,
		AddComponent,
	};

	EBpAnchorKind AnchorKindOfClass(const FString& NodeClass);

	EBpAnchorKind ParseAnchorHead(const FString& TypeId, FString& OutName);

	FString AnchorHead(EBpAnchorKind Kind, const FString& Name);

	FString AnchorNodeName(EBpAnchorKind Kind, const UEdGraphNode* Node);

	// Boxes with exactly this color omit the color tag; untagged headers keep this default.
	inline const FLinearColor BpDefaultCommentColor(0.15f, 0.15f, 0.15f, 0.5f);

	/** Whether K2 stores this struct's pin defaults in a format of its own (Vector, Vector3f,
	 *  Rotator, Transform, LinearColor) rather than as the struct's export text. The schema
	 *  validates those itself; the bridge in PinDefaultForm/PinValueFormText speaks them. */
	bool HasK2PinTextFormat(const UScriptStruct& Struct);

	/** The form a pin's stored default reads as: bool, number, string, or for a struct pin the
	 *  shared property codec's value form. Struct text the pin's type cannot parse sets OutError
	 *  and returns the placeholder; a caller with no way to fail treats that as a mismatch. */
	FDslForm PinDefaultForm(const FString& Value, const FString& TypeId, const FBpPinFacts& Facts, FString* OutError = nullptr);

	FDslForm InvertExpr(const FDslForm& Expr);

	// Inclusive LastIndex -> exclusive stop: an Int increments (4 -> 5), else (+ e 1).
	FDslForm IncrementExpr(const FDslForm& Expr);

	FString SanitizePinName(const FString& Name, const TCHAR* Default = TEXT("tmp"));

	const TArray<FString>& SupportedMetaKeywords();

	/** The ':!' keywords an entry head takes. Only :!signature, and only here: it selects the
	 *  entry kind, so the core table refuses it anywhere else instead of dropping it. */
	const TArray<FString>& EntryMetaKeywords();

	// The default exec input a plain wire or (goto ...) without a pin argument enters.
	int32 FirstExecInputIndex(const FBlueprintDslNodeInfo& Info);

	// Real node calls without the create-delegate op accept everything but :!event.
	const TArray<FString>& CallMetaKeywords();

	// Expression shorthand accepts only advisory metadata (:!pos, :!pinned).
	const TArray<FString>& SugarMetaKeywords();

	// Table lookups are case-sensitive; FString-keyed maps are not.
	struct FBpBinOpDesc
	{
		const TCHAR* Op;
		const TCHAR* GenericTypeId;

		/** The engine's type-promotion operation name, empty for an operator with no promotable
		 *  form. A promotable operator node reports this name rather than a creatable type id, so
		 *  it is how a read recovers GenericTypeId from such a node. */
		const TCHAR* PromotionOp = TEXT("");
		// When a token has several rows, the operand category this row's overload serves.
		EBpPinCategory Overload = EBpPinCategory::Unknown;
	};
	TConstArrayView<FBpBinOpDesc> BinOpDescs();

	/** Whether an operator token compares. A comparison takes exactly two operands, and a third
	 *  input on its node is the tolerance; every other operator takes each input as an operand. */
	bool IsComparisonOp(const FString& Op);

	// The node type an operator lowers to for operands of these categories.
	FString BinOpTypeId(const FString& Op, TConstArrayView<EBpPinCategory> Operands);

	// One '.attr' component access: the attribute and the Break call that reads it.
	struct FBpComponentAttrDesc
	{
		const TCHAR* Attr;
		const TCHAR* BreakTypeId;
		const TCHAR* PinName;
	};
	TConstArrayView<FBpComponentAttrDesc> ComponentAttrDescs();

	// Binop node type id -> DSL operator token, or null when the type is not a binop.
	const FString* FindOpForTypeId(const FString& TypeId);

	// DSL operator token -> generic promotable node type, or null.
	const FString* GenericTypeIdForOp(const FString& Op);

	bool IsSubtractTypeId(const FString& TypeId);

	bool IsMakeLiteralType(const FString& TypeId);

	// Full switch node type id -> short alias ("int", "string", "name"), or null.
	const FString* FindSwitchAlias(const FString& TypeId);

	// Short switch alias -> fixed node token, or null for any other head.
	const FString* SwitchTypeIdForAlias(const FString& Alias);

	/** True for the fixed node tokens above (and the parent-call token): '|'-led ids that name
	 *  a node class directly. Any other '|'-led id is a dead identity a raise reports. */
	bool IsFixedNodeTypeId(const FString& TypeId);

	// Every fixed node token, for alignment checks against the palette's creation rows.
	TConstArrayView<const TCHAR* const> FixedNodeTypeIds();

	// The node class name a '|'-led token stands for: "K2Node_" plus the token's name.
	FString NodeClassForFixedTypeId(const FString& TypeId);

	/** Whether NodeClass genuinely backs the token TypeId. A dead call's title fallback can
	 *  spell a token's exact text (a deleted function named "Select"), so a real class must
	 *  match the token's derivation exactly; the fake ops' plain EdGraphNode sentinel vouches
	 *  for the dialect's own token list and nothing else. */
	bool NodeClassVouchesForFixedTypeId(const FString& NodeClass, const FString& TypeId);

	// Whether Info is genuinely the fixed node kind Token names.
	bool NodeIsFixedKind(const FBlueprintDslNodeInfo& Info, const TCHAR* Token);

	// (Break-node type id, output pin name) -> component attribute name, or null.
	const FString* FindComponentAttr(const FString& TypeId, const FString& PinName);

	/** Whether Name spells a component-access attribute ('.x'-style; case-sensitive). The
	 *  general '(.Pin call)' selection must not collide with the component table's dispatch. */
	bool IsComponentAttrName(const FString& Name);

	TArray<const FBlueprintDslPinInfo*> DataIns(const FBlueprintDslNodeInfo& Info);

	TArray<const FBlueprintDslPinInfo*> DataOuts(const FBlueprintDslNodeInfo& Info);

	// An unwired, unvalued target pin that the node reads as the graph's own self.
	bool IsImplicitSelf(const FBlueprintDslPinInfo& Pin);

	/** The case key a Select option pin spells in (select `Type` value :`Case` result ...): false and
	 *  true by position for a bool index, the number of an "Option N" pin, an enum entry's own name. */
	FString SelectCaseKey(const FString& OptionPinName, int32 OptionIndex, bool bBoolIndex);

	// A Select's Index pin, with the option pins in OutValuePins.
	const FBlueprintDslPinInfo* SplitSelectPins(const TArray<const FBlueprintDslPinInfo*>& Ins, TArray<const FBlueprintDslPinInfo*>& OutValuePins);

	bool IsEntryNode(const FBlueprintDslNodeInfo& Info);

	/** An entry node's DSL label from its type id: the AddEvent| remainder (a custom event's
	 *  bare name unless it needs the marker), else the last '|' segment. */
	FString EntryLabelFor(const FString& TypeId);

	/** Whether a custom event's name must keep the Custom| marker in its label: bare, it would
	 *  read as another entry kind. '.' spells a member reference, '|' an input family or a
	 *  marker, '/' an asset path or a scope separator, and "InputTouch" is the one bare input
	 *  id. The editor forbids only '.' in these names, so the rest are legal and must survive. */
	bool NeedsCustomEventMarker(const FString& Name);

	// The event function name a label addresses: the label minus a leading Custom| marker.
	FString CustomEventFuncNameForLabel(const FString& Label);

	bool IsExecPin(const FBlueprintDslPinInfo& Pin);

	FString NodeSchemaText(const FBlueprintDslNodeInfo& Info);

	/** Path order with digit runs compared numerically, so Node_10 follows Node_9 (object
	 *  names auto-number without zero padding). Numerically equal runs order by digit count,
	 *  keeping the order total. */
	bool NumericPathLess(const FString& A, const FString& B);

	// Unreadable nodes terminate undirected reachability along that path.
	TSet<const UEdGraphNode*> UndirectedReachableNodes(const UEdGraphNode* Start,
		TFunctionRef<FBlueprintDslNodeInfo(const UEdGraphNode*)> InfoFor);

	// Geometry fallback when runtime comment-box membership is unavailable.
	TArray<UEdGraphNode*> NodesInBoxRect(const UEdGraphNode* Box, TArrayView<UEdGraphNode* const> Nodes,
		TFunctionRef<bool(const UEdGraphNode*)> IsCommentBox);

	FString FormatLiteral(const FDslForm& Form);

	/** Whether one pin holds an object, class, soft, or interface reference: its empty default
	 *  reads as "" and its text may carry an obj:, class:, or soft: prefix. */
	bool IsReferencePin(const FBpPinFacts& Facts);

	/** The pin text a reference pin takes from literal text: null clears it and an obj:, class:,
	 *  or soft: prefix strips. Unset for a non-reference pin or text that is neither (the caller
	 *  applies it as written), and unset with OutError for "", which has no meaning on a
	 *  reference pin. */
	TOptional<FString> ReferencePinText(const FBpPinFacts& Facts, const FString& Text, FString& OutError);

	bool IsPinValueForm(const FDslForm& Form);

	bool IsStaleForm(const FDslForm& Form);

	// A list-like form that evaluation turns into a node and output connection.
	inline bool IsExprForm(const FDslForm& Form)
	{
		return IsListLike(Form) && !IsPinValueForm(Form) && !IsStaleForm(Form);
	}

	/** Render a tuple or (struct ...) form as the pin's default text through the shared property
	 *  codec. Facts supplies the struct type; TypeId only names the pin in error text. */
	bool PinValueFormText(const FDslForm& Form, const FBpPinFacts& Facts, const FString& TypeId,
		FString& OutText, FString& OutError);
}
