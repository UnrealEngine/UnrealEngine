// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ControlRigNodeKnowledgeProvider.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Array.h"
#include "ControlRigSchema.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "KnowledgeBaseRegistry.h"
#include "Modules/ModuleManager.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "RigVMCore/RigVMDispatchFactory.h"
#include "RigVMCore/RigVMExecuteContext.h"
#include "RigVMCore/RigVMFunction.h"
#include "RigVMCore/RigVMGraphFunctionDefinition.h"
#include "RigVMCore/RigVMGraphFunctionIdentifier.h"
#include "RigVMCore/RigVMRegistry.h"
#include "RigVMCore/RigVMStruct.h"
#include "RigVMCore/RigVMTemplate.h"
#include "RigVMCore/RigVMTypeIndex.h"
#include "RigVMModel/RigVMBuildData.h"
#include "RigVMModel/RigVMSchema.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Types/KnowledgeBaseEntry.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "Units/RigUnitContext.h"

using UE::KnowledgeBase::FKnowledgeBaseEntry;

namespace UE::ControlRigKnowledgeBase::Private
{
	const FString NodeTag(TEXT("rigvm-node"));

	/** The tag URigVMBuildData::RegisterPublicFunctionsFromAsset reads; the property it comes from is protected. */
	const FLazyName PublicGraphFunctionsTagName(TEXT("PublicGraphFunctions"));

	/** Condensed: the whitespace of a pretty print would be indexed with the content. */
	FString JsonObjectToString(const TSharedRef<FJsonObject>& Object)
	{
		FString Result;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Result);
		FJsonSerializer::Serialize(Object, Writer);
		return Result;
	}

	struct FLayerDefinition
	{
		const UScriptStruct* ContextStruct = nullptr;
		const TCHAR* Name = nullptr;
	};

	/**
	 * Returns the layer a context is at or under, or empty for one outside the table. Empty rather than the
	 * base layer: "cannot place this" and "this is core" are different claims. An intermediate context added
	 * later (the animation split) goes above the base it derives from, since the first match wins.
	 */
	FString GetLayerForExecuteContext(const UScriptStruct* InExecuteContextStruct)
	{
		if (!InExecuteContextStruct)
		{
			return FString();
		}

		// Function-local: StaticStruct() on another module's type is not safe during static initialisation.
		static const TArray<FLayerDefinition, TInlineAllocator<2>> LayerDefinitions = {
			FLayerDefinition{ FControlRigExecuteContext::StaticStruct(), TEXT("controlrig") },
			FLayerDefinition{ FRigVMExecuteContext::StaticStruct(), TEXT("rigvm-core") },
		};

		for (const FLayerDefinition& Definition : LayerDefinitions)
		{
			if (Definition.ContextStruct && InExecuteContextStruct->IsChildOf(Definition.ContextStruct))
			{
				return Definition.Name;
			}
		}

		return FString();
	}

	/**
	 * The schema's own rule, applied on top of URigVMSchema::Supports*: those test execute arguments only, so
	 * a pure dispatch declared for another host passes them and is refused only at resolve time.
	 */
	bool IsExecuteContextPlaceable(const UScriptStruct* InSchemaContext, const UScriptStruct* InNodeContext)
	{
		return !InSchemaContext || !InNodeContext || InSchemaContext->IsChildOf(InNodeContext);
	}

	/** A standalone rig's controller refuses these, so a writer needs to know before placing one. */
	void DescribeModuleOnly(const UScriptStruct* Struct, const TSharedRef<FJsonObject>& Body, TArray<FString>& Tags)
	{
		if (UControlRigSchema::IsModuleOnlyUnitStruct(Struct))
		{
			Body->SetBoolField(TEXT("moduleOnly"), true);
			Tags.AddUnique(TEXT("module-only"));
		}
	}

	/** Prefixed tag: category segments are already bare lowercase tags, so "animation" would be ambiguous. */
	void DescribeLayer(const UScriptStruct* InExecuteContextStruct, const TSharedRef<FJsonObject>& Body, TArray<FString>& Tags)
	{
		const FString Layer = GetLayerForExecuteContext(InExecuteContextStruct);
		if (Layer.IsEmpty())
		{
			return;
		}

		Body->SetStringField(TEXT("layer"), Layer);
		Tags.AddUnique(FString::Printf(TEXT("layer:%s"), *Layer));
	}

	FString PinDirectionToString(const ERigVMPinDirection InDirection)
	{
		switch (InDirection)
		{
		case ERigVMPinDirection::Input:   return TEXT("input");
		case ERigVMPinDirection::Output:  return TEXT("output");
		case ERigVMPinDirection::IO:      return TEXT("io");
		case ERigVMPinDirection::Visible: return TEXT("visible");
		case ERigVMPinDirection::Hidden:  return TEXT("hidden");
		default:                          return TEXT("invalid");
		}
	}

	/**
	 * From the property metadata, not FRigVMFunctionArgument::Direction: UHT emits every generated argument
	 * as Input regardless of the UPROPERTY marker. Empty when there is none, so callers omit the field.
	 */
	FString GetPinDirectionFromProperty(const FProperty* Property)
	{
#if WITH_EDITOR
		if (!Property)
		{
			return FString();
		}

		const bool bIsInput = Property->HasMetaData(FRigVMStruct::InputMetaName);
		const bool bIsOutput = Property->HasMetaData(FRigVMStruct::OutputMetaName);

		if (bIsInput && bIsOutput)
		{
			return TEXT("io");
		}
		if (bIsOutput)
		{
			return TEXT("output");
		}
		if (bIsInput)
		{
			return TEXT("input");
		}
		if (Property->HasMetaData(FRigVMStruct::VisibleMetaName))
		{
			return TEXT("visible");
		}
		if (Property->HasMetaData(FRigVMStruct::HiddenMetaName))
		{
			return TEXT("hidden");
		}
#endif
		return FString();
	}

	FString GetPinDirectionFromProperty(const UScriptStruct* Struct, const TCHAR* ArgumentName)
	{
		return Struct && ArgumentName ? GetPinDirectionFromProperty(Struct->FindPropertyByName(FName(ArgumentName))) : FString();
	}

	struct FExecutePin
	{
		FString Name;
		FString Direction;
	};

	/**
	 * Every execute pin, base struct first, so the chaining pin precedes a loop's Completed. A template lists
	 * no execute argument, so this is the only report of them. Found by property type rather than base class,
	 * because FRigVMStructMutable and FRigUnitMutable each declare their own and neither derives from the other.
	 */
	TArray<FExecutePin, TInlineAllocator<4>> GetExecutePins(const UScriptStruct* InStruct)
	{
		TArray<const UStruct*, TInlineAllocator<4>> BaseFirst;
		for (const UStruct* Struct = InStruct; Struct; Struct = Struct->GetSuperStruct())
		{
			BaseFirst.Insert(Struct, 0);
		}

		TArray<FExecutePin, TInlineAllocator<4>> Pins;
		for (const UStruct* Struct : BaseFirst)
		{
			for (TFieldIterator<FStructProperty> It(Struct, EFieldIterationFlags::None); It; ++It)
			{
				if (It->Struct && It->Struct->IsChildOf(FRigVMExecutePin::StaticStruct()))
				{
					Pins.Add(FExecutePin{ It->GetName(), GetPinDirectionFromProperty(*It) });
				}
			}
		}

		return Pins;
	}

	TSharedRef<FJsonObject> MakeExecuteArgumentObject(const FString& Name, const FString& Direction)
	{
		const TSharedRef<FJsonObject> ExecuteObject = MakeShared<FJsonObject>();
		ExecuteObject->SetStringField(TEXT("name"), Name);
		if (!Direction.IsEmpty())
		{
			ExecuteObject->SetStringField(TEXT("direction"), Direction);
		}
		ExecuteObject->SetBoolField(TEXT("isExecute"), true);
		return ExecuteObject;
	}

	FString GetStructMetadata(const UScriptStruct* Struct, const FLazyName& Key)
	{
#if WITH_EDITOR
		if (Struct)
		{
			FString Value;
			if (Struct->GetStringMetaDataHierarchical(Key, &Value))
			{
				return Value;
			}
		}
#endif
		return FString();
	}

	/** Hierarchical, as URigVMUnitNode and URigVMDispatchNode resolve the Deprecated marker. */
	bool HasStructMetadata(const UScriptStruct* Struct, const FLazyName& Key)
	{
#if WITH_EDITOR
		return Struct && Struct->HasMetaDataHierarchical(Key) != nullptr;
#else
		return false;
#endif
	}

	bool IsStructDeprecated(const UScriptStruct* Struct)
	{
		return HasStructMetadata(Struct, FRigVMStruct::DeprecatedMetaName);
	}

	/**
	 * FTS5 treats "For_Each" and "ArrayIterator" as single tokens, so the words are put in the index by
	 * splitting on underscores, camel-case boundaries and digit runs. An acronym run stays together until a
	 * lower-case letter follows: "FRigVMFunction" becomes "FRig VMFunction", which is good enough to match.
	 */
	FString SplitIdentifierIntoWords(const FString& InIdentifier)
	{
		FString Result;
		Result.Reserve(InIdentifier.Len() + 8);

		for (int32 Index = 0; Index < InIdentifier.Len(); ++Index)
		{
			const TCHAR Character = InIdentifier[Index];

			if (Character == TEXT('_') || Character == TEXT(' '))
			{
				if (!Result.IsEmpty() && !Result.EndsWith(TEXT(" "), ESearchCase::CaseSensitive))
				{
					Result.AppendChar(TEXT(' '));
				}
				continue;
			}

			if (Index > 0 && !Result.IsEmpty() && !Result.EndsWith(TEXT(" "), ESearchCase::CaseSensitive))
			{
				const TCHAR Previous = InIdentifier[Index - 1];
				const bool bEndsLowerRun = FChar::IsUpper(Character) && !FChar::IsUpper(Previous);
				const bool bEndsAcronym = FChar::IsUpper(Character) && FChar::IsUpper(Previous)
					&& Index + 1 < InIdentifier.Len() && FChar::IsLower(InIdentifier[Index + 1]);
				const bool bStartsDigits = FChar::IsDigit(Character) && !FChar::IsDigit(Previous);

				if (bEndsLowerRun || bEndsAcronym || bStartsDigits)
				{
					Result.AppendChar(TEXT(' '));
				}
			}

			Result.AppendChar(Character);
		}

		return Result.TrimStartAndEnd();
	}

	/**
	 * Where display metadata lives: the permutation struct for a unit node, the factory's struct for a
	 * dispatch, whose permutations carry no struct at all. Reading only the permutation left every dispatch
	 * with no display name, category or keywords.
	 */
	struct FEntryDisplaySource
	{
		const UScriptStruct* PermutationStruct = nullptr;
		const FRigVMDispatchFactory* Factory = nullptr;

		const UScriptStruct* MetadataStruct() const
		{
			if (PermutationStruct)
			{
				return PermutationStruct;
			}

			return Factory ? Factory->GetScriptStruct() : nullptr;
		}

		bool IsValid() const
		{
			return MetadataStruct() != nullptr;
		}

		FString GetDisplayName() const
		{
			return GetStructMetadata(MetadataStruct(), FRigVMStruct::DisplayNameMetaName);
		}

		/** Through the factory when there is one: GetCategory and GetKeywords are virtual, so a factory may override its struct's metadata. */
		FString GetCategory() const
		{
#if WITH_EDITOR
			if (!PermutationStruct && Factory)
			{
				return Factory->GetCategory();
			}
#endif
			return GetStructMetadata(MetadataStruct(), FRigVMStruct::CategoryMetaName);
		}

		FString GetKeywords() const
		{
#if WITH_EDITOR
			if (!PermutationStruct && Factory)
			{
				return Factory->GetKeywords();
			}
#endif
			return GetStructMetadata(MetadataStruct(), FRigVMStruct::KeywordsMetaName);
		}

		/** Asked of the same struct the metadata comes from, so the build filter and the tag cannot disagree. */
		bool IsDeprecated() const
		{
			return IsStructDeprecated(MetadataStruct());
		}
	};

	/** How many concrete types an argument may spell out before it is described by category instead. */
	constexpr int32 MaxEnumeratedTypes = 24;

	FString TypeCategoryToString(const FRigVMTemplateArgument::ETypeCategory InCategory)
	{
		switch (InCategory)
		{
		case FRigVMTemplateArgument::ETypeCategory_Execute:                     return TEXT("execute");
		case FRigVMTemplateArgument::ETypeCategory_SingleAnyValue:              return TEXT("any single value");
		case FRigVMTemplateArgument::ETypeCategory_ArrayAnyValue:               return TEXT("any array");
		case FRigVMTemplateArgument::ETypeCategory_ArrayArrayAnyValue:          return TEXT("any array of arrays");
		case FRigVMTemplateArgument::ETypeCategory_SingleSimpleValue:           return TEXT("any simple value");
		case FRigVMTemplateArgument::ETypeCategory_ArraySimpleValue:            return TEXT("any array of simple values");
		case FRigVMTemplateArgument::ETypeCategory_ArrayArraySimpleValue:       return TEXT("any array of arrays of simple values");
		case FRigVMTemplateArgument::ETypeCategory_SingleMathStructValue:       return TEXT("any math struct");
		case FRigVMTemplateArgument::ETypeCategory_ArrayMathStructValue:        return TEXT("any array of math structs");
		case FRigVMTemplateArgument::ETypeCategory_ArrayArrayMathStructValue:   return TEXT("any array of arrays of math structs");
		case FRigVMTemplateArgument::ETypeCategory_SingleScriptStructValue:     return TEXT("any struct");
		case FRigVMTemplateArgument::ETypeCategory_ArrayScriptStructValue:      return TEXT("any array of structs");
		case FRigVMTemplateArgument::ETypeCategory_ArrayArrayScriptStructValue: return TEXT("any array of arrays of structs");
		case FRigVMTemplateArgument::ETypeCategory_SingleEnumValue:             return TEXT("any enum");
		case FRigVMTemplateArgument::ETypeCategory_ArrayEnumValue:              return TEXT("any array of enums");
		case FRigVMTemplateArgument::ETypeCategory_ArrayArrayEnumValue:         return TEXT("any array of arrays of enums");
		case FRigVMTemplateArgument::ETypeCategory_SingleObjectValue:           return TEXT("any object");
		case FRigVMTemplateArgument::ETypeCategory_ArrayObjectValue:            return TEXT("any array of objects");
		case FRigVMTemplateArgument::ETypeCategory_ArrayArrayObjectValue:       return TEXT("any array of arrays of objects");
		default:                                                               return TEXT("unknown");
		}
	}

	/** A wildcard argument accepts thousands of types; listing them made one entry 300KB. The category says the same thing. */
	void DescribeArgumentTypes(
		const FRigVMTemplateArgument& InArgument,
		const TSharedRef<FJsonObject>& ArgumentObject,
		const FRigVMRegistryHandle& Registry)
	{
		// Distinct indices, not GetNumTypes_NoLock, which counts permutations for an argument without categories;
		// the strings are built only for the few that are listed, since this runs under the registry read lock.
		const TArray<TRigVMTypeIndex> TypeIndices = InArgument.GetSupportedTypeIndices_NoLock(TArray<int32>(), Registry);

		if (TypeIndices.Num() <= MaxEnumeratedTypes)
		{
			TArray<TSharedPtr<FJsonValue>> Types;
			for (const FString& TypeString : InArgument.GetSupportedTypeStrings_NoLock(TArray<int32>(), Registry))
			{
				Types.Add(MakeShared<FJsonValueString>(TypeString));
			}
			ArgumentObject->SetArrayField(TEXT("types"), Types);
			return;
		}

		ArgumentObject->SetNumberField(TEXT("typeCount"), TypeIndices.Num());

		TArray<TSharedPtr<FJsonValue>> Categories;
		for (const FRigVMTemplateArgument::ETypeCategory Category : InArgument.GetTypeCategories())
		{
			Categories.Add(MakeShared<FJsonValueString>(TypeCategoryToString(Category)));
		}

		if (!Categories.IsEmpty())
		{
			ArgumentObject->SetArrayField(TEXT("typeCategories"), Categories);
		}
	}

	/**
	 * A loop's body is linked from the same pin that drives the node, and the two loop nodes name that pin
	 * differently, so the block list is the one place a writer can learn where the body goes.
	 */
	void DescribeControlFlow(
		const TArray<FName>& Blocks,
		TFunctionRef<bool(const FName&)> IsSliced,
		const TSharedRef<FJsonObject>& Body,
		TArray<FString>& Tags)
	{
		if (Blocks.IsEmpty())
		{
			return;
		}

		TArray<TSharedPtr<FJsonValue>> BlockValues;
		TArray<TSharedPtr<FJsonValue>> SlicedValues;
		for (const FName& Block : Blocks)
		{
			BlockValues.Add(MakeShared<FJsonValueString>(Block.ToString()));
			if (IsSliced(Block))
			{
				SlicedValues.Add(MakeShared<FJsonValueString>(Block.ToString()));
			}
		}

		const TSharedRef<FJsonObject> ControlFlow = MakeShared<FJsonObject>();
		ControlFlow->SetArrayField(TEXT("blocks"), BlockValues);
		if (!SlicedValues.IsEmpty())
		{
			ControlFlow->SetArrayField(TEXT("sliced"), SlicedValues);
		}
		ControlFlow->SetStringField(TEXT("note"), TEXT(
			"Each block names a pin that begins a run of execution. A sliced block runs once per iteration and "
			"is the loop body -- link the nodes it should run to that pin, which is the same pin that drives "
			"this node rather than a separate output. An unsliced block runs once when the loop is done. The "
			"hidden BlockToRun pin is internal and cannot be linked."));

		Body->SetObjectField(TEXT("controlFlow"), ControlFlow);

		Tags.AddUnique(TEXT("control-flow"));
		if (!SlicedValues.IsEmpty())
		{
			Tags.AddUnique(TEXT("loop"));
		}
	}

	void DescribeDispatchControlFlow(const FRigVMDispatchFactory& Factory, const TSharedRef<FJsonObject>& Body, TArray<FString>& Tags)
	{
#if WITH_EDITORONLY_DATA
		const FRigVMDispatchContext DispatchContext;
		DescribeControlFlow(
			Factory.GetControlFlowBlocks(DispatchContext, FRigVMTemplateTypeMap()),
			[&Factory](const FName& Block) { return Factory.IsControlFlowBlockSliced(Block); },
			Body,
			Tags);
#endif
	}

	/** FRigVMStruct's block accessors are instance methods, so an instance is built, as the editor's unit node does. */
	void DescribeUnitControlFlow(const UScriptStruct* Struct, const TSharedRef<FJsonObject>& Body, TArray<FString>& Tags)
	{
#if WITH_EDITORONLY_DATA
		if (!Struct || !Struct->IsChildOf(FRigVMStruct::StaticStruct()))
		{
			return;
		}

		const FStructOnScope Instance(Struct);
		const FRigVMStruct* Unit = reinterpret_cast<const FRigVMStruct*>(Instance.GetStructMemory());
		DescribeControlFlow(
			Unit->GetControlFlowBlocks(),
			[Unit](const FName& Block) { return Unit->IsControlFlowBlockSliced(Block); },
			Body,
			Tags);
#endif
	}

	/**
	 * The factory is looked up by name: FRigVMTemplate::GetDispatchFactory_NoLock is not exported and the
	 * exported GetDispatchFactory() takes a second read lock inside the one already held.
	 */
	FEntryDisplaySource MakeTemplateDisplaySource(const FRigVMTemplate& Template, const FRigVMRegistryHandle& Registry)
	{
		const FRigVMFunction* Primary = Template.GetPrimaryPermutation_NoLock(Registry);
		const UScriptStruct* Struct = Primary ? Primary->Struct : nullptr;

		if (Struct || !Template.UsesDispatch())
		{
			return FEntryDisplaySource{ Struct, nullptr };
		}

		const FString Notation = Template.GetNotation().ToString();

		int32 ParenIndex = INDEX_NONE;
		const FString FactoryName = Notation.FindChar(TEXT('('), ParenIndex)
			? Notation.Left(ParenIndex)
			: Notation;

		return FEntryDisplaySource{ nullptr, Registry->FindDispatchFactory_NoLock(*FactoryName) };
	}

	void DescribeDisplaySource(const FEntryDisplaySource& Source, const TSharedRef<FJsonObject>& Body, TArray<FString>& Tags)
	{
		if (!Source.IsValid())
		{
			return;
		}

		if (Source.PermutationStruct)
		{
			Body->SetStringField(TEXT("struct"), Source.PermutationStruct->GetStructCPPName());
		}
		else if (const UScriptStruct* FactoryStruct = Source.MetadataStruct())
		{
			// Not "struct": a dispatch is addressed by notation, and a document naming the factory struct as a type would be refused.
			Body->SetStringField(TEXT("factoryStruct"), FactoryStruct->GetStructCPPName());
		}

		const FString DisplayName = Source.GetDisplayName();
		if (!DisplayName.IsEmpty())
		{
			Body->SetStringField(TEXT("displayName"), DisplayName);
		}

		const FString Category = Source.GetCategory();
		if (!Category.IsEmpty())
		{
			Body->SetStringField(TEXT("category"), Category);

			TArray<FString> Segments;
			Category.ParseIntoArray(Segments, TEXT("|"), true);
			for (const FString& Segment : Segments)
			{
				Tags.AddUnique(Segment.ToLower());
			}
		}

		const FString Keywords = Source.GetKeywords();
		if (!Keywords.IsEmpty())
		{
			Body->SetStringField(TEXT("keywords"), Keywords);

			TArray<FString> Words;
			Keywords.ParseIntoArray(Words, TEXT(","), true);
			for (const FString& Word : Words)
			{
				const FString Trimmed = Word.TrimStartAndEnd().ToLower();
				if (!Trimmed.IsEmpty())
				{
					Tags.AddUnique(Trimmed);
				}
			}
		}

		if (Source.IsDeprecated())
		{
			Body->SetBoolField(TEXT("deprecated"), true);
			Tags.AddUnique(TEXT("deprecated"));
		}
	}

	/**
	 * FRigVMGraphFunctionHeader carries no execute context; a mutable function exposes its execute pins as
	 * arguments, and those are the contexts. All of them, not the first: the schema filter rejects when any
	 * one is incompatible, the layer takes the first.
	 */
	TArray<const UScriptStruct*, TInlineAllocator<1>> FindGraphFunctionExecuteContexts(const FRigVMGraphFunctionHeader& Header)
	{
		TArray<const UScriptStruct*, TInlineAllocator<1>> Contexts;

		for (const FRigVMGraphFunctionArgument& Argument : Header.Arguments)
		{
			// Get, not IsCPPTypeObjectValid: that loads the type's package, and an unloaded type is never a native execute pin.
			const UScriptStruct* ArgumentStruct = Cast<UScriptStruct>(Argument.CPPTypeObject.Get());
			if (ArgumentStruct && ArgumentStruct->IsChildOf(FRigVMExecutePin::StaticStruct()))
			{
				Contexts.Add(ArgumentStruct);
			}
		}

		return Contexts;
	}

	FString MakeSummary(const FString& Name, const FEntryDisplaySource& Source)
	{
		const FString DisplayName = Source.GetDisplayName();

		// A DisplayName is already prose; splitting it would mangle a deliberate acronym.
		const FString Label = DisplayName.IsEmpty() ? SplitIdentifierIntoWords(Name) : DisplayName;
		const FString Category = Source.GetCategory();

		return Category.IsEmpty() ? Label : FString::Printf(TEXT("%s - %s"), *Label, *Category);
	}
}

const FName FControlRigNodeKnowledgeProvider::Alias("controlrig.nodes");

FControlRigNodeKnowledgeProvider::FControlRigNodeKnowledgeProvider(bool bInIncludeDeprecated, FName InAlias)
	: bIncludeDeprecated(bInIncludeDeprecated)
	, ProviderAlias(InAlias)
{
	RegistryChangedHandle = FRigVMRegistry::Get().OnRigVMRegistryChanged().AddRaw(
		this, &FControlRigNodeKnowledgeProvider::OnRegistryChanged);

	// Loaded on demand rather than looked up, so the subscription cannot be skipped by construction order.
	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	AssetAddedHandle = AssetRegistry.OnAssetAdded().AddRaw(this, &FControlRigNodeKnowledgeProvider::OnAssetChanged);
	AssetUpdatedHandle = AssetRegistry.OnAssetUpdated().AddRaw(this, &FControlRigNodeKnowledgeProvider::OnAssetChanged);
	AssetRemovedHandle = AssetRegistry.OnAssetRemoved().AddRaw(this, &FControlRigNodeKnowledgeProvider::OnAssetChanged);
	AssetRenamedHandle = AssetRegistry.OnAssetRenamed().AddRaw(this, &FControlRigNodeKnowledgeProvider::OnAssetRenamed);
}

FControlRigNodeKnowledgeProvider::~FControlRigNodeKnowledgeProvider()
{
	if (RegistryChangedHandle.IsValid())
	{
		FRigVMRegistry::Get().OnRigVMRegistryChanged().Remove(RegistryChangedHandle);
	}

	// Null once the asset registry module has unloaded, which also dropped the subscriptions.
	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		AssetRegistry->OnAssetAdded().Remove(AssetAddedHandle);
		AssetRegistry->OnAssetUpdated().Remove(AssetUpdatedHandle);
		AssetRegistry->OnAssetRemoved().Remove(AssetRemovedHandle);
		AssetRegistry->OnAssetRenamed().Remove(AssetRenamedHandle);
	}
}

const URigVMSchema* FControlRigNodeKnowledgeProvider::GetSchema()
{
	return GetDefault<UControlRigSchema>();
}

FString FControlRigNodeKnowledgeProvider::GetDescription() const
{
	const FString DeprecationNote = bIncludeDeprecated
		? TEXT(" Deprecated nodes are included, tagged \"deprecated\".")
		: TEXT(" Deprecated nodes are excluded.");

	const FString LayerNote = TEXT(
		" Each entry carries a \"layer\" naming which node pool it comes from -- \"rigvm-core\" for the generic"
		" maths, logic and array nodes, \"controlrig\" for those that know about bones, controls and curves --"
		" and a matching \"layer:<value>\" tag to filter on. A host sees its own layer and every layer below it,"
		" so a Control Rig graph can place both, while a core graph can place only the core ones. Entries whose"
		" layer cannot be determined omit the field rather than guess."
		" A graph function's layer comes from the execute pin it was authored with, which is generic on almost"
		" every one that exists -- so they report \"rigvm-core\" whatever asset defines them, and filtering to"
		" \"layer:controlrig\" returns compiled-in nodes only. Filter by layer to narrow a search, not to decide"
		" what a rig can use.");

	const FString TagNote = TEXT(
		" The type string a graph names a node by is \"notation\" on a template entry and \"name\" on a function"
		" or graph function entry; an entry's \"arguments\" are its pins."
		" Beyond the layer tags, every entry is tagged \"rigvm-node\" plus each segment of its palette category"
		" in lower case (\"math\", \"simulation\", \"hierarchy\") and each of its keywords; nodes that begin a run"
		" of execution are tagged \"control-flow\" and loops \"loop\"; a dispatch is tagged \"dispatch\", a"
		" project-authored graph function \"graph-function\", and a node only a rig module may place"
		" \"module-only\". List the values with ListKnowledgeBaseTags.");

	return TEXT("The nodes a Control Rig graph can place, compiled-in and public graph functions alike: their pins, types and categories.")
		+ DeprecationNote
		+ LayerNote
		+ TagNote;
}

void FControlRigNodeKnowledgeProvider::OnRegistryChanged()
{
	UE::KnowledgeBase::FKnowledgeBaseRegistry::Get().Invalidate(ProviderAlias);
}

void FControlRigNodeKnowledgeProvider::OnAssetChanged(const FAssetData& InAssetData)
{
	if (InAssetData.TagsAndValues.Contains(UE::ControlRigKnowledgeBase::Private::PublicGraphFunctionsTagName.Resolve()))
	{
		UE::KnowledgeBase::FKnowledgeBaseRegistry::Get().Invalidate(ProviderAlias);
	}
}

void FControlRigNodeKnowledgeProvider::OnAssetRenamed(const FAssetData& InAssetData, const FString& InOldObjectPath)
{
	OnAssetChanged(InAssetData);
}

void FControlRigNodeKnowledgeProvider::Build(TArray<FKnowledgeBaseEntry>& OutEntries)
{
	// Before the registry lock: BuildData scans the asset registry and can load packages, which can mutate the
	// registry. An invalidation raised meanwhile is the knowledge base registry's to handle: it discards a build
	// its base was invalidated during and has the caller query again.
	AddGraphFunctions(OutEntries);

	// One read lock for the whole walk keeps the chunked arrays valid against a concurrent mutation; the
	// schema's Supports*_NoLock still nest a read lock, which the registry counts.
	FRigVMRegistryReadLock ReadLock;
	const FRigVMRegistry_NoLock& Registry = ReadLock.GetRegistry();

	const URigVMSchema* FilterSchema = GetSchema();
	const UScriptStruct* SchemaContext = FilterSchema->GetExecuteContextStruct();

	const TChunkedArray<FRigVMTemplate>& Templates = Registry.GetTemplates_NoLock();
	for (int32 Index = 0; Index < Templates.Num(); ++Index)
	{
		const FRigVMTemplate& Template = Templates[Index];
		if (!Template.IsValid())
		{
			continue;
		}

		// A null controller is how to ask the schema about a node with no graph in hand. The one rule that needs the
		// graph, UControlRigSchema::IsModuleOnlyUnitStruct, is reported on the entry instead of filtering it.
		if (!FilterSchema->SupportsTemplate_NoLock(nullptr, &Template, ReadLock)
			|| !UE::ControlRigKnowledgeBase::Private::IsExecuteContextPlaceable(SchemaContext, Template.GetExecuteContextStruct_NoLock(ReadLock)))
		{
			continue;
		}

		AddTemplateEntry(Template, ReadLock, OutEntries);
	}

	const TChunkedArray<FRigVMFunction>& Functions = Registry.GetFunctions_NoLock();
	for (int32 Index = 0; Index < Functions.Num(); ++Index)
	{
		const FRigVMFunction& Function = Functions[Index];
		if (!Function.IsValid() || Function.TemplateIndex != INDEX_NONE)
		{
			continue;
		}

		if (!FilterSchema->SupportsUnitFunction_NoLock(nullptr, &Function, ReadLock)
			|| !UE::ControlRigKnowledgeBase::Private::IsExecuteContextPlaceable(SchemaContext, Function.GetExecuteContextStruct_NoLock(ReadLock)))
		{
			continue;
		}

		AddFunctionEntry(Function, ReadLock, OutEntries);
	}
}

void FControlRigNodeKnowledgeProvider::AddTemplateEntry(const FRigVMTemplate& Template, const FRigVMRegistryHandle& Registry, TArray<FKnowledgeBaseEntry>& OutEntries) const
{
	using namespace UE::ControlRigKnowledgeBase::Private;

	// Deprecated unit-struct templates are already absent from the registry's array; deprecated dispatch factories are not.
	const FEntryDisplaySource DisplaySource = MakeTemplateDisplaySource(Template, Registry);
	if (!bIncludeDeprecated && DisplaySource.IsDeprecated())
	{
		return;
	}

	const FRigVMFunction* Primary = Template.GetPrimaryPermutation_NoLock(Registry);
	const UScriptStruct* Struct = Primary ? Primary->Struct : nullptr;

	const FString Notation = Template.GetNotation().ToString();
	const FRigVMDispatchFactory* Factory = DisplaySource.Factory;

	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("notation"), Notation);
	Body->SetStringField(TEXT("nodeName"), Template.GetNodeName().ToString());
	Body->SetNumberField(TEXT("numPermutations"), Template.NumPermutations_NoLock(Registry));

	const UScriptStruct* ExecuteContextStruct = Template.GetExecuteContextStruct_NoLock(Registry);
	if (ExecuteContextStruct)
	{
		Body->SetStringField(TEXT("executeContext"), ExecuteContextStruct->GetStructCPPName());
	}

	TArray<FString> Tags = { NodeTag, TEXT("template") };
	DescribeDisplaySource(DisplaySource, Body, Tags);
	DescribeLayer(ExecuteContextStruct, Body, Tags);
	DescribeModuleOnly(Struct, Body, Tags);

	if (Factory)
	{
		Tags.AddUnique(TEXT("dispatch"));
	}

	if (Primary)
	{
		Body->SetStringField(TEXT("module"), Primary->GetModuleName());
		Body->SetStringField(TEXT("headerPath"), Primary->GetModuleRelativeHeaderPath());
	}

	// From the template rather than the primary permutation, so every accepted type is reported.
	TArray<TSharedPtr<FJsonValue>> Arguments;
	for (int32 ArgIndex = 0; ArgIndex < Template.NumArguments(); ++ArgIndex)
	{
		const FRigVMTemplateArgument* Argument = Template.GetArgument(ArgIndex);
		if (!Argument)
		{
			continue;
		}

		const TSharedRef<FJsonObject> ArgumentObject = MakeShared<FJsonObject>();
		ArgumentObject->SetStringField(TEXT("name"), Argument->GetName().ToString());
		ArgumentObject->SetStringField(TEXT("direction"), PinDirectionToString(Argument->GetDirection()));

		// The loop nodes' BlockToRun reads as available unless said otherwise.
		if (Argument->GetDirection() == ERigVMPinDirection::Hidden)
		{
			ArgumentObject->SetBoolField(TEXT("linkable"), false);
		}

		DescribeArgumentTypes(*Argument, ArgumentObject, Registry);

		Arguments.Add(MakeShared<FJsonValueObject>(ArgumentObject));
	}

	// Execute pins are not template arguments, so a reader of the notation alone would wire the data pins and
	// leave the node out of the execution chain. A dispatch's come from the factory, a unit node's from its properties.
	TArray<TSharedPtr<FJsonValue>> ExecuteArguments;

	if (Factory)
	{
		const FRigVMDispatchContext DispatchContext;
		for (const FRigVMExecuteArgument& ExecuteArgument : Factory->GetExecuteArguments_NoLock(DispatchContext, Registry))
		{
			ExecuteArguments.Add(MakeShared<FJsonValueObject>(
				MakeExecuteArgumentObject(ExecuteArgument.Name.ToString(), PinDirectionToString(ExecuteArgument.Direction))));
		}
		DescribeDispatchControlFlow(*Factory, Body, Tags);
	}
	else
	{
		for (const FExecutePin& ExecutePin : GetExecutePins(Struct))
		{
			ExecuteArguments.Add(MakeShared<FJsonValueObject>(MakeExecuteArgumentObject(ExecutePin.Name, ExecutePin.Direction)));
		}
		if (!ExecuteArguments.IsEmpty())
		{
			DescribeUnitControlFlow(Struct, Body, Tags);
		}
	}

	for (int32 Index = ExecuteArguments.Num() - 1; Index >= 0; --Index)
	{
		Arguments.Insert(ExecuteArguments[Index], 0);
	}

	Body->SetArrayField(TEXT("arguments"), Arguments);

	FKnowledgeBaseEntry Entry;

	// Notation alone is not unique: two structs with the same TemplateName and signature register as two
	// templates under one notation (EngineTestAdd). The struct name tells them apart and is stable across sessions.
	Entry.Id = Struct
		? FString::Printf(TEXT("%s|%s"), *Notation, *Struct->GetStructCPPName())
		: Notation;
	Entry.Summary = MakeSummary(Template.GetNodeName().ToString(), DisplaySource);
	Entry.Body = JsonObjectToString(Body);
	Entry.Source = Primary ? Primary->GetModuleRelativeHeaderPath() : FString();
	Entry.Tags = MoveTemp(Tags);

	OutEntries.Add(MoveTemp(Entry));
}

void FControlRigNodeKnowledgeProvider::AddGraphFunctions(TArray<FKnowledgeBaseEntry>& OutEntries) const
{
	// Get() initializes the build data, scanning the asset registry on the first call.
	URigVMBuildData* BuildData = URigVMBuildData::Get();
	if (!BuildData)
	{
		return;
	}

	const TArray<FRigVMGraphFunctionIdentifier> Identifiers = BuildData->GetAllFunctionIdentifiers(true);
	for (const FRigVMGraphFunctionIdentifier& Identifier : Identifiers)
	{
		const FRigVMGraphFunctionHeader& Header = BuildData->FindFunctionHeader(Identifier);
		if (Header.IsValid())
		{
			AddGraphFunctionEntry(Header, OutEntries);
		}
	}
}

void FControlRigNodeKnowledgeProvider::AddGraphFunctionEntry(const FRigVMGraphFunctionHeader& Header, TArray<FKnowledgeBaseEntry>& OutEntries) const
{
	using namespace UE::ControlRigKnowledgeBase::Private;

	// Not URigVMSchema::SupportsGraphFunction_NoLock, which resolves a graph from the controller and rejects
	// everything when there is none; the same execute-context rule applied directly. Any incompatible pin
	// rejects; a pure function contributes none and is accepted.
	const TArray<const UScriptStruct*, TInlineAllocator<1>> ExecuteContexts = FindGraphFunctionExecuteContexts(Header);
	const UScriptStruct* SchemaContext = GetSchema()->GetExecuteContextStruct();
	for (const UScriptStruct* ExecuteContextStruct : ExecuteContexts)
	{
		if (!IsExecuteContextPlaceable(SchemaContext, ExecuteContextStruct))
		{
			return;
		}
	}

	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("name"), Header.Name.ToString());
	// Not Header.IsMutable(), which loads every argument's type package; an execute pin is native and already found.
	Body->SetBoolField(TEXT("isMutable"), !ExecuteContexts.IsEmpty());

	if (!Header.NodeTitle.IsEmpty())
	{
		Body->SetStringField(TEXT("displayName"), Header.NodeTitle);
	}
	if (!Header.Description.IsEmpty())
	{
		Body->SetStringField(TEXT("description"), Header.Description);
	}
	TArray<FString> Tags = { NodeTag, TEXT("graph-function"), TEXT("public") };

	if (!ExecuteContexts.IsEmpty())
	{
		Body->SetStringField(TEXT("executeContext"), ExecuteContexts[0]->GetStructCPPName());
		DescribeLayer(ExecuteContexts[0], Body, Tags);
	}

	if (!Header.Keywords.IsEmpty())
	{
		Body->SetStringField(TEXT("keywords"), Header.Keywords);

		TArray<FString> Words;
		Header.Keywords.ParseIntoArray(Words, TEXT(","), true);
		for (const FString& Word : Words)
		{
			const FString Trimmed = Word.TrimStartAndEnd().ToLower();
			if (!Trimmed.IsEmpty())
			{
				Tags.AddUnique(Trimmed);
			}
		}
	}

	if (!Header.Category.IsEmpty())
	{
		Body->SetStringField(TEXT("category"), Header.Category);

		TArray<FString> Segments;
		Header.Category.ParseIntoArray(Segments, TEXT("|"), true);
		for (const FString& Segment : Segments)
		{
			Tags.AddUnique(Segment.ToLower());
		}
	}

	// Both accessors prefer the live entry registered for the guid over the stored path, so a moved asset still resolves.
	const FString HostPath = Header.LibraryPointer.GetHostPath().ToString();
	if (!HostPath.IsEmpty())
	{
		Body->SetStringField(TEXT("hostAsset"), HostPath);
	}

	const FString LibraryNodePath = Header.LibraryPointer.GetLibraryNodePathString();
	if (!LibraryNodePath.IsEmpty())
	{
		Body->SetStringField(TEXT("libraryNodePath"), LibraryNodePath);
	}

	// Unlike a unit node's, a graph function argument's Direction is really serialized.
	TArray<TSharedPtr<FJsonValue>> Arguments;
	for (const FRigVMGraphFunctionArgument& Argument : Header.Arguments)
	{
		const TSharedRef<FJsonObject> ArgumentObject = MakeShared<FJsonObject>();
		ArgumentObject->SetStringField(TEXT("name"), Argument.Name.ToString());
		ArgumentObject->SetStringField(TEXT("type"), Argument.CPPType.ToString());
		ArgumentObject->SetStringField(TEXT("direction"), PinDirectionToString(Argument.Direction));

		if (Argument.bIsArray)
		{
			ArgumentObject->SetBoolField(TEXT("isArray"), true);
		}

		Arguments.Add(MakeShared<FJsonValueObject>(ArgumentObject));
	}
	Body->SetArrayField(TEXT("arguments"), Arguments);

	FKnowledgeBaseEntry Entry;
	// The guid survives a rename; a path-derived id would not.
	Entry.Id = FString::Printf(TEXT("graphfunction:%s"), *Header.LibraryPointer.GetGuid().ToString());
	Entry.Summary = Header.Category.IsEmpty()
		? Header.Name.ToString()
		: FString::Printf(TEXT("%s - %s"), *Header.Name.ToString(), *Header.Category);
	Entry.Body = JsonObjectToString(Body);
	Entry.Source = HostPath;
	Entry.Tags = MoveTemp(Tags);

	OutEntries.Add(MoveTemp(Entry));
}

void FControlRigNodeKnowledgeProvider::AddFunctionEntry(const FRigVMFunction& Function, const FRigVMRegistryHandle& Registry, TArray<FKnowledgeBaseEntry>& OutEntries) const
{
	using namespace UE::ControlRigKnowledgeBase::Private;

	const UScriptStruct* Struct = Function.Struct;
	const FEntryDisplaySource DisplaySource{ Struct, nullptr };
	if (!bIncludeDeprecated && DisplaySource.IsDeprecated())
	{
		return;
	}

	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("name"), Function.GetName());
	Body->SetStringField(TEXT("methodName"), Function.GetMethodName().ToString());
	Body->SetStringField(TEXT("module"), Function.GetModuleName());
	Body->SetStringField(TEXT("headerPath"), Function.GetModuleRelativeHeaderPath());

	// Through the accessor, which resolves the inherited ExecuteContext metadata: a pure Control Rig node has
	// no execute pin property, and reading the property would put every pure node in the core layer.
	const UScriptStruct* ExecuteContextStruct = Function.GetExecuteContextStruct_NoLock(Registry);
	if (ExecuteContextStruct)
	{
		Body->SetStringField(TEXT("executeContext"), ExecuteContextStruct->GetStructCPPName());
	}

	TArray<FString> Tags = { NodeTag, TEXT("function") };
	DescribeDisplaySource(DisplaySource, Body, Tags);
	DescribeLayer(ExecuteContextStruct, Body, Tags);
	DescribeModuleOnly(Struct, Body, Tags);

	TArray<TSharedPtr<FJsonValue>> Arguments;
	for (const FRigVMFunctionArgument& Argument : Function.GetArguments())
	{
		const TSharedRef<FJsonObject> ArgumentObject = MakeShared<FJsonObject>();
		ArgumentObject->SetStringField(TEXT("name"), Argument.Name ? Argument.Name : TEXT(""));
		ArgumentObject->SetStringField(TEXT("type"), Argument.Type ? Argument.Type : TEXT(""));

		const FString Direction = GetPinDirectionFromProperty(Struct, Argument.Name);
		if (!Direction.IsEmpty())
		{
			ArgumentObject->SetStringField(TEXT("direction"), Direction);
		}

		Arguments.Add(MakeShared<FJsonValueObject>(ArgumentObject));
	}

	const TArray<FExecutePin, TInlineAllocator<4>> ExecutePins = GetExecutePins(Struct);
	for (int32 Index = ExecutePins.Num() - 1; Index >= 0; --Index)
	{
		Arguments.Insert(MakeShared<FJsonValueObject>(MakeExecuteArgumentObject(ExecutePins[Index].Name, ExecutePins[Index].Direction)), 0);
	}
	if (!ExecutePins.IsEmpty())
	{
		DescribeUnitControlFlow(Struct, Body, Tags);
	}

	Body->SetArrayField(TEXT("arguments"), Arguments);

	FKnowledgeBaseEntry Entry;
	Entry.Id = Function.GetName();
	Entry.Summary = MakeSummary(Function.GetName(), DisplaySource);
	Entry.Body = JsonObjectToString(Body);
	Entry.Source = Function.GetModuleRelativeHeaderPath();
	Entry.Tags = MoveTemp(Tags);

	OutEntries.Add(MoveTemp(Entry));
}
