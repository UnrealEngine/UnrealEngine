// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/VstSerializer.h"

#include "QueryEngine/NessBlob.h"

#include "Algo/BinarySearch.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "HAL/Platform.h"
#include "HAL/UnrealMemory.h"
#include "Hash/CityHash.h"
#include "Misc/AssertionMacros.h"
#include "NessBuild.h"
#include "NessLoadMember.h"
#include "NessSave.h"
#include "NessSpecify.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Text/UTF8StringView.h"

// Blob layout, all integers little-endian:
//   Magic, FormatVersion, the snippet node, then for each node, sorted by id: Id (64 bits), NodeIndex.
// A node:
//   Type, Tag, Whence, NumNewLinesBefore, NumNewLinesAfter,
//   the fields of its type (see SaveTypeFields),
//   HasAux and the aux clause, prefix comments, postfix comments, children.
// A node list is a count followed by that many nodes. A string is a byte count followed by the bytes.

// Named, so that the using directives stay out of the rest of a unity build.
namespace VstSerializerPrivate
{
using namespace VerseLegacy::Verse::Vst;
using uLang::CUTF8String;
using uLang::CUTF8StringView;

constexpr uint32 Magic = 0x54535656; // "VVST"
// 1 - initial version
// 2 - the node ids follow the snippet node
constexpr uint32 FormatVersion = 2;

// The format is little-endian, and the writer and reader copy the bytes of a value as they are
static_assert(PLATFORM_LITTLE_ENDIAN);

// Type, Tag, Whence and the two newline counts
constexpr uint64 MinNodeSize = 1 + 1 + 16 + 4 + 4;

class FVstWriter
{
public:
	TArray64<uint8> Bytes;

	// If set, gets every node in the order it is written
	TArray<const Node*>* WrittenNodes = nullptr;

	void WriteU8(uint8 Value)
	{
		Bytes.Add(Value);
	}

	void WriteBool(bool bValue)
	{
		WriteU8(bValue ? 1 : 0);
	}

	void WriteU32(uint32 Value)
	{
		Bytes.Append(reinterpret_cast<const uint8*>(&Value), sizeof(Value));
	}

	void WriteU64(uint64 Value)
	{
		Bytes.Append(reinterpret_cast<const uint8*>(&Value), sizeof(Value));
	}

	void WriteString(const CUTF8String& Text)
	{
		const int32 NumBytes = Text.ByteLen();
		WriteU32(static_cast<uint32>(NumBytes));
		Bytes.Append(reinterpret_cast<const uint8*>(Text.AsCString()), NumBytes);
	}

	void WriteNodes(const NodeArray& Nodes)
	{
		WriteU32(static_cast<uint32>(Nodes.Num()));
		for (const TNodeRef<Node>& Child : Nodes)
		{
			WriteNode(*Child);
		}
	}

	void WriteNode(const Node& InNode)
	{
		const VerseLegacy::Verse::SLocus& Whence = InNode.Whence();

		if (WrittenNodes != nullptr)
		{
			WrittenNodes->Add(&InNode);
		}

		WriteU8(static_cast<uint8>(InNode.GetElementType()));
		WriteU8(InNode.GetTag<uint8>());
		WriteU32(Whence.BeginRow());
		WriteU32(Whence.BeginColumn());
		WriteU32(Whence.EndRow());
		WriteU32(Whence.EndColumn());
		WriteU32(static_cast<uint32>(InNode.NumNewLinesBefore()));
		WriteU32(static_cast<uint32>(InNode.NumNewLinesAfter()));

		WriteTypeFields(InNode);

		const TNodePtr<Clause>& Aux = InNode.GetAux();
		WriteBool(Aux.IsValid());
		if (Aux.IsValid())
		{
			WriteNode(*Aux);
		}

		WriteNodes(InNode.GetPrefixComments());
		WriteNodes(InNode.GetPostfixComments());
		WriteNodes(InNode.GetChildren());
	}

private:
	void WriteTypeFields(const Node& InNode)
	{
		switch (InNode.GetElementType())
		{
			case NodeType::Snippet:
			{
				const Snippet& Typed = InNode.As<Snippet>();
				WriteU64(Typed._SnippetVersion);
				WriteString(Typed._Path);
				WriteBool(Typed._bScript);
				WriteU8(static_cast<uint8>(Typed.GetForm()));
				break;
			}

			case NodeType::Clause:
			{
				const Clause& Typed = InNode.As<Clause>();
				WriteU8(static_cast<uint8>(Typed.GetForm()));
				WriteU8(static_cast<uint8>(Typed.GetPunctuation()));
				break;
			}

			case NodeType::Parens:
				WriteU8(static_cast<uint8>(InNode.As<Parens>().GetForm()));
				break;

			case NodeType::Identifier:
			{
				const Identifier& Typed = InNode.As<Identifier>();
				WriteString(Typed.GetSourceText());
				WriteBool(Typed.CanBeQualified());
				WriteNodes(Typed._QualifierPreComments);
				WriteNodes(Typed._QualifierPostComments);
				break;
			}

			case NodeType::Operator:
			case NodeType::IntLiteral:
			case NodeType::StringLiteral:
			case NodeType::PathLiteral:
			case NodeType::Interpolant:
			case NodeType::InterpolatedString:
			case NodeType::Placeholder:
				// Each derives from CAtom, whatever NodeInfo::bIsCAtom says.
				WriteString(static_cast<const CAtom&>(InNode).GetSourceText());
				break;

			case NodeType::FloatLiteral:
			{
				const FloatLiteral& Typed = InNode.As<FloatLiteral>();
				WriteString(Typed.GetSourceText());
				WriteU8(static_cast<uint8>(Typed._Format));
				break;
			}

			case NodeType::Comment:
			{
				const Comment& Typed = InNode.As<Comment>();
				WriteString(Typed.GetSourceText());
				WriteU8(static_cast<uint8>(Typed._Type));
				break;
			}

			case NodeType::CharLiteral:
			{
				const CharLiteral& Typed = InNode.As<CharLiteral>();
				WriteU8(static_cast<uint8>(Typed._Format));
				WriteU32(Typed._Value);
				break;
			}

			case NodeType::Control:
				WriteU8(static_cast<uint8>(InNode.As<Control>()._Keyword));
				break;

			case NodeType::Mutation:
			{
				const Mutation& Typed = InNode.As<Mutation>();
				WriteU8(static_cast<uint8>(Typed._Keyword));
				WriteBool(Typed._bLive);
				break;
			}

			case NodeType::Markup:
				WriteU32(static_cast<uint32>(InNode.As<Markup>().GetProperties()));
				break;

			case NodeType::TypeSpec:
				WriteNodes(InNode.As<TypeSpec>()._TypeSpecComments);
				break;

			case NodeType::Assignment:
			case NodeType::BinaryOpLogicalOr:
			case NodeType::BinaryOpLogicalAnd:
			case NodeType::PrefixOpLogicalNot:
			case NodeType::BinaryOpCompare:
			case NodeType::BinaryOpArrow:
			case NodeType::BinaryOpAddSub:
			case NodeType::BinaryOpMulDivInfix:
			case NodeType::BinaryOpRange:
			case NodeType::PrePostCall:
			case NodeType::FlowIf:
			case NodeType::Lambda:
			case NodeType::Macro:
			case NodeType::Commas:
			case NodeType::Escape:
			case NodeType::Where:
			case NodeType::Definition:
			case NodeType::MarkupTag:
				break;

			case NodeType::Project:
			case NodeType::Package:
			case NodeType::Module:
			case NodeType::ParseError:
				checkf(false, TEXT("Vst node type `%hs` cannot be saved."), GetNodeTypeName(InNode.GetElementType()));
				break;
		}
	}
};

class FVstReader
{
public:
	explicit FVstReader(FMemoryView Blob)
		: Cursor(static_cast<const uint8*>(Blob.GetData()))
		, End(Cursor + Blob.GetSize())
	{
	}

	// Every node read, in the order it was written
	TArray<const Node*> Nodes;

	bool HasFailed() const { return bFailed; }
	bool IsAtEnd() const { return Cursor == End; }

	uint8 ReadU8()
	{
		if (!CanRead(1))
		{
			return 0;
		}
		return *Cursor++;
	}

	bool ReadBool()
	{
		const uint8 Value = ReadU8();
		if (Value > 1)
		{
			bFailed = true;
		}
		return Value == 1;
	}

	uint32 ReadU32()
	{
		if (!CanRead(4))
		{
			return 0;
		}
		uint32 Value;
		FMemory::Memcpy(&Value, Cursor, sizeof(Value));
		Cursor += sizeof(Value);
		return Value;
	}

	uint64 ReadU64()
	{
		if (!CanRead(8))
		{
			return 0;
		}
		uint64 Value;
		FMemory::Memcpy(&Value, Cursor, sizeof(Value));
		Cursor += sizeof(Value);
		return Value;
	}

	CUTF8StringView ReadString()
	{
		const uint32 NumBytes = ReadU32();
		if (!CanRead(NumBytes))
		{
			return CUTF8StringView();
		}
		const CUTF8StringView Text(reinterpret_cast<const char*>(Cursor), static_cast<size_t>(NumBytes));
		Cursor += NumBytes;
		return Text;
	}

	// Calls Visit with each node of a list.
	template <typename TVisitor>
	void ReadNodes(TVisitor&& Visit)
	{
		const uint32 Num = ReadU32();
		if (!CanRead(static_cast<uint64>(Num) * MinNodeSize))
		{
			return;
		}
		for (uint32 Index = 0; Index < Num; ++Index)
		{
			TNodePtr<Node> Child = ReadNode();
			if (!Child.IsValid())
			{
				return;
			}
			Visit(Child.AsRef());
		}
	}

	// Null once reading has failed.
	TNodePtr<Node> ReadNode()
	{
		const uint8 TypeValue = ReadU8();
		const uint8 Tag = ReadU8();
		const uint32 BeginRow = ReadU32();
		const uint32 BeginColumn = ReadU32();
		const uint32 EndRow = ReadU32();
		const uint32 EndColumn = ReadU32();
		const int32 NumNewLinesBefore = static_cast<int32>(ReadU32());
		const int32 NumNewLinesAfter = static_cast<int32>(ReadU32());
		if (bFailed || TypeValue >= NumNodeTypes)
		{
			bFailed = true;
			return nullptr;
		}

		// The node comes before the nodes in the fields of its type.
		const int32 NodeIndex = Nodes.Add(nullptr);

		TNodePtr<Node> Result = ReadTypedNode(static_cast<NodeType>(TypeValue));
		if (bFailed || !Result.IsValid())
		{
			bFailed = true;
			return nullptr;
		}
		Nodes[NodeIndex] = Result.Get();

		// Set afterwards, as the constructors refuse an invalid locus and some set a tag.
		Result->SetTag(Tag);
		Result->SetWhence(VerseLegacy::Verse::SLocus(BeginRow, BeginColumn, EndRow, EndColumn));
		Result->SetNumNewLinesBefore(NumNewLinesBefore);
		Result->SetNumNewLinesAfter(NumNewLinesAfter);

		if (ReadBool())
		{
			const TNodePtr<Node> Aux = ReadNode();
			if (!Aux.IsValid() || !Aux->IsA<Clause>())
			{
				bFailed = true;
				return nullptr;
			}
			Result->SetAux(Aux.AsRef().As<Clause>());
		}

		ReadNodes([&Result](const TNodeRef<Node>& Child) { Result->AppendPrefixComment(Child); });
		ReadNodes([&Result](const TNodeRef<Node>& Child) { Result->AppendPostfixComment(Child); });
		// Through Node, as some node types hide AppendChild.
		ReadNodes([&Result](const TNodeRef<Node>& Child) { Result->AppendChild(Child); });

		if (bFailed)
		{
			return nullptr;
		}
		return Result;
	}

private:
	template <typename TNode, typename... TArgs>
	static TNodePtr<Node> MakeNode(TArgs&&... Args)
	{
		return TNodePtr<Node>(TNodeRef<TNode>::New(Forward<TArgs>(Args)...));
	}

	// Reads the fields WriteTypeFields wrote and makes the node. Null for a type that cannot be saved.
	TNodePtr<Node> ReadTypedNode(NodeType Type)
	{
		const VerseLegacy::Verse::SLocus Whence = VerseLegacy::Verse::NullWhence();

		switch (Type)
		{
			case NodeType::Snippet:
			{
				const TNodeRef<Snippet> Typed = TNodeRef<Snippet>::New();
				Typed->_SnippetVersion = ReadU64();
				Typed->_Path = ReadString();
				Typed->_bScript = ReadBool();
				Typed->SetForm(static_cast<Clause::EForm>(ReadU8()));
				return TNodePtr<Node>(Typed);
			}

			case NodeType::Clause:
			{
				const Clause::EForm Form = static_cast<Clause::EForm>(ReadU8());
				const Clause::EPunctuation Punctuation = static_cast<Clause::EPunctuation>(ReadU8());
				return MakeNode<Clause>(Whence, Form, Punctuation);
			}

			case NodeType::Parens:
				return MakeNode<Parens>(Whence, static_cast<Clause::EForm>(ReadU8()));

			case NodeType::Identifier:
			{
				const CUTF8StringView Text = ReadString();
				const bool bCanBeQualified = ReadBool();
				const TNodeRef<Identifier> Typed = TNodeRef<Identifier>::New(Text, Whence, bCanBeQualified);
				// Not parented, as in Identifier::CloneNodeFields.
				ReadNodes([&Typed](const TNodeRef<Node>& Child) { Typed->_QualifierPreComments.Add(Child); });
				ReadNodes([&Typed](const TNodeRef<Node>& Child) { Typed->_QualifierPostComments.Add(Child); });
				return TNodePtr<Node>(Typed);
			}

			case NodeType::Operator:
				return MakeNode<Operator>(ReadString(), Whence);

			case NodeType::IntLiteral:
				return MakeNode<IntLiteral>(ReadString(), Whence);

			case NodeType::StringLiteral:
				return MakeNode<StringLiteral>(Whence, ReadString());

			case NodeType::PathLiteral:
				return MakeNode<PathLiteral>(ReadString(), Whence);

			case NodeType::Interpolant:
				return MakeNode<Interpolant>(Whence, ReadString());

			case NodeType::InterpolatedString:
				return MakeNode<InterpolatedString>(Whence, ReadString());

			case NodeType::Placeholder:
				return MakeNode<Placeholder>(ReadString(), Whence);

			case NodeType::FloatLiteral:
			{
				const CUTF8StringView Text = ReadString();
				const FloatLiteral::EFormat Format = static_cast<FloatLiteral::EFormat>(ReadU8());
				return MakeNode<FloatLiteral>(Text, Format, Whence);
			}

			case NodeType::Comment:
			{
				const CUTF8StringView Text = ReadString();
				const Comment::EType CommentType = static_cast<Comment::EType>(ReadU8());
				return MakeNode<Comment>(CommentType, Text, Whence);
			}

			case NodeType::CharLiteral:
			{
				const CharLiteral::EFormat Format = static_cast<CharLiteral::EFormat>(ReadU8());
				const char32_t Value = static_cast<char32_t>(ReadU32());
				return MakeNode<CharLiteral>(Format, Value, Whence);
			}

			case NodeType::Control:
				return MakeNode<Control>(Whence, static_cast<Control::EKeyword>(ReadU8()));

			case NodeType::Mutation:
			{
				const Mutation::EKeyword Keyword = static_cast<Mutation::EKeyword>(ReadU8());
				const bool bLive = ReadBool();
				return MakeNode<Mutation>(Whence, Keyword, bLive);
			}

			case NodeType::Markup:
				return MakeNode<Markup>(Whence, static_cast<Markup::EMarkupProperty>(ReadU32()));

			case NodeType::TypeSpec:
			{
				const TNodeRef<TypeSpec> Typed = TNodeRef<TypeSpec>::New(Whence);
				ReadNodes([&Typed](const TNodeRef<Node>& Child) { Typed->AppendTypeSpecComment(Child); });
				return TNodePtr<Node>(Typed);
			}

			case NodeType::Assignment: return MakeNode<Assignment>(Whence);
			case NodeType::BinaryOpLogicalOr: return MakeNode<BinaryOpLogicalOr>(Whence);
			case NodeType::BinaryOpLogicalAnd: return MakeNode<BinaryOpLogicalAnd>(Whence);
			case NodeType::PrefixOpLogicalNot: return MakeNode<PrefixOpLogicalNot>(Whence);
			case NodeType::BinaryOpCompare: return MakeNode<BinaryOpCompare>(Whence);
			case NodeType::BinaryOpArrow: return MakeNode<BinaryOpArrow>(Whence);
			case NodeType::BinaryOpAddSub: return MakeNode<BinaryOpAddSub>(Whence);
			case NodeType::BinaryOpMulDivInfix: return MakeNode<BinaryOpMulDivInfix>(Whence);
			case NodeType::BinaryOpRange: return MakeNode<BinaryOpRange>(Whence);
			case NodeType::PrePostCall: return MakeNode<PrePostCall>(Whence);
			case NodeType::FlowIf: return MakeNode<FlowIf>(Whence);
			case NodeType::Lambda: return MakeNode<Lambda>(Whence);
			case NodeType::Macro: return MakeNode<Macro>(Whence);
			case NodeType::Commas: return MakeNode<Commas>(Whence);
			case NodeType::Escape: return MakeNode<VerseLegacy::Verse::Vst::Escape>(Whence);
			case NodeType::Where: return MakeNode<Where>(Whence);
			case NodeType::Definition: return MakeNode<Definition>(Whence);
			case NodeType::MarkupTag: return MakeNode<MarkupTag>(Whence);

			case NodeType::Project:
			case NodeType::Package:
			case NodeType::Module:
			case NodeType::ParseError:
				break;
		}
		return nullptr;
	}

	bool CanRead(uint64 NumBytes)
	{
		if (bFailed || NumBytes > static_cast<uint64>(End - Cursor))
		{
			bFailed = true;
			return false;
		}
		return true;
	}

	const uint8* Cursor;
	const uint8* End;
	bool bFailed = false;
};

// The identifier a definition's left side names, null if InNode is not a definition or names none
const Identifier* GetDefinedIdentifier(const Node& InNode)
{
	if (!InNode.IsA<Definition>() || InNode.GetChildren().Num() == 0)
	{
		return nullptr;
	}

	const Node* Element = &*InNode.GetChildren()[0];
	for (;;)
	{
		if (Element->IsA<Identifier>())
		{
			return &Element->As<Identifier>();
		}

		// `Name:type`, `var Name`, `Name(Params)`
		const int32 NumChildren = Element->GetChildren().Num();
		const bool bHoldsName = Element->IsA<TypeSpec>() ? NumChildren == 2 : (Element->IsA<Mutation>() || Element->IsA<PrePostCall>()) && NumChildren > 0;
		if (!bHoldsName)
		{
			return nullptr;
		}
		Element = &*Element->GetChildren()[0];
	}
}

// Gives each node of a snippet its id, in the order FVstWriter::WriteNode writes them
class FVstIdMaker
{
public:
	explicit FVstIdMaker(SVstSnippet& InSnippet)
		: Snippet(InSnippet)
	{
		const int32 NumNodes = Snippet.Nodes.Num();
		Snippet.NodesById.Reserve(NumNodes);

		// The snippet node is 0
		UsedIds.Add(0);
		AddNode(*Snippet.Root, 0);
		check(Snippet.NodesById.Num() == NumNodes);

		Snippet.NodesById.Sort([](const SVstSnippet::SIdIndex& A, const SVstSnippet::SIdIndex& B) { return A.Id < B.Id; });
	}

private:
	// What a node is to its parent, which is hashed with the parent's id
	enum class EChildKind : uint64
	{
		Child,
		NamedDefinition,
		Aux,
		PrefixComment,
		PostfixComment,
		// The node lists in the fields of its type
		FirstTypeList,
		SecondTypeList,
	};
	struct SChildKey
	{
		EChildKind Kind = EChildKind::Child;

		// How many children of the same kind, and for a named definition of the same name, come before it
		uint64 NumBefore = 0;

		// 0 unless it is a named definition
		uint64 NameHash = 0;
	};

	uint64 MakeId(uint64 ParentId, const SChildKey& Key)
	{
		// Two nodes of a snippet do not share an id
		uint64 Id = CityHash64WithSeed(reinterpret_cast<const char*>(&Key), sizeof(Key), ParentId);
		while (UsedIds.Contains(Id))
		{
			Id = CityHash64WithSeed(reinterpret_cast<const char*>(&Key), sizeof(Key), Id + 1);
		}
		UsedIds.Add(Id);
		return Id;
	}

	void AddNodes(const NodeArray& Nodes, uint64 ParentId, EChildKind Kind)
	{
		uint64 NumBefore = 0;
		for (const TNodeRef<Node>& Child : Nodes)
		{
			AddNode(*Child, MakeId(ParentId, SChildKey{Kind, NumBefore++}));
		}
	}

	void AddNode(const Node& InNode, uint64 Id)
	{
		const int32 NodeIndex = Snippet.NodesById.Num();
		check(Snippet.Nodes[NodeIndex] == &InNode);
		Snippet.NodesById.Add(SVstSnippet::SIdIndex{Id, NodeIndex});

		if (InNode.IsA<Identifier>())
		{
			AddNodes(InNode.As<Identifier>()._QualifierPreComments, Id, EChildKind::FirstTypeList);
			AddNodes(InNode.As<Identifier>()._QualifierPostComments, Id, EChildKind::SecondTypeList);
		}
		else if (InNode.IsA<TypeSpec>())
		{
			AddNodes(InNode.As<TypeSpec>()._TypeSpecComments, Id, EChildKind::FirstTypeList);
		}

		if (const TNodePtr<Clause>& Aux = InNode.GetAux(); Aux.IsValid())
		{
			AddNode(*Aux, MakeId(Id, SChildKey{EChildKind::Aux}));
		}

		AddNodes(InNode.GetPrefixComments(), Id, EChildKind::PrefixComment);
		AddNodes(InNode.GetPostfixComments(), Id, EChildKind::PostfixComment);

		uint64 NumChildren = 0;
		TMap<uint64, uint64> NumByNameHash;
		for (const TNodeRef<Node>& Child : InNode.GetChildren())
		{
			SChildKey Key;
			if (const Identifier* Name = GetDefinedIdentifier(*Child))
			{
				const CUTF8String& Text = Name->GetSourceText();
				const uint64 NameHash = CityHash64(Text.AsCString(), static_cast<SIZE_T>(Text.ByteLen()));
				Key = SChildKey{EChildKind::NamedDefinition, NumByNameHash.FindOrAdd(NameHash)++, NameHash};
			}
			else
			{
				Key = SChildKey{EChildKind::Child, NumChildren++};
			}
			AddNode(*Child, MakeId(Id, Key));
		}
	}

	SVstSnippet& Snippet;
	TSet<uint64> UsedIds;
};
} // namespace VstSerializerPrivate

SVstSnippet::SVstSnippet(const VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Snippet>& InRoot)
	: Root(InRoot)
{
	// The writer finds the nodes, so that they are in the order they are saved in.
	VstSerializerPrivate::FVstWriter Writer;
	Writer.WrittenNodes = &Nodes;
	Writer.WriteNode(*InRoot);

	VstSerializerPrivate::FVstIdMaker IdMaker(*this);
}

const VerseLegacy::Verse::Vst::Node* SVstSnippet::FindNode(uint64 Id) const
{
	const int32 Index = Algo::LowerBoundBy(NodesById, Id, [](const SIdIndex& Entry) { return Entry.Id; });
	return NodesById.IsValidIndex(Index) && NodesById[Index].Id == Id ? Nodes[NodesById[Index].NodeIndex] : nullptr;
}

uint64 SVstSnippet::GetId(const VerseLegacy::Verse::Vst::Node& InNode) const
{
	const int32 NodeIndex = Nodes.IndexOfByKey(&InNode);
	const SIdIndex* Entry = NodesById.FindByPredicate([NodeIndex](const SIdIndex& Other) { return Other.NodeIndex == NodeIndex; });
	checkf(NodeIndex != INDEX_NONE && Entry != nullptr, TEXT("Expected a node of the snippet."));
	return Entry->Id;
}

TArray64<uint8> SaveVstSnippet(const SVstSnippet& Snippet)
{
	VstSerializerPrivate::FVstWriter Writer;
	Writer.WriteU32(VstSerializerPrivate::Magic);
	Writer.WriteU32(VstSerializerPrivate::FormatVersion);
	Writer.WriteNode(*Snippet.Root);
	for (const SVstSnippet::SIdIndex& Entry : Snippet.NodesById)
	{
		Writer.WriteU64(Entry.Id);
		Writer.WriteU32(static_cast<uint32>(Entry.NodeIndex));
	}
	return MoveTemp(Writer.Bytes);
}

SVstSnippet LoadVstSnippet(FMemoryView Blob)
{
	using namespace VerseLegacy::Verse::Vst;

	VstSerializerPrivate::FVstReader Reader(Blob);
	if (Reader.ReadU32() != VstSerializerPrivate::Magic || Reader.ReadU32() != VstSerializerPrivate::FormatVersion)
	{
		return SVstSnippet();
	}

	const TNodePtr<Node> Root = Reader.ReadNode();
	if (Reader.HasFailed() || !Root.IsValid() || !Root->IsA<Snippet>())
	{
		return SVstSnippet();
	}

	SVstSnippet Result;
	Result.Root = Root.As<Snippet>();
	Result.Nodes = MoveTemp(Reader.Nodes);

	const int32 NumNodes = Result.Nodes.Num();
	Result.NodesById.Reserve(NumNodes);
	for (int32 Index = 0; Index < NumNodes; ++Index)
	{
		const uint64 Id = Reader.ReadU64();
		const uint32 NodeIndex = Reader.ReadU32();
		const bool bInOrder = Index == 0 || Id > Result.NodesById.Last().Id;
		if (Reader.HasFailed() || !bInOrder || NodeIndex >= static_cast<uint32>(NumNodes))
		{
			return SVstSnippet();
		}
		Result.NodesById.Add(SVstSnippet::SIdIndex{Id, static_cast<int32>(NodeIndex)});
	}
	if (!Reader.IsAtEnd())
	{
		return SVstSnippet();
	}
	return Result;
}

// SVstSnippet: one member, a range of the bytes SaveVstSnippet writes. No bytes if there is no root.
struct FVstSnippetNessBinding : Ness::ICustomBinding
{
	using Type = SVstSnippet;
	const Ness::FMemberId MemberIds[1];

	template <class Ids>
	FVstSnippetNessBinding(Ness::TCustomSpecifier<Ids, 1>& Spec)
		: MemberIds{Ids::IndexMember("Bytes")}
	{
		Spec.Members[0] = Ness::FMemberSpec(Ness::ESizeType::S32, Ness::FMemberSpec(Ness::SpecU8));
	}

	void Save(Ness::FMemberBuilder& Dst, const Type& Src, const Type* Default, const Ness::FSaveContext& Context) const
	{
		const TArray64<uint8> Blob = Src.Root.IsValid() ? SaveVstSnippet(Src) : TArray64<uint8>();
		Dst.AddRange(MemberIds[0], Ness::BuildLeafRange(Context.Scratch, Ness::ESizeType::S32, Blob.GetData(), static_cast<uint64>(Blob.Num())));
	}

	void Load(Type& Dst, Ness::FStructLoadView Src, Ness::ECustomLoadMethod Method) const
	{
		const auto Bytes = Ness::FMemberLoader(Src).GrabRange().AsLeaves().As<uint8>();
		Dst = Bytes.Num() == 0 ? Type() : LoadVstSnippet(FMemoryView(Bytes.begin(), static_cast<uint64>(Bytes.Num())));
	}

	static bool Diff(const Type& A, const Type& B, const Ness::FBindContext&) { return A.Root != B.Root; }
};
NESS_BLOB_BIND_CUSTOM_STRUCT(FVstSnippetNessBinding);
