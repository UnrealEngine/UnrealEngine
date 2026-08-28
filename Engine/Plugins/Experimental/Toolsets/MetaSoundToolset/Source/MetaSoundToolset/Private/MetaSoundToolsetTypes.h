// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendLiteral.h"

#include "MetaSoundToolsetTypes.generated.h"

/**
 * The records a MetaSound graph is described and authored in, crossing the tool boundary both ways.
 *
 * Two conventions run through all of it. Values cross as strings interpreted against the pin's
 * declared data type: the tool schema has no union type, and FMetasoundFrontendLiteral is a tagged
 * union over five typed arrays. Nodes are addressed by ref, a readable handle like "WavePlayer_3f2a";
 * a raw GUID or a graph input/output name works anywhere a ref does.
 */

namespace UE::MetaSoundToolset
{

/** Which side of a node a pin sits on. */
UENUM()
enum class EMetaSoundPinDirection : uint8
{
	Input,
	Output
};

/** Which accessor a variable node performs. */
UENUM()
enum class EMetaSoundVariableNodeKind : uint8
{
	Set,
	Get,

	/** Reads the value written one block earlier. */
	GetDelayed
};

// ---------- Pins ----------

/** One pin, on a node or on a node class. */
USTRUCT()
struct FMetaSoundPin
{
	GENERATED_BODY()

	UPROPERTY()
	FName Name;

	/** MetaSound data type, e.g. "Audio", "Float". */
	UPROPERTY()
	FName TypeName;

	/** Value for a pin read once at construction, Reference for one read every block. */
	UPROPERTY()
	EMetasoundFrontendVertexAccessType AccessType = EMetasoundFrontendVertexAccessType::Unset;

	/** What the pin is for, from the class author. Often the only record of its meaning. */
	UPROPERTY()
	FString Description;
};

// ---------- Discovery ----------

/**
 * One node, and the variants of it that matched -- best variant first.
 *
 * Classes differing only in the variant segment of their triple are one node offered over several
 * data types or channel configurations, so they arrive as one of these. Namespace, Name and a variant
 * off the list make a whole class triple, which is all that adding or describing a node takes.
 *
 * Neither pins nor per-variant prose are here. A wide query returns mostly candidates the caller
 * discards, and either is payload spent to rule them out -- the variant name is the whole
 * discriminator, since that is what the segment means. Read DescribeNodeClass for the pins on the one
 * variant that survives.
 */
USTRUCT()
struct FMetaSoundNodeClassGroup
{
	GENERATED_BODY()

	/** Namespace segment of the class triple, shared by every variant here. */
	UPROPERTY()
	FName Namespace;

	/** Name segment, shared by every variant here. */
	UPROPERTY()
	FName Name;

	/**
	 * Highest registered major version; variants of one node registered at different majors arrive as
	 * separate groups.
	 *
	 * Reported, not required: adding and describing resolve the highest themselves, so this is here to
	 * say which version you would get rather than to be quoted back.
	 */
	UPROPERTY()
	int32 MajorVersion = 0;

	/**
	 * Editor label, carried only where every class in the group answers to it. Empty where they
	 * disagree, as they do wherever the label names the configuration -- read Name instead, which is
	 * what the editor falls back to for an unlabelled class and what the group is keyed on.
	 */
	UPROPERTY()
	FString DisplayName;

	/**
	 * Description of the best-ranked variant. Siblings of one node seldom describe themselves
	 * differently, and where they do it only restates the variant name.
	 */
	UPROPERTY()
	FString Description;

	/**
	 * Variant segments this group covers, best first. Never empty.
	 *
	 * With Suffixes empty these are the choice: Namespace, Name and any one of them are a whole class
	 * triple. With Suffixes populated there is exactly one here, shared by every class in the group.
	 */
	UPROPERTY()
	TArray<FName> Variants;

	/**
	 * Name suffixes that matched, best first, e.g. "(Mono, 2)". Empty for most nodes, and where it is
	 * empty Name is already whole.
	 *
	 * Some nodes are generated per channel count or input count and spend their Name on saying which
	 * -- "Audio Mixer (Mono, 2)", "Crossfade (Audio, 2)". Name is the shared stem for those and these
	 * are the choice, so the class name is Name and one suffix joined by a space, with the group's
	 * single variant. Nothing has to be read out of the suffix text to rebuild the triple.
	 */
	UPROPERTY()
	TArray<FName> Suffixes;

	/**
	 * How many classes matched in all. Larger than the populated list holds when MaxPerGroup cut it.
	 */
	UPROPERTY()
	int32 TotalClasses = 0;
};

/**
 * One slice of a class search, and how many groups the query matched in total.
 *
 * Counts are in groups, not classes: a group is one result to scan, whatever it holds. The order
 * depends only on the query, so offset stepping needs no cursor. A class registering between calls
 * is the one thing that can shift it.
 */
USTRUCT()
struct FMetaSoundNodeClassSearchResult
{
	GENERATED_BODY()

	/** Matching groups before narrowing. More remain when FirstResult + Results is short of it. */
	UPROPERTY()
	int32 TotalMatches = 0;

	/** Where this slice starts, clamped to TotalMatches when the request overshot the end. */
	UPROPERTY()
	int32 FirstResult = 0;

	/** This slice's groups, best match first. */
	UPROPERTY()
	TArray<FMetaSoundNodeClassGroup> Results;
};

/** A registered MetaSound data type and the literal kind that produces values for it. */
USTRUCT()
struct FMetaSoundDataTypeInfo
{
	GENERATED_BODY()

	UPROPERTY()
	FName TypeName;

	UPROPERTY()
	FString DisplayName;

	/** How a value for this type is written. Scalars bare -- "true", "440", "0.5", an asset path --
	 *  arrays as JSON. None means the type takes no value. */
	UPROPERTY()
	EMetasoundFrontendLiteralType LiteralHint = EMetasoundFrontendLiteralType::None;
};

// ---------- Inspection ----------

/** Every input and output pin on a node. */
USTRUCT()
struct FMetaSoundNodeInterface
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FMetaSoundPin> Inputs;

	UPROPERTY()
	TArray<FMetaSoundPin> Outputs;
};

// ---------- Graph records ----------

/**
 * A node to add, identified by its registered class.
 *
 * No version: the highest registered is resolved, which is the one the class listing reports and the
 * one to add. The version it resolved to comes back on the node record.
 */
USTRUCT()
struct FMetaSoundNodeSpec
{
	GENERATED_BODY()

	/** Namespace, name and variant, e.g. UE / WavePlayer / Mono. Variant is None when there is none. */
	UPROPERTY()
	FMetasoundFrontendClassName ClassName;
};

/** A node as it exists on the graph. */
USTRUCT()
struct FMetaSoundNode
{
	GENERATED_BODY()

	/** Readable stable handle, e.g. "WavePlayer_3f2a". Address the node by this. */
	UPROPERTY()
	FString Ref;

	/** Underlying id. Accepted anywhere Ref is. */
	UPROPERTY()
	FGuid NodeId;

	/** Zeroed when the node's ClassID does not resolve against the document. */
	UPROPERTY()
	FMetasoundFrontendClassName ClassName;

	UPROPERTY()
	FMetasoundFrontendVersionNumber Version;
};

/** One edge. Read back in the same shape it is written, so a read can be replayed. */
USTRUCT()
struct FMetaSoundConnection
{
	GENERATED_BODY()

	/** Node ref, GUID, or graph input name. */
	UPROPERTY()
	FString FromNode;

	/** Output pin. None resolves to the only one. */
	UPROPERTY()
	FName FromPin;

	/** Node ref, GUID, or graph output name. */
	UPROPERTY()
	FString ToNode;

	/** Input pin. None resolves to the only one. */
	UPROPERTY()
	FName ToPin;
};

/** One pin on one node, for clearing whatever is wired to it. */
USTRUCT()
struct FMetaSoundPinRef
{
	GENERATED_BODY()

	/** A node ref, a GUID, or a graph input/output name. */
	UPROPERTY()
	FString Node;

	/** Pin name. None resolves to the node's only pin in the given direction. */
	UPROPERTY()
	FName Pin;

	/** Input clears the one edge feeding the pin; Output clears every edge leaving it. */
	UPROPERTY()
	EMetaSoundPinDirection Direction = EMetaSoundPinDirection::Input;
};

/** A graph input, output or variable: read back, or given to declare one. */
USTRUCT()
struct FMetaSoundGraphMember
{
	GENERATED_BODY()

	UPROPERTY()
	FName Name;

	/** MetaSound data type, e.g. "Audio", "Float". */
	UPROPERTY()
	FName DataType;

	/** Value; scalars bare, arrays as JSON. Empty leaves the type default. Always empty when an
	 *  output is read back, though one given here is applied when the output is declared. */
	UPROPERTY()
	FString Default;

	/** Set once at construction, not per-block. Ignored for variables. */
	UPROPERTY()
	bool bIsConstructor = false;
};

/** A default value to write. */
USTRUCT()
struct FMetaSoundDefault
{
	GENERATED_BODY()

	/** Node ref or GUID. Empty targets the graph input named by Pin. */
	UPROPERTY()
	FString Node;

	/** Pin name, or the graph input name when Node is empty. */
	UPROPERTY()
	FName Pin;

	/** Value, parsed against the pin's own data type. Empty clears the default. */
	UPROPERTY()
	FString Value;

	/** Page name; empty = build page. Ignored when Node is set -- node-pin defaults aren't paged. */
	UPROPERTY()
	FString Page;
};

/** A graph-input default as stored on one page. */
USTRUCT()
struct FMetaSoundDefaultInfo
{
	GENERATED_BODY()

	/** Graph input the default belongs to. */
	UPROPERTY()
	FName Pin;

	/** Value in the encoding a write takes, so a read can be replayed. */
	UPROPERTY()
	FString Value;

	/** How Value is encoded. */
	UPROPERTY()
	EMetasoundFrontendLiteralType ValueType = EMetasoundFrontendLiteralType::None;

	/** Page read from. None when the project does not declare it. */
	UPROPERTY()
	FName Page;
};

/** A Set / Get / Delayed-Get node for an already-declared graph variable. */
USTRUCT()
struct FMetaSoundVariableNodeSpec
{
	GENERATED_BODY()

	/** Name of an existing graph variable. */
	UPROPERTY()
	FName Variable;

	UPROPERTY()
	EMetaSoundVariableNodeKind Kind = EMetaSoundVariableNodeKind::Get;
};

/** A whole graph, as read or as projected before it exists. */
USTRUCT()
struct FMetaSoundGraph
{
	GENERATED_BODY()

	/** Name the builder is registered under. */
	UPROPERTY()
	FName BuilderName;

	/** Presets are structurally read-only; only graph-input defaults can change. */
	UPROPERTY()
	bool bIsPreset = false;

	/** Page mutations target. Not necessarily the page read -- reads take their own Page. */
	UPROPERTY()
	FName BuildPage;

	/** Pages this asset carries. */
	UPROPERTY()
	TArray<FName> Pages;

	/** Declared interfaces, e.g. "UE.Source.OneShot". */
	UPROPERTY()
	TArray<FMetasoundFrontendVersion> Interfaces;

	UPROPERTY()
	TArray<FMetaSoundGraphMember> Inputs;

	UPROPERTY()
	TArray<FMetaSoundGraphMember> Outputs;

	UPROPERTY()
	TArray<FMetaSoundNode> Nodes;

	UPROPERTY()
	TArray<FMetaSoundConnection> Connections;
};

/**
 * What a batched call did.
 *
 * Validation runs over the whole batch before anything is applied, so a rejected item applies
 * nothing. An item the engine then refuses mid-apply stops the batch where it is and leaves the
 * items before it applied, so Applied can land between zero and every item.
 */
USTRUCT()
struct FMetaSoundBatchReport
{
	GENERATED_BODY()

	/** True only when every item validated and applied. */
	UPROPERTY()
	bool bOk = false;

	UPROPERTY()
	int32 Applied = 0;

	/** Page the applied items landed on. Empty when the call failed before reaching the graph. */
	UPROPERTY()
	FName BuildPage;

	/** One per rejected item. Empty with bOk false means the call itself failed. */
	UPROPERTY()
	TArray<FString> Errors;

	/** Nodes this call created. */
	UPROPERTY()
	TArray<FMetaSoundNode> Nodes;
};

// ---------- Pages ----------

/** One paged graph on an asset. A page name is project-scoped: it means the same page on every asset. */
USTRUCT()
struct FMetaSoundPageInfo
{
	GENERATED_BODY()

	/** e.g. "Default", "Mobile". None when the project does not declare it. */
	UPROPERTY()
	FName Page;

	/** Page mutations target. */
	UPROPERTY()
	bool bIsBuildPage = false;

	/** Set only when Page is None. Reads accept it in place of a name. */
	UPROPERTY()
	FString PageId;
};

/** One graph input whose default differs between the two pages being compared. */
USTRUCT()
struct FMetaSoundGraphInputPageDefaultPair
{
	GENERATED_BODY()

	UPROPERTY()
	FName InputName;

	UPROPERTY()
	FMetaSoundDefaultInfo DefaultOnPageA;

	UPROPERTY()
	FMetaSoundDefaultInfo DefaultOnPageB;
};

/** Result of comparing two paged graphs. Empty arrays throughout mean the pages match. */
USTRUCT()
struct FMetaSoundPageDiff
{
	GENERATED_BODY()

	UPROPERTY()
	FName PageA;

	UPROPERTY()
	FName PageB;

	UPROPERTY()
	TArray<FMetaSoundNode> NodesOnlyOnPageA;

	UPROPERTY()
	TArray<FMetaSoundNode> NodesOnlyOnPageB;

	UPROPERTY()
	TArray<FMetaSoundConnection> EdgesOnlyOnPageA;

	UPROPERTY()
	TArray<FMetaSoundConnection> EdgesOnlyOnPageB;

	/** Inputs with a default on that page and none on the other. */
	UPROPERTY()
	TArray<FMetaSoundDefaultInfo> InputDefaultsOnlyOnPageA;

	/** Inputs with a default on that page and none on the other. */
	UPROPERTY()
	TArray<FMetaSoundDefaultInfo> InputDefaultsOnlyOnPageB;

	UPROPERTY()
	TArray<FMetaSoundGraphInputPageDefaultPair> InputDefaultsDiffering;
};

} // namespace UE::MetaSoundToolset
