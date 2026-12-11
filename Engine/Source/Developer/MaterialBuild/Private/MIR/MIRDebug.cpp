// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MIR/MIRDebug.h"
#include "MIR/MIRCommon.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRModuleAnalyzer.h"
#include "MIR/MIRValues.h"
#include "MIR/MIRTypes.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Materials/StringTemplate.h" // @todo: StringTemplate.h is a generic utility and should be moved out of Materials
#include "Shader/Preshader2Build.h"
#include "UObject/Class.h"

#if WITH_EDITOR

namespace MIR
{

// Loads the MIR Visualizer HTML template once and caches it. The template lives at
// {EngineContent}/Editor/Material/MaterialIRVisualizerTemplate.html and uses
// FStringTemplate placeholders %{material}, %{nodes}, %{edges}.
static const FStringTemplate* GetVisualizerTemplate()
{
	struct FCachedVisualizerTemplate
	{
		FStringTemplate Template;
		bool bValid = false;
	};

	static const FCachedVisualizerTemplate Cached = []()
	{
		FCachedVisualizerTemplate Result;
		const FString Path = FPaths::EngineContentDir() / TEXT("Editor/Material/MaterialIRVisualizerTemplate.html");
		FString Source;
		if (!FFileHelper::LoadFileToString(Source, *Path))
		{
			UE_LOGF(LogMIR, Warning, "MIR Visualizer: failed to load template '%ls'", *Path);
			return Result;
		}
		FStringTemplate::FErrorInfo ErrorInfo;
		if (!Result.Template.Load(MoveTemp(Source), ErrorInfo))
		{
			UE_LOGF(LogMIR, Warning, "MIR Visualizer: template parse error at line %d offset %d: %.*ls",
				ErrorInfo.Line, ErrorInfo.Offset, ErrorInfo.Message.Len(), ErrorInfo.Message.GetData());
			return Result;
		}
		Result.bValid = true;
		return Result;
	}();

	return Cached.bValid ? &Cached.Template : nullptr;
}


// Appends Str to Out with the escapes required to embed a string inside a JSON literal that will
// then be inlined into an HTML document; angle brackets and ampersand are unicode-escaped so the
// JSON cannot accidentally close the surrounding <script> tag.
static void AppendJsonEscaped(FString& Out, FStringView Str)
{
	for (TCHAR Ch : Str)
	{
		switch (Ch)
		{
			case TEXT('"'):  Out.Append(TEXT("\\\""));   break;
			case TEXT('\\'): Out.Append(TEXT("\\\\"));   break;
			case TEXT('\n'): Out.Append(TEXT("\\n"));    break;
			case TEXT('\r'): Out.Append(TEXT("\\r"));    break;
			case TEXT('\t'): Out.Append(TEXT("\\t"));    break;
			case TEXT('<'):  Out.Append(TEXT("\\u003c")); break;
			case TEXT('>'):  Out.Append(TEXT("\\u003e")); break;
			case TEXT('&'):  Out.Append(TEXT("\\u0026")); break;
			default:
				if ((uint32)Ch < 0x20)
				{
					Out.Appendf(TEXT("\\u%04x"), (uint32)Ch);
				}
				else
				{
					Out.AppendChar(Ch);
				}
				break;
		}
	}
}

// Appends Str to Out with the minimal HTML entity escaping needed when injecting plain text into
// element bodies and attribute values (used for the material name shown in the page header).
static void AppendHtmlEscaped(FString& Out, FStringView Str)
{
	for (TCHAR Ch : Str)
	{
		switch (Ch)
		{
			case TEXT('<'): Out.Append(TEXT("&lt;"));   break;
			case TEXT('>'): Out.Append(TEXT("&gt;"));   break;
			case TEXT('&'): Out.Append(TEXT("&amp;"));  break;
			case TEXT('"'): Out.Append(TEXT("&quot;")); break;
			default: Out.AppendChar(Ch); break;
		}
	}
}

// Returns the index of the uniform analysis allocated for a uniform value, INDEX_NONE when it has none.
static int32 GetUniformIndex(const FValue* Uniform)
{
	if (const FPrimitiveUniformRef* PrimitiveUniform = Uniform->As<FPrimitiveUniformRef>())
	{
		return PrimitiveUniform->Analysis_Uniform.Index;
	}
	if (const FTextureUniformRef* TextureUniform = Uniform->As<FTextureUniformRef>())
	{
		return TextureUniform->Analysis_Uniform.Index;
	}
	return Uniform->As<FTextureCollectionUniformRef>()->Analysis_Uniform.Index;
}

// Returns the id of a uniform in a dump: its index in its uniform table, after the index of the table unless it is the
// first one.
static FString BuildUniformId(const FValue* Uniform)
{
	const int32 Index = GetUniformIndex(Uniform);
	const TCHAR* Prefix = Uniform->As<FPrimitiveUniformRef>() ? TEXT("#") : TEXT("#T");
	if (Index == INDEX_NONE)
	{
		return FString::Printf(TEXT("%s?"), Prefix);
	}
	const int32 TableIndex = Uniform->Analysis_UniformTable().Index;
	return TableIndex > 0 ? FString::Printf(TEXT("%s%d.%d"), Prefix, TableIndex, Index) : FString::Printf(TEXT("%s%d"), Prefix, Index);
}

// Returns the name the frontend gives the uniform, its id when it gives none.
static FString BuildUniformName(const FValue* Uniform, const IFrontend* Frontend)
{
	FString Name = Frontend ? Frontend->GetUniformName(Uniform) : FString();
	return Name.IsEmpty() ? BuildUniformId(Uniform) : Name;
}

// Builds the inline identifier shown inside a value's box (operator op, constant value, uniform
// name, output property, subscript index, etc.). Empty when the value has no meaningful identifier.
static FString BuildValueName(const FValue* Value, const IFrontend* Frontend)
{
	FString Result;
	const FConstant* C = Value->As<FConstant>();
	if (C && C->Type.IsString())
	{
		Result = FString::Printf(TEXT("\"%.*s\""), C->String.Len, C->String.Ptr);
	}
	else if (C)
	{
		switch (C->Type.GetPrimitive().ScalarKind)
		{
			case EScalarKind::Boolean: Result = C->Boolean ? TEXT("true") : TEXT("false"); break;
			case EScalarKind::Integer: Result = FString::Printf(TEXT("%lld"), C->Integer); break;
			case EScalarKind::Float:   Result = FString::Printf(TEXT("%g"), C->Float); break;
			case EScalarKind::Double:  Result = FString::Printf(TEXT("%g"), C->Double); break;
			default: break;
		}
	}
	else if (const FRootOutput* SMO = Value->As<FRootOutput>())
	{
		Result = FString(*SMO->Name);
	}
	else if (const FSubscript* Sub = Value->As<FSubscript>())
	{
		if (Sub->Arg)
		{
			if (const FAggregate* Agg = Sub->Arg->Type.AsAggregate();
				Agg && Sub->Index >= 0 && Sub->Index < Agg->Attributes.Num())
			{
				Result = FString::Printf(TEXT(".%s"), *Agg->Attributes[Sub->Index].Name.ToString());
			}
			else if (Sub->Arg->Type.IsVector() && Sub->Index >= 0 && Sub->Index < 4)
			{
				Result = FString::Printf(TEXT(".%c"), TEXT("xyzw")[Sub->Index]);
			}
			else
			{
				Result = FString::Printf(TEXT("[%d]"), Sub->Index);
			}
		}
		else
		{
			Result = FString::Printf(TEXT("[%d]"), Sub->Index);
		}
	}
	else if (const FOperator* Op = Value->As<FOperator>())
	{
		Result = LexToString(Op->Op);
	}
	else if (const FExtern* Ext = Value->As<FExtern>())
	{
		Result = FString(Ext->GetInfo().Name);
	}
	else if (const FPrimitiveUniformRef* PU = Value->As<FPrimitiveUniformRef>())
	{
		Result = BuildUniformName(PU, Frontend);
	}
	else if (const FTextureUniformRef* TU = Value->As<FTextureUniformRef>())
	{
		Result = BuildUniformName(TU, Frontend);
	}
	return Result;
}

// Free-form text shown in the Details row of the side panel. Currently just the in-memory address,
// useful when correlating a node with logs or a debugger session.
static FString BuildValueDetail(const FValue* Value)
{
	return FString::Printf(TEXT("Address: 0x%p"), Value);
}

// Builds a comma-separated string of the value's EValueFlags. Skips the AnalyzedForStage*
// flags (always set after analysis) since they are noise for the panel; surfaces only the
// flags that say something interesting about the value's lifecycle.
static FString BuildValueFlags(const FValue* Value)
{
	FString Out;
	auto Add = [&](const TCHAR* Name)
	{
		if (!Out.IsEmpty())
		{
			Out.Append(TEXT(", "));
		}
		Out.Append(Name);
	};
	if (Value->HasFlags(EValueFlags::Uniform))
	{
		Add(TEXT("Uniform"));
	}
	if (Value->HasFlags(EValueFlags::Preshader))
	{
		Add(TEXT("Preshader"));
	}
	if (Value->HasFlags(EValueFlags::PreshaderOut))
	{
		Add(TEXT("PreshaderOut"));
	}
	if (Value->HasFlags(EValueFlags::TrivialTailSwizzle))
	{
		Add(TEXT("TrivialTailSwizzle"));
	}
	return Out;
}

// Builds a per-entry-point summary of the value's EGraphProperties. Each entry point that has at least one
// property set contributes a "EP<i>: Prop1, Prop2" segment; segments are separated by " | ". Entry points
// with no properties are skipped, and the empty string is returned if no entry point has any.
static FString BuildGraphProperties(const FValue* Value, const MIR::FModule& Module)
{
	FString Out;
	for (const int32 EntryPointIndex : Module.GetAnalyzedEntryPoints())
	{
		FString PerEntryPoint;
		auto Add = [&](const TCHAR* Name)
		{
			if (!PerEntryPoint.IsEmpty())
			{
				PerEntryPoint.Append(TEXT(", "));
			}
			PerEntryPoint.Append(Name);
		};

		if (Value->HasAccumulatedGraphProperties(EGraphProperties::PixelStageOnly, EntryPointIndex))
		{
			if (Value->HasGraphProperties(EGraphProperties::PixelStageOnly))
			{
				Add(TEXT("PixelStageOnly[source]"));
			}
			else
			{
				Add(TEXT("PixelStageOnly"));
			}
		}

		if (Value->HasAccumulatedGraphProperties(EGraphProperties::ReadsPixelNormal, EntryPointIndex))
		{
			if (Value->HasGraphProperties(EGraphProperties::ReadsPixelNormal))
			{
				Add(TEXT("ReadsPixelNormal[source]"));
			}
			else
			{
				Add(TEXT("ReadsPixelNormal"));
			}
		}

		if (PerEntryPoint.IsEmpty())
		{
			continue;
		}

		if (!Out.IsEmpty())
		{
			Out.Append(TEXT(" | "));
		}
		Out.Appendf(TEXT("EP%d: %s"), EntryPointIndex, *PerEntryPoint);
	}
	return Out;
}

// Builds the label rendered on the edge for a given use index. Only kinds where the use has a
// meaningful name (operator operands, branch arms, composite components) get a label; every other
// kind gets an empty string. Subscript intentionally returns empty since the use is implicit and
// the index is shown inside the node box already.
static FString BuildUseLabel(const FValue* Value, int32 UseIndex)
{
	if (const FComposite* C = Value->As<FComposite>())
	{
		if (const FAggregate* Agg = C->Type.AsAggregate();
			Agg && UseIndex >= 0 && UseIndex < Agg->Attributes.Num())
		{
			return Agg->Attributes[UseIndex].Name.ToString();
		}
		if (C->Type.IsVector() && UseIndex >= 0 && UseIndex < 4)
		{
			FString S; S.AppendChar(TEXT("xyzw")[UseIndex]); return S;
		}
		return FString::FromInt(UseIndex);
	}
	if (Value->As<FBranch>())
	{
		static const TCHAR* Uses[] = { TEXT("condition"), TEXT("true"), TEXT("false") };
		if (UseIndex >= 0 && UseIndex < 3)
		{
			return Uses[UseIndex];
		}
	}
	if (FSwitch const* Switch = Value->As<FSwitch>())
	{
		if (UseIndex == FSwitch::SelectorUseIndex)
		{
			return TEXT("selector");
		}
		if (UseIndex >= FSwitch::DefaultUseIndex)
		{
			// The labels selecting this arm, e.g. "default, case 2" or "case 0, case 3".
			FString Name = UseIndex == FSwitch::DefaultUseIndex ? TEXT("default") : FString();
			const TConstArrayView<uint8> CaseArms = Switch->GetCaseArms();
			for (int32 CaseIndex = 0; CaseIndex < CaseArms.Num(); ++CaseIndex)
			{
				if (FSwitch::DefaultUseIndex + CaseArms[CaseIndex] == UseIndex)
				{
					Name += Name.IsEmpty() ? TEXT("") : TEXT(", ");
					Name += FString::Printf(TEXT("case %d"), CaseIndex);
				}
			}
			return Name;
		}
	}
	if (Value->As<FLoop>())
	{
		static const TCHAR* Uses[] = { TEXT("init"), TEXT("count"), TEXT("value"), TEXT("next"), TEXT("condition") };
		if (UseIndex >= 0 && UseIndex < 5)
		{
			return Uses[UseIndex];
		}
	}
	if (Value->As<FOperator>())
	{
		static const TCHAR* Uses[] = { TEXT("a"), TEXT("b"), TEXT("c") };
		if (UseIndex >= 0 && UseIndex < 3)
		{
			return Uses[UseIndex];
		}
	}
	return FString();
}

// Helper struct that owns all the state needed to build the Cytoscape graph: streaming node JSON,
// edge dedup with per-stage merging, and the BFS scratch buffers reused across entry points.
struct FDebugDumpIRUseGraphState
{
	// (src node, tgt node, useIndex) -> (stage mask, source FValue used to render the use label).
	struct FEdgeSlot
	{
		uint8 StageMask = 0;
		const FValue* SrcValue = nullptr;

		// True iff at least one entry point that traverses this edge actually reads from it given the consumer's
		// LiveComponentMask. Edges that are dead in every entry point they appear in are rendered gray to signal
		// "the use exists in the static graph but no live consumer reads it".
		bool bLive = false;
	};

	const MIR::FModule* Module = nullptr;
	FStringView MaterialName;

	// Frontend naming the uniforms, if any.
	const IFrontend* Frontend = nullptr;

	// Each FValue gets one node id the first time it is reached.
	TMap<const FValue*, int32> NodeIds;

	// Each SetMaterialOutput is duplicated per entry point (one for Pixel, one for Compute, etc.),
	// so naive per-FValue keying creates a separate node per stage. We collapse them by Name so a
	// single visualization node represents the logical output, and the per-stage edges to its
	// arg(s) merge via the existing edge dedup logic.
	TMap<FStringView, int32> OutputIdsByName;
	FString FilePath;
	int32 NextNodeId = 0;
	FString NodesJson;
	bool bFirstNode = true;

	TMap<TTuple<int32, int32, int32>, FEdgeSlot> Edges;

	// BFS scratch, allocated once and reset per entry point.
	TSet<const FValue*> Visited;
	TArray<const FValue*> Stack;

	// Crawls the IR graph back from each entry-point's outputs and writes a self-contained
	// interactive HTML visualization to FilePath.
	void Run()
	{
		const FStringTemplate* Template = GetVisualizerTemplate();
		if (!Template)
		{
			return;
		}

		// Crawl each entry point separately so we can tag every visited use with the stage it
		// originated from. Edges shared across entry points get their stage bits OR-merged in
		// FEdgeSlot, which the JS later renders as a striped multi-color edge.
		for (const int32 EntryIdx : Module->GetAnalyzedEntryPoints())
		{
			CrawlEntryPoint(EntryIdx, Module->GetEntryPoint(EntryIdx));
		}

		FString MaterialHtml;
		AppendHtmlEscaped(MaterialHtml, MaterialName);
		MaterialHtml.Append(TEXT(" <span class=\"timestamp\">"));
		AppendHtmlEscaped(MaterialHtml, FDateTime::Now().ToString());
		MaterialHtml.Append(TEXT("</span>"));

		TMap<FString, FString> Params;
		Params.Reserve(Template->GetNumNamedParameters());
		Params.Add(TEXT("material"), MoveTemp(MaterialHtml));
		Params.Add(TEXT("nodes"),    MoveTemp(NodesJson));
		Params.Add(TEXT("edges"),    BuildEdgesJson());

		FStringTemplateResolver Resolver(*Template, Template->GetTemplateString().Len() + 1024);
		Resolver.SetParameterMap(&Params);
		const FString Html = Resolver.Finalize();

		FFileHelper::SaveStringToFile(Html, *FilePath);
	}

	// Walks the IR back from one entry point's outputs, populating NodeIds/NodesJson with nodes and
	// Edges with per-(src, tgt, useIndex) FEdgeSlot entries whose stage mask is OR-merged across entry
	// points sharing the same use.
	void CrawlEntryPoint(int32 EntryPointIndex, const MIR::FModule::FEntryPoint& EP)
	{
		Visited.Reset();
		Stack.Reset();

		for (const FValue* Output : EP.Outputs)
		{
			if (Output)
			{
				Stack.Push(Output);
			}
		}

		while (!Stack.IsEmpty())
		{
			const FValue* Value = Stack.Pop();
			if (Visited.Contains(Value))
			{
				continue;
			}
			Visited.Add(Value);

			const int32 SrcId = GetOrAddNodeId(Value);

			// Consumer's accumulated live mask for this entry point. Used to decide which use edges actually
			// contribute (live) versus exist only in the static graph (dead).
			const FComponentMask ConsumerLiveMask = Value->GetLiveComponents(EntryPointIndex);

			// UseIndex must mirror the original operand position even when an operand is null,
			// so BuildUseLabel produces the right label ("a"/"b"/"c", aggregate field name, etc.).
			TConstArrayView<FValue*> Uses = Value->GetUsesInStage(EP.Stage);
			for (int32 UseIndex = 0; UseIndex < Uses.Num(); ++UseIndex)
			{
				const FValue* Use = Uses[UseIndex];
				if (!Use)
				{
					continue;
				}
				const int32 TgtId = GetOrAddNodeId(Use);
				FEdgeSlot& Slot = Edges.FindOrAdd(MakeTuple(SrcId, TgtId, UseIndex));
				Slot.StageMask |= (uint8)(1u << (uint32)EP.Stage);
				Slot.SrcValue = Value;

				// An edge is live in this entry point iff the consumer reads any bits of the use given its live
				// mask. Stays sticky-true once any traversed entry point finds it live.
				if (Value->MapComponentsToUse(UseIndex, ConsumerLiveMask) != 0)
				{
					Slot.bLive = true;
				}

				Stack.Push(Use);
			}
		}
	}

	// Returns the node id for Value, emitting a fresh node entry the first time Value is seen.
	// SetMaterialOutput values are deduplicated by Name so that all per-stage instances share a
	// single visual node.
	int32 GetOrAddNodeId(const FValue* Value)
	{
		int32 ExistingId;
		if (Find(NodeIds, Value, ExistingId))
		{
			return ExistingId;
		}

		const int32 Id = NextNodeId;
		if (const FRootOutput* SMO = Value->As<FRootOutput>())
		{
			const FStringView Key = SMO->Name.ToView();
			if (Find(OutputIdsByName, Key, ExistingId))
			{
				NodeIds.Add(Value, ExistingId);
				return ExistingId;
			}
			OutputIdsByName.Add(Key, Id);
		}

		NodeIds.Add(Value, Id);
		EmitNodeJson(Value, Id);
		++NextNodeId;
		return Id;
	}

	// Appends one node entry (a Cytoscape `{data:{...}}` object) to NodesJson. Each field here
	// mirrors something the JS side reads — keep them in sync with the visualizer template.
	void EmitNodeJson(const FValue* Value, int32 Id)
	{
		if (!bFirstNode)
		{
			NodesJson.Append(TEXT(","));
		}
		bFirstNode = false;
		NodesJson.Appendf(TEXT("{\"data\":{\"id\":\"n%d\",\"label\":\""), Id);
		AppendJsonEscaped(NodesJson, LexToString(Value->Kind));
		NodesJson.Append(TEXT("\",\"sub\":\""));
		AppendJsonEscaped(NodesJson, BuildValueName(Value, Frontend));
		NodesJson.Append(TEXT("\",\"type\":\""));
		AppendJsonEscaped(NodesJson, Value->Type.IsPoison() ? FString(TEXT("???")) : Value->Type.GetSpelling());
		NodesJson.Append(TEXT("\",\"detail\":\""));
		AppendJsonEscaped(NodesJson, BuildValueDetail(Value));
		NodesJson.Append(TEXT("\",\"cat\":\""));
		NodesJson.Append(AsInstruction(Value) ? TEXT("instr") : TEXT("value"));
		NodesJson.Append(TEXT("\",\"const\":"));
		NodesJson.Append(Value->IsConstant() ? TEXT("true") : TEXT("false"));
		NodesJson.Append(TEXT(",\"flags\":\""));
		AppendJsonEscaped(NodesJson, BuildValueFlags(Value));
		NodesJson.Append(TEXT("\",\"props\":\""));
		AppendJsonEscaped(NodesJson, BuildGraphProperties(Value, *Module));
		NodesJson.Append(TEXT("\",\"preshader\":\""));
		NodesJson.Append(Value->HasFlags(EValueFlags::Preshader) ? TEXT("yes") : TEXT("no"));
		NodesJson.Append(TEXT("\"}}"));
	}

	// Builds the edges section of the Cytoscape JSON from the deduped edge map. Each (src, tgt,
	// useIndex) becomes one entry carrying its merged stage mask.
	FString BuildEdgesJson() const
	{
		FString Out;
		bool bFirst = true;
		int32 EdgeId = 0;
		for (const auto& Pair : Edges)
		{
			if (!bFirst)
			{
				Out.Append(TEXT(","));
			}
			bFirst = false;

			const int32 SrcId = Pair.Key.Get<0>();
			const int32 TgtId = Pair.Key.Get<1>();
			const int32 UseIndex = Pair.Key.Get<2>();
			const FEdgeSlot& Slot = Pair.Value;

			Out.Appendf(TEXT("{\"data\":{\"id\":\"e%d\",\"source\":\"n%d\",\"target\":\"n%d\",\"label\":\""), EdgeId++, SrcId, TgtId);
			AppendJsonEscaped(Out, BuildUseLabel(Slot.SrcValue, UseIndex));
			Out.Append(TEXT("\",\"stages\":["));
			AppendStageList(Out, Slot.StageMask);
			Out.Appendf(TEXT("],\"dead\":%s}}"), Slot.bLive ? TEXT("false") : TEXT("true"));
		}
		return Out;
	}

	// Appends the JSON-quoted stage names whose bit is set in StageMask, comma-separated.
	static void AppendStageList(FString& Out, uint8 StageMask)
	{
		bool bFirst = true;
		for (uint32 StageBit = 0; StageBit < (uint32)NumStages; ++StageBit)
		{
			if (!(StageMask & (1u << StageBit)))
			{
				continue;
			}
			if (!bFirst)
			{
				Out.Append(TEXT(","));
			}
			bFirst = false;
			Out.Appendf(TEXT("\"%s\""), LexToString((EStage)StageBit));
		}
	}
};

void DebugDumpIRUseGraph(FStringView MaterialName, const MIR::FModule& Module, const FString& FilePath, const IFrontend* Frontend)
{
	FDebugDumpIRUseGraphState State;
	State.Module = &Module;
	State.MaterialName = MaterialName;
	State.FilePath = FilePath;
	State.Frontend = Frontend;
	State.Run();
}

/* Module IR to textual representation dumping */

// Returns whether given instruction kind has a number of arguments that varies per instance, such as the Operator
// instruction which can have one, two or three arguments, or a switch, which has one per case.
static bool InstrHasVariableArgCount(MIR::EValueKind Kind)
{
	return Kind == MIR::VK_Operator || Kind == MIR::VK_Loop || Kind == MIR::VK_Switch;
}

// Helper struct to wrap the state used during IR to text dumping.
struct FDebugDumpIRState
{
	// The module we are printing the IR for.
	const MIR::FModule* Module{};

	// Analysis of the module to print preshader information from, if any.
	const FModuleAnalysisResult* AnalysisResult{};

	// Frontend naming the uniforms, if any.
	const IFrontend* Frontend{};

	// Output string containing the generated result.
	FString Out{}; 

	// String used for temporary operations. Clear before use.
	FString Temp{};

	// Maps values to an incrementing id. Used to give values a "name" for future referencing (e.g. "%6")
	TMap<const FValue*, uint32> ValueToIdMap{};

	// Counter used to assign an id to encountered values.
	uint32 InstrIdCounter{};

	// Array of encountered parameters. Used later on to generate the a recap of all referenced parameters.
	TArray<TPair<uint32, const FValue*>> ReferencedUniforms{};
	
	// Array of encountered user HLSL functions.
	TArray<const MIR::FFunctionHLSL*> ReferencedFunctionHLSLs{};

	int32 CurrentEntryPointIndex{};

	// Stage we're currently emitting to.
	MIR::EStage CurrentStage{};

	// Material name, displayed in the dump header.
	FStringView MaterialName{};

	// Descriptions of the origins of each value, see DebugDumpIR(). When null, metadata rendering is skipped.
	const TMultiMap<const FValue*, FStringView>* ValueOrigins{};

	// Distinct origin descriptions referenced by the emitted !N tags, in !N order.
	TArray<FStringView> ValueOriginsList{};

	// ValueOrigin tag (!N) assigned to each origin description; equal descriptions share a tag.
	TMap<FStringView, int32> ValueOriginToIndex{};

	// Prints a block of instructions to `Out`. Indentation indicates how many levels of indentation to put
	// to the left of printed instruction.
	// Iterates the block's instructions in order, appending each line.
	void AppendBlock(const FBlock& Block, int32 Indentation)
	{
		for (FInstruction* Instr = Block.Instructions; Instr; Instr = Instr->GetNext(CurrentEntryPointIndex))
		{
			AppendInstruction(Instr, Indentation);
		}
	}

	// Appends a single instruction line: "<left column>opcode (uses) <properties> <Users=N> [origin]".
	void AppendInstruction(FInstruction* Instr, int32 Indentation)
	{
		// Left column: "%4 = " for referenceable instructions, blank otherwise.
		Temp.Empty();
		if (Instr->Kind != VK_RootOutput)
		{
			Temp.Appendf(TEXT("%%%u = "), ReferenceInstruction(Instr));
		}
		AppendLeftColumn(Indentation, Temp);

		// Opcode and use list.
		Out.Append(LexToString(Instr->Kind));
		Out.Append(TEXT(" ("));
	
		// Composites take a kind-specific path. Everything else uses the generic walker.
		if (const FComposite* Composite = Instr->As<FComposite>())
		{
			AppendCompositeUses(Composite);
		}
		else
		{
			AppendGenericInstructionUses(Instr, Indentation);
		}
		
		Out.Append(TEXT(")"));

		// Trailing metadata.
		AppendInstructionProperties(Instr);
		Out.Appendf(TEXT(" <Users=%d>"), Instr->Linkage[CurrentEntryPointIndex].NumUsers);
		AppendValueOriginTag(Instr);

		Out.Append(TEXT("\n"));
	}

	// Generic use list: comma-separated "<type> <ref>" entries. Variable-arg-count kinds skip null slots; otherwise
	// nulls render as "null". Uses that live in a child block are inlined as "{ ... }" before the reference.
	void AppendGenericInstructionUses(FInstruction* Instr, int32 Indentation)
	{
		bool bAddComma = false;
		TArray<const FBlock*, TInlineAllocator<2>> AppendedBlocks;
		TConstArrayView<FValue*> Uses = Instr->GetUsesInStage(CurrentStage);
		for (int32 UseIndex = 0; UseIndex < Uses.Num(); ++UseIndex)
		{
			const FValue* Use = Uses[UseIndex];
			if (!Use && InstrHasVariableArgCount(Instr->Kind))
			{
				continue;
			}

			if (bAddComma)
			{
				Out.Append(TEXT(", "));
			}
			bAddComma = true;

			if (!Use)
			{
				Out.Append(TEXT("null"));
				continue;
			}

			Out.Appendf(TEXT("%s "), *Use->Type.GetSpelling());

			const FBlock* UseBlock = Instr->GetTargetBlockForUse(CurrentEntryPointIndex, UseIndex);
			// Several uses can share a child block (e.g. a loop's next value and exit condition), so print it once.
			if (UseBlock != Instr->GetBlock(CurrentEntryPointIndex) && UseBlock->Instructions && !AppendedBlocks.Contains(UseBlock))
			{
				AppendedBlocks.Add(UseBlock);
				Out.Append(TEXT("{\n"));
				AppendBlock(*UseBlock, Indentation + 1);

				AppendLeftColumn(Indentation, TEXT(""));
				Out.Append(TEXT("} "));
			}

			AppendValueReference(Use);
		}
	}

	// Composite use list. Aggregate and tuple composites render sparsely as "index: <type> <ref>" for live, non-null
	// components only. Primitive composites keep positional layout, with dead lanes as "disabled" and missing
	// components as "null" so the partial liveness mask is visible at a glance.
	void AppendCompositeUses(const FComposite* Composite)
	{
		TConstArrayView<FValue*> Components = Composite->GetComponents();
		const bool bIsCompound = Composite->Type.IsCompound();

		bool bAddComma = false;
		for (int32 i = 0; i < Components.Num(); ++i)
		{
			const bool bLive = Composite->IsComponentLive(i, CurrentEntryPointIndex);
			const FValue* Component = Components[i];

			if (bIsCompound)
			{
				if (!bLive || !Component)
				{
					continue;
				}

				if (bAddComma)
				{
					Out.Append(TEXT(", "));
				}
				bAddComma = true;

				Out.Appendf(TEXT("%d: %s "), i, *Component->Type.GetSpelling());
				AppendValueReference(Component);
			}
			else
			{
				if (bAddComma)
				{
					Out.Append(TEXT(", "));
				}
				bAddComma = true;

				if (!bLive)
				{
					Out.Append(TEXT("disabled"));
					continue;
				}
				if (!Component)
				{
					Out.Append(TEXT("null"));
					continue;
				}

				Out.Appendf(TEXT("%s "), *Component->Type.GetSpelling());
				AppendValueReference(Component);
			}
		}
	}

	// Appends extra information regarding the instruction.
	void AppendInstructionProperties(const FInstruction* Instr)
	{
		if (const FRootOutput* RootOutput = Instr->As<FRootOutput>())
		{
			Out.Appendf(TEXT(" \"%s\""), *RootOutput->Name);
		}
		else if (const FOperator* Operator = Instr->As<FOperator>())
		{
			Out.Appendf(TEXT(" \"%s\""), LexToString(Operator->Op));
		}
		else if (const FSubscript* Subscript = Instr->As<FSubscript>())
		{
			if (Subscript->Arg->Type.IsVector())
			{
				check(Subscript->Index < 4);
				Out.Appendf(TEXT(" .%c"), TEXT("XYZW")[Subscript->Index]);
			}
			else
			{
				Out.Appendf(TEXT(" Index=%d"), Subscript->Index);
			}
		}
		else if (const FTextureRead* TextureRead = Instr->As<FTextureRead>())
		{
			Out.Appendf(TEXT(" Mode=\"%s\""), MIR::LexToString(TextureRead->Mode));
			Out.Appendf(TEXT(" SamplerSourceMode=\"%s\""), *StaticEnum<ESamplerSourceMode>()->GetDisplayNameTextByValue(TextureRead->SamplerSourceMode).ToString());
			Out.Appendf(TEXT(" SamplerType=\"%s\""), *StaticEnum<EMaterialSamplerType>()->GetDisplayNameTextByValue(TextureRead->SamplerType).ToString());
			Out.Appendf(TEXT(" AutomaticViewMipBias=%d"), TextureRead->bAutomaticViewMipBias ? 1 : 0);
		}
		else if (const FApplyAddressMode* ApplyAddressMode = Instr->As<FApplyAddressMode>())
		{
			Out.Appendf(TEXT(" AddressX=\"%s\""), *StaticEnum<TextureAddress>()->GetDisplayNameTextByValue(ApplyAddressMode->AddressX).ToString());
			Out.Appendf(TEXT(" AddressY=\"%s\""), *StaticEnum<TextureAddress>()->GetDisplayNameTextByValue(ApplyAddressMode->AddressY).ToString());
			if (ApplyAddressMode->Type.GetPrimitive().NumColumns >= 3)
			{
				Out.Appendf(TEXT(" AddressZ=\"%s\""), *StaticEnum<TextureAddress>()->GetDisplayNameTextByValue(ApplyAddressMode->AddressZ).ToString());
			}
		}
		else if (const FPartialDerivative* Derivative = Instr->As<FPartialDerivative>())
		{
			Out.Append(Derivative->Axis == MIR::EDerivativeAxis::X ? TEXT(" \"ddx\"") : TEXT(" \"ddy\""));
		}
		else if (const FCall* Call = Instr->As<FCall>())
		{
			if (Call->Function->Kind == MIR::FFunctionKind::HLSL)
			{
				ReferencedFunctionHLSLs.AddUnique(static_cast<const MIR::FFunctionHLSL*>(Call->Function));
				Out.Appendf(TEXT(" FunctionHLSL=\"%s\""), Call->Function->Name.GetData());
			}
			else if (Call->Function->Kind == MIR::FFunctionKind::Graph)
			{
				Out.Appendf(TEXT(" FunctionGraph=\"%.*s\""), Call->Function->Name.Len(), Call->Function->Name.GetData());
			}
		}
		else if (const FCallParameterOutput* CallOutput = Instr->As<FCallParameterOutput>())
		{
			Out.Appendf(TEXT(" Output=\"%s\""), *CallOutput->Call->As<FCall>()->Function->GetOutputParameter(CallOutput->Index).Name.ToString());
		}
		else if (const FExtern* Extern = Instr->As<FExtern>())
		{
			Out.Appendf(TEXT(" \"%s\" "), Extern->GetInfo().Name.GetData());
			Extern->EmitDebugInfo(Out);
		}

		if (Instr->HasFlags(MIR::EValueFlags::PreshaderOut))
		{
			Out.Appendf(TEXT(" PreshaderOut"));
		}
		else if (Instr->HasFlags(MIR::EValueFlags::Preshader))
		{
			Out.Appendf(TEXT(" Preshader"));
		}
		if (Instr->HasFlags(MIR::EValueFlags::TrivialTailSwizzle))
		{
			Out.Appendf(TEXT(" TrivialTailSwizzle"));
		}
	}

	// Appends a reference to the specified value. This will look like "%x" if Value is an
	// instruction, otherwise it will inline information regarding the value.
	void AppendValueReference(const FValue* Value)
	{
		if (ValueToIdMap.Contains(Value))
		{
			Out.Appendf(TEXT("%%%u"), ValueToIdMap[Value]);
			return;
		}

		if (Value->As<FInvalid>())
		{
			Out.Append(TEXT("Invalid"));
		}
		else if (const FConstant* Constant = Value->As<FConstant>())
		{
			if (Constant->Type.IsString())
			{
				Out.Appendf(TEXT("\"%.*s\""), Constant->String.Len, Constant->String.Ptr);
			}
			else if (Constant->Type.IsBoolScalar())
			{
				Out.Append(Constant->Boolean ? TEXT("true") : TEXT("false"));
			}
			else if (Constant->Type.IsInteger())
			{
				Out.Appendf(TEXT("%lld"), Constant->Integer);
			}
			else if (Constant->Type.IsFloat())
			{
				Out.Appendf(TEXT("%.5ff"), Constant->Float);
			}
			else if (Constant->Type.IsDouble())
			{
				Out.Appendf(TEXT("%.8f"), Constant->Double);
			}
			else
			{
				UE_MIR_UNREACHABLE();
			}
		}
		else if (const FPrimitiveUniformRef* PrimitiveUniform = Value->As<FPrimitiveUniformRef>())
		{
			const TCHAR* PreshaderText = TEXT("");
			if (Value->HasFlags(MIR::EValueFlags::PreshaderOut))
			{
				PreshaderText = TEXT(" PreshaderOut");
			}
			else if (Value->HasFlags(MIR::EValueFlags::Preshader))
			{
				PreshaderText = TEXT(" Preshader");
			}

			Out.Appendf(TEXT("[Uniform %s \"%s\"%s]"), *BuildUniformId(PrimitiveUniform), *GetUniformName(PrimitiveUniform), PreshaderText);
			ReferencedUniforms.AddUnique({ (uint32)GetUniformIndex(PrimitiveUniform), PrimitiveUniform });
		}
		else if (const FTextureUniformRef* TextureUniform = Value->As<FTextureUniformRef>())
		{
			Out.Appendf(TEXT("[Uniform %s \"%s\"]"), *BuildUniformId(TextureUniform), *GetUniformName(TextureUniform));
			ReferencedUniforms.AddUnique({ (uint32)GetUniformIndex(TextureUniform), TextureUniform });
		}
		else if (const FFunctionParameterValue* FunctionParameter = Value->As<FFunctionParameterValue>())
		{
			Out.Appendf(TEXT("[%s Parameter=%d]"), LexToString(Value->Kind), FunctionParameter->ParameterIndex);
		}
		else
		{
			Out.Appendf(TEXT("[%s]"), LexToString(Value->Kind));
		}
	}

	// Gets the instruction reference.
	uint32 ReferenceInstruction(const FInstruction* Instr)
	{
		uint32 Id;
		if (!MIR::Find(ValueToIdMap, static_cast<const FValue*>(Instr), Id))
		{
			Id = InstrIdCounter++;
			ValueToIdMap.Add(Instr, Id);
		}
		return Id;
	}
	
	// Emits indentation followed by LeftColumn, right-aligned to a fixed 8-char column so all the
	// '=' signs that follow line up vertically across the whole dump.
	void AppendLeftColumn(int32 Indentation, FStringView LeftColumn)
	{
		for (int32 i = 0; i < Indentation; ++i)
		{
			Out.Append("        ");
		}
		
		// Put some padding so that all '=' are aligned to the right.
		for (int32 i = 0, Spaces = 8 - LeftColumn.Len(); i < Spaces; ++i)
		{
			Out.Append(TEXT(" "));
		}

		Out += LeftColumn;
	}

	// Adapted from the AppendUniformLocation utility function in Preshader2.cpp, but applied to MIR type.
	void AppendUniformLocation(const FValue* Value, FString& InoutResult)
	{
		check(Value->Analysis_PreshaderOffset);

		static const TCHAR* LinearSwizzles[4][5] =
		{
			{ TEXT(".?"), TEXT(".x"), TEXT(".xy"), TEXT(".xyz"), TEXT(".xyzw") },
			{ TEXT(".?"), TEXT(".y"), TEXT(".yz"), TEXT(".yzw"), TEXT(".????") },
			{ TEXT(".?"), TEXT(".z"), TEXT(".zw"), TEXT(".???"), TEXT(".????") },
			{ TEXT(".?"), TEXT(".w"), TEXT(".??"), TEXT(".???"), TEXT(".????") },
		};

		FPrimitive Primitive = Value->Type.GetPrimitive();
		EScalarKind ScalarKind = Primitive.ScalarKind;
		int32 Dimension = Primitive.NumComponents();
		int32 Offset = Value->Analysis_PreshaderOffset - 1;			// One is added to preshader offsets, so zero can represent none, subtract that here.

		// Bools are bit-packed, with a bit offset (word * 32 + bit) rather than a word offset.
		if (ScalarKind == EScalarKind::Boolean)
		{
			int32 WordOffset = Offset / 32;
			int32 BitOffset = Offset % 32;
			InoutResult.Appendf(TEXT("[%d]%s "), WordOffset / 4, LinearSwizzles[WordOffset % 4][1]);
			if (Dimension > 1)
			{
				InoutResult.Appendf(TEXT("bits %d-%d"), BitOffset, BitOffset + Dimension - 1);
			}
			else
			{
				InoutResult.Appendf(TEXT("bit %d"), BitOffset);
			}
			return;
		}

		int32 WordCount;
		if (const FPrimitiveUniformRef* Parameter = Value->As<FPrimitiveUniformRef>())
		{
			WordCount = Parameter->Analysis_NumComponents();
		}
		else
		{
			WordCount = Primitive.NumComponents();
		}

		if (ScalarKind == EScalarKind::Double)
		{
			WordCount *= 2;
		}

		// Note that the Preshader system supports locations that span float4 buffer elements, such as LWC/Double.  So we need to wrap across buffer
		// elements in order to communicate that.  For example, a 3-element double would display as [1].xyzw, [2].xy, indicating that
		// it uses 6 words across two buffer elements.
		bool bNeedComma = false;
		while (WordCount > 0)
		{
			if (bNeedComma)
			{
				InoutResult.Append(TEXT(", "));
			}
			bNeedComma = true;

			// Figure out how many words we need to print at the current offset
			int32 WordsToPrint = FMath::Min(4 - Offset % 4, WordCount);
			InoutResult.Appendf(TEXT("[%d]%s"), Offset / 4, LinearSwizzles[Offset % 4][WordsToPrint]);

			WordCount -= WordsToPrint;
			Offset += WordsToPrint;
		}
	}
	
	// Appends a !N tag for each origin associated with this instruction.
	void AppendValueOriginTag(const FInstruction* Instr)
	{
		if (!ValueOrigins)
		{
			return;
		}

		TArray<FStringView, TInlineAllocator<4>> Origins;
		ValueOrigins->MultiFind(static_cast<const FValue*>(Instr), Origins);

		for (FStringView Origin : Origins)
		{
			int32 Id;
			if (!MIR::Find(ValueOriginToIndex, Origin, Id))
			{
				Id = ValueOriginsList.Num();
				ValueOriginsList.Add(Origin);
				ValueOriginToIndex.Add(Origin, Id);
			}
			Out.Appendf(TEXT(" !%d"), Id);
		}
	}

	FString GetUniformName(const FValue* Uniform) const
	{
		return Frontend ? Frontend->GetUniformName(Uniform) : FString();
	}

	// Prints the uniform recap section.
	void DumpReferencedParameters()
	{
		if (ReferencedUniforms.IsEmpty())
		{
			return;
		}

		// Dump the list of referenced uniforms, the ones of a uniform table together.
		ReferencedUniforms.Sort([](const auto& Param1, const auto& Param2)
		{
			if (Param1.Value->Analysis_UniformTableIndex != Param2.Value->Analysis_UniformTableIndex)
			{
				return Param1.Value->Analysis_UniformTableIndex < Param2.Value->Analysis_UniformTableIndex;
			}
			return (Param1.Value->Analysis_PreshaderOffset != Param2.Value->Analysis_PreshaderOffset)
				? Param1.Value->Analysis_PreshaderOffset < Param2.Value->Analysis_PreshaderOffset
				: Param1.Key < Param2.Key;
		});

		Out.Append(TEXT("\n; Referenced uniforms\n"));
		for (const auto& ParamPair : ReferencedUniforms)
		{
			const FValue* Value = ParamPair.Value;
			if (const FPrimitiveUniformRef* PrimitiveUniform = Value->As<FPrimitiveUniformRef>())
			{
				AppendUniformLocation(PrimitiveUniform, Out);

				Out.Appendf(TEXT(" = %s Name=\"%s\" Type=\"%s\" Mask=.%s%s%s%s\n"),
					*BuildUniformId(PrimitiveUniform),
					*GetUniformName(PrimitiveUniform),
					*PrimitiveUniform->Type.GetSpelling(),
					(PrimitiveUniform->Analysis_ComponentMask & (1 << 0)) ? TEXT("x") : TEXT(""),
					(PrimitiveUniform->Analysis_ComponentMask & (1 << 1)) ? TEXT("y") : TEXT(""),
					(PrimitiveUniform->Analysis_ComponentMask & (1 << 2)) ? TEXT("z") : TEXT(""),
					(PrimitiveUniform->Analysis_ComponentMask & (1 << 3)) ? TEXT("w") : TEXT(""));
			}
			else if (const FTextureUniformRef* TextureUniform = Value->As<FTextureUniformRef>())
			{
				Out.Appendf(TEXT("%s = Name=\"%s\" Type=\"%s\"\n"),
					*BuildUniformId(TextureUniform),
					*GetUniformName(TextureUniform),
					*TextureUniform->Type.GetSpelling());
			}
		}
	}

	// Prints the buffer layout and the preshader of each uniform table, under a heading when the module has several.
	void DumpUniformTables()
	{
		const int32 NumUniformTables = Module->GetNumUniformTables();
		for (int32 TableIndex = 0; TableIndex < NumUniformTables; ++TableIndex)
		{
			if (NumUniformTables > 1)
			{
				Out.Appendf(TEXT("\n; Uniform table %d\n"), TableIndex);
			}
			DumpHalfPrecisionSummary({ TableIndex });
			DumpPreshader({ TableIndex });
		}
	}

	// Prints summary of where half precision elements are present in the output buffer of a uniform table.
	void DumpHalfPrecisionSummary(FUniformTableId Table)
	{
		const FUniformTable& UniformTable = Module->GetUniformTable(Table);
		const int32 HalfHead = UniformTable.NumHalfHeadFloat4s;
		const int32 HalfTail = UniformTable.NumHalfTailFloat4s;
		if (!HalfHead && !HalfTail)
		{
			return;
		}

		Out.Append(TEXT("\nHalf precision buffer ranges:  "));

		if (HalfHead)
		{
			Out.Appendf(TEXT("[%d-%d]"), 0, HalfHead - 1);
			if (HalfTail)
			{
				Out.Append(TEXT(", "));
			}
		}

		if (HalfTail)
		{
			const int32 TailOffset = UniformTable.NumFloat4s - HalfTail;
			Out.Appendf(TEXT("[%d-%d]"), TailOffset, TailOffset + HalfTail - 1);
		}

		Out.Append(TEXT("\n"));
	}

	// Prints Preshader data of a uniform table
	void DumpPreshader(FUniformTableId Table)
	{
		if (!AnalysisResult || !AnalysisResult->UniformTables.IsValidIndex(Table.Index))
		{
			return;
		}
		const UE::Shader::FPreshaderData& PreshaderData = AnalysisResult->UniformTables[Table.Index].Preshader;
		if (PreshaderData.Data.IsEmpty())
		{
			return;
		}

		// Name the buffer locations of the primitive uniforms for the printer.
		TArray<UE::Preshader2::FPrintParameterInfo> ParameterInfos;
		const TConstArrayView<FPrimitiveUniform> Uniforms = Module->GetUniformTable(Table).Primitives;
		for (int32 UniformIndex = 0; UniformIndex < Uniforms.Num(); ++UniformIndex)
		{
			const FPrimitiveUniform& Uniform = Uniforms[UniformIndex];
			const FString Name = Uniform.Ref ? BuildUniformName(Uniform.Ref, Frontend) : FString::Printf(TEXT("#%d"), UniformIndex);

			// Bool uniforms are bit-packed, with a bit offset rather than a word offset.
			UE::Preshader2::FPrintParameterInfo& ParameterInfo = ParameterInfos.AddDefaulted_GetRef();
			ParameterInfo.Name = FScriptName(FName(*Name));
			ParameterInfo.Offset = (uint16)Uniform.Location;
			ParameterInfo.ComponentCount = (uint16)Uniform.NumComponents;
			ParameterInfo.bDouble = Uniform.Type.IsDouble();
			ParameterInfo.bPackedBool = Uniform.Type.IsBoolean();
		}

		Out.Append(TEXT("\n; Preshader Instructions\n"));

		TArray<FString> Instructions;
		UE::Preshader2::Print(PreshaderData, ParameterInfos, Instructions);

		for (const FString& Instruction : Instructions)
		{
			Out.Append(Instruction);
			Out.Append(TEXT("\n"));
		}
	}

	// Prints the recap of user-authored HLSL functions referenced by the IR, with their parameters.
	void DumpFunctionHLSLs()
	{
		if (ReferencedFunctionHLSLs.IsEmpty())
		{
			return;
		}

		Out.Append(TEXT("\n; Referenced user HLSL functions\n"));

		for (const MIR::FFunctionHLSL* Function : ReferencedFunctionHLSLs)
		{
			Out.Appendf(TEXT("FunctionHLSL Name=\"%s\" ReturnType=\"%s\"\n"), Function->Name.GetData(), *Function->ReturnType.GetSpelling());
			for (int i = 0; i < Function->NumParameters; ++i)
			{
				const TCHAR* Keyword = (i < Function->NumInputOnlyParams) ? TEXT("In")
					: (i < Function->NumInputAndOutputParams) ? TEXT("InOut")
					: TEXT("Out");
				
				Out.Appendf(TEXT("\tParam %s Name=\"%s\" Type=\"%s\"\n"), Keyword, *Function->Parameters[i].Name.ToString(), *Function->Parameters[i].Type.GetSpelling());
			}
		}
	}
	
	// Prints the metadata recap: the description of the origin of each !N tag.
	void DumpValueOriginMetadata()
	{
		if (ValueOriginsList.IsEmpty())
		{
			return;
		}

		Out.Append(TEXT("\n; Value origin\n"));
		for (int32 Id = 0; Id < ValueOriginsList.Num(); ++Id)
		{
			Out.Appendf(TEXT("!%d = "), Id);
			Out.Append(ValueOriginsList[Id]);
		}
	}
};

// Produces the textual IR dump string for the given module: per-entry-point instructions followed
// by the referenced-parameters / preshader / HLSL-functions / value-origin metadata recaps.
FString DebugDumpIR(FStringView ModuleName, const MIR::FModule& Module, const FModuleAnalysisResult* AnalysisResult, const TMultiMap<const FValue*, FStringView>* ValueOrigins, const IFrontend* Frontend)
{
	FDebugDumpIRState State{};
	State.Module = &Module;
	State.AnalysisResult = AnalysisResult;
	State.Frontend = Frontend;
	State.MaterialName = ModuleName;
	State.ValueOrigins = ValueOrigins;
	State.Out.Append(TEXT("; Material IR module dump.\n"));
	State.Out.Appendf(TEXT(";    Material: %.*s\n"), ModuleName.Len(), ModuleName.GetData());

	// Dump the IR instructions in the root block.
	static const TCHAR* Header = TEXT("; Material \"%s\" translated IR dump\n\n");
	for (const int32 EntryPointIndex : Module.GetAnalyzedEntryPoints())
	{
		const MIR::FModule::FEntryPoint& EntryPoint = Module.GetEntryPoint(EntryPointIndex);
		State.Out.Appendf(TEXT("\n; Entry Point %d \"%s\" (stage \"%s\")\n"), EntryPointIndex, EntryPoint.Name.GetData(), MIR::LexToString(EntryPoint.Stage));

		State.CurrentEntryPointIndex = EntryPointIndex;
		State.CurrentStage = EntryPoint.Stage;
		State.AppendBlock(EntryPoint.RootBlock, 0);
	}

	// Print the referenced uniforms recap if any
	State.DumpReferencedParameters();
	State.DumpUniformTables();
	State.DumpFunctionHLSLs();
	State.DumpValueOriginMetadata();
	return State.Out;
}

} // namespace MIR

#endif // #if WITH_EDITOR
