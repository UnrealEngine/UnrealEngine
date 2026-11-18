// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/Translation/MaterialMIRToHLSL.h"
#include "Materials/Translation/MaterialModuleData.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "Engine/Font.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialAggregate.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialExpressionVolumetricAdvancedMaterialOutput.h"
#include "Materials/MaterialExternalCodeRegistry.h"
#include "MIR/MIRValues.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRTypes.h"
#include "Materials/Translation/MaterialEmitter.h"
#include "Materials/MaterialToMIRVirtualTexture.h"
#include "Materials/MaterialParameterCollection.h"
#include "MaterialShared.h"
#include "Materials/MaterialSharedPrivate.h"
#include "Misc/LargeWorldRenderPosition.h"
#include "ParameterCollection.h"
#include "RenderUtils.h"
#include "ShaderCore.h"
#include "ShaderCompiler.h"

#if WITH_EDITOR

#define TAB "    "

using namespace MIR::PrintTokens;

// The aggregates whose type was printed, which need a struct declaration (see GenerateMaterialAggregatesDeclarations).
struct FAggregatesRequiringDeclaration
{
	// Each aggregate in the order it was first printed, mapped to the suffix that makes its HLSL type name unique among
	// aggregates sharing its identifier, or INDEX_NONE if it needs none.
	TMap<const MIR::FAggregate*, int32> Suffixes;

	// The number of aggregates added with each identifier.
	TMap<FString, int32> IdentifierCounts;

	void Add(const MIR::FAggregate* Aggregate);
};

struct FPrinter
{
	FString Buffer;
	bool bFirstListItem = false;
	int32 Tabs = 0;
	FAggregatesRequiringDeclaration& MaterialAggregatesRequiringDeclaration;

	FPrinter(FAggregatesRequiringDeclaration& MaterialAggregatesRequiringDeclaration, int32 Tabs = 0)
		: Tabs{ Tabs }
		, MaterialAggregatesRequiringDeclaration { MaterialAggregatesRequiringDeclaration }
	{
		*this << Indentation;
	}

	FPrinter& operator<<(FStringView Text)
	{
		Buffer.Append(Text);
		return *this;
	}

	FPrinter& operator<<(int32 Value)
	{
		Buffer.Appendf(TEXT("%d"), Value);
		return *this;
	}

	FPrinter& operator<<(uint32 Value)
	{
		Buffer.Appendf(TEXT("%u"), Value);
		return *this;
	}

	FPrinter& operator<<(float Value)
	{
		if (FGenericPlatformMath::IsNaN(Value))
		{
			Buffer.Append(TEXTVIEW("(0.0f / 0.0f)"));
		}
		else if (!FGenericPlatformMath::IsFinite(Value))
		{
			Buffer.Append(TEXTVIEW("INFINITE_FLOAT"));
		}
		else
		{
			Buffer.Appendf(TEXT("%#.8gf"), Value);
		}
		return *this;
	}

    FPrinter& operator<<(ENoOp)
	{
		return *this;
	}

    FPrinter& operator<<(ENewLine)
    {
		Buffer.AppendChar(TEXT('\n'));
		operator<<(Indentation);
        return *this;
    }

	FPrinter& operator<<(EIndentation)
	{
		for (int32 i = 0; i < Tabs; ++i)
		{
			Buffer.AppendChar(TEXT('\t'));
		}
		return *this;
	}

	FPrinter& operator<<(EEndOfStatement)
	{
		// Find the last non-whitespace character to determine how to terminate.
		int32 LastNonWS = Buffer.Len() - 1;
		while (LastNonWS >= 0 && FChar::IsWhitespace(Buffer[LastNonWS]))
		{
			--LastNonWS;
		}

		if (LastNonWS >= 0 && Buffer[LastNonWS] == TEXT(';'))
		{
			return *this; // already terminated, nothing to do
		}

		if (LastNonWS < 0 || Buffer[LastNonWS] != TEXT('}'))
		{
			Buffer.AppendChar(TEXT(';'));
		}

		*this << NewLine;
		return *this;
	}

    FPrinter& operator<<(EOpenBlock)
    {
		*this << NewLine;
		Buffer.AppendChar(TEXT('{'));
        ++Tabs;
        *this << NewLine;
        return *this;
    }

    FPrinter& operator<<(ECloseBlock)
    {
        --Tabs;
        Buffer.LeftChopInline(1); // undo tab
        Buffer.AppendChar(TEXT('}'));
        return *this;
    }
	
    FPrinter& operator<<(EBeginArgs)
    {
        Buffer.AppendChar(TEXT('('));
		BeginList();
        return *this;
    }

    FPrinter& operator<<(EEndArgs)
    {
        Buffer.AppendChar(TEXT(')'));
        return *this;
    }

	FPrinter& operator<<(EListSeparator)
    {
		PrintListSeparator();
        return *this;
    }

	FPrinter& operator<<(TCHAR Ch)
    {
        Buffer.AppendChar(Ch);
        return *this;
    }

	void BeginList()
	{
		bFirstListItem = true;
	}

	void PrintListSeparator()
	{
		if (!bFirstListItem)
		{
			Buffer.Append(TEXTVIEW(", "));
		}
		bFirstListItem = false;
	}
};

// Scoped helper for emitting a function-call argument list that may be pretty-printed.  When bPrettyPrint is true,
// every argument after the first is placed on its own (indented) line, with an aligned /*Name*/ prefix comment.
// The prefix comment is omitted if no name string is specified to the Next() function.  Usage:
//
//   Printer << TEXTVIEW("SomeFunction");
//   {
//       FCallArgListPrinter Args(Printer, /*bPrettyPrint*/ true, /*ValueColumn*/ 38);
//       Args.Next();                       Printer << TEXTVIEW("Parameters.Foo");   // Parameters.Foo   (on '(' line)
//       Args.Next(TEXTVIEW("BaseColor"));  Printer << LowerValue(...);              // /*BaseColor*/ <value>
//       Args.Next();                       Printer << TEXTVIEW("Parameters.Bar");   // Parameters.Bar
//   }
struct FCallArgListPrinter
{
	FPrinter& Printer;
	bool bPrettyPrint;
	int32 ValueColumn;   // column (chars after the line indent) at which pretty-printed values are aligned
	bool bFirstArg = true;

	FCallArgListPrinter(FPrinter& InPrinter, bool bInPrettyPrint, int32 InValueColumn = 0)
		: Printer(InPrinter)
		, bPrettyPrint(bInPrettyPrint)
		, ValueColumn(InValueColumn)
	{
		Printer << BeginArgs;
		if (bPrettyPrint)
		{
			++Printer.Tabs;   // nest the argument lines one level under the call
		}
	}

	~FCallArgListPrinter()
	{
		if (bPrettyPrint)
		{
			--Printer.Tabs;
		}
		Printer << EndArgs;
	}

	// Begins the next argument; call once immediately before emitting that argument's value.
	// A non-empty Name prints an aligned /*Name*/ prefix comment (pretty mode only).
	void Next(FStringView Name = FStringView())
	{
		if (!bFirstArg)
		{
			Printer << TEXT(',');
			if (bPrettyPrint)
			{
				Printer << NewLine;   // NewLine reapplies the current indentation
				if (!Name.IsEmpty())
				{
					Printer << TEXTVIEW("/*") << Name << TEXTVIEW("*/");
					const int32 CommentLen = 2 + Name.Len() + 2;
					const int32 Pad = FMath::Max(1, ValueColumn - CommentLen);
					for (int32 i = 0; i < Pad; ++i)
					{
						Printer << TEXT(' ');
					}
				}
			}
		}
		bFirstArg = false;
	}
};

static void PrintUserIdentifier(FPrinter& Printer, FStringView Identifier)
{
	if (!Identifier.IsEmpty() && FChar::IsDigit(Identifier[0]))
	{
		Printer << TEXT('_');
	}
	for (TCHAR Char : Identifier)
	{
		Printer << (FChar::IsAlnum(Char) || Char == TEXT('_') ? Char : TEXT('_'));
	}
}

void FAggregatesRequiringDeclaration::Add(const MIR::FAggregate* Aggregate)
{
	if (!Suffixes.Contains(Aggregate))
	{
		// Count identifiers rather than names, since replacing invalid characters can make different names equal.
		FPrinter Identifier{ *this };
		PrintUserIdentifier(Identifier, Aggregate->Name.ToString());
		int32& Count = IdentifierCounts.FindOrAdd(MoveTemp(Identifier.Buffer));
		Suffixes.Add(Aggregate, Count > 0 ? Count : INDEX_NONE);
		++Count;
	}
}

// Prints the HLSL type name of an aggregate added to the printer aggregates requiring declaration.
static void PrintAggregateTypeName(FPrinter& Printer, const MIR::FAggregate* Aggregate)
{
	Printer << TEXT('F');

	// The suffix goes first: identifiers never start with a digit, so a suffixed name can't match another aggregate's.
	const int32 Suffix = Printer.MaterialAggregatesRequiringDeclaration.Suffixes.FindChecked(Aggregate);
	if (Suffix != INDEX_NONE)
	{
		Printer << Suffix << TEXT('_');
	}

	PrintUserIdentifier(Printer, Aggregate->Name.ToString());
}

// Prints the MIR type HLSL declaration to the specified printer.
static FPrinter& operator<<(FPrinter& Printer, const MIR::FType& Type)
{
	if (TOptional<MIR::FPrimitive> PrimitiveType = Type.AsPrimitive())
	{
		if (PrimitiveType->IsDouble())
		{
			if (PrimitiveType->IsScalar())
			{
				Printer << TEXTVIEW("FWSScalar");
			}
			else if (PrimitiveType->IsRowVector())
			{
				Printer << TEXTVIEW("FWSVector") << PrimitiveType->NumComponents();
			}
			else if (PrimitiveType->bIsLWCInverseMatrix)
			{
				Printer << TEXTVIEW("FWSInverseMatrix");
			}
			else
			{
				Printer << TEXTVIEW("FWSMatrix");
			}
		}
		else
		{
			switch (PrimitiveType->ScalarKind)
			{
				case MIR::EScalarKind::Boolean:  Printer << TEXTVIEW("bool"); break;
				case MIR::EScalarKind::Integer:   Printer << TEXTVIEW("int"); break;
				case MIR::EScalarKind::Float: Printer << TEXTVIEW("MaterialFloat"); break;
			}

			if (PrimitiveType->NumRows == 1 && PrimitiveType->NumColumns > 1)
			{
				Printer << PrimitiveType->NumColumns;
			}
			else if (PrimitiveType->IsMatrix())
			{
				Printer << PrimitiveType->NumRows << TEXTVIEW("x") << PrimitiveType->NumColumns;
			}
		}
	}
	else if (const MIR::FAggregate* Aggregate = Type.AsAggregate())
	{
		Printer.MaterialAggregatesRequiringDeclaration.Add(Aggregate);
		PrintAggregateTypeName(Printer, Aggregate);
	}
	else if (const MIR::FUserType* UserType = Type.AsUserType())
	{
		Printer << UserType->GetHLSLSpelling();
	}
	else
	{
		switch (Type.GetKind())
		{
			case MIR::ETypeKind::Void: Printer << TEXTVIEW("void"); break;
			case MIR::ETypeKind::Texture2D: Printer << TEXTVIEW("Texture2D"); break;
			case MIR::ETypeKind::TextureCube: Printer << TEXTVIEW("TextureCube"); break;
			case MIR::ETypeKind::Texture2DArray: Printer << TEXTVIEW("Texture2DArray"); break;
			case MIR::ETypeKind::TextureCubeArray: Printer << TEXTVIEW("TextureCubeArray"); break;
			case MIR::ETypeKind::Texture3D: Printer << TEXTVIEW("Texture3D"); break;
			case MIR::ETypeKind::TextureExternal: Printer << TEXTVIEW("TextureExternal"); break;
			case MIR::ETypeKind::TextureCollection: Printer << TEXTVIEW("FResourceCollection"); break;
			case MIR::ETypeKind::SubstrateData: Printer << TEXTVIEW("FSubstrateData"); break;
			default: UE_MIR_UNREACHABLE();
		}
	}
	return Printer;
}

// Prints the name of the property as it is called in the HLSL shader template.
static void PrintMaterialPropertyName(FPrinter& Printer, EMaterialProperty Property)
{
	if (Property == MP_SubsurfaceColor)
	{
		// Because, for some reason, this is called "Subsurface" in the shader.
		Printer << TEXTVIEW("Subsurface");
	}
	else
	{
		Printer << FMaterialAttributeDefinitionMap::GetAttributeName(Property);
	}
}

// Number of float2 entries occupied by the user vertex interpolator block.
// Interpolators are packed two float scalars per entry.
static int32 GetNumUserVertexInterpolatorEntries(MIR::FModule const* Module)
{
	return FMath::DivideAndRoundUp((int32)FMaterialModuleData::Get(*Module).CompilationOutput.NumUsedCustomInterpolatorScalars, FMaterialIRToHLSLTranslation::NumVertexInterpolatorSlotsPerPage);
}

// This struct encapsulates the full state and logic required to translate a single Material IR entry point into HLSL. It outputs
// a the generated HLSL that evaluates a given entry point as described in the module.
// Returns the material property the given root output sets, MP_MAX if it sets none.
static EMaterialProperty GetMaterialOutputProperty(const MIR::FModule& Module, const MIR::FInstruction* Output)
{
	const FMaterialEmitter::FOutputInfo* OutputInfo = FMaterialEmitter::FindOutputInfo(Module, Output);
	return OutputInfo ? OutputInfo->Property : MP_MAX;
}

struct FEntryPointCodeGen
{
	// The resulting generated HLSL code snippets.
	struct FResult
	{
		// The code generated to evalute normal attribute needs to be placed in a separate slot than the other attributes (before).
		// If the Normal SetMaterialOutput instruction is encountered, the code generated so far will be saved here and Printer.Buffer
		// will contain the remaining code of this entry point.
		FString NormalAttributeHLSL;

		// The code generated to evaluate all other non-Normal attribute outputs.
		FString NonNormalHLSL;
	};

	// The Material IR module, which contains the intermediate representation of the material graph.
	const MIR::FModule* Module{};

	// Utility for emitting HLSL code
	FPrinter Printer;

	// Used internally. See FResult::OutputNormalAttributeCode
	FString OutputNormalAttributeCode;

	// Number of local variables generated during translation.
	int32 NumLocals{};
	
	// Mapping from instructions to their corresponding local variable index
	// Used to map instructions that have more than one use to a local identifier like "_42".
	TMap<const MIR::FInstruction*, uint32> InstrToLocalIndex{};

	// The index of the current entry point being generated.
	int32 CurrentEntryPointIndex{};

	// Current material stage being translated (e.g., vertex, pixel)
	MIR::EStage CurrentStage{};

	// Set when generating world position offset HLSL using previous frame data.
	// Affects token replacement for <PREV> in external code, and code generation for certain external inputs.
	bool bCompilingPreviousFrame{};
	
	// Used to increase generated HLSL readability, so that we add a newline before the first instruction that follows a SetMateiralOutput.
	bool bLastInstructionWasSetMaterialOutput{};

	// Tracks whether the instruction currently being emitted was resolved to half precision.  Set by LowerInstruction at entry to the
	// precision of the instruction being lowered, restored on exit.  Together with bCurrentConsumerHasHalfOperand below it forms the
	// operand precision scope (IsCurrentOperandScopeHalf) that LowerValue reads to decide whether to insert a precision narrowing
	// cast around any full-precision operand it emits.
	bool bCurrentConsumerHalf{};

	// Tracks whether any operand of the instruction currently being emitted already resolved to half (see MIR::EValueFlags::Analysis_HalfOperand).
	// A half instruction only narrows its operands when one of them is already half; with all-full operands the operation is emitted at
	// full precision and the cast is applied on the result instead.
	bool bCurrentConsumerHasHalfOperand{};

	// When set, this entry point output is lowered as the return statement of the generated function.
	const MIR::FInstruction* ReturnedOutput = nullptr;

	// When non-null, every emitted LWC helper (WS*) call is tallied here for the editor's material stats grid.
	FMaterialCompilationOutput* LWCUsageOutput = nullptr;

	// The variable custom outputs are written to, e.g. "Parameters.TangentOutput0".
	FStringView CustomOutputTarget = TEXTVIEW("Parameters");

	FEntryPointCodeGen(const MIR::FModule* Module, FAggregatesRequiringDeclaration& MaterialAggregateRequiringDeclaration, FMaterialCompilationOutput* LWCUsageOutput = nullptr)
	: Module { Module }
	, Printer{ MaterialAggregateRequiringDeclaration, 1 }
	, LWCUsageOutput { LWCUsageOutput }
	{}

	// Records one emitted LWC helper call against the stage currently being generated, mirroring FHLSLMaterialTranslator::AddLWCFuncUsage
	// so both translators feed the stats grid the same way: a tally of the WS* calls that actually reach the generated HLSL, counted once
	// per emission (so a value inlined at three use sites counts three times, which is what the shader pays).  Previous-frame code is
	// skipped for parity with the legacy translator, which treats it as non-actionable.
	void AddLWCFuncUsage(ELWCFunctionKind Kind, uint32 Count = 1)
	{
		if (!LWCUsageOutput || bCompilingPreviousFrame)
		{
			return;
		}

		switch (CurrentStage)
		{
			case MIR::Stage_Vertex:  LWCUsageOutput->EstimatedLWCFuncUsagesVS[(int)Kind] += Count; break;
			case MIR::Stage_Pixel:   LWCUsageOutput->EstimatedLWCFuncUsagesPS[(int)Kind] += Count; break;
			case MIR::Stage_Compute: LWCUsageOutput->EstimatedLWCFuncUsagesCS[(int)Kind] += Count; break;
			default: break;
		}
	}

	// Maps an operator resolved to the LWC path (one of its arguments is double, so LowerOperator emits a WS* call) to the stat kind for that
	// call.  Mirrors the WS* names chosen in LowerOperator; helpers without a dedicated kind (WSFmodDemote, WSMin, WSDot, the comparisons, ...)
	// fall into Other, matching the legacy translator.
	static ELWCFunctionKind GetLWCFuncKindForOperator(const MIR::FOperator* Operator)
	{
		switch (Operator->Op)
		{
			case MIR::BO_Add: return ELWCFunctionKind::Add;
			case MIR::BO_Subtract: return ELWCFunctionKind::Subtract;
			case MIR::BO_Divide: return ELWCFunctionKind::Divide;
			case MIR::BO_Multiply: return ELWCFunctionKind::MultiplyVectorVector;
			case MIR::BO_MatrixMultiply:
				return (Operator->AArg->Type.IsMatrix() && Operator->BArg && Operator->BArg->Type.IsMatrix())
					? ELWCFunctionKind::MultiplyMatrixMatrix
					: ELWCFunctionKind::MultiplyVectorMatrix;
			default: return ELWCFunctionKind::Other;
		}
	}

	// Generates the HLSL evaluating the outputs of the given entry point.
	FResult GenerateEntryPoint(int32 ModuleEntryPointIndex, bool bPreviousFrame = false)
	{
		const MIR::FModule::FEntryPoint& EntryPoint = Module->GetEntryPoint(ModuleEntryPointIndex);

		CurrentEntryPointIndex = ModuleEntryPointIndex;
		CurrentStage = EntryPoint.Stage;
		bCompilingPreviousFrame = bPreviousFrame;
		InstrToLocalIndex.Empty(InstrToLocalIndex.Num());

		LowerBlock(EntryPoint.RootBlock);

		return { MoveTemp(OutputNormalAttributeCode), MoveTemp(Printer.Buffer) };
	}

	// Generates the body of a function returning the single output of the given entry point.
	FString GenerateGetterBody(int32 ModuleEntryPointIndex, bool bPreviousFrame = false)
	{
		const MIR::FModule::FEntryPoint& EntryPoint = Module->GetEntryPoint(ModuleEntryPointIndex);
		check(EntryPoint.Outputs.Num() == 1);

		ReturnedOutput = EntryPoint.Outputs[0];
		FString Body = GenerateEntryPoint(ModuleEntryPointIndex, bPreviousFrame).NonNormalHLSL;
		ReturnedOutput = nullptr;
		return Body;
	}

	// Lowers each instruction in the block to HLSL, declaring a local for each result that needs one.
	// If DirectAssignmentInstruction is set, its result is assigned to the existing local TargetLocal
	// (e.g. a branch arm writing straight into the branch's phi local) instead of declaring a new one.
	// If bScoped is false, the block is emitted into the enclosing HLSL scope and its locals stay declared after it.
	ENoOp LowerBlock(const MIR::FBlock& Block, const MIR::FInstruction* DirectAssignmentInstruction = nullptr, int32 TargetLocal = INDEX_NONE, bool bScoped = true)
	{
		int32 OldNumLocals = NumLocals;
		ON_SCOPE_EXIT
		{
			if (bScoped)
			{
				NumLocals = OldNumLocals;
			}
		};

		for (MIR::FInstruction* Instr = Block.Instructions; Instr; Instr = Instr->GetNext(CurrentEntryPointIndex))
		{
			if (InstructionShouldBeSkipped(Instr))
			{
				continue;
			}

			// If instruction should be inlined, don't lower it to HLSL now, but when it is referenced.
			if (InstructionShouldBeInlined(Instr))
			{
				continue;
			}

			// If this isn't a set material output instruction but last one was, add a newline for better readability.
			const MIR::FRootOutput* SetMaterialOutput = MIR::As<MIR::FRootOutput>(Instr);
			if (!SetMaterialOutput && bLastInstructionWasSetMaterialOutput)
			{
				Printer << NewLine;
				bLastInstructionWasSetMaterialOutput = false;
			}

			if (Instr == DirectAssignmentInstruction)
			{
				InstrToLocalIndex.Add(Instr, TargetLocal);
				if (!InstructionUsesPhiValue(Instr))
				{
					Printer << TEXTVIEW("_") << TargetLocal << TEXTVIEW(" = ");
				}
			}
			else if (InstructionNeedsLocal(Instr) && !InstrToLocalIndex.Find(Instr))
			{
				// Allocate a new local index for this instruction
				uint32 LocalIndex = NumLocals++;

				// Remember the mapping between this instruction and its local index
				InstrToLocalIndex.Add(Instr, LocalIndex);

				if (Instr->Type.AsTuple())
				{
					LowerTupleLocalDeclaration(Instr, LocalIndex);
				}
				else
				{
					// Print the local declaration "<Type> _<LocalIndex>", e.g. "float4 _3" or "MaterialFloat4 _3"
					// if the value resolved to half precision.
					LowerLocalDeclarationType(Instr);
					Printer << TEXTVIEW(" _") << LocalIndex;

					// If this instruction doesn't use a phi value, we'll immediately assign its local to its result so output the "="
					// E.g., if Instr is a branch, we will set its value inside the generate "if" {} scopes, so no need for a "=" now.
					if (InstructionUsesPhiValue(Instr))
					{
						Printer << EndOfStatement;
					}
					else
					{
						Printer << TEXTVIEW(" = ");
					}
				}
			}

			LowerInstruction(Instr);
			
			Printer << EndOfStatement;

			// Store the code needed to evaluate the normal in a separate chunk than the other material attributes
			// since this needs to be emitted before the others in the material template.
			if (SetMaterialOutput && GetMaterialOutputProperty(*Module, SetMaterialOutput) == MP_Normal)
			{
				// "Normal" is treated in a special way because the rest of the attributes may lead back to reading it.
				// Therefore, in the way MaterialTemplate.ush is structured, it needs to be evaluated before other attributes.
				OutputNormalAttributeCode = MoveTemp(Printer.Buffer);
				bLastInstructionWasSetMaterialOutput = false;
			}
		}

		return NoOp;
	}
	
	ENoOp LowerInstruction(const MIR::FInstruction* Instr)
	{
		// Push the consumer precision scope to the instruction being lowered.  Operands emitted inside this call (via LowerValue)
		// will see this scope and wrap themselves with the appropriate float<N> or MaterialFloat<N> cast depending on their precision.
		// The previous values are restored on return so nested inlined calls work correctly.
		//
		// Constants have no precision opinion of their own.  Instead, they need to inherit precision from the parent instruction
		// referencing them, and so the scope is deliberately left untouched for those.
		const bool PrevConsumerHalf = bCurrentConsumerHalf;
		const bool PrevConsumerHasHalfOperand = bCurrentConsumerHasHalfOperand;
		if (!MIR::ConsumerImposesPrecisionOnOperands(Instr))
		{
			// Texture reads define their result precision through the sample function they call, not through their operands.
			// Force a full precision consumer scope (rather than inheriting the caller's) so a texture read by a half
			// consumer emits its UVs without an unwanted half precision cast.
			bCurrentConsumerHalf = false;
			bCurrentConsumerHasHalfOperand = false;
		}
		else if (!Instr->IsConstant())
		{
			bCurrentConsumerHalf = Instr->HasFlags(MIR::EValueFlags::Analysis_Half);
			bCurrentConsumerHasHalfOperand = Instr->HasFlags(MIR::EValueFlags::Analysis_HalfOperand);
		}
		ON_SCOPE_EXIT
		{
			bCurrentConsumerHalf = PrevConsumerHalf;
			bCurrentConsumerHasHalfOperand = PrevConsumerHasHalfOperand;
		};

		switch (Instr->Kind)
		{
			case MIR::VK_Nop: LowerNop(static_cast<const MIR::FNop*>(Instr)); break;
			case MIR::VK_SideEffect: LowerSideEffect(static_cast<const MIR::FSideEffect*>(Instr)); break;
			case MIR::VK_Composite: LowerComposite(static_cast<const MIR::FComposite*>(Instr)); break;
			case MIR::VK_RootOutput: LowerSetMaterialOutput(static_cast<const MIR::FRootOutput*>(Instr)); break;
			case MIR::VK_Operator: LowerOperator(static_cast<const MIR::FOperator*>(Instr)); break;
			case MIR::VK_Branch: LowerBranch(static_cast<const MIR::FBranch*>(Instr)); break;
			case MIR::VK_Subscript: LowerSubscript(static_cast<const MIR::FSubscript*>(Instr)); break;
			case MIR::VK_Scalar: LowerScalar(static_cast<const MIR::FScalar*>(Instr)); break;
			case MIR::VK_PrecisionCast: LowerPrecisionCast(static_cast<const MIR::FPrecisionCast*>(Instr)); break;
			case MIR::VK_ApplyAddressMode: LowerApplyAddressMode(static_cast<const MIR::FApplyAddressMode*>(Instr)); break;
			case MIR::VK_TextureRead: LowerTextureRead(static_cast<const MIR::FTextureRead*>(Instr)); break;
			case MIR::VK_TextureFromCollection: LowerTextureFromCollection(static_cast<const MIR::FTextureFromCollection*>(Instr)); break;
			case MIR::VK_TextureCollectionCount: LowerTextureCollectionCount(static_cast<const MIR::FTextureCollectionCount*>(Instr)); break;
			case MIR::VK_Extern: LowerExtern(static_cast<const MIR::FExtern*>(Instr)); break;
			case MIR::VK_StageSwitch: LowerStageSwitch(static_cast<const MIR::FStageSwitch*>(Instr)); break;
			case MIR::VK_PartialDerivative: LowerPartialDerivative(static_cast<const MIR::FPartialDerivative*>(Instr)); break;
			case MIR::VK_SetVertexInterpolator: LowerSetVertexInterpolator(static_cast<const MIR::FSetVertexInterpolator*>(Instr)); break;
			case MIR::VK_Call: LowerCall(static_cast<const MIR::FCall*>(Instr)); break;
			case MIR::VK_CallParameterOutput: LowerCallOutput(static_cast<const MIR::FCallParameterOutput*>(Instr)); break;
			case MIR::VK_LoopIterationValue: LowerLoopIterationValue(static_cast<const MIR::FLoopIterationValue*>(Instr)); break;
			case MIR::VK_LoopIterationIndex: LowerLoopIterationIndex(static_cast<const MIR::FLoopIterationIndex*>(Instr)); break;
			case MIR::VK_Loop: LowerLoop(static_cast<const MIR::FLoop*>(Instr)); break;
			case MIR::VK_SubstrateDefaultSlab: LowerSubstrateDefaultSlab(static_cast<const MIR::FSubstrateDefaultSlab*>(Instr)); break;
			case MIR::VK_SubstrateSlab: LowerSubstrateSlab(static_cast<const MIR::FSubstrateSlab*>(Instr)); break;
			case MIR::VK_SubstrateShadingModels: LowerSubstrateShadingModel(static_cast<const MIR::FSubstrateShadingModels*>(Instr)); break;
			case MIR::VK_SubstrateToon: LowerSubstrateToon(static_cast<const MIR::FSubstrateToon*>(Instr)); break;
			case MIR::VK_SubstrateHorizontalMixing: LowerSubstrateHorizontalMixing(static_cast<const MIR::FSubstrateHorizontalMixing*>(Instr)); break;
			case MIR::VK_SubstrateVerticalLayering: LowerSubstrateVerticalLayering(static_cast<const MIR::FSubstrateVerticalLayering*>(Instr)); break;
			case MIR::VK_SubstrateCoverageWeight: LowerSubstrateCoverageWeight(static_cast<const MIR::FSubstrateCoverageWeight*>(Instr)); break;
			case MIR::VK_SubstrateAdd: LowerSubstrateAdd(static_cast<const MIR::FSubstrateAdd*>(Instr)); break;
			case MIR::VK_SubstrateSelect: LowerSubstrateSelect(static_cast<const MIR::FSubstrateSelect*>(Instr)); break;
			case MIR::VK_SubstratePromoteToOperator: LowerSubstratePromoteToOperator(static_cast<const MIR::FSubstratePromoteToOperator*>(Instr)); break;
			case MIR::VK_SubstrateDefaultToonProfileId: LowerSubstrateDefaultToonProfileId(static_cast<const MIR::FSubstrateDefaultToonProfileId*>(Instr)); break;
			default: UE_MIR_UNREACHABLE();
		}
	
		return NoOp;
	}

	// Emits a precision-aware float type spelling.  Half emits "MaterialFloat<N>", which becomes half<N> when half math
	// is enabled in the pixel shader, float<N> otherwise.
	void EmitFloatTypeAtPrecision(const MIR::FPrimitive& Primitive, bool bIsHalf)
	{
		Printer << (bIsHalf ? TEXTVIEW("MaterialFloat") : TEXTVIEW("float"));
		if (Primitive.NumRows == 1 && Primitive.NumColumns > 1)
		{
			Printer << Primitive.NumColumns;
		}
		else if (Primitive.IsMatrix())
		{
			Printer << Primitive.NumRows << TEXTVIEW("x") << Primitive.NumColumns;
		}
	}

	// Emits an HLSL type spelling: float primitives go through the precision-aware function, while everything else falls back
	// to the generic FType printer.  Use this for any C-style cast or constructor expression where the emitted type should match
	// the producing instruction's resolved Analysis_Half, rather than the global MaterialFloat alias.
	void EmitTypeAtPrecision(const MIR::FType& Type, bool bIsHalf)
	{
		TOptional<MIR::FPrimitive> Primitive = Type.AsPrimitive();
		if (Primitive.IsSet() && Primitive->ScalarKind == MIR::EScalarKind::Float)
		{
			EmitFloatTypeAtPrecision(*Primitive, bIsHalf);
		}
		else
		{
			Printer << Type;
		}
	}

	// Emits the local-variable declaration type for an instruction's result.  Thin wrapper that
	// pulls the precision flag off the instruction so call sites don't have to.
	void LowerLocalDeclarationType(const MIR::FInstruction* Instr)
	{
		EmitTypeAtPrecision(Instr->Type, Instr->HasFlags(MIR::EValueFlags::Analysis_Half));
	}

	// The path of an element in a tuple, outermost index first: an element of a tuple held by another tuple is the index of
	// the held tuple followed by the index of the element in it.
	using FTupleElementPath = TArray<int32, TInlineAllocator<4>>;

	// Calls Visit on each element under Path that isn't a tuple itself, Type being the type at Path and
	// FirstLeafComponent the index of its first leaf component in the outermost tuple (see
	// MIR::FType::GetNumLeafComponents). Visit takes the type and path of the element, and the range of its leaf
	// components in the outermost tuple: one leaf component, or those of the aggregate the element holds.
	template <typename TVisit>
	static void ForEachTupleLeafComponent(const MIR::FType& Type, FTupleElementPath& Path, int32 FirstLeafComponent, TVisit&& Visit)
	{
		const MIR::FTupleType* Tuple = Type.AsTuple();
		if (!Tuple)
		{
			Visit(Type, TConstArrayView<int32>(Path), FirstLeafComponent, Type.IsCompound() ? Type.GetNumLeafComponents() : 1);
			return;
		}
		for (int32 ElementIndex = 0; ElementIndex < Tuple->Elements.Num(); ++ElementIndex)
		{
			Path.Push(ElementIndex);
			ForEachTupleLeafComponent(Tuple->Elements[ElementIndex], Path, FirstLeafComponent + Type.GetFirstLeafComponentIn(ElementIndex), Visit);
			Path.Pop();
		}
	}

	// Tuples have no HLSL type. Instead, each live element of a tuple instruction gets a local of its own, named after the
	// instruction local and the element index, e.g. "float3 _4_0; float2 _4_1;". An element that is a tuple gets a local per
	// live element in turn, e.g. "float _4_2_0;". Elements are declared at full precision.
	void LowerTupleLocalDeclaration(const MIR::FInstruction* Instr, int32 LocalIndex)
	{
		FTupleElementPath Path;
		ForEachTupleLeafComponent(Instr->Type, Path, 0, [this, Instr, LocalIndex](const MIR::FType& Type, TConstArrayView<int32> LeafComponentPath, int32 FirstLeafComponent, int32 NumLeafComponents)
		{
			if (!Instr->IsAnyLeafComponentLive(FirstLeafComponent, NumLeafComponents, CurrentEntryPointIndex))
			{
				return;
			}
			EmitTypeAtPrecision(Type, /* bIsHalf */ false);
			Printer << TEXT(' ');
			PrintTupleElementLocal(LocalIndex, LeafComponentPath);
			Printer << EndOfStatement;
		});
	}

	// Prints the identifier of the local holding the element at Path of the tuple stored in LocalIndex.
	void PrintTupleElementLocal(int32 LocalIndex, TConstArrayView<int32> Path)
	{
		Printer << TEXT('_') << LocalIndex;
		for (int32 ElementIndex : Path)
		{
			Printer << TEXT('_') << ElementIndex;
		}
	}

	// Lowers the element at Path of a tuple value, which isn't a tuple itself.
	void LowerTupleElement(const MIR::FValue* Tuple, TConstArrayView<int32> Path)
	{
		check(Tuple->Type.AsTuple() && !Path.IsEmpty());

		// Stage switches, side effects and subscripts are inlined, so they have no locals of their own: read through them.
		if (const MIR::FStageSwitch* StageSwitch = Tuple->As<MIR::FStageSwitch>())
		{
			LowerTupleElement(StageSwitch->Args[CurrentStage], Path);
			return;
		}
		if (const MIR::FSideEffect* SideEffect = Tuple->As<MIR::FSideEffect>())
		{
			LowerTupleElement(SideEffect->PassthroughValue, Path);
			return;
		}
		if (const MIR::FSubscript* Subscript = Tuple->As<MIR::FSubscript>())
		{
			// The tuple is an element of another tuple.
			FTupleElementPath OuterPath{ Subscript->Index };
			OuterPath.Append(Path.GetData(), Path.Num());
			LowerTupleElement(Subscript->Arg, OuterPath);
			return;
		}

		const MIR::FInstruction* Instr = MIR::AsInstruction(Tuple);
		check(Instr);
		if (const uint32* LocalIndex = InstrToLocalIndex.Find(Instr))
		{
			PrintTupleElementLocal(*LocalIndex, Path);
		}
		else
		{
			// A composite without locals: its elements are read from its components (see InstructionShouldBeInlined).
			const MIR::FComposite* Composite = Tuple->As<MIR::FComposite>();
			check(Composite);
			LowerCompositeTupleElement(Composite, Path);
		}
	}

	// Lowers the element at Path of a tuple composite from its components.
	void LowerCompositeTupleElement(const MIR::FComposite* Composite, TConstArrayView<int32> Path)
	{
		const MIR::FValue* Component = Composite->GetComponents()[Path[0]];
		check(Component);
		if (Path.Num() == 1)
		{
			LowerValue(Component);
		}
		else
		{
			LowerTupleElement(Component, Path.RightChop(1));
		}
	}

	// Assigns each element of Source live in Target to the corresponding element local of TargetLocal.
	void LowerTupleAssignment(const MIR::FInstruction* Target, int32 TargetLocal, const MIR::FValue* Source)
	{
		check(Target && Source);
		const MIR::FComposite* SourceComposite = Source->As<MIR::FComposite>();
		TConstArrayView<MIR::FType> Elements = Target->Type.AsTuple()->Elements;
		for (int32 ElementIndex = 0; ElementIndex < Elements.Num(); ++ElementIndex)
		{
			// Composites built by branch collapsing leave the elements they don't carry null.
			if (SourceComposite && !SourceComposite->GetComponents()[ElementIndex])
			{
				continue;
			}

			FTupleElementPath Path{ ElementIndex };
			ForEachTupleLeafComponent(Elements[ElementIndex], Path, Target->Type.GetFirstLeafComponentIn(ElementIndex), [this, Target, TargetLocal, Source, SourceComposite](const MIR::FType&, TConstArrayView<int32> LeafComponentPath, int32 FirstLeafComponent, int32 NumLeafComponents)
			{
				if (!Target->IsAnyLeafComponentLive(FirstLeafComponent, NumLeafComponents, CurrentEntryPointIndex))
				{
					return;
				}
				PrintTupleElementLocal(TargetLocal, LeafComponentPath);
				Printer << TEXTVIEW(" = ");
				if (SourceComposite == Target)
				{
					LowerCompositeTupleElement(SourceComposite, LeafComponentPath);
				}
				else
				{
					LowerTupleElement(Source, LeafComponentPath);
				}
				Printer << EndOfStatement;
			});
		}
	}

	// The precision the operands of the instruction currently being emitted are actually read at.  A half instruction only
	// casts its operands to half when one of them is already half.  With all-full operands it runs at full precision instead
	// and narrows only its result.  The goal is to achieve slightly more conservative precision behavior, but for binary
	// operations, this can be a net performance win, as casts themselves cost ALU, and 2 full casts + 1 half op
	// could cost more than 1 full op + 1 full cast.
	bool IsCurrentOperandScopeHalf() const
	{
		return bCurrentConsumerHalf && bCurrentConsumerHasHalfOperand;
	}

	// Determines whether a Value operand requires a precision-narrowing cast wrap.  A cast is only needed when a full operand
	// is read by a half operand scope (the half->full direction is an implicit free promote in HLSL).  Constants are skipped
	// because numeric literals adopt the destination precision via HLSL's normal conversion rules.
	bool ValueReferenceNeedsPrecisionCast(const MIR::FValue* Value) const
	{
		if (!IsCurrentOperandScopeHalf())
		{
			return false;
		}
		if (Value->HasFlags(MIR::EValueFlags::Analysis_Half))
		{
			return false;
		}
		if (Value->IsConstant())
		{
			return false;
		}
		if (EnumHasAnyFlags(Value->PrecisionFlags, MIR::EPrecisionFlags::Unbounded))
		{
			// An unbounded operand (expression involving Time, world position, ...) has no half representation, so it is
			// never narrowed, even alongside half operands.
			return false;
		}
		TOptional<MIR::FPrimitive> Primitive = Value->Type.AsPrimitive();
		return Primitive.IsSet() && Primitive->ScalarKind == MIR::EScalarKind::Float;
	}

	ENoOp LowerValue(const MIR::FValue* Value)
	{
		checkf(!Value->Type.AsTuple(), TEXT("Tuple values have no HLSL representation and must be lowered per element (see LowerTupleElement)."));

		// @jason.hoerner this is okay as this is simply emitting the instruction that reads the preshader result.
		if (Value->Analysis_PreshaderOffset && Value->HasFlags(MIR::EValueFlags::PreshaderOut))
		{
			EmitPreshaderBufferRead(Value);
			return NoOp;
		}

		// Optional half precision operand cast.
		const bool bNeedCast = ValueReferenceNeedsPrecisionCast(Value);
		if (bNeedCast)
		{
			EmitFloatTypeAtPrecision(*Value->Type.AsPrimitive(), /*bIsHalf=*/true);
			Printer << TEXTVIEW("(");
		}

		// Instruction results may be shared among other dependent instructions. No need to lower it here, only reference its local.
		if (const MIR::FInstruction* Instr = MIR::AsInstruction(Value))
		{
			if (InstructionShouldBeInlined(Instr))
			{
				LowerInstruction(Instr);
			}
			else
			{
				check(InstrToLocalIndex.Contains(Instr));
				Printer << TEXTVIEW("_") << InstrToLocalIndex[Instr];
			}
		}
		else
		{
			switch (Value->Kind)
			{
				case MIR::VK_Constant: LowerConstant(static_cast<const MIR::FConstant*>(Value)); break;
				case MIR::VK_Builtin: LowerBuiltin(static_cast<const MIR::FBuiltin*>(Value)); break;
				case MIR::VK_MaterialParameterCollection: LowerMaterialParameterCollection(static_cast<const MIR::FMaterialParameterCollection*>(Value)); break;
				case MIR::VK_TextureUniform: LowerTextureUniform(static_cast<const MIR::FTextureUniform*>(Value)); break;
				case MIR::VK_TextureCollectionUniform: LowerTextureCollectionUniform(static_cast<const MIR::FTextureCollectionUniform*>(Value)); break;
				case MIR::VK_GetVertexInterpolator: LowerGetVertexInterpolator(static_cast<const MIR::FGetVertexInterpolator*>(Value)); break;
				case MIR::VK_PrimitiveUniform: EmitPreshaderBufferRead(Value); break;
				default: UE_MIR_UNREACHABLE();
			}
		}

		if (bNeedCast)
		{
			Printer << TEXTVIEW(")");
		}

		return NoOp;
	}

	void LowerConstant(const MIR::FConstant* Constant)
	{
		TOptional<MIR::FPrimitive> Primitive = Constant->Type.AsPrimitive();
		check(Primitive && Primitive->IsScalar());

		switch (Primitive->ScalarKind)
		{
			case MIR::EScalarKind::Boolean:
				Printer << (Constant->Boolean ? TEXTVIEW("true") : TEXTVIEW("false"));
				break;
				
			case MIR::EScalarKind::Integer:
				Printer.Buffer.Appendf(TEXT("%lld"), Constant->Integer);
				break;
			
			case MIR::EScalarKind::Float:
				Printer << Constant->Float;
				break;
			
			case MIR::EScalarKind::Double:
			{
				FLargeWorldRenderScalar ConstantLWC(Constant->Double);
				AddLWCFuncUsage(ELWCFunctionKind::Constructor);
				Printer << TEXTVIEW("MakeLWCScalar(") << ConstantLWC.GetTile() << TEXTVIEW(", ") << ConstantLWC.GetOffset() << TEXTVIEW(")");
				break;
			}
		}
	}

	void LowerBuiltin(const MIR::FBuiltin* ExternalInput)
	{
		int32 ExternalInputIndex = (int32)ExternalInput->Id;
	
		FStringView Code;
		switch (ExternalInput->Id)
		{
			case MIR::EBuiltin::TextureMipBias: Code = TEXTVIEW("View.MaterialTextureMipBias"); break;
			case MIR::EBuiltin::TextureDerivativeMultiply: Code = TEXTVIEW("View.MaterialTextureDerivativeMultiply"); break;
			default: UE_MIR_UNREACHABLE();
		}
		Printer << Code;
	}

	void LowerMaterialParameterCollection(const MIR::FMaterialParameterCollection* MaterialParameterCollection)
	{
		Printer << MaterialParameterCollection->Analysis_CollectionIndex;
	}

	void LowerGetVertexInterpolator(const MIR::FGetVertexInterpolator* GetVertexInterpolator, const TCHAR* Suffix = TEXT(""))
	{
		if (GetVertexInterpolator->Type.GetPrimitive().NumComponents() > 1)
		{
			Printer << GetVertexInterpolator->Type << TEXT('(');
		}

		ComputeUserVertexInterpolatorAllocation(GetVertexInterpolator->SetInstr, [this, Suffix](int32 Index, int32 RegisterIndex, FStringView RegisterSwizzle, FStringView)
		{
			if (Index > 0)
			{
				Printer << TEXTVIEW(", ");
			}
			Printer << TEXTVIEW("Parameters.TexCoords") << Suffix;
			Printer << TEXT('[') << RegisterIndex << TEXTVIEW("].") << RegisterSwizzle;
		});

		if (GetVertexInterpolator->Type.GetPrimitive().NumComponents() > 1)
		{
			Printer << TEXT(')');
		}
	}

	MIR::FExternPrinterHLSL MakeExternPrinter(MIR::EExternDifferential Differential, MIR::FExternArgs Arguments)
	{
		return {
			.Buffer             = Printer.Buffer,
			.Module             = Module,
			.Differential       = Differential,
			.Stage              = CurrentStage,
			.bIsPreviousFrame   = bCompilingPreviousFrame,
			.Arguments          = Arguments,
			.LowerValueFunction = +[](const MIR::FValue* Value, void* UserData)
			{
				static_cast<FEntryPointCodeGen*>(UserData)->LowerValue(Value);
			},
			.LowerValueUserData = this,
		};
	}

	void LowerExtern(const MIR::FExtern* Extern)
	{
		MIR::FExternPrinterHLSL ExternPrinter = MakeExternPrinter(MIR::EExternDifferential::None, Extern->GetArguments());
		Extern->ToHLSL(ExternPrinter);
	}

	void LowerTextureUniform(const MIR::FTextureUniform* TextureUniform)
	{
		if (TextureUniform->Type.IsSparseVolumeTexture())
		{
			const int32 N = TextureUniform->Analysis_UniformIndex;
			check(N >= 0);
			Printer << TEXTVIEW("SparseVolumeTextureUnpackUniforms(")
				<< GetMaterialUBName() << TEXTVIEW(".SVTPackedUniform[") << N << TEXTVIEW("*2], ")
				<< GetMaterialUBName() << TEXTVIEW(".SVTPackedUniform[") << N << TEXTVIEW("*2+1])");
			return;
		}
		Printer << GetMaterialUBName() << TEXTVIEW(".") << LowerTextureTypeKind(TextureUniform->Type, true) << TEXTVIEW("_") << TextureUniform->Analysis_UniformIndex;
	}

	void LowerTextureCollectionUniform(const MIR::FTextureCollectionUniform* TextureCollectionUniform)
	{
		Printer << GetMaterialUBName() << TEXTVIEW(".TextureCollection_") << TextureCollectionUniform->Analysis_UniformIndex;
	}

	void LowerTextureFromCollection(const MIR::FTextureFromCollection* TextureFromCollection)
	{
		// The instruction's Type drives the HLSL specialization (TextureFromCollection_Texture2D, _TextureCube, ...).
		// FEmitter::TextureFromCollection validates the type is one of the supported member kinds before construction.
		Printer << TEXTVIEW("TextureFromCollection_") << TextureFromCollection->Type << TEXT('(') << LowerValue(TextureFromCollection->Collection) << TEXTVIEW(", ") << LowerValue(TextureFromCollection->Index) << TEXT(')');
	}

	// Strips SideEffect wrappers and returns the underlying FTextureCollectionUniform. Asserts if not found.
	static const MIR::FTextureCollectionUniform* ResolveCollectionUniform(const MIR::FValue* CollectionValue)
	{
		CollectionValue = CollectionValue ? CollectionValue->GetUnderlyingValue() : nullptr;
		const MIR::FTextureCollectionUniform* Uniform = CollectionValue ? CollectionValue->As<MIR::FTextureCollectionUniform>() : nullptr;
		checkf(Uniform, TEXT("Collection source must be reachable as an FTextureCollectionUniform."));
		return Uniform;
	}

	void LowerTextureCollectionCount(const MIR::FTextureCollectionCount* Count)
	{
		ResolveCollectionUniform(Count->Collection);
		Printer << TEXTVIEW("GetCountFromResourceCollection(") << LowerValue(Count->Collection) << TEXT(')');
	}

	void EmitPreshaderBufferReadDoubleVector(uint32 GlobalComponentOffset, int32 SourceComponents, int32 UsedComponents)
	{
		// Must be a multiple of 2 if a single component, and multiple of 4 if more than one component.
		check(!(GlobalComponentOffset & (SourceComponents == 1 ? 0x1 : 0x3)));
		check(UsedComponents <= SourceComponents);

		// Global offsets include any half-precision head slots, which are emitted as a separate UB member.
		// Doubles are always allocated in the full-precision region, at or beyond the head.
		const uint32 HalfHead = FMaterialModuleData::Get(*Module).CompilationOutput.UniformExpressionSet.GetUniformBufferHalfHead();
		check(GlobalComponentOffset / 4 >= HalfHead);
		const uint32 BufferSlotIndex = GlobalComponentOffset / 4 - HalfHead;
		const TCHAR* UBName = GetMaterialUBName();

		AddLWCFuncUsage(ELWCFunctionKind::Constructor);

		if (UsedComponents == 1)
		{
			Printer << TEXTVIEW("DFToWS(MakeDFScalar");
		}
		else
		{
			Printer << TEXTVIEW("DFToWS(MakeDFVector") << UsedComponents;
		}

		static const TCHAR* Components = TEXT("xyzw");
		static const TCHAR* ComponentSubsets[4] = { TEXT("x"), TEXT("xy"), TEXT("xyz"), TEXT("xyzw") };

		switch (SourceComponents)
		{
		case 1:
			// Emit two individual components
			Printer << TEXTVIEW("(") << UBName << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex << TEXTVIEW("].") << Components[GlobalComponentOffset % 4];
			Printer << TEXTVIEW(", ") << UBName << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex << TEXTVIEW("].") << Components[GlobalComponentOffset % 4 + 1] << TEXTVIEW("))");
			break;
		case 2:
			// Emit XY and ZW, or just X and Z
			Printer << TEXTVIEW("(") << UBName << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex << (UsedComponents == 2 ? TEXTVIEW("].xy") : TEXTVIEW("].x"));
			Printer << TEXTVIEW(", ") << UBName << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex << (UsedComponents == 2 ? TEXTVIEW("].zw))") : TEXTVIEW("].z))"));
			break;
		case 3:
			if (UsedComponents == 3)
			{
				// Emit XYZ and float3(W, XY)
				Printer << TEXTVIEW("(") << UBName << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex << TEXTVIEW("].xyz");
				Printer << TEXTVIEW(", float3(") << UBName << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex << TEXTVIEW("].w");
				Printer << TEXTVIEW(", ") << UBName << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex + 1 << TEXTVIEW("].xy)))");
			}
			else if (UsedComponents == 2)
			{
				// Emit XY and float2(W, X)
				Printer << TEXTVIEW("(") << UBName << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex << TEXTVIEW("].xy");
				Printer << TEXTVIEW(", float2(") << UBName << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex << TEXTVIEW("].w");
				Printer << TEXTVIEW(", ") << UBName << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex + 1 << TEXTVIEW("].x)))");
			}
			else
			{
				// Emit X and W
				Printer << TEXTVIEW("(") << UBName << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex << TEXTVIEW("].x");
				Printer << TEXTVIEW(", ") << UBName << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex << TEXTVIEW("].w))");
			}
			break;
		case 4:
			// Emit used components
			Printer << TEXTVIEW("(") << UBName << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex << TEXTVIEW("].") << ComponentSubsets[UsedComponents - 1];
			Printer << TEXTVIEW(", ") << UBName << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex + 1 << TEXTVIEW("].") << ComponentSubsets[UsedComponents - 1] << TEXTVIEW("))");
			break;
		}
	}

	void EmitBufferSlotSwizzle(uint32 BufferSlotOffset, int32 NumComponents)
	{
		if (NumComponents < 4)
		{
			Printer << TEXTVIEW(".");

			const TCHAR* Components = TEXT("xyzw");
			for (int32 i = 0; i < NumComponents; ++i)
			{
				check(BufferSlotOffset + i < 4);
				Printer.Buffer.AppendChar(Components[BufferSlotOffset + i]);
			}
		}
	}

	void EmitPreshaderBufferReadFloatVector(const MIR::FPrimitive& PrimitiveType, uint32 GlobalComponentOffset, uint32 NumComponents, bool bHalfPrecision)
	{
		const FMaterialModuleData& ModuleData = FMaterialModuleData::Get(*Module);
		// Index of the float4 slot
		uint32 BufferSlotIndex = GlobalComponentOffset / 4;

		// Starting component of the float4 slot
		uint32 BufferSlotOffset = GlobalComponentOffset % 4;

		if (PrimitiveType.IsInteger())
		{
			Printer << TEXTVIEW("asint(");
		}

		uint32 HalfHead = ModuleData.CompilationOutput.UniformExpressionSet.GetUniformBufferHalfHead();
		if (bHalfPrecision)
		{
			if (BufferSlotIndex < HalfHead)
			{
				Printer << GetMaterialUBName() << TEXTVIEW(".PreshaderHalfHead[") << BufferSlotIndex << TEXTVIEW("]");
			}
			else
			{
				const uint32 TailOffset = ModuleData.CompilationOutput.UniformExpressionSet.GetUniformBufferHalfTailOffset();
				check(BufferSlotIndex >= TailOffset);
				Printer << GetMaterialUBName() << TEXTVIEW(".PreshaderHalfTail[") << BufferSlotIndex - TailOffset << TEXTVIEW("]");
			}
		}
		else
		{
			Printer << GetMaterialUBName() << TEXTVIEW(".PreshaderBuffer[") << BufferSlotIndex - HalfHead << TEXTVIEW("]");
		}
		EmitBufferSlotSwizzle(BufferSlotOffset, NumComponents);

		if (PrimitiveType.IsInteger())
		{
			Printer << TEXTVIEW(")"); // close the "asint(" bracket
		}
	}

	void EmitPreshaderBufferRead(const MIR::FValue* Value)
	{
		check(Value->Analysis_PreshaderOffset);

		uint32 GlobalComponentOffset = Value->Analysis_PreshaderOffset - 1;
		MIR::FPrimitive PrimitiveType = Value->Type.GetPrimitive();

		check(PrimitiveType.IsScalar() || PrimitiveType.IsRowVector()); // no matrices yet

		if (PrimitiveType.IsBoolean())
		{
			// Bool uniforms are bit-packed: offset = component_slot * 32 + bit_position, with vector components in consecutive bits of one slot.
			// Bools are always allocated in the full-precision region, so shift past any half-precision head slots.
			uint32 ComponentSlot = GlobalComponentOffset / 32;
			uint32 BitOffset = GlobalComponentOffset % 32;
			uint32 NumComponents = PrimitiveType.NumComponents();
			uint32 HalfHead = FMaterialModuleData::Get(*Module).CompilationOutput.UniformExpressionSet.GetUniformBufferHalfHead();
			check(ComponentSlot / 4 >= HalfHead);
			check(BitOffset + NumComponents <= 32);
			uint32 RegisterIndex = ComponentSlot / 4 - HalfHead;
			uint32 RegisterOffset = ComponentSlot % 4;

			Printer << TEXTVIEW("UnpackUniform_bool");
			if (NumComponents > 1)
			{
				Printer << NumComponents;
			}
			Printer << TEXTVIEW("(asuint(")
				<< GetMaterialUBName() << TEXTVIEW(".PreshaderBuffer[") << RegisterIndex
				<< TEXTVIEW("][") << RegisterOffset << TEXTVIEW("]), ") << BitOffset << TEXTVIEW(")");
		}
		// LWC parameters are handled differently, they have their own dedicated function.
		else if (PrimitiveType.IsDouble())
		{
			// For double uniform parameters, we need to get the analysis component count, because it affects the stride
			// between the high and low portion in the DF format.  We can be lazier for float vectors below, because
			// there's no stride to worry about, and it doesn't matter how many components were in the original vector.
			int32 NumComponents = PrimitiveType.NumComponents();
			if (const MIR::FPrimitiveUniform* PrimitiveUniform = Value->As<MIR::FPrimitiveUniform>())
			{
				NumComponents = PrimitiveUniform->Analysis_NumComponents();
			}

			EmitPreshaderBufferReadDoubleVector(GlobalComponentOffset, NumComponents, NumComponents);
		}
		else
		{
			EmitPreshaderBufferReadFloatVector(PrimitiveType, GlobalComponentOffset, PrimitiveType.NumComponents(), Value->HasFlags(MIR::EValueFlags::Analysis_Half));
		}
	}

	bool HasMatchingScalarComponentCastChain(MIR::FValue* FirstComponent, MIR::FValue* CurrentComponent, int32 Index, int32 NumComponents)
	{
		const MIR::FSubscript* FirstComponentAsSubscript = FirstComponent->As<MIR::FSubscript>();
		const MIR::FSubscript* CurrentComponentAsSubscript = CurrentComponent->As<MIR::FSubscript>();
		if (FirstComponentAsSubscript && CurrentComponentAsSubscript)
		{
			if (FirstComponentAsSubscript->Arg == CurrentComponentAsSubscript->Arg // Both subscripts have the same argument
				&& FirstComponentAsSubscript->Arg->Type.IsVector()
				&& FirstComponentAsSubscript->Index == 0 && CurrentComponentAsSubscript->Index == Index)
			{
				MIR::FPrimitive ArgPrimitiveType = FirstComponentAsSubscript->Arg->Type.GetPrimitive();

				// Exact match?
				if (ArgPrimitiveType.NumColumns == NumComponents)
				{
					return true;
				}

				// Subset of components? See if we can generate a swizzled vector.
				if (ArgPrimitiveType.NumColumns >= NumComponents)
				{
					// Allow swizzle for non-LWC values or uniform parameters (the latter having a special case for LWC)
					return !ArgPrimitiveType.IsDouble() || FirstComponentAsSubscript->Arg->As<MIR::FPrimitiveUniform>();
				}
			}
		}
		else
		{
			const MIR::FScalar* FirstComponentAsScalar = FirstComponent->As<MIR::FScalar>();
			const MIR::FScalar* CurrentComponentAsScalar = CurrentComponent->As<MIR::FScalar>();
			if (FirstComponentAsScalar && CurrentComponentAsScalar && FirstComponentAsScalar->Type == CurrentComponentAsScalar->Type)
			{
				return HasMatchingScalarComponentCastChain(FirstComponentAsScalar->Arg, CurrentComponentAsScalar->Arg, Index, NumComponents);
			}
		}
		return false;
	}

	ENoOp LowerVectorCastChain(MIR::FValue* FirstComponent, int32 NumComponents)
	{
		if (const MIR::FScalar* FirstComponentAsScalar = FirstComponent->As<MIR::FScalar>())
		{
			MIR::FValue* Arg = FirstComponentAsScalar->Arg;
			MIR::FPrimitive PrimitiveType = FirstComponent->Type.GetPrimitive();
			MIR::FPrimitive ArgPrimitiveType = Arg->Type.GetPrimitive();

			// The scalar that's about to be replicated into a vector carries the resolved precision for
			// the cast; spell the cast wrapper accordingly so we don't get e.g. (MaterialFloat2)X
			// inside a full-precision instruction.
			const bool bIsHalf = FirstComponentAsScalar->HasFlags(MIR::EValueFlags::Analysis_Half);
			const MIR::FType VectorType = MIR::FType::MakeVector(PrimitiveType.ScalarKind, NumComponents);

			if (ArgPrimitiveType.IsDouble())
			{
				// Cast from LWC - every branch below wraps the operand in a single WSDemote.
				AddLWCFuncUsage(ELWCFunctionKind::Demote);

				if (PrimitiveType.IsBoolean())
				{
					// Cast to bool requires a comparison with zero, outside the WSDemote
					Printer << TEXTVIEW("(WSDemote(") << LowerVectorCastChain(Arg, NumComponents) << TEXTVIEW(") != 0)");
				}
				else if (!PrimitiveType.IsFloat())
				{
					// Cast to non-float (integer) requires a cast to the type, outside the WSDemote
					EmitTypeAtPrecision(VectorType, bIsHalf);
					Printer << TEXTVIEW("(WSDemote(") << LowerVectorCastChain(Arg, NumComponents) << TEXTVIEW("))");
				}
				else
				{
					// Cast to float
					Printer << TEXTVIEW("WSDemote(") << LowerVectorCastChain(Arg, NumComponents) << TEXTVIEW(")");
				}
			}
			else if (PrimitiveType.IsDouble())
			{
				// Cast to LWC - every branch below wraps the operand in a single WSPromote.
				AddLWCFuncUsage(ELWCFunctionKind::Promote);

				if (ArgPrimitiveType.IsBoolean())
				{
					// Cast from bool requires a select between 1.0f and 0.0f, inside the WSPromote
					Printer << TEXTVIEW("WSPromote(select(") << LowerVectorCastChain(Arg, NumComponents) << TEXTVIEW(", (float") << NumComponents << TEXTVIEW(")1.0f, (float") << NumComponents << TEXTVIEW(")0.0f))");
				}
				else if (!ArgPrimitiveType.IsFloat())
				{
					// Cast from non-float (integer) requires a cast to float, inside the WSPromote
					Printer << TEXTVIEW("WSPromote(float") << NumComponents << TEXTVIEW("(") << LowerVectorCastChain(Arg, NumComponents) << TEXTVIEW("))");
				}
				else
				{
					// Cast from float
					Printer << TEXTVIEW("WSPromote(") << LowerVectorCastChain(Arg, NumComponents) << TEXTVIEW(")");
				}
			}
			else
			{
				// Cast between intrinsic types
				if (PrimitiveType.IsBoolean())
				{
					// Cast to bool requires a comparison with zero
					Printer << TEXTVIEW("(") << LowerVectorCastChain(Arg, NumComponents) << TEXTVIEW(" != 0)");
				}
				else if (ArgPrimitiveType.IsBoolean())
				{
					// Cast from bool requires a select between 1 and 0
					Printer << TEXTVIEW("select(") << LowerVectorCastChain(Arg, NumComponents) << TEXTVIEW(", (");
					EmitTypeAtPrecision(VectorType, bIsHalf);
					Printer << TEXTVIEW(")1, (");
					EmitTypeAtPrecision(VectorType, bIsHalf);
					Printer << TEXTVIEW(")0)");
				}
				else
				{
					// Cast between arithmetic types
					EmitTypeAtPrecision(VectorType, bIsHalf);
					Printer << TEXTVIEW("(") << LowerVectorCastChain(Arg, NumComponents) << TEXTVIEW(")");
				}
			}
		}
		else if (auto FirstComponentAsSubscript = FirstComponent->As<MIR::FSubscript>())
		{
			// Finally reached the inner subscript, print its vector argument
			const MIR::FValue* Arg = FirstComponentAsSubscript->Arg;
			const MIR::FPrimitiveUniform* ArgAsPrimitiveUniform = Arg->As<MIR::FPrimitiveUniform>();
			if (ArgAsPrimitiveUniform)
			{
				check(Arg->Type.IsVector());
				const uint32 GlobalComponentOffset = ArgAsPrimitiveUniform->Analysis_PreshaderOffset - 1;
				if (Arg->Type.IsDouble())
				{
					// LWC types support special case swizzling logic for uniform parameters on initial fetch. See HasMatchingScalarComponentCastChain above.
					check(NumComponents >= 2 && NumComponents <= 4);
					EmitPreshaderBufferReadDoubleVector(GlobalComponentOffset, ArgAsPrimitiveUniform->Analysis_NumComponents(), NumComponents);
				}
				else
				{
					EmitPreshaderBufferReadFloatVector(Arg->Type.GetPrimitive(), GlobalComponentOffset, NumComponents, Arg->HasFlags(MIR::EValueFlags::Analysis_Half));
				}
			}
			else
			{
				// Arg is non-preshader. LowerValue() will produce a vector that we index from 0.
				Printer << LowerValue(Arg);
				if (Arg->Type.GetPrimitive().NumColumns > NumComponents)
				{
					EmitBufferSlotSwizzle(0, NumComponents);
				}
			}
		}
		else
		{
			UE_MIR_UNREACHABLE();
		}
		return NoOp;
	}

	// Check if we can tidy up casts from non-LWC scalar to LWC vectors (assuming we already know all components are the same and LWC)
	static bool IsScalarToLWCVectorCast(const MIR::FValue* FirstComponent)
	{
		if (const MIR::FScalar* AsScalar = FirstComponent->As<MIR::FScalar>())
		{
			// Check if this is a cast from an arithmetic non-LWC scalar type. If so, we can cast the scalar to a float vector, and then to LWC.
			return !AsScalar->Arg->Type.IsBoolean() && !AsScalar->Arg->Type.IsDouble();
		}
		else if (const MIR::FConstant* AsConstant = FirstComponent->As<MIR::FConstant>())
		{
			// Check if this is a cast from a constant representable exactly as a non-LWC float
			return AsConstant->Type.IsDouble() && FLargeWorldRenderScalar(AsConstant->Double).GetTile() == 0.0f;
		}
		return false;
	}

	void LowerNop(const MIR::FNop* Nop)
	{
		// NOP instructions are only used to analyze their argument, but have no effect, thus we compile it to a default
		// value based on its type.
		checkf(!Nop->Type.IsDouble(), TEXT("NOPs do not support LWC primitive type yet"));
		Printer << TEXTVIEW("((") << Nop->Type << TEXTVIEW(")0)");
	}

	void LowerSideEffect(const MIR::FSideEffect* SideEffect)
	{
		LowerValue(SideEffect->PassthroughValue);
	}

	void LowerComposite(const MIR::FComposite* Composite)
	{
		if (TOptional<MIR::FPrimitive> PrimitiveType = Composite->Type.AsPrimitive())
		{
			LowerPrimitiveComposite(Composite, *PrimitiveType);
		}
		else if (const MIR::FAggregate* Aggregate = Composite->Type.AsAggregate())
		{
			LowerAggregateComposite(Composite, Aggregate, InstrToLocalIndex[Composite]);
		}
		else if (Composite->Type.AsTuple())
		{
			LowerTupleAssignment(Composite, InstrToLocalIndex[Composite], Composite);
		}
		else
		{
			UE_MIR_UNREACHABLE();
		}
	}

	void LowerPrimitiveComposite(const MIR::FComposite* Composite, MIR::FPrimitive PrimitiveType)
	{
		check(!PrimitiveType.IsScalar());
		TConstArrayView<MIR::FValue*> Components = Composite->GetComponents();

		// In order to generate smaller and tidier HLSL, first check whether all components
		// of this dimensional are actually the same. If so, we can simply emit the
		// component and cast it to the type.  LWC doesn't support casting, and always needs
		// to call a function to convert types.
		bool bSameComponents = true;

		// Track if all components are part of a constant vector
		bool bConstantVector = Components[0]->As<MIR::FConstant>() && PrimitiveType.IsRowVector();

		// We can also generate tidier HLSL for cases where casts are done for whole vectors.  This is a frequent case for LWC, where casts happen
		// in both directions (LWC to float and back), due to operations automatically casting their inputs or outputs.  For example, BO_Sub
		// automatically downcasts LWC to float, but if you feed that into a BO_Add that has LWC for its other input, it will immediately cast it
		// back to LWC -- two consecutive casts.  These then get expanded into individual scalar casts, which we would like to do as whole vector
		// casts for readability.  We only need to consider this special case if the first component is a Scalar, and the type is a Vector.
		bool bWholeVectorCast = PrimitiveType.IsRowVector() && (Components[0]->As<MIR::FScalar>() || Components[0]->As<MIR::FSubscript>());

		for (int32 i = 1; i < Components.Num(); ++i)
		{
			bSameComponents &= (Components[i] == Components[0]);
			bConstantVector &= Components[i]->As<MIR::FConstant>() != nullptr;
			bWholeVectorCast = bWholeVectorCast && HasMatchingScalarComponentCastChain(Components[0], Components[i], i, Components.Num());
		}

		if (bSameComponents && !PrimitiveType.IsDouble())
		{
			// Constants use the precision their instruction scope reads operands at, rather than their local flag.
			const bool bIsHalf = Composite->IsConstant() ? IsCurrentOperandScopeHalf() : Composite->HasFlags(MIR::EValueFlags::Analysis_Half);

			Printer << TEXTVIEW("(");
			EmitTypeAtPrecision(Composite->Type, bIsHalf);
			Printer << TEXTVIEW(")") << LowerValue(Components[0]);
		}
		else if (bSameComponents && PrimitiveType.IsRowVector() && IsScalarToLWCVectorCast(Components[0]))
		{
			// Cast scalar to float vector, then promote, for example:  "WSPromote((float3)1.0f)"
			AddLWCFuncUsage(ELWCFunctionKind::Promote);
			Printer << TEXTVIEW("WSPromote") << TEXTVIEW("((float") << PrimitiveType.NumColumns << TEXTVIEW(")");
			if (const MIR::FScalar* Scalar = Components[0]->As<MIR::FScalar>())
			{
				// Print the inner non-LWC scalar value
				LowerValue(Scalar->Arg);
			}
			else if (const MIR::FConstant* Constant = Components[0]->As<MIR::FConstant>())
			{
				// Print the inner double constant in its non-LWC form
				Printer << (float)Constant->Double;
			}
			else
			{
				UE_MIR_UNREACHABLE();
			}
			Printer << TEXTVIEW(")");
		}
		else if (bWholeVectorCast)
		{
			LowerVectorCastChain(Components[0], Components.Num());
		}
		else if (bConstantVector && PrimitiveType.IsDouble())
		{
			// Special case for LWC constant vectors
			bool bAllTileValuesZero = true;
			float TileValues[4];
			float OffsetValues[4];
			for (int32 Index = 0; Index < Components.Num(); Index++)
			{
				FLargeWorldRenderScalar ConstantLWC(Components[Index]->As<MIR::FConstant>()->Double);
				TileValues[Index] = ConstantLWC.GetTile();
				OffsetValues[Index] = ConstantLWC.GetOffset();
				bAllTileValuesZero &= TileValues[Index] == 0.0f;
			}

			if (bAllTileValuesZero)
			{
				// Vector representable as regular floats (all tile values zero), call WSPromote on the offset vector
				AddLWCFuncUsage(ELWCFunctionKind::Promote);
				Printer << TEXTVIEW("WSPromote(");
			}
			else
			{
				// Vector needs tile values, call LWC constructor and generate tile vector, before generating offset vector below
				AddLWCFuncUsage(ELWCFunctionKind::Constructor);
				Printer << TEXTVIEW("MakeLWCVector") << Components.Num() << TEXTVIEW("(float") << Components.Num() << BeginArgs;
				for (int32 Index = 0; Index < Components.Num(); Index++)
				{
					Printer << ListSeparator << TileValues[Index];
				}
				Printer << EndArgs << TEXTVIEW(", ");
			}

			// Generate offset vector, plus extra parentheses to close WSPromote or MakeLWCVector call
			Printer << TEXTVIEW("float") << Components.Num() << BeginArgs;
			for (int32 Index = 0; Index < Components.Num(); Index++)
			{
				Printer << ListSeparator << OffsetValues[Index];
			}
			Printer << EndArgs << TEXTVIEW(")");
		}
		else
		{
			if (PrimitiveType.IsDouble())
			{
				if (PrimitiveType.IsRowVector())
				{
					AddLWCFuncUsage(ELWCFunctionKind::Constructor);
					Printer << TEXTVIEW("MakeWSVector") << BeginArgs;
				}
				else
				{
					// @todo-jason.hoerner - LWC Matrix support.  I don't think there are any nodes that can build LWC matrices from scratch, these
					// generally can only come from external inputs or material parameter collections, so this isn't necessary at the moment.
					UE_MIR_UNREACHABLE();
				}
			}
			else
			{
				// Constants use the precision their instruction scope reads operands at, rather than their local flag.
				const bool bIsHalf = Composite->IsConstant() ? IsCurrentOperandScopeHalf() : Composite->HasFlags(MIR::EValueFlags::Analysis_Half);

				EmitTypeAtPrecision(Composite->Type, bIsHalf);
				Printer << BeginArgs;
			}

			for (const MIR::FValue* Component : Components)
			{
				Printer << ListSeparator << LowerValue(Component);
			}

			Printer << EndArgs;
		}
	}

	void LowerAggregateComposite(const MIR::FComposite* Composite, const MIR::FAggregate* Aggregate, int32 TargetLocal)
	{
		auto Components = Composite->GetComponents();
		for (int i = 0; i < Components.Num(); ++i)
		{
			if (!Components[i] || !Composite->IsComponentLive(i, CurrentEntryPointIndex))
			{
				continue;
			}

			Printer << TEXT('_') << TargetLocal << TEXT('.');
			PrintUserIdentifier(Printer, Aggregate->Attributes[i].Name.ToString());
			Printer << TEXT(" = ") << LowerValue(Components[i]) << EndOfStatement;
		}
	}

	void LowerSetMaterialOutput(const MIR::FRootOutput* SetMaterialOutput)
	{
		if (SetMaterialOutput == ReturnedOutput)
		{
			Printer << TEXTVIEW("return ") << LowerValue(SetMaterialOutput->Arg);
			return;
		}

		const EMaterialProperty Property = GetMaterialOutputProperty(*Module, SetMaterialOutput);
		if (Property >= MP_CustomizedUVs0 && Property <= MP_LastCustomizedUVs)
		{
			Printer << TEXTVIEW("Parameters.CustomizedUVs[") << (int)(Property - MP_CustomizedUVs0) << TEXT(']');
		}
		else if (Property == MP_CustomOutput)
		{
			Printer << CustomOutputTarget << TEXT('.') << *SetMaterialOutput->Name;
		}
		else
		{
			Printer << (CurrentStage != MIR::Stage_Vertex ? TEXTVIEW("PixelMaterialInputs.") : TEXTVIEW("Parameters."));
			PrintMaterialPropertyName(Printer, Property);
		}

		Printer << TEXTVIEW(" = ") << LowerValue(SetMaterialOutput->Arg);

		bLastInstructionWasSetMaterialOutput = true;
	}

	void LowerOperator(const MIR::FOperator* Operator)
	{
		// LWCTile operator is special in that it has an extra zero parameter, so it can't go through the normal operator code path
		if (Operator->Op == MIR::UO_LWCTile)
		{
			// Given input float3, generate LWC3 type with the given tile value and zero offset.
			AddLWCFuncUsage(ELWCFunctionKind::Constructor);
			Printer << TEXTVIEW("MakeLWCVector3(") << LowerValue(Operator->AArg) << TEXTVIEW(", 0)");
			return;
		}

		if (Operator->Op == MIR::TO_Select)
		{
			LowerSelect(Operator->Type, Operator->AArg, Operator->BArg, Operator->CArg);
			return;
		}

		// Whether any of this operator's arguments has double type which requires special handling in the shader.
		bool bIsDouble = Operator->AArg->Type.IsDouble() || (Operator->BArg && Operator->BArg->Type.IsDouble()) || (Operator->CArg && Operator->CArg->Type.IsDouble());

		// Whether the operator in HLSL is infix between its arguments, e.g. "4 + 4"
		bool bOperatorIsInfix = false;
		if (!bIsDouble)
		{
			switch (Operator->Op)
			{
				case MIR::BO_And:
				case MIR::BO_Or:
					// HLSL 2021 (DXC) rejects && / || if EITHER operand is non-scalar. Vector operands fall through
					// to the call-form branch below, which emits and(a, b) / or(a, b). Matches the legacy
					// translator's hand-authored and(a, b) calls in HLSLMaterialDerivativeAutogen.cpp.
					bOperatorIsInfix = Operator->AArg->Type.IsScalar() && Operator->BArg && Operator->BArg->Type.IsScalar();
					break;

				case MIR::BO_GreaterThan:
				case MIR::BO_GreaterThanOrEquals:
				case MIR::BO_LessThan:
				case MIR::BO_LessThanOrEquals:
				case MIR::BO_Equals:
				case MIR::BO_NotEquals:
				case MIR::BO_Add:
				case MIR::BO_Multiply:
				case MIR::BO_Subtract:
				case MIR::BO_Divide:
				case MIR::BO_Modulo:
				case MIR::BO_BitwiseAnd:
				case MIR::BO_BitwiseOr:
				case MIR::BO_BitwiseXor:
				case MIR::BO_BitShiftLeft:
				case MIR::BO_BitShiftRight:
					bOperatorIsInfix = true;
					break;

				default: break;
			}
		}

		if (bOperatorIsInfix)
		{
			FStringView OpString;
			switch (Operator->Op)
			{
				case MIR::BO_And: OpString = TEXTVIEW("&&"); break;
				case MIR::BO_Or: OpString = TEXTVIEW("||"); break;
				case MIR::BO_Add: OpString = TEXTVIEW("+"); break;
				case MIR::BO_Divide: OpString = TEXTVIEW("/"); break;
				case MIR::BO_Modulo: OpString = TEXTVIEW("%"); break;
				case MIR::BO_Equals: OpString = TEXTVIEW("=="); break;
				case MIR::BO_GreaterThan: OpString = TEXTVIEW(">"); break;
				case MIR::BO_GreaterThanOrEquals: OpString = TEXTVIEW(">="); break;
				case MIR::BO_LessThan: OpString = TEXTVIEW("<"); break;
				case MIR::BO_LessThanOrEquals: OpString = TEXTVIEW("<="); break;
				case MIR::BO_Multiply: OpString = TEXTVIEW("*"); break;
				case MIR::BO_NotEquals: OpString = TEXTVIEW("!="); break;
				case MIR::BO_Subtract: OpString = TEXTVIEW("-"); break;
				case MIR::BO_BitwiseAnd: OpString = TEXTVIEW("&"); break;
				case MIR::BO_BitwiseOr: OpString = TEXTVIEW("|"); break;
				case MIR::BO_BitwiseXor: OpString = TEXTVIEW("^"); break;
				case MIR::BO_BitShiftLeft: OpString = TEXTVIEW("<<"); break;
				case MIR::BO_BitShiftRight: OpString = TEXTVIEW(">>"); break;
				default: UE_MIR_UNREACHABLE();
			}

			Printer << TEXTVIEW("(") << LowerValue(Operator->AArg) << TEXT(' ') << OpString << TEXT(' ') << LowerValue(Operator->BArg) << TEXTVIEW(")");
		}
		else
		{
			FStringView OpString;
			if (bIsDouble)
			{
				// Exactly one WS* call is emitted per double operator (bIsDouble forces the call form above), so tally it here.
				AddLWCFuncUsage(GetLWCFuncKindForOperator(Operator));

				// "Demotes LWC" indicates the given operator returns a non-LWC float, even if the input is LWC.  Besides that, comparison
				// operators all return bool, instead of LWC, and a couple specific operators require specific inputs to always be non-LWC
				// (second argument of Fmod, and third argument of Lerp).
				switch (Operator->Op)
				{
					case MIR::UO_Abs: OpString = TEXTVIEW("WSAbs"); break;
					case MIR::UO_ACos: OpString = TEXTVIEW("WSACos"); break;						// Demotes LWC
					case MIR::UO_ASin: OpString = TEXTVIEW("WSASin"); break;						// Demotes LWC
					case MIR::UO_ATan: OpString = TEXTVIEW("WSATan"); break;						// Demotes LWC
					case MIR::UO_Ceil: OpString = TEXTVIEW("WSCeil"); break;
					case MIR::UO_Cos: OpString = TEXTVIEW("WSCos"); break;							// Demotes LWC
					case MIR::UO_Floor: OpString = TEXTVIEW("WSFloor"); break;
					case MIR::UO_Frac: OpString = TEXTVIEW("WSFracDemote"); break;					// Demotes LWC
					case MIR::UO_Length: OpString = TEXTVIEW("WSLength"); break;
					case MIR::UO_Negate: OpString = TEXTVIEW("WSNegate"); break;
					case MIR::UO_Normalize: OpString = TEXTVIEW("WSNormalizeDemote"); break;		// Demotes LWC
					case MIR::UO_Round: OpString = TEXTVIEW("WSRound"); break;
					case MIR::UO_Saturate: OpString = TEXTVIEW("WSSaturateDemote"); break;			// Demotes LWC
					case MIR::UO_Sign: OpString = TEXTVIEW("WSSign"); break;						// Demotes LWC
					case MIR::UO_Sin: OpString = TEXTVIEW("WSSin"); break;							// Demotes LWC
					case MIR::UO_Sqrt: OpString = TEXTVIEW("WSSqrtDemote"); break;					// Demotes LWC
					case MIR::UO_Tan: OpString = TEXTVIEW("WSTan"); break;							// Demotes LWC
					case MIR::UO_Truncate: OpString = TEXTVIEW("WSTrunc"); break;

					case MIR::BO_Add: OpString = TEXTVIEW("WSAdd"); break;
					case MIR::BO_Distance: OpString = TEXTVIEW("WSDistance"); break;
					case MIR::BO_Divide: OpString = TEXTVIEW("WSDivide"); break;
					case MIR::BO_Dot: OpString = TEXTVIEW("WSDot"); break;
					case MIR::BO_Equals: OpString = TEXTVIEW("WSEquals"); break;					// Bool output
					case MIR::BO_Fmod: OpString = TEXTVIEW("WSFmodDemote"); break;					// Demotes LWC, second input must be float (not LWC)!
					case MIR::BO_GreaterThan: OpString = TEXTVIEW("WSGreater"); break;				// Bool output
					case MIR::BO_GreaterThanOrEquals: OpString = TEXTVIEW("WSGreaterEqual"); break;	// Bool output
					case MIR::BO_LessThan: OpString = TEXTVIEW("WSLess"); break;					// Bool output
					case MIR::BO_LessThanOrEquals: OpString = TEXTVIEW("WSLessEqual"); break;		// Bool output
					case MIR::BO_Max: OpString = TEXTVIEW("WSMax"); break;
					case MIR::BO_Min: OpString = TEXTVIEW("WSMin"); break;
					case MIR::BO_Multiply: OpString = TEXTVIEW("WSMultiply"); break;
					case MIR::BO_MatrixMultiply: OpString = TEXTVIEW("WSMultiply"); break;			// TODO: implement WSMultiplyVector, WSMultiplyDemote through tiling
					case MIR::BO_NotEquals: OpString = TEXTVIEW("WSNotEquals"); break;				// Bool output
					case MIR::BO_Step: OpString = TEXTVIEW("WSStep"); break;						// Demotes LWC
					case MIR::BO_Subtract: OpString = TEXTVIEW("WSSubtract"); break;

					case MIR::TO_Clamp: OpString = TEXTVIEW("WSClamp"); break;
					case MIR::TO_Lerp: OpString = TEXTVIEW("WSLerp"); break;						// Third input must be float (not LWC)!
					case MIR::TO_Smoothstep: OpString = TEXTVIEW("WSSmoothStepDemote"); break;		// Demotes LWC

					default: UE_MIR_UNREACHABLE();
				}
			}
			else
			{
				switch (Operator->Op)
				{
					case MIR::UO_Abs: OpString = TEXTVIEW("abs"); break;
					case MIR::UO_ACos: OpString = TEXTVIEW("acos"); break;
					case MIR::UO_ACosFast: OpString = TEXTVIEW("acosFast"); break;
					case MIR::UO_ACosh: OpString = TEXTVIEW("acosh"); break;
					case MIR::UO_ASin: OpString = TEXTVIEW("asin"); break;
					case MIR::UO_ASinFast: OpString = TEXTVIEW("asinFast"); break;
					case MIR::UO_ASinh: OpString = TEXTVIEW("asinh"); break;
					case MIR::UO_ATan: OpString = TEXTVIEW("atan"); break;
					case MIR::UO_ATanFast: OpString = TEXTVIEW("atanFast"); break;
					case MIR::UO_ATanh: OpString = TEXTVIEW("atanh"); break;
					case MIR::UO_BitwiseNot: OpString = TEXTVIEW("~"); break;
					case MIR::UO_Ceil: OpString = TEXTVIEW("ceil"); break;
					case MIR::UO_Cos: OpString = TEXTVIEW("cos"); break;
					case MIR::UO_Cosh: OpString = TEXTVIEW("cosh"); break;
					case MIR::UO_Exponential: OpString = TEXTVIEW("exp"); break;
					case MIR::UO_Exponential2: OpString = TEXTVIEW("exp2"); break;
					case MIR::UO_Floor: OpString = TEXTVIEW("floor"); break;
					case MIR::UO_Frac: OpString = TEXTVIEW("frac"); break;
					case MIR::UO_IsFinite: OpString = TEXTVIEW("isfinite"); break;
					case MIR::UO_IsInf: OpString = TEXTVIEW("isinf"); break;
					case MIR::UO_IsNan: OpString = TEXTVIEW("isnan"); break;
					case MIR::UO_Length: OpString = TEXTVIEW("length"); break;
					case MIR::UO_Logarithm: OpString = TEXTVIEW("log"); break;
					case MIR::UO_Logarithm10: OpString = TEXTVIEW("log10"); break;
					case MIR::UO_Logarithm2: OpString = TEXTVIEW("log2"); break;
					case MIR::UO_Negate: OpString = TEXTVIEW("-"); break;
					case MIR::UO_Normalize: OpString = TEXTVIEW("normalize"); break;
					case MIR::UO_Not: OpString = TEXTVIEW("!"); break;
					case MIR::UO_Reciprocal: OpString = TEXTVIEW("rcp"); break;
					case MIR::UO_Round: OpString = TEXTVIEW("round"); break;
					case MIR::UO_Rsqrt: OpString = TEXTVIEW("rsqrt"); break;
					case MIR::UO_Saturate: OpString = TEXTVIEW("saturate"); break;
					case MIR::UO_Sign: OpString = TEXTVIEW("sign"); break;
					case MIR::UO_Sin: OpString = TEXTVIEW("sin"); break;
					case MIR::UO_Sinh: OpString = TEXTVIEW("sinh"); break;
					case MIR::UO_Sqrt: OpString = TEXTVIEW("sqrt"); break;
					case MIR::UO_Tan: OpString = TEXTVIEW("tan"); break;
					case MIR::UO_Tanh: OpString = TEXTVIEW("tanh"); break;
					case MIR::UO_Truncate: OpString = TEXTVIEW("trunc"); break;

					case MIR::BO_And: OpString = TEXTVIEW("and"); break;
					case MIR::BO_ATan2: OpString = TEXTVIEW("atan2"); break;
					case MIR::BO_ATan2Fast: OpString = TEXTVIEW("atan2Fast"); break;
					case MIR::BO_Cross: OpString = TEXTVIEW("cross"); break;
					case MIR::BO_Distance: OpString = TEXTVIEW("distance"); break;
					case MIR::BO_Dot: OpString = TEXTVIEW("dot"); break;
					case MIR::BO_Fmod: OpString = TEXTVIEW("fmod"); break;
					case MIR::BO_Max: OpString = TEXTVIEW("max"); break;
					case MIR::BO_MatrixMultiply: OpString = TEXTVIEW("mul"); break;
					case MIR::BO_Min: OpString = TEXTVIEW("min"); break;
					case MIR::BO_Or: OpString = TEXTVIEW("or"); break;
					case MIR::BO_Pow: OpString = TEXTVIEW("pow"); break;
					case MIR::BO_Step: OpString = TEXTVIEW("step"); break;

					case MIR::TO_Clamp: OpString = TEXTVIEW("clamp"); break;
					case MIR::TO_Lerp: OpString = TEXTVIEW("lerp"); break;
					case MIR::TO_Smoothstep: OpString = TEXTVIEW("smoothstep"); break;
			
					default: UE_MIR_UNREACHABLE();
				}
			}

			// Unary
			Printer << OpString << TEXTVIEW("(") << LowerValue(Operator->AArg);

			// Binary
			if (Operator->BArg)
			{
				check(MIR::IsBinaryOperator(Operator->Op) || MIR::IsTernaryOperator(Operator->Op));
				Printer << TEXTVIEW(", ") << LowerValue(Operator->BArg);
			}

			// Ternary
			if (Operator->CArg)
			{
				check(MIR::IsTernaryOperator(Operator->Op));
				Printer << TEXTVIEW(", ") << LowerValue(Operator->CArg);
			}

			Printer << TEXTVIEW(")");
		}
	}

	// Lowers a per-component selection through select(), since HLSL 2021 ternaries require a scalar condition and
	// short-circuit. select() takes both operands as call arguments, so both are evaluated before selecting.
	void LowerSelect(const MIR::FType& Type, const MIR::FValue* Condition, const MIR::FValue* TrueValue, const MIR::FValue* FalseValue)
	{
		if (Type.IsDouble())
		{
			AddLWCFuncUsage(ELWCFunctionKind::Other);

			// WSSelect takes a condition with one component per value component.
			Printer << TEXTVIEW("WSSelect(");
			const int32 NumComponents = Type.GetPrimitive().NumComponents();
			if (NumComponents > 1 && Condition->Type.IsScalar())
			{
				Printer << TEXTVIEW("(") << MIR::FType::MakeVector(MIR::EScalarKind::Boolean, NumComponents) << TEXTVIEW(")");
			}
			Printer << LowerValue(Condition) << TEXTVIEW(", ") << LowerValue(TrueValue) << TEXTVIEW(", ") << LowerValue(FalseValue) << TEXTVIEW(")");
		}
		else if (Type.IsInteger())
		{
			// Cast integer select operands to the result type. Otherwise bare literals are ambiguous
			// between the int and uint select_internal() overloads on shader platforms where both exist.
			Printer << TEXTVIEW("select(") << LowerValue(Condition) << TEXTVIEW(", ");
			EmitTypeAtPrecision(Type, /* bIsHalf */ false);
			Printer << TEXTVIEW("(") << LowerValue(TrueValue) << TEXTVIEW("), ");
			EmitTypeAtPrecision(Type, /* bIsHalf */ false);
			Printer << TEXTVIEW("(") << LowerValue(FalseValue) << TEXTVIEW("))");
		}
		else
		{
			// select_internal() overloads are ambiguous for mixed half and float operands. Half scopes already narrow full
			// operands in LowerValue, so only half operands of a full selection need widening.
			auto LowerSelectOperand = [this](const MIR::FValue* Value)
			{
				if (!bCurrentConsumerHalf && Value->Type.IsPrimitive() && Value->HasFlags(MIR::EValueFlags::Analysis_Half))
				{
					EmitTypeAtPrecision(Value->Type, /* bIsHalf */ false);
					Printer << TEXTVIEW("(") << LowerValue(Value) << TEXTVIEW(")");
				}
				else
				{
					Printer << LowerValue(Value);
				}
			};

			Printer << TEXTVIEW("select(") << LowerValue(Condition) << TEXTVIEW(", ");
			LowerSelectOperand(TrueValue);
			Printer << TEXTVIEW(", ");
			LowerSelectOperand(FalseValue);
			Printer << TEXTVIEW(")");
		}
	}

	void LowerBranch(const MIR::FBranch* Branch)
	{
		const int32 Local = InstrToLocalIndex[Branch];

		// Lowers a branch arm's block.
		auto LowerBranchArm = [this, Branch, Local](MIR::FBlock& Block, const MIR::FValue* Arg)
		{
			const MIR::FInstruction* ArgInstruction = MIR::AsInstruction(Arg);
			const MIR::FComposite* ArgComposite = Arg->As<MIR::FComposite>();
			const bool bAggregateComposite = ArgComposite && Arg->Type.AsAggregate();
			const bool bTupleComposite = ArgComposite && Arg->Type.AsTuple();

			// Keep precision-changing and shared results in their own locals.
			const bool bSamePrecision = !Arg->Type.IsPrimitive() || Arg->HasFlags(MIR::EValueFlags::Analysis_Half) == Branch->HasFlags(MIR::EValueFlags::Analysis_Half);
			const bool bDirectAssignment = ArgInstruction
				&& (Arg->Type.IsPrimitive() || bAggregateComposite || bTupleComposite)
				&& ArgInstruction->GetBlock(CurrentEntryPointIndex) == &Block
				&& ArgInstruction->GetNumUsers(CurrentEntryPointIndex) == 1
				&& InstructionNeedsLocal(ArgInstruction)
				&& !InstructionShouldBeInlined(ArgInstruction)
				&& !Arg->HasFlags(MIR::EValueFlags::Preshader)
				&& bSamePrecision;

			Printer << LowerBlock(Block, bDirectAssignment ? ArgInstruction : nullptr, Local);

			if (!bDirectAssignment)
			{
				if (bAggregateComposite)
				{
					LowerAggregateComposite(ArgComposite, ArgComposite->Type.AsAggregate(), Local);
				}
				else if (Arg->Type.AsTuple())
				{
					LowerTupleAssignment(Branch, Local, Arg);
				}
				else
				{
					Printer << TEXTVIEW("_") << Local << TEXTVIEW(" = ") << LowerValue(Arg) << EndOfStatement;
				}
			}
		};

		// Arms that only route existing values are cheaper as a select, which also avoids data-dependent control flow that
		// some drivers fail to compile (e.g. Adreno 6xx GLES when branching on SSBO-loaded values).
		if (CanLowerBranchAsSelect(Branch))
		{
			// Without an "if" scope, locals declared by either arm must remain valid for the select.
			Printer << LowerBlock(Branch->TrueBlock[CurrentEntryPointIndex], nullptr, INDEX_NONE, false);
			Printer << LowerBlock(Branch->FalseBlock[CurrentEntryPointIndex], nullptr, INDEX_NONE, false);

			Printer << TEXTVIEW("_") << Local << TEXTVIEW(" = ");
			LowerSelect(Branch->Type, Branch->ConditionArg, Branch->TrueArg, Branch->FalseArg);
			return;
		}

		Printer << TEXTVIEW("if (") << LowerValue(Branch->ConditionArg) << TEXTVIEW(")") << OpenBlock;
		LowerBranchArm(Branch->TrueBlock[CurrentEntryPointIndex], Branch->TrueArg);
		Printer << CloseBlock << NewLine;

		Printer << TEXTVIEW("else") << OpenBlock;
		LowerBranchArm(Branch->FalseBlock[CurrentEntryPointIndex], Branch->FalseArg);
		Printer << CloseBlock;
	}
			
	void LowerSubscript(const MIR::FSubscript* Subscript)
	{
		if (TOptional<MIR::FPrimitive> ArgVectorType = Subscript->Arg->Type.AsVector())
		{
			if (ArgVectorType->IsDouble())
			{
				FStringView LwcComponentsStr[] = { TEXTVIEW("WSGetX("), TEXTVIEW("WSGetY("), TEXTVIEW("WSGetZ("), TEXTVIEW("WSGetW(") };
				check(Subscript->Index < ArgVectorType->NumComponents() && Subscript->Index < 4);

				AddLWCFuncUsage(ELWCFunctionKind::Other);

				Printer << LwcComponentsStr[Subscript->Index] << LowerValue(Subscript->Arg) << TEXTVIEW(")");
			}
			else
			{
				LowerValue(Subscript->Arg);
				
				FStringView ComponentsStr[] = { TEXTVIEW(".x"), TEXTVIEW(".y"), TEXTVIEW(".z"), TEXTVIEW(".w") };
				check(Subscript->Index < ArgVectorType->NumComponents() && Subscript->Index < 4);

				Printer << ComponentsStr[Subscript->Index];
			}
		}
		else if (TOptional<MIR::FPrimitive> MatrixType = Subscript->Arg->Type.AsMatrix())
		{
			check(!MatrixType->IsDouble()); // The emitter should have checked this

			LowerValue(Subscript->Arg);

			// Print matrix component swizzle, e.g. `M._m00`
			check(Subscript->Index < MatrixType->NumComponents());
			Printer << TEXTVIEW("._m") << (Subscript->Index % MatrixType->NumRows) << (Subscript->Index / MatrixType->NumRows);
		}
		else if (const MIR::FAggregate* Aggregate = Subscript->Arg->Type.AsAggregate())
		{
			LowerValue(Subscript->Arg);
			Printer << TEXT('.');
			PrintUserIdentifier(Printer, Aggregate->Attributes[Subscript->Index].Name.ToString());
		}
		else if (Subscript->Arg->Type.AsTuple())
		{
			const int32 Path[] = { Subscript->Index };
			LowerTupleElement(Subscript->Arg, Path);
		}
		else
		{
			// The builder should never emit subscripts of scalar types.
			UE_MIR_UNREACHABLE();
		}
	}

	void LowerScalar(const MIR::FScalar* Scalar)
	{
		MIR::FPrimitive PrimitiveType = Scalar->Type.GetPrimitive();
		MIR::FPrimitive ArgPrimitiveType = Scalar->Arg->Type.GetPrimitive();
		const bool bIsHalf = Scalar->HasFlags(MIR::EValueFlags::Analysis_Half);

		if (ArgPrimitiveType.IsDouble())
		{
			// Cast from LWC - every branch below wraps the operand in a single WSDemote.
			AddLWCFuncUsage(ELWCFunctionKind::Demote);

			if (PrimitiveType.IsBoolean())
			{
				// Cast to bool requires a comparison with zero, outside the WSDemote
				Printer << TEXTVIEW("(WSDemote(") << LowerValue(Scalar->Arg) << TEXTVIEW(") != 0)");
			}
			else if (!PrimitiveType.IsFloat())
			{
				// Cast to non-float (integer) requires a cast to the type, outside the WSDemote
				EmitTypeAtPrecision(Scalar->Type, bIsHalf);
				Printer << TEXTVIEW("(WSDemote(") << LowerValue(Scalar->Arg) << TEXTVIEW("))");
			}
			else
			{
				// Cast to float
				Printer << TEXTVIEW("WSDemote(") << LowerValue(Scalar->Arg) << TEXTVIEW(")");
			}
		}
		else if (PrimitiveType.IsDouble())
		{
			// Cast to LWC - every branch below wraps the operand in a single WSPromote.
			AddLWCFuncUsage(ELWCFunctionKind::Promote);

			if (ArgPrimitiveType.IsBoolean())
			{
				// Cast from bool requires a select between 1.0f and 0.0f, inside the WSPromote
				Printer << TEXTVIEW("WSPromote(") << LowerValue(Scalar->Arg) << TEXTVIEW(" ? 1.0f : 0.0f)");
			}
			else if (!ArgPrimitiveType.IsFloat())
			{
				// Cast from non-float (integer) requires a cast to float, inside the WSPromote
				Printer << TEXTVIEW("WSPromote(float(") << LowerValue(Scalar->Arg) << TEXTVIEW("))");
			}
			else
			{
				// Cast from float
				Printer << TEXTVIEW("WSPromote(") << LowerValue(Scalar->Arg) << TEXTVIEW(")");
			}
		}
		else
		{
			// Cast between intrinsic types
			if (PrimitiveType.IsBoolean())
			{
				// Cast to bool requires a comparison with zero
				Printer << TEXTVIEW("(") << LowerValue(Scalar->Arg) << TEXTVIEW(" != 0)");
			}
			else if (ArgPrimitiveType.IsBoolean())
			{
				// Cast from bool requires a select between 1 and 0
				EmitTypeAtPrecision(Scalar->Type, bIsHalf);
				Printer << TEXTVIEW("(") << LowerValue(Scalar->Arg) << TEXTVIEW(" ? 1 : 0)");
			}
			else
			{
				// Cast between arithmetic types
				EmitTypeAtPrecision(Scalar->Type, bIsHalf);
				Printer << TEXTVIEW("(") << LowerValue(Scalar->Arg) << TEXTVIEW(")");
			}
		}
	}

	void LowerPrecisionCast(const MIR::FPrecisionCast* PrecisionCast)
	{
		// Precision-only passthrough: type matches the operand, and can be directly assigned.  The local declaration
		// emitted around this instruction (LowerLocalDeclarationType) uses the wrapper's Analysis_Half to pick
		// MaterialFloat<N> vs float<N>, so HLSL's narrowing on assignment applies the wrapper's precision.
		Printer << LowerValue(PrecisionCast->Arg);
	}

	void LowerApplyAddressMode(const MIR::FApplyAddressMode* ApplyAddressMode)
	{
		auto AddressModeToString = [](TextureAddress Address) -> FStringView
		{
			switch (Address)
			{
				case TA_Clamp: return TEXTVIEW("LWCADDRESSMODE_CLAMP");
				case TA_Mirror: return TEXTVIEW("LWCADDRESSMODE_MIRROR");
				default: return TEXTVIEW("LWCADDRESSMODE_WRAP");
			}
		};

		// The coordinate width selects the WSApplyAddressMode overload. ConvertTexCoordForSampling only routes two and
		// three component coordinates here, as there is no four component overload for a cube array coordinate.
		const int32 NumComponents = ApplyAddressMode->Type.GetPrimitive().NumColumns;

		AddLWCFuncUsage(ELWCFunctionKind::Other);

		Printer << TEXTVIEW("WSApplyAddressMode(") << LowerValue(ApplyAddressMode->Arg);
		Printer << TEXTVIEW(", ") << AddressModeToString(ApplyAddressMode->AddressX);
		if (NumComponents >= 2)
		{
			Printer << TEXTVIEW(", ") << AddressModeToString(ApplyAddressMode->AddressY);
		}
		if (NumComponents >= 3)
		{
			Printer << TEXTVIEW(", ") << AddressModeToString(ApplyAddressMode->AddressZ);
		}
		Printer << TEXTVIEW(")");
	}

	ENoOp LowerTextureTypeKind(const MIR::FType& Type, bool bForResourceDeclarations)
	{
	    // @massimo.tristano Double check we need this.
		if (bForResourceDeclarations && Type.Is(MIR::ETypeKind::Texture3D))
		{
			Printer << TEXTVIEW("VolumeTexture");
		}
		else if (bForResourceDeclarations && Type.Is(MIR::ETypeKind::TextureExternal))
		{
			Printer << TEXTVIEW("ExternalTexture");
		}
		else
		{
			Printer << Type;
		}
		return NoOp;
	}

	void LowerStandardTextureRead(const MIR::FTextureRead* TextureRead)
	{
		LowerTextureTypeKind(TextureRead->TextureUniform->Type, false);

		switch (TextureRead->Mode)
		{
			case MIR::ETextureReadMode::GatherRed: Printer << TEXTVIEW("GatherRed"); break;
			case MIR::ETextureReadMode::GatherGreen: Printer << TEXTVIEW("GatherGreen"); break;
			case MIR::ETextureReadMode::GatherBlue: Printer << TEXTVIEW("GatherBlue"); break;
			case MIR::ETextureReadMode::GatherAlpha: Printer << TEXTVIEW("GatherAlpha"); break;
			case MIR::ETextureReadMode::MipAuto: Printer << TEXTVIEW("Sample"); break;
			case MIR::ETextureReadMode::MipLevel: Printer << TEXTVIEW("SampleLevel"); break;
			case MIR::ETextureReadMode::MipBias: Printer << TEXTVIEW("SampleBias"); break;
			case MIR::ETextureReadMode::Derivatives: Printer << TEXTVIEW("SampleGrad"); break;
			default: UE_MIR_UNREACHABLE();
		}

		// Select the explicit full-precision wrapper when this sample has been resolved to
		// full precision. The default wrappers return MaterialFloat4 (half4 when half-precision
		// math is enabled in the pixel shader); the _Prec variants return float4 to preserve
		// full precision through the sample destination. See TextureSampleFunctions.ush.
		if (TextureRead->Type.IsFloat() && !TextureRead->HasFlags(MIR::EValueFlags::Analysis_Half))
		{
			Printer << TEXTVIEW("_Prec");
		}

		Printer << BeginArgs
				<< ListSeparator << LowerValue(TextureRead->TextureUniform)
				<< ListSeparator << LowerTextureSamplerReference(TextureRead)
				<< ListSeparator << LowerValue(TextureRead->TexCoord);

		switch (TextureRead->Mode)
		{
			case MIR::ETextureReadMode::MipLevel: Printer << ListSeparator << LowerValue(TextureRead->MipValue); break;
			case MIR::ETextureReadMode::MipBias: Printer << ListSeparator << LowerValue(TextureRead->MipValue); break;
			case MIR::ETextureReadMode::Derivatives: Printer << ListSeparator << LowerValue(TextureRead->TexCoordDdx) << ListSeparator << LowerValue(TextureRead->TexCoordDdy); break;
			default: break;
		}

		Printer << EndArgs;
	}

	void LowerTextureRead(const MIR::FTextureRead* TextureRead)
	{
		bool bSamplerNeedsBrackets = false;
		LowerSamplerType(TextureRead->SamplerType, bSamplerNeedsBrackets);
		if (bSamplerNeedsBrackets)
		{
			Printer << TEXTVIEW("(");
		}

		checkf(
			TextureRead->TextureUniform->Type.IsTexture(),
			TEXT("Invalid texture object type")
		);

		LowerStandardTextureRead(TextureRead);

		if (bSamplerNeedsBrackets)
		{
			Printer << TEXTVIEW(")");
		}
	}

	void LowerSamplerType(EMaterialSamplerType SamplerType, bool& bOutSamplerNeedsBrackets)
	{
		bOutSamplerNeedsBrackets = true;

		switch (SamplerType)
		{
			case SAMPLERTYPE_External:
				Printer << TEXTVIEW("ProcessMaterialExternalTextureLookup");
				break;

			case SAMPLERTYPE_Color:
				Printer << TEXTVIEW("ProcessMaterialColorTextureLookup");
				break;
			case SAMPLERTYPE_VirtualColor:
				// has a mobile specific workaround
				Printer << TEXTVIEW("ProcessMaterialVirtualColorTextureLookup");
				break;

			case SAMPLERTYPE_LinearColor:
			case SAMPLERTYPE_VirtualLinearColor:
				Printer << TEXTVIEW("ProcessMaterialLinearColorTextureLookup");
				break;

			case SAMPLERTYPE_Alpha:
			case SAMPLERTYPE_VirtualAlpha:
			case SAMPLERTYPE_DistanceFieldFont:
				Printer << TEXTVIEW("ProcessMaterialAlphaTextureLookup");
				break;

			case SAMPLERTYPE_Grayscale:
			case SAMPLERTYPE_VirtualGrayscale:
				Printer << TEXTVIEW("ProcessMaterialGreyscaleTextureLookup");
				break;

			case SAMPLERTYPE_LinearGrayscale:
			case SAMPLERTYPE_VirtualLinearGrayscale:
				Printer << TEXTVIEW("ProcessMaterialLinearGreyscaleTextureLookup");
				break;
				
				// Normal maps need to be unpacked in the pixel shader.
			case SAMPLERTYPE_Normal:
				Printer << TEXTVIEW("UnpackNormalMap");
				break;
			case SAMPLERTYPE_VirtualNormal:
				Printer << TEXTVIEW("UnpackNormalMapVT");
				break;

			case SAMPLERTYPE_Masks:
			case SAMPLERTYPE_VirtualMasks:
			case SAMPLERTYPE_Data:
				bOutSamplerNeedsBrackets = false;
				break;

			default:
				UE_MIR_UNREACHABLE();
		}
	}

	// Emits the shared sampler state for the given shared sampler source mode. The view's Wrap/Clamp samplers
	// carry the material texture mip bias baked into their sampler state; reads that did not request the
	// automatic view mip bias use the material's unbiased group samplers instead, matching the legacy
	// translator's sampler selection (FHLSLMaterialTranslator::TextureSample). The terrain weightmap sampler
	// is unbiased and used unconditionally.
	ENoOp LowerSharedSamplerState(ESamplerSourceMode SamplerSource, bool bAutomaticViewMipBias)
	{
		switch (SamplerSource)
		{
			case SSM_Wrap_WorldGroupSettings:
				if (bAutomaticViewMipBias)
				{
					Printer << TEXTVIEW("View.MaterialTextureBilinearWrapedSampler");
				}
				else
				{
					Printer << GetMaterialUBName() << TEXTVIEW(".Wrap_WorldGroupSettings");
				}
				break;

			case SSM_Clamp_WorldGroupSettings:
				if (bAutomaticViewMipBias)
				{
					Printer << TEXTVIEW("View.MaterialTextureBilinearClampedSampler");
				}
				else
				{
					Printer << GetMaterialUBName() << TEXTVIEW(".Clamp_WorldGroupSettings");
				}
				break;

			case SSM_TerrainWeightmapGroupSettings:
				Printer << TEXTVIEW("View.LandscapeWeightmapSampler");
				break;

			default:
				checkNoEntry();
				break;
		}
		return NoOp;
	}

	ENoOp LowerTextureSamplerReference(const MIR::FTextureRead* TextureRead)
	{
		MIR::FValue* TextureValue = TextureRead->TextureUniform;
		const ESamplerSourceMode SamplerSource = TextureRead->SamplerSourceMode;
		const bool bAutomaticViewMipBias = TextureRead->bAutomaticViewMipBias;

		// Extern-produced and collection-derived textures have no sampler companion.
		MIR::FValue* UnwrappedTexture = TextureValue->GetUnderlyingValue();
		if (MIR::As<MIR::FExtern>(UnwrappedTexture))
		{
			check(SamplerSource != SSM_FromTextureAsset);
			LowerSharedSamplerState(SamplerSource, bAutomaticViewMipBias);
			return NoOp;
		}
		if (const MIR::FTextureFromCollection* FromCollection = MIR::As<MIR::FTextureFromCollection>(UnwrappedTexture))
		{
			// Collection members use the shared sampler directly.
			check(SamplerSource != SSM_FromTextureAsset);
			LowerSharedSamplerState(SamplerSource, bAutomaticViewMipBias);
			return NoOp;
		}

		if (SamplerSource == SSM_FromTextureAsset)
		{
			Printer << LowerValue(TextureValue) << TEXTVIEW("Sampler");
		}
		else
		{
			Printer << TEXTVIEW("GetMaterialSharedSampler(") << LowerValue(TextureValue) << TEXTVIEW("Sampler, ")
				<< LowerSharedSamplerState(SamplerSource, bAutomaticViewMipBias) << TEXTVIEW(")");
		}

		return NoOp;
	}

	void LowerStageSwitch(const MIR::FStageSwitch* StageSwitch)
	{
		LowerValue(StageSwitch->Args[CurrentStage]);
	}

	void LowerPartialDerivative(const MIR::FPartialDerivative* PartialDerivative)
	{
		if (PartialDerivative->bHardwareDerivative)
		{
			// This is differentiating a generic expression.
			if (PartialDerivative->Arg->Type.IsDouble())
			{
				// Expression emitter assumes these to be LWC for analytic derivative evaluation, so we promote them on load
				AddLWCFuncUsage(ELWCFunctionKind::Other);		// WSDdxDemote / WSDdyDemote
				AddLWCFuncUsage(ELWCFunctionKind::Promote);
				Printer << (PartialDerivative->Axis == MIR::EDerivativeAxis::X ? TEXTVIEW("WSPromote(WSDdxDemote(") : TEXTVIEW("WSPromote(WSDdyDemote(")) << LowerValue(PartialDerivative->Arg) << TEXTVIEW("))");
			}
			else
			{
				Printer << (PartialDerivative->Axis == MIR::EDerivativeAxis::X ? TEXTVIEW("DDX(") : TEXTVIEW("DDY(")) << LowerValue(PartialDerivative->Arg) << TEXTVIEW(")");
			}
		}
		else if (const MIR::FExtern* ExternArg = PartialDerivative->Arg->As<MIR::FExtern>())
		{
			// Otherwise invoke the extern to generate the differential code by itself
			const MIR::EExternDifferential Differential = PartialDerivative->Axis == MIR::EDerivativeAxis::X ? MIR::EExternDifferential::ScreenSpaceX : MIR::EExternDifferential::ScreenSpaceY;
			MIR::FExternPrinterHLSL ExternPrinter = MakeExternPrinter(Differential, ExternArg->GetArguments());
			ExternArg->ToHLSL(ExternPrinter);
		}
		else if (const MIR::FGetVertexInterpolator* InterpolatorArg = PartialDerivative->Arg->As<MIR::FGetVertexInterpolator>())
		{
			LowerGetVertexInterpolator(InterpolatorArg, PartialDerivative->Axis == MIR::EDerivativeAxis::X ? TEXT("_DDX") : TEXT("_DDY"));
		}
		else
		{
			UE_MIR_UNREACHABLE();
		}
	}

	// Only lowered into the body of GetCustomInterpolators, see GenerateCustomInterpolatorsBody.
	void LowerSetVertexInterpolator(const MIR::FSetVertexInterpolator* SetVertexInterpolator)
	{
		// If the argument is foldable, first assign it to a HLSL local variable to avoid getting it evaluated more than once should
		// the interpolator spill its base entry to the next.
		uint32 Local;
		const MIR::FInstruction* ArgAsInstr = MIR::AsInstruction(SetVertexInterpolator->Arg);
		if (!ArgAsInstr || !MIR::Find(InstrToLocalIndex, ArgAsInstr, Local))
		{
			Local = NumLocals++;
			Printer << SetVertexInterpolator->Arg->Type << TEXT(" _") << Local << TEXTVIEW(" = ") << LowerValue(SetVertexInterpolator->Arg) << EndOfStatement;
		}

		ComputeUserVertexInterpolatorAllocation(SetVertexInterpolator, [this, Local](int32 Index, int32 RegisterIndex, FStringView RegisterSwizzle, FStringView ArgumentSwizzle)
		{
			if (Index > 0)
			{
				Printer << EndOfStatement;
			}
			Printer << TEXTVIEW("OutTexCoords[") << RegisterIndex << TEXTVIEW("].") << RegisterSwizzle << TEXTVIEW(" = _") << Local;
			if (!ArgumentSwizzle.IsEmpty())
			{
				Printer << TEXTVIEW(".") << ArgumentSwizzle;
			}
		});
	}

	void LowerCall(const MIR::FCall* Call)
	{
		int32 ParamLocal = NumLocals;
		
		// Generate locals to store the output and input-output parameters
		for (int32 i = Call->Function->NumInputOnlyParams; i < Call->Function->NumParameters; ++i)
		{
			Printer << Call->Function->Parameters[i].Type << TEXTVIEW(" _") << (NumLocals++);
			
			if (i < Call->NumArguments)
			{
				Printer << TEXTVIEW(" = ") << LowerValue(Call->Arguments[i]);
			}

			Printer << EndOfStatement;
		}

		// Print the local that will store the result and assign it to the call to the custom function.
		Printer << Call->Function->ReturnType << TEXTVIEW(" _") << NumLocals << TEXTVIEW(" = ") << TEXT('C') << Call->Function->UniqueId << TEXT('_') << Call->Function->Name;
		
		Printer << BeginArgs << TEXTVIEW("Parameters");

		// Print function call arguments
		for (int32 i = 0; i < Call->Function->NumParameters; ++i)
		{
			Printer << TEXTVIEW(", ");

			// Outputs and input-output parameters are stored in special locals. Refer to them
			if (i >= Call->Function->NumInputOnlyParams)
			{
				Printer << TEXT('_') << ParamLocal++;
			}
			else
			{
				// Input-only parameters instead can inline their value instead
				const MIR::FType& ParamType = Call->Function->Parameters[i].Type;

				if (ParamType.IsDouble())
				{
					// LWC types get two values: first the value demoted to float, then the raw LWC value
					AddLWCFuncUsage(ELWCFunctionKind::Demote);
					Printer << TEXTVIEW("WSDemote(") << LowerValue(Call->Arguments[i]) << TEXTVIEW("), ");
				}

				Printer << LowerValue(Call->Arguments[i]);

				// Texture parameters require an accompanying sampler argument
				if (ParamType.IsTexture())
				{
					Printer << TEXTVIEW(", ") << LowerValue(Call->Arguments[i]) << TEXTVIEW("Sampler");
				}
			}
		}
		Printer << EndArgs;

		// Assign a local to the call result
		InstrToLocalIndex.Add(Call, NumLocals++);
	}
	
	void LowerCallOutput(const MIR::FCallParameterOutput* CallOutput)
	{
		const MIR::FCall* Call = CallOutput->Call->As<MIR::FCall>();
		const int32 NumOutputParams = Call->Function->GetNumOutputParameters();
		// Compute the index of the local that stores the additional output parameter 
		const int32 ParamIndex = InstrToLocalIndex[Call] - NumOutputParams + CallOutput->Index;

		Printer << TEXT('_') << ParamIndex;
	}

	// The iteration value reads the loop phi, which is the local of its loop.
	void LowerLoopIterationValue(const MIR::FLoopIterationValue* IterationValue)
	{
		Printer << TEXTVIEW("_") << InstrToLocalIndex[IterationValue];
	}

	// Prints the name of the loop counter, which is derived from the phi local of the loop.
	ENoOp LowerLoopCounter(const MIR::FValue* IterationValue)
	{
		Printer << TEXTVIEW("_i") << InstrToLocalIndex[static_cast<const MIR::FInstruction*>(IterationValue)];
		return NoOp;
	}

	void LowerLoopIterationIndex(const MIR::FLoopIterationIndex* IterationIndex)
	{
		LowerLoopCounter(IterationIndex->IterationValueArg);
	}

	// The local of the loop is its phi: initialized before the loop, updated by each iteration and holding the loop result
	// after it. The loop body ends by assigning the next value to the phi and, if the loop has an exit condition, breaking
	// out of the loop when it is false.
	void LowerLoop(const MIR::FLoop* Loop)
	{
		const MIR::FInstruction* IterationValue = static_cast<const MIR::FInstruction*>(Loop->IterationValueArg);
		const uint32 PhiLocal = InstrToLocalIndex[Loop];
		InstrToLocalIndex.Add(IterationValue, PhiLocal);

		// An aggregate phi is declared on its own, as a branch result is, while a primitive one is initialized by its declaration.
		// A tuple phi has a local per element, assigned one by one.
		if (Loop->Type.AsTuple())
		{
			LowerTupleAssignment(Loop, PhiLocal, Loop->InitArg);
		}
		else
		{
			if (InstructionUsesPhiValue(Loop))
			{
				Printer << TEXTVIEW("_") << PhiLocal << TEXTVIEW(" = ");
			}
			Printer << LowerValue(Loop->InitArg) << EndOfStatement;
		}

		Printer << TEXTVIEW("for (int ") << LowerLoopCounter(IterationValue) << TEXTVIEW(" = 0; ")
			<< LowerLoopCounter(IterationValue) << TEXTVIEW(" < ") << LowerValue(Loop->CountArg) << TEXTVIEW("; ++")
			<< LowerLoopCounter(IterationValue) << TEXTVIEW(")") << OpenBlock;
		Printer << LowerBlock(Loop->BodyBlock[CurrentEntryPointIndex]);

		// The condition is read before the phi is updated, as an inlined condition may read the phi itself.
		if (Loop->ConditionArg)
		{
			Printer << TEXTVIEW("bool _c") << PhiLocal << TEXTVIEW(" = ") << LowerValue(Loop->ConditionArg) << EndOfStatement;
		}
		if (Loop->Type.AsTuple())
		{
			LowerTupleAssignment(Loop, PhiLocal, Loop->NextArg);
		}
		else
		{
			Printer << TEXTVIEW("_") << PhiLocal << TEXTVIEW(" = ") << LowerValue(Loop->NextArg) << EndOfStatement;
		}
		if (Loop->ConditionArg)
		{
			Printer << TEXTVIEW("if (!_c") << PhiLocal << TEXTVIEW(")") << OpenBlock;
			Printer << TEXTVIEW("break") << EndOfStatement;
			Printer << CloseBlock << NewLine;
		}
		Printer << CloseBlock;
	}

	// Returns the name of the material uniform buffer for the current stage.
	const TCHAR* GetMaterialUBName() const
	{
		return ::GetMaterialUBName(CurrentStage);
	}

	void LowerSubstrateDefaultSlab(const MIR::FSubstrateDefaultSlab* SubstrateParameter)
	{
		Printer << TEXTVIEW("GetInitialisedSubstrateData()");
	}

	void LowerSubstrateDefaultToonProfileId(const MIR::FSubstrateDefaultToonProfileId* Parameter)
	{
		Printer << TEXTVIEW("0.0f");
	}

	static FStringView GetSharedLocalBasesTypes(bool bFullySimplifiedInstruction)
	{
		return bFullySimplifiedInstruction ? TEXTVIEW("Parameters.SharedLocalBasesFullySimplified.Types") : TEXTVIEW("Parameters.SharedLocalBases.Types");
	}

	static FStringView GetSubstrateTree(bool bFullySimplifiedInstruction)
	{
		return bFullySimplifiedInstruction ? TEXTVIEW("Parameters.SubstrateTreeFullySimplified") : TEXTVIEW("Parameters.SubstrateTree");
	}

	void LowerSubstrateSlab(const MIR::FSubstrateSlab* SubstrateParameter)
	{
		Printer << TEXTVIEW("GetSubstrateSlabBSDF");

		// This call takes a large number of arguments; pretty-print one named argument per line for readability.
		FCallArgListPrinter Args(Printer, /*bPrettyPrint*/ true, /*ValueColumn*/ 38);
		Args.Next();                                             Printer << TEXTVIEW("Parameters.SubstratePixelFootprint");
		Args.Next(TEXTVIEW("Normal"));                           Printer << LowerValue(SubstrateParameter->Normal);
		Args.Next(TEXTVIEW("DiffuseAlbedo"));                    Printer << LowerValue(SubstrateParameter->DiffuseAlbedo);
		Args.Next(TEXTVIEW("F0"));                               Printer << LowerValue(SubstrateParameter->F0);
		Args.Next(TEXTVIEW("F90"));                              Printer << LowerValue(SubstrateParameter->F90);
		Args.Next(TEXTVIEW("Roughness"));                        Printer << LowerValue(SubstrateParameter->Roughness);
		Args.Next(TEXTVIEW("Anisotropy"));                       Printer << LowerValue(SubstrateParameter->Anisotropy);
		Args.Next(TEXTVIEW("SSSProfileId"));                     Printer << TEXT("ExtractSubsurfaceProfileInt(") << LowerValue(SubstrateParameter->SSSProfileId) << TEXT(")");
		Args.Next(TEXTVIEW("bSupportDefaultSSSProfile"));        Printer << TEXTVIEW("false");
		Args.Next(TEXTVIEW("SSSMFP"));                           Printer << LowerValue(SubstrateParameter->SSSMFP);
		Args.Next(TEXTVIEW("SSSMFPScale"));                      Printer << LowerValue(SubstrateParameter->SSSMFPScale);
		Args.Next(TEXTVIEW("SSSPhaseAniso"));                    Printer << LowerValue(SubstrateParameter->SSSPhaseAniso);
		Args.Next(TEXTVIEW("SSSType"));                          Printer << LowerValue(SubstrateParameter->SSSType);
		Args.Next(TEXTVIEW("EmissiveColor"));                    Printer << LowerValue(SubstrateParameter->EmissiveColor);
		Args.Next(TEXTVIEW("SecondRoughness"));                  Printer << LowerValue(SubstrateParameter->SecondRoughness);
		Args.Next(TEXTVIEW("SecondRoughnessWeight"));            Printer << LowerValue(SubstrateParameter->SecondRoughnessWeight);
		Args.Next(TEXTVIEW("SecondRoughnessAsSimpleClearCoat")); Printer << LowerValue(SubstrateParameter->SecondRoughnessAsSimpleClearCoat);
		Args.Next(TEXTVIEW("ClearCoatUseSecondNormal"));         Printer << LowerValue(SubstrateParameter->ClearCoatUseSecondNormal);
		Args.Next(TEXTVIEW("ClearCoatBottomNormal"));            Printer << LowerValue(SubstrateParameter->ClearCoatBottomNormal);
		Args.Next(TEXTVIEW("FuzzAmount"));                       Printer << LowerValue(SubstrateParameter->FuzzAmount);
		Args.Next(TEXTVIEW("FuzzColor"));                        Printer << LowerValue(SubstrateParameter->FuzzColor);
		Args.Next(TEXTVIEW("FuzzRoughness"));                    Printer << LowerValue(SubstrateParameter->FuzzRoughness);
		Args.Next(TEXTVIEW("GlintValue"));                       Printer << LowerValue(SubstrateParameter->GlintValue);
		Args.Next(TEXTVIEW("GlintUV"));                          Printer << LowerValue(SubstrateParameter->GlintUV);
		Args.Next(TEXTVIEW("SpecularProfileId"));                Printer << LowerValue(SubstrateParameter->SpecularProfileId);
		Args.Next(TEXTVIEW("Thickness"));                        Printer << LowerValue(SubstrateParameter->Thickness);
		Args.Next(TEXTVIEW("IsThin"));                           Printer << LowerValue(SubstrateParameter->IsThin);
		Args.Next(TEXTVIEW("IsAtBottom"));                       Printer << LowerValue(SubstrateParameter->IsAtBottom);
		Args.Next(TEXTVIEW("LocalBasisIndex"));                  Printer << LowerValue(SubstrateParameter->LocalBasisIndex);
		Args.Next();                                             Printer << GetSharedLocalBasesTypes(SubstrateParameter->bFullySimplifiedInstruction);
		// Args destructor emits the closing ')'.
	}

	void LowerSubstrateShadingModel(const MIR::FSubstrateShadingModels* SubstrateParameter)
	{
		Printer << TEXTVIEW("SubstrateConvertLegacyMaterial") << (SubstrateParameter->bHasDynamicShadingModels ? TEXTVIEW("Dynamic") : TEXTVIEW("Static"));

		// This call takes a large number of arguments; pretty-print one named argument per line for readability.
		FCallArgListPrinter Args(Printer, /*bPrettyPrint*/ true, /*ValueColumn*/ 38);
		Args.Next();                                            Printer << TEXTVIEW("Parameters.SubstratePixelFootprint");
		Args.Next(TEXTVIEW("BaseColor"));                       Printer << LowerValue(SubstrateParameter->BaseColor);
		Args.Next(TEXTVIEW("Specular"));                        Printer << LowerValue(SubstrateParameter->Specular);
		Args.Next(TEXTVIEW("Metallic"));                        Printer << LowerValue(SubstrateParameter->Metallic);
		Args.Next(TEXTVIEW("Roughness"));                       Printer << LowerValue(SubstrateParameter->Roughness);
		Args.Next(TEXTVIEW("Anisotropy"));                      Printer << LowerValue(SubstrateParameter->Anisotropy);
		Args.Next(TEXTVIEW("SubSurfaceColor"));                 Printer << LowerValue(SubstrateParameter->SubSurfaceColor);
		Args.Next(TEXTVIEW("SubSurfaceProfileId"));             Printer << TEXT("ExtractSubsurfaceProfileInt(") << LowerValue(SubstrateParameter->SubSurfaceProfileId) << TEXT(")");
		Args.Next(TEXTVIEW("ClearCoat"));                       Printer << LowerValue(SubstrateParameter->ClearCoat);
		Args.Next(TEXTVIEW("ClearCoatRoughness"));              Printer << LowerValue(SubstrateParameter->ClearCoatRoughness);
		Args.Next(TEXTVIEW("EmissiveColor"));                   Printer << LowerValue(SubstrateParameter->EmissiveColor);
		Args.Next(TEXTVIEW("Opacity"));                         Printer << LowerValue(SubstrateParameter->Opacity);
		Args.Next(TEXTVIEW("ThinTranslucentTransmittanceColor")); Printer << LowerValue(SubstrateParameter->ThinTranslucentTransmittanceColor);
		Args.Next(TEXTVIEW("ThinTranslucentSurfaceCoverage"));  Printer << LowerValue(SubstrateParameter->ThinTranslucentSurfaceCoverage);
		Args.Next(TEXTVIEW("WaterScatteringCoefficients"));     Printer << LowerValue(SubstrateParameter->WaterScatteringCoefficients);
		Args.Next(TEXTVIEW("WaterAbsorptionCoefficients"));     Printer << LowerValue(SubstrateParameter->WaterAbsorptionCoefficients);
		Args.Next(TEXTVIEW("WaterPhaseG"));                     Printer << LowerValue(SubstrateParameter->WaterPhaseG);
		Args.Next(TEXTVIEW("ColorScaleBehindWater"));           Printer << LowerValue(SubstrateParameter->ColorScaleBehindWater);
		Args.Next(TEXTVIEW("InShadingModel"));                  Printer << LowerValue(SubstrateParameter->ShadingModel);
		Args.Next(TEXTVIEW("Normal"));                          Printer << LowerValue(SubstrateParameter->Normal);
		Args.Next(TEXTVIEW("Tangent"));                         Printer << LowerValue(SubstrateParameter->Tangent);
		Args.Next(TEXTVIEW("ClearCoat_Normal"));                Printer << LowerValue(SubstrateParameter->ClearCoatNormal);
		Args.Next(TEXTVIEW("CustomTangent_Tangent"));           Printer << LowerValue(SubstrateParameter->CustomTangent);
		Args.Next(TEXTVIEW("LocalBasisIndex"));                 Printer << LowerValue(SubstrateParameter->BasisIndexMacro);
		Args.Next(TEXTVIEW("ClearCoat_SharedLocalBasisIndex")); Printer << LowerValue(SubstrateParameter->ClearCoat_BasisIndexMacro);
		Args.Next();                                            Printer << GetSharedLocalBasesTypes(SubstrateParameter->bFullySimplifiedInstruction);
		// Args destructor emits the closing ')'.
	}

	void LowerSubstrateToon(const MIR::FSubstrateToon* SubstrateParameter)
	{
		Printer << TEXTVIEW("GetSubstrateToonBSDF");
		Printer << BeginArgs;
		Printer << LowerValue(SubstrateParameter->ToonProfileId) << TEXTVIEW(",");
		Printer << LowerValue(SubstrateParameter->BaseColor) << TEXTVIEW(",");
		Printer << LowerValue(SubstrateParameter->Metallic) << TEXTVIEW(",");
		Printer << LowerValue(SubstrateParameter->Specular) << TEXTVIEW(",");
		Printer << LowerValue(SubstrateParameter->Roughness) << TEXTVIEW(",");
		Printer << LowerValue(SubstrateParameter->EmissiveColor) << TEXTVIEW(",");
		Printer << LowerValue(SubstrateParameter->PatternUVs) << TEXTVIEW(",");
		Printer << LowerValue(SubstrateParameter->Anisotropy) << TEXTVIEW(",");
		Printer << LowerValue(SubstrateParameter->LocalBasisIndex) << TEXTVIEW(",");
		Printer << GetSharedLocalBasesTypes(SubstrateParameter->bFullySimplifiedInstruction);
		Printer << EndArgs;
	}

	void LowerSubstrateHorizontalMixing(const MIR::FSubstrateHorizontalMixing* SubstrateParameter)
	{
		if (SubstrateParameter->bParameterBlendingEnabled)
		{
			Printer << TEXTVIEW("SubstrateHorizontalMixingParameterBlending");
			Printer << BeginArgs;
			Printer << LowerValue(SubstrateParameter->Background) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->Foreground) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->Mix) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->NormalMix) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->SharedLocalBasisIndexMacro) << TEXTVIEW(",");
			Printer << GetSharedLocalBasesTypes(SubstrateParameter->bFullySimplifiedInstruction) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->BackgroundNoV) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->ForegroundNoV);
			Printer << EndArgs;
		}
		else
		{
			Printer << GetSubstrateTree(SubstrateParameter->bFullySimplifiedInstruction) << TEXTVIEW(".SubstrateHorizontalMixing");
			Printer << BeginArgs;
			Printer << LowerValue(SubstrateParameter->Background) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->Foreground) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->Mix) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->OperatorIndex) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->MaxDistanceFromLeaves);
			Printer << EndArgs;
		}
	}

	void LowerSubstrateVerticalLayering(const MIR::FSubstrateVerticalLayering* SubstrateParameter)
	{
		if (SubstrateParameter->bParameterBlendingEnabled)
		{
			Printer << TEXTVIEW("SubstrateVerticalLayeringParameterBlending");
			Printer << BeginArgs;
			Printer << LowerValue(SubstrateParameter->Top) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->Base) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->SharedLocalBasisIndexMacro) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->TopNoV) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->BaseNoV);
			Printer << EndArgs;
		}
		else
		{
			Printer << GetSubstrateTree(SubstrateParameter->bFullySimplifiedInstruction) << TEXTVIEW(".SubstrateVerticalLayering");
			Printer << BeginArgs;
			Printer << LowerValue(SubstrateParameter->Top) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->Base) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->OperatorIndex) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->MaxDistanceFromLeaves);
			Printer << EndArgs;
		}
	}

	void LowerSubstrateCoverageWeight(const MIR::FSubstrateCoverageWeight* SubstrateParameter)
	{
		if (SubstrateParameter->bParameterBlendingEnabled)
		{
			Printer << TEXTVIEW("SubstrateWeightParameterBlending");
			Printer << BeginArgs;
			Printer << LowerValue(SubstrateParameter->A) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->Weight);
			Printer << EndArgs;
		}
		else
		{
			Printer << GetSubstrateTree(SubstrateParameter->bFullySimplifiedInstruction) << TEXTVIEW(".SubstrateWeight");
			Printer << BeginArgs;
			Printer << LowerValue(SubstrateParameter->A) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->Weight) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->OperatorIndex) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->MaxDistanceFromLeaves);
			Printer << EndArgs;
		}
	}

	void LowerSubstrateAdd(const MIR::FSubstrateAdd* SubstrateParameter)
	{
		if (SubstrateParameter->bParameterBlendingEnabled)
		{
			Printer << TEXTVIEW("SubstrateAddParameterBlending");
			Printer << BeginArgs;
			Printer << LowerValue(SubstrateParameter->A) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->B) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->NormalMix) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->SharedLocalBasisIndexMacro) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->ANoV) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->BNoV);
			Printer << EndArgs;
		}
		else
		{
			Printer << GetSubstrateTree(SubstrateParameter->bFullySimplifiedInstruction) << TEXTVIEW(".SubstrateAdd");
			Printer << BeginArgs;
			Printer << LowerValue(SubstrateParameter->A) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->B) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->OperatorIndex) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->MaxDistanceFromLeaves);
			Printer << EndArgs;
		}
	}

	void LowerSubstrateSelect(const MIR::FSubstrateSelect* SubstrateParameter)
	{
		if (SubstrateParameter->bParameterBlendingEnabled)
		{
			Printer << TEXTVIEW("SubstrateSelectParameterBlending");
			Printer << BeginArgs;
			Printer << LowerValue(SubstrateParameter->A) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->B) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->SelectValue) << TEXTVIEW(",");
			Printer << LowerValue(SubstrateParameter->SharedLocalBasisIndexMacro) << TEXTVIEW(",");
			Printer << GetSharedLocalBasesTypes(SubstrateParameter->bFullySimplifiedInstruction);
			Printer << EndArgs;
		}
		else
		{
			Printer << TEXTVIEW("SubstrateSelect - Parameter Blending is required for the select node.");
		}
	}

	void LowerSubstratePromoteToOperator(const MIR::FSubstratePromoteToOperator* SubstrateParameter)
	{
		Printer << GetSubstrateTree(SubstrateParameter->bFullySimplifiedInstruction) << TEXTVIEW(".PromoteParameterBlendedBSDFToOperator");
		Printer << BeginArgs;
		Printer << LowerValue(SubstrateParameter->SubstrateDataInput) << TEXTVIEW(",");
		Printer << LowerValue(SubstrateParameter->OperatorIndex) << TEXTVIEW(",");
		Printer << LowerValue(SubstrateParameter->BSDFIndex) << TEXTVIEW(",");
		Printer << LowerValue(SubstrateParameter->LayerDepth) << TEXTVIEW(",");
		Printer << LowerValue(SubstrateParameter->bIsBottom);
		Printer << EndArgs;
	}

	// Maps the allocation computed by MIR analysis to HLSL entries and swizzles.
	//  - Index is the assignment index
	//  - RegisterIndex is the allocated interpolant page
	//  - RegisterSwizzle is the entry swizzle for this mapping, one of "xy", "x" or "y" because entries are float2
	//  - ArgumentSwizzle is the components of SetVertexInterpolator->Arg for this mapping
	// For instance, this may generate mappings like so when TexCoords[0] is occupied (Arg is a float3)
	//    0) TexCoords[1].xy <==> Arg.xy
	//    1) TexCoords[2].x <==> Arg.z
	void ComputeUserVertexInterpolatorAllocation(const MIR::FSetVertexInterpolator* SetVertexInterpolator, TFunctionRef<void(int32 MappingIndex, int32 RegisterIndex, FStringView RegisterSwizzle, FStringView ArgumentSwizzle)> Function)
	{
		static const TCHAR* SwizzleComponents = TEXT("xyzw");

		int MappingIndex = 0;
		const int NumComponents = SetVertexInterpolator->Arg->Type.GetPrimitive().NumComponents();

		int ComponentBegin = 0;
		while (ComponentBegin < NumComponents)
		{
			const MIR::FSetVertexInterpolator::FComponentAllocation Allocation = SetVertexInterpolator->Analysis_ComponentAllocations[ComponentBegin];
			const int RegisterIndex = Allocation.PageIndex;
			const int RegisterSlotOffset = Allocation.SlotIndex;

			// Keep this mapping within the current float2.
			const int PlaceableSlots = FMath::Min(FMaterialIRToHLSLTranslation::NumVertexInterpolatorSlotsPerPage - RegisterSlotOffset, NumComponents - ComponentBegin);

			FStringView RegisterSwizzle{ &SwizzleComponents[RegisterSlotOffset], PlaceableSlots };
			FStringView ArgumentSwizzle{};

			// Swizzle the argument when this mapping uses only part of it.
			if (!(ComponentBegin == 0 && PlaceableSlots == NumComponents))
			{
				ArgumentSwizzle = { &SwizzleComponents[ComponentBegin], PlaceableSlots };
			}

			Function(MappingIndex, RegisterIndex, RegisterSwizzle, ArgumentSwizzle);

			ComponentBegin += PlaceableSlots;
			++MappingIndex;
		}
	}

	/* helpers */

	// Matches legacy by keeping WPO out of the shared vertex attribute evaluation.
	static FString GenerateWorldPositionOffsetGetterBody(const MIR::FModule* Module, FAggregatesRequiringDeclaration& MaterialAggregatesRequiringDeclaration, bool bPreviousFrame, FMaterialCompilationOutput* LWCUsageOutput)
	{
		const int32 EntryPointIndex = FMaterialModuleData::Get(*Module).EntryPoints.WorldPositionOffset;
		if (Module->GetEntryPoint(EntryPointIndex).Outputs.IsEmpty())
		{
			return FString(TEXT("return float3(0, 0, 0)"));
		}

		FEntryPointCodeGen CodeGen { Module, MaterialAggregatesRequiringDeclaration, LWCUsageOutput };
		return CodeGen.GenerateGetterBody(EntryPointIndex, bPreviousFrame);
	}

	// Matches legacy by evaluating custom vertex interpolators where GetCustomInterpolators is called, which vertex factories
	// do after world position offset, rather than in the shared vertex attribute evaluation that runs before it.
	static FString GenerateCustomInterpolatorsBody(const MIR::FModule* Module, FAggregatesRequiringDeclaration& MaterialAggregatesRequiringDeclaration, FMaterialCompilationOutput* LWCUsageOutput)
	{
		const int32 EntryPointIndex = FMaterialModuleData::Get(*Module).EntryPoints.VertexInterpolators;
		FEntryPointCodeGen CodeGen { Module, MaterialAggregatesRequiringDeclaration, LWCUsageOutput };

		// Zero the pages first, like legacy, so a slot no interpolator writes holds a defined value.
		uint32 WrittenPagesMask = 0;
		for (MIR::FInstruction const* Output : Module->GetEntryPoint(EntryPointIndex).Outputs)
		{
			CodeGen.ComputeUserVertexInterpolatorAllocation(MIR::As<MIR::FSetVertexInterpolator>(Output), [&WrittenPagesMask](int32 Index, int32 RegisterIndex, FStringView RegisterSwizzle, FStringView ArgumentSwizzle)
			{
				WrittenPagesMask |= 1u << RegisterIndex;
			});
		}
		for (uint32 PagesMask = WrittenPagesMask; PagesMask != 0; PagesMask &= PagesMask - 1)
		{
			CodeGen.Printer << TEXTVIEW("OutTexCoords[") << (int32)FMath::CountTrailingZeros(PagesMask) << TEXTVIEW("] = 0.0f") << EndOfStatement;
		}

		return CodeGen.GenerateEntryPoint(EntryPointIndex).NonNormalHLSL;
	}

	bool InstructionShouldBeInlined(const MIR::FInstruction* Instr) const
	{
		if (Instr->Type.IsPrimitive() && Instr->IsConstant())
		{
			return true;
		}
		if (Instr->Kind == MIR::VK_Extern)
		{
			const MIR::EExternFlags Flags = static_cast<const MIR::FExtern*>(Instr)->GetInfo().Flags;

			if (EnumHasAnyFlags(Flags, MIR::EExternFlags::ForceInline))
			{
				return true;
			}
			if (!EnumHasAnyFlags(Flags, MIR::EExternFlags::Inline))
			{
				return false;
			}
			return !Instr->Type.IsPrimitive() || Instr->GetNumUsers(CurrentEntryPointIndex) <= 1;
		}
		if (Instr->Kind == MIR::VK_Composite && Instr->Type.AsTuple())
		{
			// The elements of a tuple composite are read straight from its components, without locals of their own. Unless
			// a component is half, as tuple elements are read at full precision, or is inlined itself: it could then read
			// a loop value that is assigned before the element is read, e.g. the next value of a loop swapping two of its
			// elements.
			TConstArrayView<MIR::FValue*> Components = static_cast<const MIR::FComposite*>(Instr)->GetComponents();
			for (int32 Index = 0; Index < Components.Num(); ++Index)
			{
				// A component nothing reads was not analyzed, and no element is read from it.
				if (!Instr->IsComponentLive(Index, CurrentEntryPointIndex))
				{
					continue;
				}

				const MIR::FValue* Component = Components[Index];
				const MIR::FInstruction* ComponentInstr = Component ? MIR::AsInstruction(Component) : nullptr;
				const bool bIsTupleComposite = ComponentInstr && ComponentInstr->Kind == MIR::VK_Composite && ComponentInstr->Type.AsTuple();
				const bool bIsHalf = Component && Component->Type.IsFloat() && Component->HasFlags(MIR::EValueFlags::Analysis_Half);
				const bool bIsInlined = ComponentInstr && !bIsTupleComposite && !ComponentInstr->IsConstant() && InstructionShouldBeInlined(ComponentInstr);
				if (bIsHalf || bIsInlined)
				{
					return false;
				}
			}
			return true;
		}
		return Instr->Kind == MIR::VK_Subscript
			|| Instr->Kind == MIR::VK_Scalar
			|| Instr->Kind == MIR::VK_StageSwitch
			|| Instr->Kind == MIR::VK_SideEffect
			|| Instr->Kind == MIR::VK_LoopIterationValue
			|| Instr->Kind == MIR::VK_LoopIterationIndex;
	}

	// Returns whether the instruction is linked into a block but not lowered into the HLSL being generated.
	bool InstructionShouldBeSkipped(const MIR::FInstruction* Instr) const
	{
		// @massimo.tristano This works but it isn't ideal. We should instead omit linking instruction
		// in the Step_LinkInstructions (skip them) that do not satisfy this condition. Only instructions that truly need
		// evaluation in the various stages should be linked so that here we never skip any.

		// Preshader values are evaluated on the CPU-side preshader, so they aren't lowered to HLSL here: interior
		// preshaders are consumed only by other preshaders (nothing GPU-side references them), and PreshaderOut
		// values are read from a uniform buffer slot at their reference site. TrivialTailSwizzle is the exception:
		// the value is used from HLSL but is cobbled together via swizzles from an underlying PreshaderOut source,
		// so we still want to emit the GPU-side expansion. Note that PreshaderOut implies Preshader, so a single
		// Preshader check covers both.
		return Instr->HasFlags(MIR::EValueFlags::Preshader) && !Instr->HasFlags(MIR::EValueFlags::TrivialTailSwizzle);
	}

	// Returns whether the branch can be lowered as a select of its arm values. Its arms must only route existing values,
	// possibly through nested branches that are selects themselves, so evaluating both costs at most a few selects.
	bool CanLowerBranchAsSelect(const MIR::FBranch* Branch, int32 Depth = 0) const
	{
		// Bounds the selects evaluated unconditionally by chains of nested branches.
		constexpr int32 MaxDepth = 4;

		// select() and WSSelect() have no matrix overloads.
		return Depth < MaxDepth
			&& Branch->Type.IsPrimitive()
			&& !Branch->Type.IsMatrix()
			&& IsBlockFreeToEvaluateUnconditionally(Branch->TrueBlock[CurrentEntryPointIndex], Depth)
			&& IsBlockFreeToEvaluateUnconditionally(Branch->FalseBlock[CurrentEntryPointIndex], Depth);
	}

	// Returns whether every instruction this block would emit only routes existing values (swizzles, casts, vector
	// construction) or is a nested branch lowered as a select, so evaluating it outside of a branch arm is cheap.
	bool IsBlockFreeToEvaluateUnconditionally(const MIR::FBlock& Block, int32 Depth) const
	{
		for (MIR::FInstruction* Instr = Block.Instructions; Instr; Instr = Instr->GetNext(CurrentEntryPointIndex))
		{
			// Primitive constants are inlined as literals.
			if (InstructionShouldBeSkipped(Instr) || (Instr->Type.IsPrimitive() && Instr->IsConstant()))
			{
				continue;
			}

			switch (Instr->Kind)
			{
				case MIR::VK_Nop:
				case MIR::VK_Subscript:
				case MIR::VK_Scalar:
				case MIR::VK_PrecisionCast:
				case MIR::VK_StageSwitch:
					break;

				case MIR::VK_Composite:
					if (!Instr->Type.IsPrimitive())
					{
						return false;
					}
					break;

				case MIR::VK_Branch:
					if (!CanLowerBranchAsSelect(static_cast<const MIR::FBranch*>(Instr), Depth + 1))
					{
						return false;
					}
					break;

				default:
					return false;
			}
		}
		return true;
	}

	static bool InstructionNeedsLocal(const MIR::FInstruction* Instr)
	{
		if (Instr->Type.IsVoid())
		{
			return false;
		}
		switch (Instr->Kind)
		{
			case MIR::VK_Call:
			case MIR::VK_RootOutput:
				return false;
			default:
				return true;
		}
	}
	
	static bool InstructionUsesPhiValue(const MIR::FInstruction* Instr)
	{
		switch (Instr->Kind)
		{
			case MIR::VK_Branch:
				return true;
			case MIR::VK_Composite:
				return Instr->Type.IsCompound();
			case MIR::VK_Loop:
				return Instr->Type.IsCompound();
			default:
				return false;
		}
	}
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static void GenerateStageEntryPoints(const MIR::FModule* Module, TMap<FString, FString>& OutParameters, FAggregatesRequiringDeclaration& MaterialAggregatesRequiringDeclaration, FMaterialCompilationOutput* LWCUsageOutput)
{
	const FMaterialEntryPoints& EntryPoints = FMaterialModuleData::Get(*Module).EntryPoints;
	FEntryPointCodeGen CodeGen { Module, MaterialAggregatesRequiringDeclaration, LWCUsageOutput };
	FEntryPointCodeGen::FResult Result;

	// World position offset gets its own function body rather than riding along in the vertex attribute blob, so that
	// it is only instantiated where GetMaterialWorldPositionOffset is actually called.
	OutParameters.Add(TEXT("get_material_world_position_offset_raw"), FEntryPointCodeGen::GenerateWorldPositionOffsetGetterBody(Module, MaterialAggregatesRequiringDeclaration, false, LWCUsageOutput));
	OutParameters.Add(TEXT("get_material_previous_world_position_offset_raw"), FEntryPointCodeGen::GenerateWorldPositionOffsetGetterBody(Module, MaterialAggregatesRequiringDeclaration, true, LWCUsageOutput));
	OutParameters.Add(TEXT("get_custom_interpolators"), FEntryPointCodeGen::GenerateCustomInterpolatorsBody(Module, MaterialAggregatesRequiringDeclaration, LWCUsageOutput));

	// Generate current frame vertex stage HLSL
	Result = CodeGen.GenerateEntryPoint(EntryPoints.VertexStage, false);
	OutParameters.Add(TEXT("evaluate_vertex_material_attributes"), MoveTemp(Result.NonNormalHLSL));

	// Generate previous frame vertex stage HLSL
	Result = CodeGen.GenerateEntryPoint(EntryPoints.VertexStage, true);
	OutParameters.Add(TEXT("evaluate_vertex_material_attributes_prev"), MoveTemp(Result.NonNormalHLSL));

	// Generate pixel stage HLSL
	Result = CodeGen.GenerateEntryPoint(EntryPoints.PixelStage);
	Result.NonNormalHLSL += FMaterialModuleData::Get(*CodeGen.Module).SubstrateData.PixelInputInitializerValuesHLSL;
	OutParameters.Add(TEXT("calc_pixel_material_inputs_normal"), MoveTemp(Result.NormalAttributeHLSL));
	OutParameters.Add(TEXT("calc_pixel_material_inputs_other_inputs"), MoveTemp(Result.NonNormalHLSL));

	// Generate compute stage HLSL
	Result = CodeGen.GenerateEntryPoint(EntryPoints.ComputeStage);
	Result.NonNormalHLSL += FMaterialModuleData::Get(*CodeGen.Module).SubstrateData.PixelInputInitializerValuesHLSL;
	OutParameters.Add(TEXT("calc_pixel_material_inputs_analytic_derivatives_normal"), MoveTemp(Result.NormalAttributeHLSL));
	OutParameters.Add(TEXT("calc_pixel_material_inputs_analytic_derivatives_other_inputs"), MoveTemp(Result.NonNormalHLSL));
}

static void GenerateCustomOutputDeclarations(const FMaterial* Material, const MIR::FModule* Module, TMap<FString, FString>& OutParameters, FAggregatesRequiringDeclaration& MaterialAggregatesRequiringDeclaration, FMaterialCompilationOutput* LWCUsageOutput)
{
	// The custom output getters below emit WS* helpers outside FEntryPointCodeGen, so they're tallied here instead.
	// A getter runs in the stage its output frequency names, so attribute per-vertex outputs to VS and the rest to PS.
	auto AddCustomOutputLWCFuncUsage = [LWCUsageOutput](EMaterialOutputFrequency Frequency, ELWCFunctionKind Kind)
	{
		if (!LWCUsageOutput)
		{
			return;
		}

		if (Frequency == EMaterialOutputFrequency::PerVertex)
		{
			LWCUsageOutput->EstimatedLWCFuncUsagesVS[(int)Kind] += 1;
		}
		else
		{
			LWCUsageOutput->EstimatedLWCFuncUsagesPS[(int)Kind] += 1;
		}
	};

	// Generate the added fields of the structs FMaterialVertexParameters and FMaterialPixelParameters. Custom outputs
	// land in whichever of the two matches their frequency and are computed and set by the function that calculates
	// all material outputs (e.g. BaseColor). The arrays declared below are vertex-stage only.
	FPrinter VertexPrinter{ MaterialAggregatesRequiringDeclaration, 1 };
	FPrinter PixelPrinter{ MaterialAggregatesRequiringDeclaration, 1 };

	const int NumCustomizedUVs = Material->GetNumCustomizedUVs();
	if (NumCustomizedUVs > 0)
	{
		VertexPrinter << TEXTVIEW("MaterialFloat2 CustomizedUVs[") << NumCustomizedUVs << TEXT(']') << EndOfStatement;
	}

	// Groups with their own entry point return their outputs in a dedicated struct instead, see below.
	for (const FMaterialEmitter::FCustomOutputGroup& Group : FMaterialEmitter::GetCustomOutputGroups(*Module))
	{
		if (Group.EntryPointIndex != INDEX_NONE)
		{
			continue;
		}

		for (int32 i = 0; i < Group.NumEmittedOutputs; ++i)
		{
			const FMaterialEmitter::FCustomOutput& Output = FMaterialEmitter::GetCustomOutputs(*Module)[i + Group.CustomOutputInstructionsBegin];
			if (Output.EntryPointIndex != INDEX_NONE)
			{
				continue;
			}

			FPrinter& ThePrinter = Output.Frequency == EMaterialOutputFrequency::PerVertex ? VertexPrinter : PixelPrinter;
			ThePrinter << Output.Type << TEXT(' ') << Output.Name << EndOfStatement;
		}
	}
		
	OutParameters.Add(TEXT("material_vertex_parameter_decls"), MoveTemp(VertexPrinter.Buffer));
	OutParameters.Add(TEXT("material_pixel_parameter_decls"), MoveTemp(PixelPrinter.Buffer));

	// The material shader expects a getter function for each custom output. Generate these getter functions
	// for each FMaterialPixelParameters field, generated above, matching each custom output in each group.
	// Development Note: this is really just cruft necessary for backwards compatibility with the way the
	// 	  old translator supported custom outputs and could be removed entirely with a little refactoring
	//    of MaterialTemplate.ush.
	FPrinter Printer = { MaterialAggregatesRequiringDeclaration };
	for (const FMaterialEmitter::FCustomOutputGroup& Group : FMaterialEmitter::GetCustomOutputGroups(*Module))
	{
		Printer << TEXTVIEW("#define NUM_MATERIAL_OUTPUTS_GET") << *FString(Group.Name).ToUpper() << TEXT(' ') << Group.NumOutputs << NewLine;

		// A group with its own entry point computes all its outputs in one function returning them in a struct.
		const bool bDedicatedEntryPoint = Group.EntryPointIndex != INDEX_NONE;
		const FString CalcFunctionName = FString::Printf(TEXT("Calc%.*sCustomOutputs"), Group.Name.Len(), Group.Name.GetData());
		if (bDedicatedEntryPoint)
		{
			const FString GroupStructName = FString::Printf(TEXT("F%.*sCustomOutputs"), Group.Name.Len(), Group.Name.GetData());
			Printer << TEXTVIEW("#define HAVE_") << CalcFunctionName << TEXTVIEW(" 1") << NewLine << NewLine;

			Printer << TEXTVIEW("struct ") << GroupStructName << OpenBlock;
			for (int32 i = 0; i < Group.NumEmittedOutputs; ++i)
			{
				const FMaterialEmitter::FCustomOutput& Output = FMaterialEmitter::GetCustomOutputs(*Module)[i + Group.CustomOutputInstructionsBegin];
				Printer << Output.Type << TEXT(' ') << Output.Name << EndOfStatement;
			}
			Printer << CloseBlock << TEXT(';') << NewLine;

			Printer << GroupStructName << TEXT(' ') << CalcFunctionName << TEXTVIEW("(inout FMaterialPixelParameters Parameters)") << OpenBlock;
			Printer << GroupStructName << TEXTVIEW(" CustomOutputs = (") << GroupStructName << TEXTVIEW(")0") << EndOfStatement;
			Printer.Buffer.LeftChopInline(1); // GroupCG body has its own indentation; undo the tab NewLine added

			FEntryPointCodeGen GroupCG(Module, MaterialAggregatesRequiringDeclaration, LWCUsageOutput);
			GroupCG.CustomOutputTarget = TEXTVIEW("CustomOutputs");
			FEntryPointCodeGen::FResult GroupResult = GroupCG.GenerateEntryPoint(Group.EntryPointIndex);
			Printer.Buffer.Append(GroupResult.NonNormalHLSL);

			Printer << TEXTVIEW("return CustomOutputs") << EndOfStatement << CloseBlock << NewLine;
		}

		// Iterate emitted getters only. NumOutputs above is the declared slot count and may exceed NumEmittedOutputs when callers skipped slots.
		for (int i = 0; i < Group.NumEmittedOutputs; ++i)
		{
			const FMaterialEmitter::FCustomOutput& Output = FMaterialEmitter::GetCustomOutputs(*Module)[i + Group.CustomOutputInstructionsBegin];
			Printer << TEXTVIEW("#define HAVE_Get") << Output.Name << TEXTVIEW(" 1") << NewLine << NewLine;

			// Select the right XXXParameters HLSL struct used by this output based on its frequency.
			FStringView Signature = Output.Frequency == EMaterialOutputFrequency::PerVertex
				? TEXTVIEW("(inout FMaterialVertexParameters Parameters)")
				: TEXTVIEW("(inout FMaterialPixelParameters Parameters)");

			const bool bIsLWC = Output.Type.IsDouble();
			bool bSupportsLWCWrapper = false;
			if (Output.Type.IsPrimitive())
			{
				const MIR::FPrimitive Primitive = Output.Type.GetPrimitive();
				bSupportsLWCWrapper = Primitive.IsScalar() || Primitive.IsRowVector() || (Primitive.NumRows == 4 && Primitive.NumColumns == 4);
			}
			checkf(!bIsLWC || bSupportsLWCWrapper, TEXT("Unsupported LWC custom-output shape in HLSL generation."));

			const FStringView NativeSuffix = bIsLWC ? TEXTVIEW("_LWC") : TEXTVIEW("");

			// Keep the implementation at native precision and convert only in the wrapper.
			Printer << Output.Type << TEXTVIEW(" Get") << Output.Name << NativeSuffix << Signature << OpenBlock;
			if (Output.EntryPointIndex != INDEX_NONE)
			{
				Printer.Buffer.LeftChopInline(1); // GetterCG body has its own indentation; undo the tab OpenBlock added

				FEntryPointCodeGen GetterCG(Module, MaterialAggregatesRequiringDeclaration, LWCUsageOutput);
				Printer.Buffer.Append(GetterCG.GenerateGetterBody(Output.EntryPointIndex));
			}
			else if (bDedicatedEntryPoint)
			{
				Printer << TEXTVIEW("return ") << CalcFunctionName << TEXTVIEW("(Parameters).") << Output.Name << EndOfStatement;
			}
			else
			{
				Printer << TEXTVIEW("return Parameters.") << Output.Name << EndOfStatement;
			}
			Printer << CloseBlock << NewLine;

			if (bSupportsLWCWrapper)
			{
				const MIR::FType ReturnType = Output.Type.GetPrimitive().ToScalarKind(bIsLWC ? MIR::EScalarKind::Float : MIR::EScalarKind::Double);
				const FStringView WrapperSuffix = bIsLWC ? TEXTVIEW("") : TEXTVIEW("_LWC");
				const FStringView ConversionName = bIsLWC ? TEXTVIEW("WSDemote") : TEXTVIEW("WSPromote");

				// The native getter above stays at native precision, so this wrapper is the getters' only conversion:
				// exactly one WSDemote for an LWC output, one WSPromote for a non-LWC one.
				AddCustomOutputLWCFuncUsage(Output.Frequency, bIsLWC ? ELWCFunctionKind::Demote : ELWCFunctionKind::Promote);
				Printer << ReturnType << TEXTVIEW(" Get") << Output.Name << WrapperSuffix << Signature << OpenBlock;
				Printer << TEXTVIEW("return ") << ConversionName << TEXTVIEW("(Get") << Output.Name << NativeSuffix << TEXTVIEW("(Parameters))") << EndOfStatement;
				Printer << CloseBlock << NewLine;
			}
		}
	}

	OutParameters.Add(TEXT("custom_outputs"), MoveTemp(Printer.Buffer));
}

// Generates the definitions of all the custom HLSL functions in the module and puts the resulting string
// into the "custom_functions" source template parameter.
static void GenerateCustomFunctionsHLSL(const MIR::FModule* Module, TMap<FString, FString>& OutParameters, FAggregatesRequiringDeclaration& MaterialAggregatesRequiringDeclaration)
{
	FPrinter Printer = { MaterialAggregatesRequiringDeclaration };

	for (const MIR::FFunctionHLSL* Function : Module->GetFunctionHLSLs())
	{
		// Print the user-specified defines
		for (const MIR::FFunctionHLSLDefine& Define : Function->Defines)
		{
			Printer << TEXTVIEW("#ifndef ") << Define.Name << NewLine;
			Printer << TEXTVIEW("\t#define ") << Define.Name << TEXT(' ') << Define.Value << NewLine;
			Printer << TEXTVIEW("#endif") << NewLine;
		}

		// Print the user-specified include directives
		for (FStringView Include : Function->Includes)
		{
			Printer << TEXTVIEW("#include \"") << Include << TEXT('\"') << NewLine;
		}

		// Print the user-specified preamble (helper functions) before the function definition.
		if (!Function->Preamble.IsEmpty())
		{
			Printer << Function->Preamble << NewLine << NewLine;
		}

		// Emit one overload per stage so that the correct Parameters type (FMaterialVertexParameters vs
		// FMaterialPixelParameters) is used. When a function is called from multiple stages, HLSL overload
		// resolution at the call site picks the right overload based on the type of 'Parameters' in scope.
		const MIR::EStage Stages[] = { MIR::Stage_Vertex, MIR::Stage_Pixel }; // Compute still uses FMaterialPixelParameters
		for (int StageIndex = 0; StageIndex < UE_ARRAY_COUNT(Stages); ++StageIndex)
		{
			MIR::EStage Stage = Stages[StageIndex];
			if (!MIR::IsStageInMask(Stage, Function->Analysis_CallStageMask))
			{
				continue;
			}

			// Write the custom function signature, for example "C5_MyCustomNode".
			// - 'C' is only a "namespace" for custom functions
			// - '5' is a unique id used to disambiguate distinct custom functions with the same name.
			Printer << Function->ReturnType << TEXTVIEW(" C") << Function->UniqueId << TEXT('_') << Function->Name << BeginArgs;
			Printer << (Stage == MIR::Stage_Vertex ? TEXTVIEW("FMaterialVertexParameters") : TEXTVIEW("FMaterialPixelParameters"));
			Printer << TEXTVIEW(" Parameters");

			// Write the parameter declarations
			for (uint16 i = 0; i < Function->NumParameters; ++i)
			{
				Printer << TEXTVIEW(", ");

				// Print the io keyword
				Printer << (i < Function->NumInputOnlyParams ? TEXTVIEW("")
				: i < Function->NumInputAndOutputParams ? TEXTVIEW("inout ")
				: TEXTVIEW("out "));

				// Type and name
				const MIR::FType& ParamType = Function->Parameters[i].Type;
				const FString& ParamName = Function->Parameters[i].Name.ToString();

				if (ParamType.IsDouble())
				{
					// LWC types get two parameters: first a demoted float version, then the raw LWC value.
					// This way legacy custom expressions can continue to operate on regular float values.
					int32 NumComp = ParamType.GetPrimitive().NumComponents();
					Printer << TEXTVIEW("float");
					if (NumComp > 1)
					{
						Printer << NumComp;
					}
					Printer << TEXT(' ') << *ParamName;
					Printer << TEXTVIEW(", ") << ParamType << TEXTVIEW(" LWC") << *ParamName;
				}
				else
				{
					Printer << ParamType << TEXT(' ') << *ParamName;

					// Texture parameters require an accompanying sampler argument
					if (ParamType.IsTexture())
					{
						Printer << TEXTVIEW(", SamplerState ") << *ParamName << TEXTVIEW("Sampler");
					}
				}
			}

			Printer << EndArgs << OpenBlock;

			// If the function does not contain a "return" keyword, add one.
			bool bContainsReturn = Function->Code.Contains(TEXT("return"));
			if (!bContainsReturn)
			{
				Printer << TEXTVIEW("return") << NewLine;
			}

			// Write the function code
			Printer << Function->Code << NewLine;

			if (!bContainsReturn)
			{
				Printer << TEXT(';');
			}

			Printer << NewLine << CloseBlock << NewLine << NewLine;
		}
	}

	OutParameters.Add(TEXT("custom_functions"), MoveTemp(Printer.Buffer));
}
	
// Prints the HLSL type name for a float-typed material attribute field at the attribute's declared precision.
// Full precision attributes need an explicit float<N>, since MaterialFloat<N> resolves to the platform half type
// when half-math is enabled in the shader.  Half and Default both keep MaterialFloat<N>, matching what the generic
// FType printer emits.  Shared by the FPixelMaterialInputs and aggregate struct declarations so the two can't drift.
static void PrintAttributeFloatTypeName(FPrinter& Printer, bool bFullPrecision, int32 NumRows, int32 NumColumns)
{
	Printer << (bFullPrecision ? TEXTVIEW("float") : TEXTVIEW("MaterialFloat"));

	if (NumRows > 1)
	{
		Printer << NumRows << TEXTVIEW("x") << NumColumns;
	}
	else if (NumColumns > 1)
	{
		Printer << NumColumns;
	}
}

static void GenerateOtherTemplateStringParameters(const FMaterial* Material, const MIR::FModule* Module, TMap<FString, FString>& OutParameters, FAggregatesRequiringDeclaration& MaterialAggregatesRequiringDeclaration)
{
	const FMaterialModuleData& ModuleData = FMaterialModuleData::Get(*Module);
	const FMaterialModuleData::FSubstrateData& SubstrateData = FMaterialModuleData::Get(*Module).SubstrateData;

	// pixel_material_inputs (field declarations of the FPixelMaterialInputs struct)
	{
		FPrinter Printer { MaterialAggregatesRequiringDeclaration, 1 };
		const MIR::FAggregate* MaterialAttributes = FMaterialEmitter::GetMaterialAttributesAggregate(*Module);
		for (EMaterialProperty Property : MaterialAttributesAggregate::GetMaterialProperties())
		{
			if (Property == MP_WorldPositionOffset || (Property >= MP_CustomizedUVs0 && Property <= MP_LastCustomizedUVs)) // todo: fixme
			{
				continue;
			}
			const int32 AttributeIndex = MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property);
			if (AttributeIndex != INDEX_NONE)
			{
				// Float fields are printed at the attribute's declared precision; everything else (LWC, bool, uint,
				// nested aggregates) falls through to the generic FType printer.
				const MIR::FAggregateAttribute& Attribute = MaterialAttributes->Attributes[AttributeIndex];
				const MIR::FType FieldType = Attribute.Type;
				const TOptional<MIR::FPrimitive> FieldPrimitive = FieldType.AsPrimitive();
				if (FieldPrimitive.IsSet() && FieldPrimitive->ScalarKind == MIR::EScalarKind::Float)
				{
					PrintAttributeFloatTypeName(Printer, EnumHasAnyFlags(Attribute.Flags, MIR::EAggregateAttributeFlags::FullPrecision), FieldPrimitive->NumRows, FieldPrimitive->NumColumns);
					Printer << TEXT(' ');
				}
				else
				{
					Printer << FieldType << TEXT(' ');
				}
				PrintMaterialPropertyName(Printer, Property);
				Printer << EndOfStatement;
			}
		}

		// Add Substrate pixel members declaration code
		Printer.Buffer.Append(SubstrateData.PixelMembersDeclarationHLSL);

		OutParameters.Add(TEXT("pixel_material_inputs"), MoveTemp(Printer.Buffer));
	}

	// The highest used TexCoord index defines the interpolated TexCoord span.
	const int32 NumInterpolatedTexCoords = 32 - static_cast<int32>(FMath::CountLeadingZeros(ModuleData.InterpolatedTexCoordsMask));
	const int32 NumUserVertexInterpolators = GetNumUserVertexInterpolatorEntries(Module);
	// Custom interpolators fill unused pages before extending the span.
	const int32 NumUnusedPagesWithinTexCoordSpan = NumInterpolatedTexCoords - FMath::CountBits(ModuleData.InterpolatedTexCoordsMask);
	const int32 NumTexCoordInterpolators = NumInterpolatedTexCoords + FMath::Max(NumUserVertexInterpolators - NumUnusedPagesWithinTexCoordSpan, 0);
	// Mesh UV-attribute count drives the vertex factory's TexCoord input declaration and fetch loop. It must
	// cover every UV channel either stage reads without including user interpolators, which are not mesh UV channels.
	const int32 NumVertexTexCoords = FMath::Max(ModuleData.NumVertexTexCoords, NumInterpolatedTexCoords);

	// get_material_customized_u_vs
	{
		FPrinter Printer { MaterialAggregatesRequiringDeclaration, 1 };
		for (int32 i = 0; i < NumInterpolatedTexCoords; i++)
		{
			const bool bIsCustomizedUV = i < MP_NumCustomizedUVs && FMaterialModuleData::Get(*Module).IsMaterialPropertyUsed((EMaterialProperty)(MP_CustomizedUVs0 + i));
			Printer << TEXTVIEW("OutTexCoords[") << i << TEXTVIEW("] = Parameters.");
			Printer << (bIsCustomizedUV ? TEXTVIEW("CustomizedUVs[") : TEXTVIEW("TexCoords["));
			Printer << i << TEXT(']') << EndOfStatement;
		}
		OutParameters.Add(TEXT("get_material_customized_u_vs"), MoveTemp(Printer.Buffer));
	}

	// texcoords parameters
	{
		OutParameters.Add(TEXT("num_material_texcoords"), FString::FromInt(NumInterpolatedTexCoords));
		OutParameters.Add(TEXT("num_material_texcoords_vertex"), FString::FromInt(NumVertexTexCoords));
		OutParameters.Add(TEXT("num_custom_vertex_interpolators"), FString::FromInt(NumUserVertexInterpolators));
		OutParameters.Add(TEXT("num_tex_coord_interpolators"), FString::FromInt(NumTexCoordInterpolators));
	}

	// material properties
	{
		#define SET_PARAM_RETURN_FLOAT(ParamName, Value) OutParameters.Add(TEXT(ParamName), FString::Printf(TEXT(TAB "return %.5f"), Value))
		SET_PARAM_RETURN_FLOAT("get_material_translucency_directional_lighting_intensity", Material->GetTranslucencyDirectionalLightingIntensity());
		SET_PARAM_RETURN_FLOAT("get_material_translucent_shadow_density_scale", Material->GetTranslucentShadowDensityScale());
		SET_PARAM_RETURN_FLOAT("get_material_translucent_self_shadow_density_scale", Material->GetTranslucentSelfShadowDensityScale());
		SET_PARAM_RETURN_FLOAT("get_material_translucent_self_shadow_second_density_scale", Material->GetTranslucentSelfShadowSecondDensityScale());
		SET_PARAM_RETURN_FLOAT("get_material_translucent_self_shadow_second_opacity", Material->GetTranslucentSelfShadowSecondOpacity());
		SET_PARAM_RETURN_FLOAT("get_material_translucent_backscattering_exponent", Material->GetTranslucentBackscatteringExponent());
		SET_PARAM_RETURN_FLOAT("get_material_opacity_mask_clip_value", Material->GetOpacityMaskClipValue());

		// USE_FORCE_TEXTURE_MIP forces explicit mip texture fetches in the compute pass, so we do not need a derivative free variation.
		// The legacy translator does generate one but this is likely historical.
		// TODO: Validate that the legacy can also take this simpler path and if so remove get_material_emissive_for_cs entirely, replacing with an inline call to GetMaterialEmissive().
		OutParameters.Add(TEXT("get_material_emissive_for_cs"), TEXT(TAB "return GetMaterialEmissive(PixelMaterialInputs)"));

		FLinearColor Extinction = Material->GetTranslucentMultipleScatteringExtinction();
		OutParameters.Add(TEXT("get_material_translucent_multiple_scattering_extinction"), FString::Printf(TEXT(TAB "return MaterialFloat3(%.5f, %.5f, %.5f)"), Extinction.R, Extinction.G, Extinction.B));
	}

	// user_scene_texture_remap
	OutParameters.Add(TEXT("user_scene_texture_remap"), UE::MaterialTranslatorUtils::GenerateUserSceneTextureRemapHLSLDefines(FMaterialModuleData::Get(*Module).CompilationOutput));
	
	{
		FString UniformMaterialExpressions = TEXT("#define __Material_UB__ Material" HLSL_LINE_TERMINATOR);
		if (UseMaterialVSUniformBuffer())
		{
			UniformMaterialExpressions += TEXT(
				"#if (VERTEXSHADER || MESHSHADER || (SHADER_USES_ONLY_VERTEX_DATA && SHADER_SUPPORTS_MATERIAL_VS_UB))" HLSL_LINE_TERMINATOR
				"#define __Material_UB_VS__ MaterialVS" HLSL_LINE_TERMINATOR
				"#define USE_MATERIAL_VS_UB 1" HLSL_LINE_TERMINATOR
				"#else" HLSL_LINE_TERMINATOR
				"#define __Material_UB_VS__ Material" HLSL_LINE_TERMINATOR
				"#define USE_MATERIAL_VS_UB 0" HLSL_LINE_TERMINATOR
				"#endif" HLSL_LINE_TERMINATOR);
		}
		else
		{
			// When we want to compile a Nanite compute shader which is also calling SF_Vertex level 
			// functions, we actually remap __Material_UB_VS__ to the generic Material UB. 
			// Since the indices are the same for VS-accessed uniforms, we only need to replace the UB name
			UniformMaterialExpressions += TEXT("#define __Material_UB_VS__ Material" HLSL_LINE_TERMINATOR);
			UniformMaterialExpressions += TEXT("#define USE_MATERIAL_VS_UB 0" HLSL_LINE_TERMINATOR);
		}

		if (Substrate::IsSubstrateEnabled())
		{
			UniformMaterialExpressions += SubstrateData.TreeHLSL;
			// SUBSTRATE_TODO also add in there DescriptionStringCommentForDebug
		}

		OutParameters.Add(TEXT("uniform_material_expressions"), MoveTemp(UniformMaterialExpressions));
	}
}

static const TCHAR* GetShadingModelParameterName(EMaterialShadingModel InModel)
{
	switch (InModel)
	{
		case MSM_Unlit: return TEXT("MATERIAL_SHADINGMODEL_UNLIT");
		case MSM_DefaultLit: return TEXT("MATERIAL_SHADINGMODEL_DEFAULT_LIT");
		case MSM_Subsurface: return TEXT("MATERIAL_SHADINGMODEL_SUBSURFACE");
		case MSM_PreintegratedSkin: return TEXT("MATERIAL_SHADINGMODEL_PREINTEGRATED_SKIN");
		case MSM_ClearCoat: return TEXT("MATERIAL_SHADINGMODEL_CLEAR_COAT");
		case MSM_SubsurfaceProfile: return TEXT("MATERIAL_SHADINGMODEL_SUBSURFACE_PROFILE");
		case MSM_TwoSidedFoliage: return TEXT("MATERIAL_SHADINGMODEL_TWOSIDED_FOLIAGE");
		case MSM_Hair: return TEXT("MATERIAL_SHADINGMODEL_HAIR");
		case MSM_Cloth: return TEXT("MATERIAL_SHADINGMODEL_CLOTH");
		case MSM_Eye: return TEXT("MATERIAL_SHADINGMODEL_EYE");
		case MSM_SingleLayerWater: return TEXT("MATERIAL_SHADINGMODEL_SINGLELAYERWATER");
		case MSM_ThinTranslucent: return TEXT("MATERIAL_SHADINGMODEL_THIN_TRANSLUCENT");
		case MSM_Strata: return TEXT("MATERIAL_SHADINGMODEL_SUBSTRATE");
		default: UE_MIR_UNREACHABLE();
	}
}

// Prints the struct declaration of an aggregate after those of the aggregates nested in it, since HLSL requires a type
// to be declared before it is used. Skips aggregates already in Declared.
static void PrintAggregateDeclaration(FPrinter& Printer, const MIR::FAggregate* Aggregate, TSet<const MIR::FAggregate*>& Declared)
{
	bool bAlreadyDeclared = false;
	Declared.Add(Aggregate, &bAlreadyDeclared);
	if (bAlreadyDeclared)
	{
		return;
	}

	for (const MIR::FAggregateAttribute& Attribute : Aggregate->Attributes)
	{
		if (const MIR::FAggregate* NestedAggregate = Attribute.Type.AsAggregate())
		{
			Printer.MaterialAggregatesRequiringDeclaration.Add(NestedAggregate);
			PrintAggregateDeclaration(Printer, NestedAggregate, Declared);
		}
	}

	Printer << TEXTVIEW("\nstruct ");
	PrintAggregateTypeName(Printer, Aggregate);
	Printer << OpenBlock;

	for (const MIR::FAggregateAttribute& Attribute : Aggregate->Attributes)
	{
		// Float fields are declared at the attribute's preferred precision and integer fields as unsigned.
		const TOptional<MIR::FPrimitive> Primitive = Attribute.Type.AsPrimitive();
		if (Primitive && Primitive->IsFloat())
		{
			PrintAttributeFloatTypeName(Printer, EnumHasAnyFlags(Attribute.Flags, MIR::EAggregateAttributeFlags::FullPrecision), Primitive->NumRows, Primitive->NumColumns);
		}
		else if (Primitive && Primitive->IsInteger() && !Primitive->IsMatrix())
		{
			Printer << TEXTVIEW("uint");
			if (Primitive->NumColumns > 1)
			{
				Printer << Primitive->NumColumns;
			}
		}
		else
		{
			Printer << Attribute.Type;
		}

		Printer << TEXT(' ');

		PrintUserIdentifier(Printer, Attribute.Name.ToString());

		Printer << EndOfStatement;
	}

	Printer << CloseBlock << TEXT(";\n");
}

static void GenerateMaterialAggregatesDeclarations(TMap<FString, FString>& OutParameters, FAggregatesRequiringDeclaration& MaterialAggregatesRequiringDeclaration)
{
	FPrinter Printer { MaterialAggregatesRequiringDeclaration };

	// Copy the keys, since declaring adds the nested aggregates to the map.
	TArray<const MIR::FAggregate*> Aggregates;
	MaterialAggregatesRequiringDeclaration.Suffixes.GenerateKeyArray(Aggregates);

	TSet<const MIR::FAggregate*> Declared;
	for (const MIR::FAggregate* Aggregate : Aggregates)
	{
		PrintAggregateDeclaration(Printer, Aggregate, Declared);
	}

	OutParameters.Add(TEXT("material_aggregates_declarations"), MoveTemp(Printer.Buffer));
}

static void GetShaderCompilerEnvironment(const FMaterial* Material, const MIR::FModule* Module, const ITargetPlatform* TargetPlatform, FShaderCompilerEnvironment& OutEnvironment)
{
	const FMaterialModuleData& ModuleData = FMaterialModuleData::Get(*Module);
	const FMaterialCompilationOutput& CompilationOutput = ModuleData.CompilationOutput;
	EShaderPlatform ShaderPlatform = ModuleData.ShaderPlatform;

	OutEnvironment.TargetPlatform = TargetPlatform;
	OutEnvironment.SetDefine(TEXT("ENABLE_NEW_HLSL_GENERATOR"), 1);
	OutEnvironment.SetDefine(TEXT("MATERIAL_ATMOSPHERIC_FOG"), false);
	OutEnvironment.SetDefine(TEXT("MATERIAL_SKY_ATMOSPHERE"), false);
	OutEnvironment.SetDefine(TEXT("INTERPOLATE_VERTEX_COLOR"), false);
	OutEnvironment.SetDefine(TEXT("NEEDS_PARTICLE_COLOR"), false);
	OutEnvironment.SetDefine(TEXT("NEEDS_PARTICLE_LOCAL_TO_WORLD"), false);
	OutEnvironment.SetDefine(TEXT("NEEDS_PARTICLE_WORLD_TO_LOCAL"), false);
	OutEnvironment.SetDefine(TEXT("NEEDS_PER_INSTANCE_RANDOM_PS"), false);
	OutEnvironment.SetDefine(TEXT("USES_EYE_ADAPTATION"), false);
	OutEnvironment.SetDefine(TEXT("USES_PER_INSTANCE_CUSTOM_DATA"), false);
	OutEnvironment.SetDefine(TEXT("USES_PER_INSTANCE_FADE_AMOUNT"), false);
	OutEnvironment.SetDefine(TEXT("USES_TRANSFORM_VECTOR"), false);
	OutEnvironment.SetDefine(TEXT("WANT_PIXEL_DEPTH_OFFSET"), CompilationOutput.bUsesPixelDepthOffset);
	OutEnvironment.SetDefine(TEXT("PIXEL_DEPTH_OFFSET_MODE"), (int32)Material->GetPixelDepthOffsetMode());
	OutEnvironment.SetDefine(TEXT("NUM_CUSTOMIZED_UVS"), Material->GetNumCustomizedUVs());
	OutEnvironment.SetDefine(TEXT("MATERIAL_PATH_TRACING_BUFFER_READ"), (uint32)CompilationOutput.UsedPathTracingBufferTextures);
	OutEnvironment.SetDefine(TEXT("MATERIAL_ENABLE_TRANSLUCENT_LOCAL_LIGHT_SHADOW"), Material->AllowTranslucentLocalLightShadow());
	OutEnvironment.SetDefine(TEXT("MATERIAL_ENABLE_TRANSLUCENT_HIGH_QUALITY_LOCAL_LIGHT_SHADOW"), Material->GetTranslucentLocalLightShadowQuality() > 0);
	OutEnvironment.SetDefine(TEXT("MATERIAL_ENABLE_TRANSLUCENT_HIGH_QUALITY_DIRECTIONAL_LIGHT_SHADOW"), Material->GetTranslucentDirectionalLightShadowQuality() > 0);

	// Same as legacy: post process materials not outputting alpha propagate it from the input holding SceneColor.
	if (Material->GetMaterialDomain() == MD_PostProcess && !Material->GetBlendableOutputAlpha())
	{
		const bool bAlphaPropagatePostProcessInput0 = CompilationOutput.IsSceneTextureUsed(PPI_PostProcessInput0);
		if (bAlphaPropagatePostProcessInput0 || !CompilationOutput.UserSceneTextureInputs.IsEmpty())
		{
			OutEnvironment.SetDefine(TEXT("POST_PROCESS_PROPAGATE_ALPHA_INPUT"), bAlphaPropagatePostProcessInput0 ? TEXT("PPI_PostProcessInput0") : TEXT("UserSceneTextureSceneColorInput"));

			// Only the PPI_PostProcessInput0..4 bits are needed by the shader.
			OutEnvironment.SetDefine(TEXT("POST_PROCESS_USED_SCENE_TEXTURES"), uint32(uint64(CompilationOutput.UsedSceneTextures) & 0x00000000FFFFFFFF));
		}
	}
	OutEnvironment.SetDefineAndCompileArgument(TEXT("USES_WORLD_POSITION_OFFSET"), (bool)CompilationOutput.bUsesWorldPositionOffset);
	OutEnvironment.SetDefineAndCompileArgument(TEXT("USES_DISPLACEMENT"), (bool)CompilationOutput.bUsesDisplacement);
	OutEnvironment.SetDefineAndCompileArgument(TEXT("SHADER_SUPPORTS_MATERIAL_VS_UB"), !CompilationOutput.bUsesDisplacement);
	OutEnvironment.SetDefine(TEXT("USES_EMISSIVE_COLOR"), false);
	OutEnvironment.SetDefine(TEXT("USES_DISTORTION"), Material->IsDistorted());
	OutEnvironment.SetDefine(TEXT("MATERIAL_ENABLE_TRANSLUCENCY_FOGGING"), Material->ShouldApplyFogging());
	OutEnvironment.SetDefine(TEXT("MATERIAL_ENABLE_TRANSLUCENCY_CLOUD_FOGGING"), Material->ShouldApplyCloudFogging());
	OutEnvironment.SetDefine(TEXT("MATERIAL_IS_SKY"), Material->IsSky());
	OutEnvironment.SetDefine(TEXT("MATERIAL_COMPUTE_FOG_PER_PIXEL"), Material->ComputeFogPerPixel());
	OutEnvironment.SetDefine(TEXT("MATERIAL_FULLY_ROUGH"), ModuleData.IsFullyRough() || Material->IsFullyRough());
	OutEnvironment.SetDefine(TEXT("MATERIAL_USES_ANISOTROPY"), CompilationOutput.bUsesAnisotropy);
	OutEnvironment.SetDefine(TEXT("MATERIAL_USES_SPECULAR_PROFILE"), EnumHasAnyFlags(CompilationOutput.SubstrateMaterialCompilationOutput.SubstrateMaterialBsdfFeatures, ESubstrateBsdfFeature::SpecularProfile) && Substrate::IsSpecularProfileEnabled(ShaderPlatform));
	OutEnvironment.SetDefine(TEXT("MATERIAL_NEURAL_POST_PROCESS"), (CompilationOutput.bUsedWithNeuralNetworks || Material->IsUsedWithNeuralNetworks()) && Material->IsPostProcessMaterial());
	OutEnvironment.SetDefine(TEXT("IS_MATERIAL_SHADER"), true);

	// Set all defines that are defined by the module.
	// Any conditional exemption via material properties, such as 'Material->IsUsedWithInstancedStaticMeshes()', are handled during the material IR analysis.
	// @massimo.tristano refactor this
	for (const FName& EnvironmentDefine : ModuleData.EnvironmentDefines)
	{
		OutEnvironment.SetDefine(EnvironmentDefine, true);
	}

	// Temporary solution. Define the integer environment defines
	// @massimo.tristano refactor this
	for (const auto& Pair : ModuleData.IntegerEnvironmentDefines)
	{
		OutEnvironment.SetDefine(Pair.Key, Pair.Value);
	}

	FMaterialShadingModelField ShadingModels = ModuleData.ShadingModelsFromCompilation;
	ensure(ShadingModels.IsValid());

	// Logic from FHLSLMaterialTranslator::TranslateMaterial
	bool bOpacityPropertyIsUsed = ModuleData.IsMaterialPropertyUsed(MP_Opacity);

	bool bUsesCurvature = ModuleData.FeatureLevel == ERHIFeatureLevel::ES3_1 &&
		((ShadingModels.HasShadingModel(MSM_SubsurfaceProfile) && ModuleData.IsMaterialPropertyUsed(MP_CustomData0))
		|| (ShadingModels.HasShadingModel(MSM_Eye) && bOpacityPropertyIsUsed));

	int32 NumActiveShadingModels = 0;
	if (ShadingModels.IsLit())
	{
		// This is to have platforms use the simple single layer water shading similar to mobile: no dynamic lights, only sun and sky, no distortion, no colored transmittance on background, no custom depth read.
		const bool bSingleLayerWaterUsesSimpleShading = FDataDrivenShaderPlatformInfo::GetWaterUsesSimpleForwardShading(ShaderPlatform) && IsForwardShadingEnabled(ShaderPlatform);

		for (int32 i = 0; i < MSM_NUM; ++i)
		{
			// SUBSTRATE_TODO handle that using EnumHasAnyFlags(SubstrateTranslatorData.SubstrateMaterialBsdfFeatures, ESubstrateBsdfFeature::SSS)
			EMaterialShadingModel Model = (EMaterialShadingModel)i;
			if (!ShadingModels.HasShadingModel(Model))
			{
				continue;
			}

			if (Model == MSM_SingleLayerWater && bSingleLayerWaterUsesSimpleShading)
			{
				// Value must match SINGLE_LAYER_WATER_SHADING_QUALITY_MOBILE_WITH_DEPTH_TEXTURE in SingleLayerWaterCommon.ush!
				OutEnvironment.SetDefine(TEXT("SINGLE_LAYER_WATER_SHADING_QUALITY"), true);
			}

			OutEnvironment.SetDefine(GetShadingModelParameterName(Model), true);
			NumActiveShadingModels += 1;
		}

		if (ShadingModels.HasShadingModel(MSM_SubsurfaceProfile) && bUsesCurvature)
		{
			OutEnvironment.SetDefine(TEXT("MATERIAL_SUBSURFACE_PROFILE_USE_CURVATURE"), true);
		}

		if (ShadingModels.HasShadingModel(MSM_Eye) && bUsesCurvature)
		{
			OutEnvironment.SetDefine(TEXT("MATERIAL_SHADINGMODEL_EYE_USE_CURVATURE"), true);
		}

		if (ShadingModels.HasShadingModel(MSM_SingleLayerWater) && FDataDrivenShaderPlatformInfo::GetRequiresDisableForwardLocalLights(ShaderPlatform))
		{
			OutEnvironment.SetDefine(TEXT("DISABLE_FORWARD_LOCAL_LIGHTS"), true);
		}

		if (EnumHasAnyFlags(CompilationOutput.SubstrateMaterialCompilationOutput.SubstrateMaterialBsdfFeatures, ESubstrateBsdfFeature::Toon))
		{
			// This uses the MSM_Strata shading model as a global representative shading model. It also tells mobile that there are non DefaultLit material in the scene.
			OutEnvironment.SetDefine(TEXT("MATERIAL_SHADINGMODEL_TOON"), TEXT("1"));
		}

		if (CompilationOutput.SubstrateMaterialCompilationOutput.MaterialType == SUBSTRATE_MATERIAL_TYPE_VOLUMETRIC6AXIS)
		{
			OutEnvironment.SetDefine(TEXT("MATERIAL_SHADINGMODEL_VOLUMETRIC6AXIS"), TEXT("1"));
		}

		const bool bIsWaterDistanceFieldShadowEnabled = IsWaterDistanceFieldShadowEnabled(ShaderPlatform);
		const bool bIsWaterVSMFilteringEnabled = IsWaterVirtualShadowMapFilteringEnabled(ShaderPlatform);
		if (ShadingModels.HasShadingModel(MSM_SingleLayerWater) && (bIsWaterDistanceFieldShadowEnabled || bIsWaterVSMFilteringEnabled))
		{
			OutEnvironment.SetDefine(TEXT("SINGLE_LAYER_WATER_SEPARATED_MAIN_LIGHT"), TEXT("1"));
		}
	}
	else
	{
		// Unlit shading model can only exist by itself
		OutEnvironment.SetDefine(GetShadingModelParameterName(MSM_Unlit), true);
		NumActiveShadingModels += 1;
	}

	if (NumActiveShadingModels == 1)
	{
		OutEnvironment.SetDefine(TEXT("MATERIAL_SINGLE_SHADINGMODEL"), true);
	}
	else if (!ensure(NumActiveShadingModels > 0))
	{
		UE_LOGF(LogMaterial, Warning, "Unknown material shading model(s). Setting to MSM_DefaultLit");
		OutEnvironment.SetDefine(GetShadingModelParameterName(MSM_DefaultLit), true);
	}

	OutEnvironment.SetDefine(TEXT("MATERIAL_LWC_ENABLED"), UE::MaterialTranslatorUtils::IsLWCEnabled() ? 1 : 0);
	OutEnvironment.SetDefine(TEXT("WSVECTOR_IS_TILEOFFSET"), true);
	OutEnvironment.SetDefine(TEXT("WSVECTOR_IS_DOUBLEFLOAT"), false);

	if (Material->GetMaterialDomain() == MD_Volume)
	{
		TArray<const UMaterialExpressionVolumetricAdvancedMaterialOutput*> VolumetricAdvancedExpressions;
		Material->GetMaterialInterface()->GetMaterial()->GetAllExpressionsOfType(VolumetricAdvancedExpressions);
		if (VolumetricAdvancedExpressions.Num() > 0)
		{
			if (VolumetricAdvancedExpressions.Num() > 1)
			{
				UE_LOGF(LogMaterial, Fatal, "Only a single UMaterialExpressionVolumetricAdvancedMaterialOutput node is supported.");
			}

			const UMaterialExpressionVolumetricAdvancedMaterialOutput* VolumetricAdvancedNode = VolumetricAdvancedExpressions[0];
			const TCHAR* Param = VolumetricAdvancedNode->GetEvaluatePhaseOncePerSample() ? TEXT("MATERIAL_VOLUMETRIC_ADVANCED_PHASE_PERSAMPLE") : TEXT("MATERIAL_VOLUMETRIC_ADVANCED_PHASE_PERPIXEL");
			OutEnvironment.SetDefine(Param, true);

			OutEnvironment.SetDefine(TEXT("MATERIAL_VOLUMETRIC_ADVANCED"), true);
			OutEnvironment.SetDefine(TEXT("MATERIAL_VOLUMETRIC_ADVANCED_GRAYSCALE_MATERIAL"), VolumetricAdvancedNode->bGrayScaleMaterial);
			OutEnvironment.SetDefine(TEXT("MATERIAL_VOLUMETRIC_ADVANCED_RAYMARCH_VOLUME_SHADOW"), VolumetricAdvancedNode->bRayMarchVolumeShadow);
			OutEnvironment.SetDefine(TEXT("MATERIAL_VOLUMETRIC_ADVANCED_CLAMP_MULTISCATTERING_CONTRIBUTION"), VolumetricAdvancedNode->bClampMultiScatteringContribution);
			OutEnvironment.SetDefine(TEXT("MATERIAL_VOLUMETRIC_ADVANCED_MULTISCATTERING_OCTAVE_COUNT"), VolumetricAdvancedNode->GetMultiScatteringApproximationOctaveCount());
			OutEnvironment.SetDefine(TEXT("MATERIAL_VOLUMETRIC_ADVANCED_CONSERVATIVE_DENSITY"), VolumetricAdvancedNode->ConservativeDensity.IsConnected());
			OutEnvironment.SetDefine(TEXT("MATERIAL_VOLUMETRIC_ADVANCED_OVERRIDE_AMBIENT_OCCLUSION"), Material->HasAmbientOcclusionConnected());
			OutEnvironment.SetDefine(TEXT("MATERIAL_VOLUMETRIC_ADVANCED_GROUND_CONTRIBUTION"), VolumetricAdvancedNode->bGroundContribution);
		}
	}

	OutEnvironment.SetDefine(TEXT("DUAL_SOURCE_COLOR_BLENDING_ENABLED"), Material->IsDualBlendingEnabled() ? 1 : 0);
	OutEnvironment.SetDefine(TEXT("TEXTURE_SAMPLE_DEBUG"), false);

	TConstArrayView<UMaterialParameterCollection*> ParameterCollections = ModuleData.ParameterCollections;
	for (int32 CollectionIndex = 0; CollectionIndex < ParameterCollections.Num(); CollectionIndex++)
	{
		// Add uniform buffer declarations for any parameter collections referenced
		static_assert(MaxNumParameterCollectionsPerMaterial == 2);
		static const TCHAR* CollectionNames[MaxNumParameterCollectionsPerMaterial] =
		{
			TEXT("MaterialCollection0"),
			TEXT("MaterialCollection1"),
		};

		// Check that the parameter collection loaded successfully.
		UMaterialParameterCollection* ParameterCollection = ParameterCollections[CollectionIndex];
		if (!ParameterCollection)
		{
			UE_LOGF(LogMaterial, Warning, "Null parameter collection found in environment defines while translating material.");
			continue;
		}

		// Ensure PostLoad is called so the uniform buffers are created in case the parameter collection was loaded async 
		ParameterCollection->ConditionalPostLoad();

		// Check that the parameter collection uniform buffer structure is valid
		if (!ParameterCollection->HasValidUniformBufferStruct())
		{
			UE_LOGF(LogMaterial, Warning, "Invalid parameter collection uniform buffer struct found in environment defines while translating material.");
			continue;
		}

		// This can potentially become an issue for MaterialCollection Uniform Buffers if they ever get non-numeric resources (eg Textures), as
		// OutEnvironment.ResourceTableMap has a map by name, and the N ParameterCollection Uniform Buffers ALL are names "MaterialCollection"
		// (and the hlsl cbuffers are named MaterialCollection0, etc, so the names don't match the layout)
		FShaderUniformBufferParameter::ModifyCompilationEnvironment(CollectionNames[CollectionIndex], ParameterCollection->GetUniformBufferStruct(), ModuleData.ShaderPlatform, OutEnvironment);
	}
}

void FMaterialIRToHLSLTranslation::Run(TMap<FString, FString>& OutShaderParameters, FShaderCompilerEnvironment& OutEnvironment)
{
	OutShaderParameters.Empty();

	// Added first so that it keeps the FMaterialAttributes name the material template expects.
	FAggregatesRequiringDeclaration MaterialAggregatesRequiringDeclaration;
	MaterialAggregatesRequiringDeclaration.Add(FMaterialEmitter::GetMaterialAttributesAggregate(*Module));

	GenerateStageEntryPoints(Module, OutShaderParameters, MaterialAggregatesRequiringDeclaration, LWCUsageOutput);
	GenerateCustomOutputDeclarations(Material, Module, OutShaderParameters, MaterialAggregatesRequiringDeclaration, LWCUsageOutput);
	GenerateCustomFunctionsHLSL(Module, OutShaderParameters, MaterialAggregatesRequiringDeclaration);
	GenerateOtherTemplateStringParameters(Material, Module, OutShaderParameters, MaterialAggregatesRequiringDeclaration);
	MaterialToMIR::VirtualTexture::GenerateHLSL(Material, Module, OutShaderParameters);
	GenerateMaterialAggregatesDeclarations(OutShaderParameters, MaterialAggregatesRequiringDeclaration);
	GetShaderCompilerEnvironment(Material, Module, TargetPlatform, OutEnvironment);
	MaterialToMIR::VirtualTexture::ModifyCompilationEnvironment(Material, Module, OutEnvironment);
}

#undef TAB
#endif // #if WITH_EDITOR
