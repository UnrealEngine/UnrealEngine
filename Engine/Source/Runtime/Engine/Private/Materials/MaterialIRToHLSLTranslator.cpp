// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialIRToHLSLTranslator.h"
#include "Materials/MaterialIRModule.h"
#include "Materials/MaterialIRTypes.h"
#include "Materials/MaterialIR.h"
#include "Materials/MaterialExternalCodeRegistry.h"
#include "MaterialIRInternal.h"
#include "MaterialSharedPrivate.h"

#include "ShaderCore.h"
#include "MaterialShared.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Materials/MaterialExpressionVolumetricAdvancedMaterialOutput.h"
#include "Misc/LargeWorldRenderPosition.h"
#include "RenderUtils.h"
#include "Engine/Texture.h"

#include <inttypes.h>

#if WITH_EDITOR

enum ENoOp { NoOp };
enum ENewLine { NewLine };
enum EEndOfStatement { EndOfStatement };
enum EOpenBrace { OpenBrace };
enum ECloseBrace { CloseBrace };
enum EIndentation { Indentation };
enum EBeginArgs { BeginArgs };
enum EEndArgs { EndArgs };
enum EListSeparator { ListSeparator };

#define TAB "    "

static const char* GVector4SwizzleSubset[4] = { ".x", ".xy", ".xyz", "" };

struct FHLSLPrinter
{
	FString Buffer;
	bool bFirstListItem = false;
	int32 Tabs = 0;

	FHLSLPrinter& operator<<(const TCHAR* Text)
	{
		Buffer.Append(Text);
		return *this;
	}
	
	FHLSLPrinter& operator<<(const FString& Text)
	{
		Buffer.Append(Text);
		return *this;
	}

	FHLSLPrinter& operator<<(const FStringView& Text)
	{
		Buffer.Append(Text);
		return *this;
	}

	FHLSLPrinter& operator<<(int32 Value)
	{
		Buffer.Appendf(TEXT("%d"), Value);
		return *this;
	}

	FHLSLPrinter& operator<<(uint32 Value)
	{
		Buffer.Appendf(TEXT("%u"), Value);
		return *this;
	}

	FHLSLPrinter& operator<<(float Value)
	{
		if (FGenericPlatformMath::IsNaN(Value))
		{
			Buffer.Append(TEXT("(0.0f / 0.0f)"));
		}
		else if (!FGenericPlatformMath::IsFinite(Value))
		{
			Buffer.Append(TEXT("INFINITE_FLOAT"));
		}
		else
		{
			Buffer.Appendf(TEXT("%#.8gf"), Value);
		}
		return *this;
	}

    FHLSLPrinter& operator<<(ENoOp)
	{
		return *this;
	}

    FHLSLPrinter& operator<<(ENewLine)
    {
		Buffer.AppendChar('\n');
		operator<<(Indentation);
        return *this;
    }

	FHLSLPrinter& operator<<(EIndentation)
	{
		for (int32 i = 0; i < Tabs; ++i)
		{
			Buffer.AppendChar('\t');
		}
		return *this;
	}

	FHLSLPrinter& operator<<(EEndOfStatement)
	{
		Buffer.AppendChar(';');
        *this << NewLine;
        return *this;
	}

    FHLSLPrinter& operator<<(EOpenBrace)
    {
        Buffer.Append("{");
        ++Tabs;
        *this << NewLine;
        return *this;
    }

    FHLSLPrinter& operator<<(ECloseBrace)
    {
        --Tabs;
        Buffer.LeftChopInline(1); // undo tab
        Buffer.AppendChar('}');
        return *this;
    }
	
    FHLSLPrinter& operator<<(EBeginArgs)
    {
        Buffer.AppendChar('(');
		BeginList();
        return *this;
    }

    FHLSLPrinter& operator<<(EEndArgs)
    {
        Buffer.AppendChar(')');
        return *this;
    }

	FHLSLPrinter& operator<<(EListSeparator)
    {
		PrintListSeparator();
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
			Buffer.Append(TEXT(", "));
		}
		bFirstListItem = false;
	}
};

static const TCHAR* GetHLSLTypeString(EMaterialValueType Type)
{
	switch (Type)
	{
		case MCT_Float1: return TEXT("MaterialFloat");
		case MCT_Float2: return TEXT("MaterialFloat2");
		case MCT_Float3: return TEXT("MaterialFloat3");
		case MCT_Float4: return TEXT("MaterialFloat4");
		case MCT_Float: return TEXT("MaterialFloat");
		case MCT_Texture2D: return TEXT("texture2D");
		case MCT_TextureCube: return TEXT("textureCube");
		case MCT_Texture2DArray: return TEXT("texture2DArray");
		case MCT_VolumeTexture: return TEXT("volumeTexture");
		case MCT_StaticBool: return TEXT("static bool");
		case MCT_Bool:  return TEXT("bool");
		case MCT_MaterialAttributes: return TEXT("FMaterialAttributes");
		case MCT_TextureExternal: return TEXT("TextureExternal");
		case MCT_TextureVirtual: return TEXT("TextureVirtual");
		case MCT_VTPageTableResult: return TEXT("VTPageTableResult");
		case MCT_ShadingModel: return TEXT("uint");
		case MCT_UInt: return TEXT("uint");
		case MCT_UInt1: return TEXT("uint");
		case MCT_UInt2: return TEXT("uint2");
		case MCT_UInt3: return TEXT("uint3");
		case MCT_UInt4: return TEXT("uint4");
		case MCT_Substrate: return TEXT("FSubstrateData");
		case MCT_TextureCollection: return TEXT("FResourceCollection");
		default: return TEXT("unknown");
	};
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
		default: UE_MIR_UNREACHABLE();
	}
}

static bool InstructionUsesPhiValue(const MIR::FInstruction* Instr, MIR::EStage Stage)
{
	if (auto Branch = Instr->As<MIR::FBranch>())
	{
		return Branch->TrueBlock[Stage].Instructions
			|| Branch->FalseBlock[Stage].Instructions;
	}
	return false;
}

static bool IsFoldable(const MIR::FInstruction* Instr, MIR::EStage Stage)
{
	// Instructions that use Phi values cannot be folded/inlined.
	if (InstructionUsesPhiValue(Instr, Stage))
	{
		return false;
	}

	// Don't fold instructions that become very long to improve readability
	switch (Instr->Kind)
	{
	case MIR::VK_VTPageTableRead:
		return false;
	default:
		break;
	}

	return true;
}

/// Returns whether the operator in HLSL is infix between its arguments, e.g. "4 + 4"
static bool IsOperatorInfix(MIR::EOperator Op)
{
	switch (Op)
	{
		case MIR::BO_GreaterThan:
		case MIR::BO_GreaterThanOrEquals:
		case MIR::BO_LessThan:
		case MIR::BO_LessThanOrEquals:
		case MIR::BO_Equals:
		case MIR::BO_NotEquals:
		case MIR::BO_Add:
		case MIR::BO_Subtract:
		case MIR::BO_Multiply:
		case MIR::BO_Divide:
		case MIR::BO_Modulo:
			return true;
		default: return false;
	}
}

struct FTranslator : FMaterialIRToHLSLTranslation
{
	int32 NumLocals{};
	TMap<const MIR::FInstruction*, FString> LocalIdentifier;
	MIR::EStage CurrentStage;
	FHLSLPrinter Printer;
	FString PixelAttributesHLSL;
	FString WorldPositionOffsetHLSL;
	FString EvaluateNormalMaterialAttributeHLSL[MIR::NumStages];
	FString EvaluateOtherMaterialAttributesHLSL[MIR::NumStages];

	void GeneratePixelAttributesHLSL()
	{
		for (int32 PropertyIndex = 0; PropertyIndex < MP_MAX; ++PropertyIndex)
		{
			EMaterialProperty Property = (EMaterialProperty)PropertyIndex;
			if (!MIR::Internal::IsMaterialPropertyEnabled(Property) || !MIR::MaterialOutputEvaluatesInStage(Property, MIR::Stage_Pixel))
			{
				continue;
			}
		
			check(FMaterialAttributeDefinitionMap::GetShaderFrequency(Property) == SF_Pixel);
			
			// Special case MP_SubsurfaceColor as the actual property is a combination of the color and the profile but we don't want to expose the profile
			FString PropertyName = (Property == MP_SubsurfaceColor) ? "Subsurface" : FMaterialAttributeDefinitionMap::GetAttributeName(Property);
			EMaterialValueType Type = (Property == MP_SubsurfaceColor) ? MCT_Float4 : FMaterialAttributeDefinitionMap::GetValueType(Property);
			check(PropertyName.Len() > 0);

			PixelAttributesHLSL.Appendf(TEXT(TAB "%s %s;\n"), GetHLSLTypeString(Type), *PropertyName);
		}
	}
	
	void GenerateVertexStageHLSL()
	{
		BeginStage(MIR::Stage_Vertex);

		LowerBlock(Module->GetRootBlock(MIR::Stage_Vertex));

		WorldPositionOffsetHLSL = MoveTemp(Printer.Buffer);
	}

	void GenerateOtherStageHLSL(MIR::EStage Stage)
	{
		BeginStage(Stage);

		LowerBlock(Module->GetRootBlock(CurrentStage));

		if (Stage == MIR::Stage_Pixel)
		{
			Printer << TEXT("PixelMaterialInputs.Subsurface = 0") << EndOfStatement;

			if (Substrate::IsSubstrateEnabled())
			{
				Printer << TEXT("// Substrate normal and tangent") << NewLine;
				Printer << TEXT("Parameters.SharedLocalBases.Normals[0] = TransformTangentNormalToWorld(Parameters.TangentToWorld, PixelMaterialInputs.Normal)") << EndOfStatement;
				Printer << TEXT("#if MATERIAL_TANGENTSPACENORMAL") << NewLine;
				Printer << TEXT("Parameters.SharedLocalBases.Normals[0] *= Parameters.TwoSidedSign") << EndOfStatement;
				Printer << TEXT("#endif") << NewLine;
				Printer << TEXT("Parameters.SharedLocalBases.Tangents[0] = Parameters.TangentToWorld[0]") << EndOfStatement;
				Printer << TEXT("#if MATERIAL_TANGENTSPACENORMAL") << NewLine;
				Printer << TEXT("Parameters.SharedLocalBases.Tangents[0] *= Parameters.TwoSidedSign") << EndOfStatement;
				Printer << TEXT("#endif") << NewLine;
				Printer << TEXT("Parameters.SharedLocalBases.Count = 1") << EndOfStatement;
			}
			else
			{
				Printer << TEXT("PixelMaterialInputs.FrontMaterial = GetInitialisedSubstrateData()") << EndOfStatement;
			}
		}

		EvaluateOtherMaterialAttributesHLSL[CurrentStage] = MoveTemp(Printer.Buffer);
	}
	
	void BeginStage(MIR::EStage Stage)
	{
		Printer = {};
		Printer.Tabs = 1;
		Printer << Indentation;
		CurrentStage = Stage;
	}
	
	ENoOp LowerBlock(const MIR::FBlock& Block)
	{
		int32 OldNumLocals = NumLocals;
		for (MIR::FInstruction* Instr = Block.Instructions; Instr; Instr = Instr->Next[CurrentStage])
		{
            if (Instr->NumUsers[CurrentStage] == 1 && IsFoldable(Instr, CurrentStage))
			{
                continue;
            }
            
			if (Instr->NumUsers[CurrentStage] >= 1)
			{
                FString LocalStr = FString::Printf(TEXT("_%d"), NumLocals);
                ++NumLocals;

                Printer << LowerType(Instr->Type) << TEXT(" ") << LocalStr;

                LocalIdentifier.Add(Instr, MoveTemp(LocalStr));
                if (!InstructionUsesPhiValue(Instr, CurrentStage))
				{
                    Printer << TEXT(" = ");
                }
            }

			LowerInstruction(Instr);

			if (Printer.Buffer.EndsWith(TEXT("}")))
			{
				Printer << NewLine;
			}
			else
			{
				Printer << EndOfStatement;
			}

			// Store the code needed to evaluate the normal in a separate chunk than the other material attributes
			// since this needs to be emitted before the others in the material template.
			const MIR::FSetMaterialOutput* SetMaterialOutput = MIR::As<MIR::FSetMaterialOutput>(Instr);
			if (SetMaterialOutput && SetMaterialOutput->Property == MP_Normal) 
			{
				EvaluateNormalMaterialAttributeHLSL[CurrentStage] = MoveTemp(Printer.Buffer);
			}
        }

        NumLocals = OldNumLocals;

		return NoOp;
	}
	
	ENoOp LowerValue(MIR::FValue* InValue)
	{
		if (MIR::FInstruction* Instr = MIR::AsInstruction(InValue))
		{
			if (Instr->NumUsers[CurrentStage] <= 1 && IsFoldable(Instr, CurrentStage))
			{
				Printer << LowerInstruction(Instr);
			}
			else
			{
				Printer << LocalIdentifier[Instr];
			}

			return NoOp;
		}

		switch (InValue->Kind)
		{
			case MIR::VK_Constant: LowerConstant(static_cast<const MIR::FConstant*>(InValue)); break;
			case MIR::VK_ExternalInput: LowerExternalInput(static_cast<const MIR::FExternalInput*>(InValue)); break;
			case MIR::VK_TextureObject: LowerTextureObject(static_cast<const MIR::FTextureObject*>(InValue)); break;
			case MIR::VK_UniformParameter: LowerUniformParameter(static_cast<const MIR::FUniformParameter*>(InValue)); break;
			default: UE_MIR_UNREACHABLE();
		}

		return NoOp;
	}

	ENoOp LowerInstruction(const MIR::FInstruction* Instr)
	{
		switch (Instr->Kind)
		{
			case MIR::VK_Composite: LowerComposite(static_cast<const MIR::FComposite*>(Instr)); break;
			case MIR::VK_SetMaterialOutput: LowerSetMaterialOutput(static_cast<const MIR::FSetMaterialOutput*>(Instr)); break;
			case MIR::VK_Operator: LowerOperator(static_cast<const MIR::FOperator*>(Instr)); break;
			case MIR::VK_Branch: LowerBranch(static_cast<const MIR::FBranch*>(Instr)); break;
			case MIR::VK_Subscript: LowerSubscript(static_cast<const MIR::FSubscript*>(Instr)); break;
			case MIR::VK_Scalar: LowerScalar(static_cast<const MIR::FScalar*>(Instr)); break;
			case MIR::VK_TextureRead: LowerTextureRead(static_cast<const MIR::FTextureRead*>(Instr)); break;
			case MIR::VK_VTPageTableRead: LowerVTPageTableRead(static_cast<const MIR::FVTPageTableRead*>(Instr)); break;
			case MIR::VK_InlineHLSL: LowerInlineHLSL(static_cast<const MIR::FInlineHLSL*>(Instr)); break;
			case MIR::VK_PromoteSubstrateParameter: LowerPromoteSubstrateParameter(static_cast<const MIR::FPromoteSubstrateParameter*>(Instr)); break;
			case MIR::VK_StageSwitch: LowerStageSwitch(static_cast<const MIR::FStageSwitch*>(Instr)); break;
			case MIR::VK_HardwarePartialDerivative: LowerHardwarePartialDerivative(static_cast<const MIR::FHardwarePartialDerivative*>(Instr)); break;
			default: UE_MIR_UNREACHABLE();
		}
	
		return NoOp;
	}

	void LowerConstant(const MIR::FConstant* Constant)
	{
		const MIR::FPrimitiveType* checkNoEntry = Constant->Type->AsPrimitive();
		check(checkNoEntry && checkNoEntry->IsScalar());

		switch (checkNoEntry->ScalarKind)
		{
			case MIR::ScalarKind_Bool:
				Printer.Buffer.Append(Constant->Boolean ? TEXT("true") : TEXT("false"));
				break;
				
			case MIR::ScalarKind_Int:
				Printer.Buffer.Appendf(TEXT("%") PRId64, Constant->Integer);
				break;
			
			case MIR::ScalarKind_Float:
				Printer << Constant->Float;
				break;

			case MIR::ScalarKind_LWC:
				{
					FLargeWorldRenderScalar ConstantLWC(Constant->LWCValue);
					Printer << "MakeLWCScalar(" << ConstantLWC.GetTile() << ", " << ConstantLWC.GetOffset() << ")";
				}
				break;
		}
	}

	void LowerExternalInput(const MIR::FExternalInput* ExternalInput)
	{
		// @todo-laura.hermanns - Must be replaced as soon as this state is available in MIR
		constexpr bool bCompilingPreviousFrame = false;

		int32 ExternalInputIndex = (int32)ExternalInput->Id;
		if (MIR::IsExternalInputTexCoord(ExternalInput->Id))
		{
			int32 Index = ExternalInputIndex - (int32)MIR::EExternalInput::TexCoord0;
			Printer.Buffer.Appendf(TEXT("Parameters.TexCoords[%d]"), Index);
		}
		else if (MIR::IsExternalInputTexCoordDdx(ExternalInput->Id))
		{
			int32 Index = ExternalInputIndex - (int32)MIR::EExternalInput::TexCoord0_Ddx;
			Printer.Buffer.Appendf(TEXT("Parameters.TexCoords_DDX[%d]"), Index);
		}
		else if (MIR::IsExternalInputTexCoordDdy(ExternalInput->Id))
		{
			int32 Index = ExternalInputIndex - (int32)MIR::EExternalInput::TexCoord0_Ddy;
			Printer.Buffer.Appendf(TEXT("Parameters.TexCoords_DDY[%d]"), Index);
		}
		else if (ExternalInput->Id >= MIR::EExternalInput::WorldPosition_Absolute && ExternalInput->Id <= MIR::EExternalInput::WorldPosition_CameraRelativeNoOffsets)
		{
			// Various function permutations exist to fetch world position.  "Prev" permutations are only available in the vertex shader, while
			// "MoMaterialOffsets" permutations are only available in the pixel shader, so we need to cobble together the permutation string
			// factoring in those limitations.  Logic adapted from FHLSLMaterialTranslator::WorldPosition.
			// 
			// Format:  Get[Prev][Translated]WorldPosition[_NoMaterialOffsets](Parameters)
			//
			Printer.Buffer.Append(TEXT("Get"));

			// If compiling for the previous frame in the vertex shader
			if (CurrentStage == MIR::EStage::Stage_Vertex && bCompilingPreviousFrame)
			{
				Printer.Buffer.Append(TEXT("Prev"));
			}

			if (ExternalInput->Id == MIR::EExternalInput::WorldPosition_CameraRelative || ExternalInput->Id == MIR::EExternalInput::WorldPosition_CameraRelativeNoOffsets)
			{
				Printer.Buffer.Append(TEXT("Translated"));
			}

			Printer.Buffer.Append(TEXT("WorldPosition"));

			if (CurrentStage == MIR::EStage::Stage_Pixel && (ExternalInput->Id == MIR::EExternalInput::WorldPosition_AbsoluteNoOffsets || ExternalInput->Id == MIR::EExternalInput::WorldPosition_CameraRelativeNoOffsets))
			{
				Printer.Buffer.Append(TEXT("_NoMaterialOffsets"));
			}

			Printer.Buffer.Append(TEXT("(Parameters)"));
		}
		else if (ExternalInput->Id >= MIR::EExternalInput::WorldPosition_Absolute_Ddx && ExternalInput->Id <= MIR::EExternalInput::WorldPosition_CameraRelativeNoOffsets_Ddx)
		{
			// Expression emitter assumes these to be LWC for analytic derivative evaluation, so we promote them on load
			Printer.Buffer.Append(TEXT("WSPromote(Parameters.WorldPosition_DDX)"));
		}
		else if (ExternalInput->Id >= MIR::EExternalInput::WorldPosition_Absolute_Ddy && ExternalInput->Id <= MIR::EExternalInput::WorldPosition_CameraRelativeNoOffsets_Ddy)
		{
			// Expression emitter assumes these to be LWC for analytic derivative evaluation, so we promote them on load
			Printer.Buffer.Append(TEXT("WSPromote(Parameters.WorldPosition_DDY)"));
		}
		else if (ExternalInput->Id == MIR::EExternalInput::ActorPosition_Absolute)
		{
			const bool bPrevious = (CurrentStage == MIR::EStage::Stage_Vertex && bCompilingPreviousFrame);
			Printer.Buffer.Append(bPrevious ? TEXT("GetPreviousActorWorldPosition(Parameters)") : TEXT("GetActorWorldPosition(Parameters)"));
		}
		else if (ExternalInput->Id == MIR::EExternalInput::ActorPosition_CameraRelative)
		{
			const bool bPrevious = (CurrentStage == MIR::EStage::Stage_Vertex && bCompilingPreviousFrame);
			Printer.Buffer.Append(bPrevious ? TEXT("GetPreviousActorTranslatedWorldPosition(Parameters)") : TEXT("GetActorTranslatedWorldPosition(Parameters)"));
		}
		else
		{
			const TCHAR* Code{};
			switch (ExternalInput->Id)
			{
				case MIR::EExternalInput::ObjectPosition_Absolute: Code = TEXT("GetObjectWorldPosition(Parameters)"); break;
				case MIR::EExternalInput::ObjectPosition_CameraRelative: Code = TEXT("GetObjectTranslatedWorldPosition(Parameters)"); break;
				case MIR::EExternalInput::ViewMaterialTextureMipBias: Code = TEXT("View.MaterialTextureMipBias"); break;
				case MIR::EExternalInput::ViewMaterialTextureDerivativeMultiply: Code = TEXT("View.MaterialTextureDerivativeMultiply"); break;
				default: UE_MIR_UNREACHABLE();
			}
			Printer << Code;
		}
	}

	void LowerInlineHLSLWithArgumentsInternal(const FStringView& Code, const TConstArrayView<MIR::FValue*>& InArguments)
	{
		// Substitute argument tokens with instruction arguments
		int32 ArgumentTokenStart = 0, ArgumentTokenEnd = 0;

		// Prints the pending substring of the code and moves the range forward.
		auto FlushCodeSubstring = [this, &ArgumentTokenEnd, &Code](int32 EndIndex) -> void
			{
				if (EndIndex > ArgumentTokenEnd)
				{
					Printer << Code.Mid(ArgumentTokenEnd, EndIndex - ArgumentTokenEnd);
					ArgumentTokenEnd = EndIndex;
				}
			};

		auto SubstituteNextArgument = [this, &ArgumentTokenStart, &ArgumentTokenEnd, &Code, &InArguments]() -> void
			{
				// Scan digits for argument index
				int32 ArgumentIndexValue = 0;
				int32 NumDigits = 0;

				while (ArgumentTokenStart + NumDigits < Code.Len())
				{
					TCHAR CodeCharacter = Code[ArgumentTokenStart + NumDigits];
					if (!FChar::IsDigit(CodeCharacter))
					{
						break;
					}
					ArgumentIndexValue *= 10;
					ArgumentIndexValue += (CodeCharacter - TEXT('0'));
					++NumDigits;
				}

				checkf(NumDigits > 0, TEXT("Failed to scan integer in inline-HLSL after token '$':\n\"%.*s\""), Code.Len(), Code.GetData());

				checkf(
					ArgumentIndexValue < InArguments.Num(), TEXT("Failed to substitute token $%d in inline-HLSL with given number of arguments (%d):\n\"%.*s\""),
					ArgumentIndexValue, InArguments.Num(), Code.Len(), Code.GetData()
				);

				LowerValue(InArguments[ArgumentIndexValue]);

				ArgumentTokenEnd = ArgumentTokenStart + NumDigits;
			};

		auto MatchCharacter = [&Code](int32& Position, TCHAR InCharacter) -> bool
			{
				if (Position < Code.Len() && Code[Position] == InCharacter)
				{
					++Position;
					return true;
				}
				return false;
			};

		// Find all argument token characters '$'. For example "MyFunction($1, $0.xxxw)" can be subsituted with "MyFunction(MySecondArgument, MyFirstArgument.xxxw)"
		while ((ArgumentTokenStart = Code.Find(TEXT("$"), ArgumentTokenEnd)) != INDEX_NONE)
		{
			FlushCodeSubstring(ArgumentTokenStart);

			++ArgumentTokenStart;
			if (MatchCharacter(ArgumentTokenStart, TEXT('{')))
			{
				SubstituteNextArgument();
				const bool bMatchedArgumentToken = MatchCharacter(ArgumentTokenEnd, TEXT('}'));
				checkf(bMatchedArgumentToken, TEXT("Failed to match argument token in inline-HLSL with syntax '${N}':\n\"%.*s\""), Code.Len(), Code.GetData());
			}
			else
			{
				SubstituteNextArgument();
			}
		}

		FlushCodeSubstring(Code.Len());
	}

	void LowerInlineHLSL(const MIR::FInlineHLSL* ExternalCode)
	{
		auto PrintHLSLCode = [this, ExternalCode](const FStringView& Code) -> void
			{
				if (ExternalCode->NumArguments > 0)
				{
					check(ExternalCode->Arguments);
					LowerInlineHLSLWithArgumentsInternal(Code, TConstArrayView<MIR::FValue*>(ExternalCode->Arguments, ExternalCode->NumArguments));
				}
				else
				{
					Printer << Code;
				}
			};

		if (ExternalCode->HasFlags(MIR::EValueFlags::HasDynamicHLSLCode))
		{
			check(ExternalCode->Code != nullptr);

			// Substitute placeholder tokens now unless disabled for custom nodes
			if (ExternalCode->HasFlags(MIR::EValueFlags::SubstituteTagsInInlineHLSL))
			{
				FString Code = ExternalCode->Code;

				// @todo-laura.hermanns - Must be replaced as soon as this state is available in MIR
				constexpr bool bCompilingPreviousFrame = false;
				Code.ReplaceInline(TEXT("<PREV>"), bCompilingPreviousFrame ? TEXT("Prev") : TEXT(""));
	
				PrintHLSLCode(Code);
			}
			else
			{
				PrintHLSLCode(ExternalCode->Code);
			}
		}
		else
		{
			check(ExternalCode->ExternalCodeDeclaration != nullptr);
			if (ExternalCode->HasFlags(MIR::EValueFlags::DerivativeDDX))
			{
				PrintHLSLCode(ExternalCode->ExternalCodeDeclaration->DefinitionDDX);
			}
			else if (ExternalCode->HasFlags(MIR::EValueFlags::DerivativeDDY))
			{
				PrintHLSLCode(ExternalCode->ExternalCodeDeclaration->DefinitionDDY);
			}
			else
			{
				PrintHLSLCode(ExternalCode->ExternalCodeDeclaration->Definition);
			}
		}
	}

	void LowerTextureObject(const MIR::FTextureObject* TextureObject)
	{
		LowerTextureReference(TextureObject->Texture->GetMaterialType(), TextureObject->Analysis_UniformParameterIndex);
	}

	void LowerUniformParameter(const MIR::FUniformParameter* UniformParameter)
	{
		if (UniformParameter->Type->IsObjectOfKind(MIR::ObjectKind_Texture2D))
		{
		 	EMaterialValueType TextureType = Module->GetParameterMetadata(UniformParameter->ParameterIdInModule).Value.Texture->GetMaterialType();
			LowerTextureReference(TextureType, UniformParameter->Analysis_UniformParameterIndex);
		}
		else
		{
			LowerPrimitiveUniformParameter(UniformParameter);
		}
	}

	struct FSubstrateLegacyArgument
	{
		const MIR::FType* ParameterType;
		const TCHAR* ParameterName;
		EMaterialProperty MaterialProperty;
		const TCHAR* DefaultInlineHLSL;
	};

	static TConstArrayView<FSubstrateLegacyArgument> GetSubstrateLegacyConversionArguments()
	{
		static const FSubstrateLegacyArgument LegacyArguments[] =
		{
			{ MIR::FPrimitiveType::GetFloat3(), TEXT("BaseColor"), MP_BaseColor, nullptr },
			{ MIR::FPrimitiveType::GetFloat(), TEXT("Specular"), MP_SpecularColor, TEXT("0.5f") },
			{ MIR::FPrimitiveType::GetFloat(), TEXT("Metallic"), MP_Metallic, nullptr },
			{ MIR::FPrimitiveType::GetFloat(), TEXT("Roughness"), MP_Roughness, nullptr },
			{ MIR::FPrimitiveType::GetFloat(), TEXT("Anisotropy"), MP_Anisotropy, nullptr },
			{ MIR::FPrimitiveType::GetFloat3(), TEXT("SubSurfaceColor"), MP_SubsurfaceColor, TEXT("(float3)1") },
			{ MIR::FPrimitiveType::GetFloat(), TEXT("SubSurfaceProfileId"), MP_MAX, TEXT("0") },
			{ MIR::FPrimitiveType::GetFloat(), TEXT("ClearCoat"), MP_MAX, TEXT("1.0f") },
			{ MIR::FPrimitiveType::GetFloat(), TEXT("ClearCoatRoughness"), MP_MAX, TEXT("0.1f") },
			{ MIR::FPrimitiveType::GetFloat3(), TEXT("Emissive"), MP_EmissiveColor, nullptr },
			{ MIR::FPrimitiveType::GetFloat(), TEXT("Opacity"), MP_Opacity, nullptr },
			{ MIR::FPrimitiveType::GetFloat3(), TEXT("ThinTranslucentTransmittanceColor"), MP_MAX, TEXT("(float3)0.5f") },
			{ MIR::FPrimitiveType::GetFloat(), TEXT("ThinTranslucentSurfaceCoverage"), MP_MAX, TEXT("1.0f") },
			{ MIR::FPrimitiveType::GetFloat3(), TEXT("WaterScatteringCoefficients"), MP_MAX, nullptr },
			{ MIR::FPrimitiveType::GetFloat3(), TEXT("WaterAbsorptionCoefficients"), MP_MAX, nullptr },
			{ MIR::FPrimitiveType::GetFloat(), TEXT("WaterPhaseG"), MP_MAX, nullptr },
			{ MIR::FPrimitiveType::GetFloat3(), TEXT("ColorScaleBehindWater"), MP_MAX, TEXT("(float3)1.0f") },
			{ MIR::FPrimitiveType::GetInt(), TEXT("ShadingModel"), MP_MAX, TEXT("1") },
			{ MIR::FPrimitiveType::GetFloat3(), TEXT("RawNormal"), MP_Normal, TEXT("Parameters.TangentToWorld[2]") },
			{ MIR::FPrimitiveType::GetFloat3(), TEXT("RawTangent"), MP_Tangent, TEXT("Parameters.TangentToWorld[0]") },
			{ MIR::FPrimitiveType::GetFloat3(), TEXT("RawClearCoatNormal"), MP_Normal, TEXT("Parameters.TangentToWorld[2]") },
			{ MIR::FPrimitiveType::GetFloat3(), TEXT("RawCustomTangent"), MP_Tangent, TEXT("Parameters.TangentToWorld[0]") },
			{ MIR::FPrimitiveType::GetInt(), TEXT("SharedLocalBasisIndex"), MP_MAX, nullptr },
			{ MIR::FPrimitiveType::GetInt(), TEXT("ClearCoatBottomNormal_SharedLocalBasisIndex"), MP_MAX, nullptr },
			{ MIR::FPrimitiveType::GetInt(), TEXT("SharedLocalBasisTypes"), MP_MAX, TEXT("Parameters.SharedLocalBases.Types") },
		};
		return LegacyArguments;
	}

	static TConstArrayView<FSubstrateLegacyArgument> GetSubstrateUnlitArguments()
	{
		static const FSubstrateLegacyArgument LegacyArguments[] =
		{
			{ MIR::FPrimitiveType::GetFloat3(), TEXT("Emissive"), MP_EmissiveColor, nullptr },
			{ MIR::FPrimitiveType::GetFloat(), TEXT("TransmittanceColor"), MP_MAX, TEXT("(float3)0.0f") },
			{ MIR::FPrimitiveType::GetFloat3(), TEXT("RawNormal"), MP_Normal, TEXT("Parameters.TangentToWorld[2]") },
		};
		return LegacyArguments;
	}

	void LowerPromoteSubstrateParameter(const MIR::FPromoteSubstrateParameter* SubstrateParameter)
	{
		Printer << TEXT("Parameters.SubstrateTree.PromoteParameterBlendedBSDFToOperator") << BeginArgs;
		Printer.Tabs++;
		Printer << NewLine << (SubstrateParameter->bIsUnlit ? TEXT("GetSubstrateUnlitBSDF") : TEXT("SubstrateConvertLegacyMaterialStatic")) << BeginArgs;
		Printer.Tabs++;
		Printer << ListSeparator << NewLine << TEXT("/*PixelFootprint:*/ Parameters.SubstratePixelFootprint");

		TConstArrayView<FSubstrateLegacyArgument> Arguments = SubstrateParameter->bIsUnlit ? GetSubstrateUnlitArguments() : GetSubstrateLegacyConversionArguments();

		for (const FSubstrateLegacyArgument& Argument : Arguments)
		{
			Printer << ListSeparator << NewLine << TEXT("/*") << Argument.ParameterName << TEXT("*/ ");

			switch (Argument.MaterialProperty)
			{
				case MP_Normal:
				{
					LowerValue(SubstrateParameter->WorldSpaceTangentsAndNormals[0]);
				}
				break;

				case MP_Tangent:
				{
					LowerValue(SubstrateParameter->WorldSpaceTangentsAndNormals[1]);
				}
				break;

				default:
				{
			if (Argument.MaterialProperty != MP_MAX && SubstrateParameter->PropertyArgs[Argument.MaterialProperty])
			{
				LowerValue(SubstrateParameter->PropertyArgs[Argument.MaterialProperty]);
			}
			else if (Argument.DefaultInlineHLSL)
			{
				Printer << Argument.DefaultInlineHLSL;
			}
			else if (const MIR::FPrimitiveType* PrimitiveType = Argument.ParameterType->AsPrimitive())
			{
				if (const MIR::FPrimitiveType* ScalarType = Argument.ParameterType->AsScalar())
				{
					Printer << TEXT("0.0f");
				}
				else
				{
					LowerType(Argument.ParameterType);
					Printer << BeginArgs;
					for (int32 ComponentIndex = 0; ComponentIndex < PrimitiveType->NumRows; ++ComponentIndex)
					{
						Printer << ListSeparator << TEXT("0.0f");
					}
					Printer << EndArgs;
				}
			}
			else
			{
				UE_MIR_UNREACHABLE();
			}
		}
				break;
			}
		}

		Printer.Tabs--;
		Printer << NewLine << EndArgs << ListSeparator;
		Printer << NewLine << TEXT("0, 0, 0, 1");
		Printer.Tabs--;
		Printer << NewLine << EndArgs;
	}

	void LowerPrimitiveUniformParameter(const MIR::FUniformParameter* UniformParameter)
	{
		const MIR::FPrimitiveType* PrimitiveType = UniformParameter->Type->AsPrimitive();
		check(PrimitiveType);
		check(PrimitiveType->IsScalar() || PrimitiveType->IsVector()); // no matrices yet

		const FUniformExpressionSet& UniformExpressionSet = Module->GetCompilationOutput().UniformExpressionSet;
		
		// Get the global float4 component index (e.g. if this is 13, it refer to PreshaderBuffer[3].y)
		uint32 GlobalComponentOffset = UniformExpressionSet.GetNumericParameterEvaluationOffset(UniformParameter->Analysis_UniformParameterIndex);
		
		// Index of the float4 slot
		uint32 BufferSlotIndex = GlobalComponentOffset / 4;

		// Starting component of the float4 slot
		uint32 BufferSlotOffset = GlobalComponentOffset % 4;

		if (PrimitiveType->ScalarKind == MIR::EScalarKind::ScalarKind_LWC)
		{
			// Currently preshaders store values as DF, but eventually it would be more efficient to store them as LWC to avoid conversion.
			// LWC parameters are always four element vectors, so we assume the slot offset is zero.
			check(BufferSlotOffset == 0);
			Printer << "DFToWS(MakeDFVector4(Material.PreshaderBuffer[" << BufferSlotIndex << "], Material.PreshaderBuffer[" << BufferSlotIndex + 1 << "]))";
		}
		else
		{
			if (PrimitiveType->ScalarKind == MIR::EScalarKind::ScalarKind_Int)
			{
				Printer << TEXT("asint(");
			}

			Printer << TEXT("Material.PreshaderBuffer[") << BufferSlotIndex << TEXT("]");

			if (PrimitiveType->NumComponents() < 4)
			{
				Printer << TEXT(".");

				static const TCHAR* Components = TEXT("xyzw");
				for (int32 i = 0; i < PrimitiveType->NumComponents(); ++i)
				{
					check(BufferSlotOffset + i < sizeof(Components));
					Printer.Buffer.AppendChar(Components[BufferSlotOffset + i]);
				}
			}

			if (PrimitiveType->ScalarKind == MIR::EScalarKind::ScalarKind_Int)
			{
				Printer << ")"; // close the "asint(" bracket
			}
		}
	}

	// Variation of LowerPrimitiveUniformParameter specific to LWC, to support fetching a subset of an LWC vector
	void LowerPrimitiveUniformParameterLWC(const MIR::FUniformParameter* UniformParameter, int32 NumComponents)
	{
		check(NumComponents >= 2 && NumComponents <= 4);

		const MIR::FPrimitiveType* PrimitiveType = UniformParameter->Type->AsPrimitive();
		check(PrimitiveType->IsLWC());

		const FUniformExpressionSet& UniformExpressionSet = Module->GetCompilationOutput().UniformExpressionSet;

		// Get the global float4 component index (e.g. if this is 13, it refer to PreshaderBuffer[3].y)
		uint32 GlobalComponentOffset = UniformExpressionSet.GetNumericParameterEvaluationOffset(UniformParameter->Analysis_UniformParameterIndex);

		// Index of the float4 slot.  LWC parameters always have four elements, so there won't be an offset.
		uint32 BufferSlotIndex = GlobalComponentOffset / 4;

		Printer << "DFToWS(MakeDFVector" << NumComponents;
		Printer << "(Material.PreshaderBuffer[" << BufferSlotIndex << "]" << GVector4SwizzleSubset[NumComponents - 1];
		Printer << ", Material.PreshaderBuffer[" << BufferSlotIndex + 1 << "]" << GVector4SwizzleSubset[NumComponents - 1] << "))";
	}

	bool HasMatchingScalarComponentCastChain(MIR::FValue* FirstComponent, MIR::FValue* CurrentComponent, int32 Index, int32 NumComponents)
	{
		if (FirstComponent->Kind == MIR::VK_Subscript && CurrentComponent->Kind == MIR::VK_Subscript)
		{
			if (((MIR::FSubscript*)FirstComponent)->Arg == ((MIR::FSubscript*)CurrentComponent)->Arg)
			{
				const MIR::FPrimitiveType* PrimitiveType = ((MIR::FSubscript*)FirstComponent)->Arg->Type->AsVector();
				if (PrimitiveType && ((MIR::FSubscript*)FirstComponent)->Index == 0 && ((MIR::FSubscript*)CurrentComponent)->Index == Index)
				{
					// Exact match?
					if (PrimitiveType->NumRows == NumComponents)
					{
						return true;
					}

					// Subset of components?  See if we can generate a swizzled vector.
					if (PrimitiveType->NumRows >= NumComponents)
					{
						// Allow swizzle for non-LWC values or uniform parameters (the latter having a special case for LWC)
						return PrimitiveType->ScalarKind != MIR::ScalarKind_LWC || ((MIR::FSubscript*)FirstComponent)->Arg->Kind == MIR::VK_UniformParameter;
					}
				}
			}
		}
		else if (FirstComponent->Kind == MIR::VK_Scalar && CurrentComponent->Kind == MIR::VK_Scalar)
		{
			if (((MIR::FScalar*)FirstComponent)->Type == ((MIR::FScalar*)CurrentComponent)->Type)
			{
				return HasMatchingScalarComponentCastChain(((MIR::FScalar*)FirstComponent)->Arg, ((MIR::FScalar*)CurrentComponent)->Arg, Index, NumComponents);
			}
		}
		return false;
	}

	ENoOp LowerVectorCastChain(MIR::FValue* FirstComponent, int32 NumComponents)
	{
		if (FirstComponent->Kind == MIR::VK_Scalar)
		{
			MIR::FValue* Arg = ((MIR::FScalar*)FirstComponent)->Arg;

			const MIR::EScalarKind ScalarKind = ((MIR::FPrimitiveType*)FirstComponent->Type)->ScalarKind;
			const MIR::EScalarKind ArgScalarKind = ((MIR::FPrimitiveType*)Arg->Type)->ScalarKind;

			if (ArgScalarKind == MIR::ScalarKind_LWC)
			{
				// Cast from LWC
				if (ScalarKind == MIR::ScalarKind_Bool)
				{
					// Cast to bool requires a comparison with zero, outside the WSDemote
					Printer << "(WSDemote(" << LowerVectorCastChain(Arg, NumComponents) << ") != 0)";
				}
				else if (ScalarKind != MIR::ScalarKind_Float)
				{
					// Cast to non-float (integer) requires a cast to the type, outside the WSDemote
					const MIR::FPrimitiveType* VectorType = MIR::FPrimitiveType::GetVector(ScalarKind, NumComponents);
					Printer << LowerType(VectorType) << "(WSDemote(" << LowerVectorCastChain(Arg, NumComponents) << "))";
				}
				else
				{
					// Cast to float
					Printer << "WSDemote(" << LowerVectorCastChain(Arg, NumComponents) << ")";
				}
			}
			else if (ScalarKind == MIR::ScalarKind_LWC)
			{
				// Cast to LWC
				if (ArgScalarKind == MIR::ScalarKind_Bool)
				{
					// Cast from bool requires a select between 1.0f and 0.0f, inside the WSPromote
					Printer << "WSPromote(select(" << LowerVectorCastChain(Arg, NumComponents) << ", (float" << NumComponents << ")1.0f, (float" << NumComponents << ")0.0f))";
				}
				else if (ArgScalarKind != MIR::ScalarKind_Float)
				{
					// Cast from non-float (integer) requires a cast to float, inside the WSPromote
					Printer << "WSPromote(float" << NumComponents << "(" << LowerVectorCastChain(Arg, NumComponents) << "))";
				}
				else
				{
					// Cast from float
					Printer << "WSPromote(" << LowerVectorCastChain(Arg, NumComponents) << ")";
				}
			}
			else
			{
				// Cast between intrinsic types
				if (ScalarKind == MIR::ScalarKind_Bool)
				{
					// Cast to bool requires a comparison with zero
					Printer << "(" << LowerVectorCastChain(Arg, NumComponents) << " != 0)";
				}
				else if (ArgScalarKind == MIR::ScalarKind_Bool)
				{
					// Cast from bool requires a select between 1 and 0
					const MIR::FPrimitiveType* VectorType = MIR::FPrimitiveType::GetVector(ScalarKind, NumComponents);
					Printer << "select(" << LowerVectorCastChain(Arg, NumComponents) << ", (" << LowerType(VectorType) << ")1, (" << LowerType(VectorType) << ")0)";
				}
				else
				{
					// Cast between arithmetic types
					const MIR::FPrimitiveType* VectorType = MIR::FPrimitiveType::GetVector(ScalarKind, NumComponents);
					Printer << LowerType(VectorType) << "(" << LowerVectorCastChain(Arg, NumComponents) << ")";
				}
			}
		}
		else
		{
			// Finally reached the inner subscript, print its vector argument
			check(FirstComponent->Kind == MIR::VK_Subscript);
			MIR::FValue* InnerArg = ((MIR::FSubscript*)FirstComponent)->Arg;
			const MIR::FPrimitiveType* PrimitiveType = InnerArg->Type->AsVector();

			if (PrimitiveType->IsLWC() && InnerArg->Kind == MIR::VK_UniformParameter)
			{
				// LWC types support special case swizzling logic for uniform parameters on initial fetch.  See HasMatchingScalarComponentCastChain above.
				LowerPrimitiveUniformParameterLWC((const MIR::FUniformParameter*)InnerArg, NumComponents);
			}
			else
			{
				Printer << LowerValue(InnerArg);

				if (PrimitiveType->NumRows > NumComponents)
				{
					Printer << GVector4SwizzleSubset[NumComponents - 1];
				}
			}
		}
		return NoOp;
	}

	// Check if we can tidy up casts from non-LWC scalar to LWC vectors (assuming we already know all components are the same and LWC)
	bool IsScalarToLWCVectorCast(const MIR::FValue* FirstComponent)
	{
		if (FirstComponent->Kind == MIR::VK_Scalar)
		{
			// Check if this is a cast from an arithmetic non-LWC scalar type.  If so, we can cast the scalar to a float vector, and then to LWC.
			const MIR::FScalar* Scalar = (const MIR::FScalar*)FirstComponent;
			const MIR::EScalarKind ArgScalarKind = Scalar->Arg->Type->AsPrimitive()->ScalarKind;

			return ArgScalarKind != MIR::ScalarKind_LWC && ArgScalarKind != MIR::ScalarKind_Bool;
		}
		else if (FirstComponent->Kind == MIR::VK_Constant)
		{
			// Check if this is a cast from a constant representable exactly as a non-LWC float
			return ((const MIR::FConstant*)FirstComponent)->IsLWCRepresentableAsFloat();
		}
		return false;
	}

	void LowerComposite(const MIR::FComposite* Dimensional) 
	{
		TArrayView<MIR::FValue* const> Components = Dimensional->GetComponents();
		const MIR::FPrimitiveType* ArithmeticType = Dimensional->Type->AsPrimitive();
		check(ArithmeticType && !ArithmeticType->IsScalar());
		
		// In order to generate smaller and tidier HLSL, first check whether all components
		// of this dimensional are actually the same. If so, we can simply emit the 
		// component and cast it to the type.  LWC doesn't support casting, and always needs
		// to call a function to convert types.
		bool bSameComponents = true;

		// Track if all components are part of a constant vector
		bool bConstantVector = Components[0]->Kind == MIR::VK_Constant && ArithmeticType->IsVector();

		// We can also generate tidier HLSL for cases where casts are done for whole vectors.  This is a frequent case for LWC, where casts happen
		// in both directions (LWC to float and back), due to operations automatically casting their inputs or outputs.  For example, BO_Sub
		// automatically downcasts LWC to float, but if you feed that into a BO_Add that has LWC for its other input, it will immediately cast it
		// back to LWC -- two consecutive casts.  These then get expanded into individual scalar casts, which we would like to do as whole vector
		// casts for readability.  We only need to consider this special case if the first component is a Scalar, and the type is a Vector.
		bool bWholeVectorCast = ArithmeticType->IsVector() && (Components[0]->Kind == MIR::VK_Scalar || Components[0]->Kind == MIR::VK_Subscript);

		for (int32 i = 1; i < Components.Num(); ++i)
		{
			bSameComponents &= (Components[i] == Components[0]);
			bConstantVector &= Components[i]->Kind == MIR::VK_Constant;
			bWholeVectorCast = bWholeVectorCast && HasMatchingScalarComponentCastChain(Components[0], Components[i], i, Components.Num());
		}
		
		if (bSameComponents && ArithmeticType->ScalarKind != MIR::ScalarKind_LWC)
		{
			Printer << TEXT("(") << LowerType(ArithmeticType) << TEXT(")") << LowerValue(Components[0]);
		}
		else if (bSameComponents && ArithmeticType->IsVector() && IsScalarToLWCVectorCast(Components[0]))
		{
			// Cast scalar to float vector, then promote, for example:  "WSPromote((float3)1.0f)"
			Printer << "WSPromote" << "((float" << ArithmeticType->NumRows << ")";
			if (Components[0]->Kind == MIR::VK_Scalar)
			{
				// Print the inner non-LWC scalar value
				const MIR::FScalar* Scalar = (const MIR::FScalar*)Components[0];
				LowerValue(Scalar->Arg);
			}
			else
			{
				// Print the inner double constant in its non-LWC form
				check(Components[0]->Kind == MIR::VK_Constant)
				Printer << (float)((const MIR::FConstant*)Components[0])->LWCValue;
			}
			Printer << ")";
		}
		else if (bWholeVectorCast)
		{
			LowerVectorCastChain(Components[0], Components.Num());
		}
		else if (bConstantVector && ArithmeticType->ScalarKind == MIR::ScalarKind_LWC)
		{
			// Special case for LWC constant vectors
			bool bAllTileValuesZero = true;
			float TileValues[4];
			float OffsetValues[4];
			for (int32 Index = 0; Index < Components.Num(); Index++)
			{
				FLargeWorldRenderScalar ConstantLWC(((const MIR::FConstant*)Components[Index])->LWCValue);
				TileValues[Index] = ConstantLWC.GetTile();
				OffsetValues[Index] = ConstantLWC.GetOffset();
				bAllTileValuesZero &= TileValues[Index] == 0.0f;
			}

			if (bAllTileValuesZero)
			{
				// Vector representable as regular floats (all tile values zero), call WSPromote on the offset vector
				Printer << "WSPromote(";
			}
			else
			{
				// Vector needs tile values, call LWC constructor and generate tile vector, before generating offset vector below
				Printer << "MakeLWCVector" << Components.Num() << "(float" << Components.Num() << BeginArgs;
				for (int32 Index = 0; Index < Components.Num(); Index++)
				{
					Printer << ListSeparator << TileValues[Index];
				}
				Printer << EndArgs << ", ";
			}

			// Generate offset vector, plus extra parentheses to close WSPromote or MakeLWCVector call
			Printer << "float" << Components.Num() << BeginArgs;
			for (int32 Index = 0; Index < Components.Num(); Index++)
			{
				Printer << ListSeparator << OffsetValues[Index];
			}
			Printer << EndArgs << ")";
		}
		else
		{
			if (ArithmeticType->ScalarKind == MIR::ScalarKind_LWC)
			{
				if (ArithmeticType->NumColumns == 1)
				{
					Printer << (ArithmeticType->NumRows == 1 ? TEXT("MakeWSScalar") : TEXT("MakeWSVector")) << BeginArgs;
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
				Printer << LowerType(ArithmeticType) << BeginArgs;
			}
			for (MIR::FValue* Component : Components)
			{
				Printer << ListSeparator << LowerValue(Component);
			}
			Printer << EndArgs;
		}

	}

	void LowerSetMaterialOutput(const MIR::FSetMaterialOutput* Output)
	{
		// Special case MP_SubsurfaceColor as the actual property is a combination of the color and the profile but we don't want to expose the profile
		const FString& PropertyName = (Output->Property == MP_SubsurfaceColor) ? "Subsurface" : FMaterialAttributeDefinitionMap::GetAttributeName(Output->Property);

		if (Output->Property == MP_WorldPositionOffset)
		{
			Printer << TEXT("return ");
		}
		else
		{
			Printer << TEXT("PixelMaterialInputs.") << PropertyName << TEXT(" = ");
		}

		if (Substrate::IsSubstrateEnabled())
		{
			// Lower to default value when Substrate is enabled
			switch (Output->Property)
			{
				case MP_EmissiveColor:		Printer << TEXT("0"); break;
				case MP_Opacity:			Printer << TEXT("1.0f"); break;
				case MP_OpacityMask:		Printer << TEXT("1.0f"); break;
				case MP_BaseColor:			Printer << TEXT("0"); break;
				case MP_Metallic:			Printer << TEXT("0"); break;
				case MP_Specular:			Printer << TEXT("0"); break;
				case MP_Roughness:			Printer << TEXT("0"); break;
				case MP_Anisotropy:			Printer << TEXT("0"); break;
				case MP_Normal:				LowerValue(Output->Arg); break;
				case MP_Tangent:			Printer << TEXT("0"); break;
				case MP_SubsurfaceColor:	Printer << TEXT("0"); break;
				case MP_AmbientOcclusion:	Printer << TEXT("1.0f"); break;
				case MP_Refraction:			Printer << TEXT("0"); break;
				case MP_PixelDepthOffset:	Printer << TEXT("0.0f"); break;
				case MP_ShadingModel:		Printer << TEXT("0"); break;
				case MP_SurfaceThickness:	Printer << TEXT("0.01f"); break;
				case MP_Displacement:		Printer << TEXT("-1.0f"); break;
				default: LowerValue(Output->Arg); break;
			}
		}
		else
		{
			LowerValue(Output->Arg);
		}
	}

	void LowerOperator(const MIR::FOperator* Operator)
	{
		bool bIsLWC = Operator->AArg->Type->IsLWC() || (Operator->Op == MIR::TO_Select && Operator->BArg->Type->IsLWC());

		if (IsOperatorInfix(Operator->Op) && !bIsLWC)
		{
			const TCHAR* OpString;
			switch (Operator->Op)
			{
				case MIR::BO_Add: OpString = TEXT("+"); break;
				case MIR::BO_Divide: OpString = TEXT("/"); break;
				case MIR::BO_Modulo: OpString = TEXT("%"); break;
				case MIR::BO_Equals: OpString = TEXT("=="); break;
				case MIR::BO_GreaterThan: OpString = TEXT(">"); break;
				case MIR::BO_GreaterThanOrEquals: OpString = TEXT(">="); break;
				case MIR::BO_LessThan: OpString = TEXT("<"); break;
				case MIR::BO_LessThanOrEquals: OpString = TEXT("<="); break;
				case MIR::BO_Multiply: OpString = TEXT("*"); break;
				case MIR::BO_NotEquals: OpString = TEXT("!="); break;
				case MIR::BO_Subtract: OpString = TEXT("-"); break;
				default: UE_MIR_UNREACHABLE();
			}

			Printer << "(" << LowerValue(Operator->AArg) << " " << OpString << " " << LowerValue(Operator->BArg) << ")";
		}
		else
		{
			const TCHAR* OpString;
			if (bIsLWC)
			{
				// "Demotes LWC" indicates the given operator returns a non-LWC float, even if the input is LWC.  Besides that, comparison
				// operators all return bool, instead of LWC, and a couple specific operators require specific inputs to always be non-LWC
				// (second argument of Fmod, and third argument of Lerp).
				switch (Operator->Op)
				{
					case MIR::UO_Abs: OpString = TEXT("WSAbs"); break;
					case MIR::UO_ACos: OpString = TEXT("WSACos"); break;						// Demotes LWC
					case MIR::UO_ASin: OpString = TEXT("WSASin"); break;						// Demotes LWC
					case MIR::UO_ATan: OpString = TEXT("WSATan"); break;						// Demotes LWC
					case MIR::UO_Ceil: OpString = TEXT("WSCeil"); break;
					case MIR::UO_Cos: OpString = TEXT("WSCos"); break;							// Demotes LWC
					case MIR::UO_Floor: OpString = TEXT("WSFloor"); break;
					case MIR::UO_Frac: OpString = TEXT("WSFracDemote"); break;					// Demotes LWC
					case MIR::UO_Length: OpString = TEXT("WSLength"); break;
					case MIR::UO_Negate: OpString = TEXT("WSNegate"); break;
					case MIR::UO_Round: OpString = TEXT("WSRound"); break;
					case MIR::UO_Saturate: OpString = TEXT("WSSaturateDemote"); break;			// Demotes LWC
					case MIR::UO_Sign: OpString = TEXT("WSSign"); break;						// Demotes LWC
					case MIR::UO_Sin: OpString = TEXT("WSSin"); break;							// Demotes LWC
					case MIR::UO_Sqrt: OpString = TEXT("WSSqrtDemote"); break;					// Demotes LWC
					case MIR::UO_Tan: OpString = TEXT("WSTan"); break;							// Demotes LWC
					case MIR::UO_Truncate: OpString = TEXT("WSTrunc"); break;

					case MIR::BO_Add: OpString = TEXT("WSAdd"); break;
					case MIR::BO_Distance: OpString = TEXT("WSDistance"); break;
					case MIR::BO_Divide: OpString = TEXT("WSDivide"); break;
					case MIR::BO_Dot: OpString = TEXT("WSDot"); break;
					case MIR::BO_Equals: OpString = TEXT("WSEquals"); break;					// Bool output
					case MIR::BO_Fmod: OpString = TEXT("WSFmodDemote"); break;					// Demotes LWC, second input must be float (not LWC)!
					case MIR::BO_GreaterThan: OpString = TEXT("WSGreater"); break;				// Bool output
					case MIR::BO_GreaterThanOrEquals: OpString = TEXT("WSGreaterEqual"); break;	// Bool output
					case MIR::BO_LessThan: OpString = TEXT("WSLess"); break;					// Bool output
					case MIR::BO_LessThanOrEquals: OpString = TEXT("WSLessEqual"); break;		// Bool output
					case MIR::BO_Max: OpString = TEXT("WSMax"); break;
					case MIR::BO_Min: OpString = TEXT("WSMin"); break;
					case MIR::BO_Multiply: OpString = TEXT("WSMultiply"); break;
					case MIR::BO_NotEquals: OpString = TEXT("WSNotEquals"); break;				// Bool output
					case MIR::BO_Step: OpString = TEXT("WSStep"); break;						// Demotes LWC
					case MIR::BO_Subtract: OpString = TEXT("WSSubtract"); break;

					case MIR::TO_Clamp: OpString = TEXT("WSClamp"); break;
					case MIR::TO_Lerp: OpString = TEXT("WSLerp"); break;						// Third input must be float (not LWC)!
					case MIR::TO_Select: OpString = TEXT("WSSelect"); break;
					case MIR::TO_Smoothstep: OpString = TEXT("WSSmoothStepDemote"); break;		// Demotes LWC

					default: UE_MIR_UNREACHABLE();
				}
			}
			else
			{
				switch (Operator->Op)
				{
					case MIR::UO_Abs: OpString = TEXT("abs"); break;
					case MIR::UO_ACos: OpString = TEXT("acos"); break;
					case MIR::UO_ACosFast: OpString = TEXT("acosFast"); break;
					case MIR::UO_ACosh: OpString = TEXT("acosh"); break;
					case MIR::UO_ASin: OpString = TEXT("asin"); break;
					case MIR::UO_ASinFast: OpString = TEXT("asinFast"); break;
					case MIR::UO_ASinh: OpString = TEXT("asinh"); break;
					case MIR::UO_ATan: OpString = TEXT("atan"); break;
					case MIR::UO_ATanFast: OpString = TEXT("atanFast"); break;
					case MIR::UO_ATanh: OpString = TEXT("atanh"); break;
					case MIR::UO_Ceil: OpString = TEXT("ceil"); break;
					case MIR::UO_Cos: OpString = TEXT("cos"); break;
					case MIR::UO_Cosh: OpString = TEXT("cosh"); break;
					case MIR::UO_Exponential: OpString = TEXT("exp"); break;
					case MIR::UO_Exponential2: OpString = TEXT("exp2"); break;
					case MIR::UO_Floor: OpString = TEXT("floor"); break;
					case MIR::UO_Frac: OpString = TEXT("frac"); break;
					case MIR::UO_IsFinite: OpString = TEXT("isfinite"); break;
					case MIR::UO_IsInf: OpString = TEXT("isinf"); break;
					case MIR::UO_IsNan: OpString = TEXT("isnan"); break;
					case MIR::UO_Length: OpString = TEXT("length"); break;
					case MIR::UO_Logarithm: OpString = TEXT("log"); break;
					case MIR::UO_Logarithm10: OpString = TEXT("log10"); break;
					case MIR::UO_Logarithm2: OpString = TEXT("log2"); break;
					case MIR::UO_Reciprocal: OpString = TEXT("rcp"); break;
					case MIR::UO_Round: OpString = TEXT("round"); break;
					case MIR::UO_Rsqrt: OpString = TEXT("rsqrt"); break;
					case MIR::UO_Saturate: OpString = TEXT("saturate"); break;
					case MIR::UO_Sign: OpString = TEXT("sign"); break;
					case MIR::UO_Sin: OpString = TEXT("sin"); break;
					case MIR::UO_Sinh: OpString = TEXT("sinh"); break;
					case MIR::UO_Sqrt: OpString = TEXT("sqrt"); break;
					case MIR::UO_Tan: OpString = TEXT("tan"); break;
					case MIR::UO_Tanh: OpString = TEXT("tanh"); break;
					case MIR::UO_Truncate: OpString = TEXT("trunc"); break;

					case MIR::BO_And: OpString = TEXT("and"); break;
					case MIR::BO_ATan2: OpString = TEXT("atan2"); break;
					case MIR::BO_ATan2Fast: OpString = TEXT("atan2Fast"); break;
					case MIR::BO_Cross: OpString = TEXT("cross"); break;
					case MIR::BO_Distance: OpString = TEXT("distance"); break;
					case MIR::BO_Dot: OpString = TEXT("dot"); break;
					case MIR::BO_Fmod: OpString = TEXT("fmod"); break;
					case MIR::BO_Max: OpString = TEXT("max"); break;
					case MIR::BO_Min: OpString = TEXT("min"); break;
					case MIR::BO_Or: OpString = TEXT("or"); break;
					case MIR::BO_Pow: OpString = TEXT("pow"); break;
					case MIR::BO_Step: OpString = TEXT("step"); break;

					case MIR::TO_Clamp: OpString = TEXT("clamp"); break;
					case MIR::TO_Lerp: OpString = TEXT("lerp"); break;
					case MIR::TO_Select: OpString = TEXT("select"); break;
					case MIR::TO_Smoothstep: OpString = TEXT("smoothstep"); break;
			
					default: UE_MIR_UNREACHABLE();
				}
			}

			// Unary
			Printer << OpString << "(" << LowerValue(Operator->AArg);

			// Binary
			if (Operator->BArg)
			{
				check(MIR::IsBinaryOperator(Operator->Op) || MIR::IsTernaryOperator(Operator->Op));
				Printer << ", " << LowerValue(Operator->BArg);
			}

			// Ternary
			if (Operator->CArg)
			{
				check(MIR::IsTernaryOperator(Operator->Op));
				Printer << ", " << LowerValue(Operator->CArg);
			}

			Printer << ")";
		}
	}

	void LowerBranch(const MIR::FBranch* Branch)
	{
		if (IsFoldable(Branch, CurrentStage))
		{
			if (Branch->TrueArg->Type->IsLWC())
			{
				Printer << TEXT("WSSelect(") << LowerValue(Branch->ConditionArg)
					<< TEXT(", ") << LowerValue(Branch->TrueArg)
					<< TEXT(", ") << LowerValue(Branch->FalseArg)
					<< TEXT(")");
			}
			else
			{
				Printer << LowerValue(Branch->ConditionArg)
					<< TEXT(" ? ") << LowerValue(Branch->TrueArg)
					<< TEXT(" : ") << LowerValue(Branch->FalseArg);
			}
		}
		else
		{
			Printer << EndOfStatement;
			Printer << TEXT("if (") << LowerValue(Branch->ConditionArg) << TEXT(")") << NewLine << OpenBrace;
			Printer << LowerBlock(Branch->TrueBlock[CurrentStage]);
			Printer << LocalIdentifier[Branch] << " = " << LowerValue(Branch->TrueArg) << EndOfStatement;
			Printer << CloseBrace << NewLine;
			Printer << TEXT("else") << NewLine << OpenBrace;
			Printer << LowerBlock(Branch->FalseBlock[CurrentStage]);
			Printer << LocalIdentifier[Branch] << " = " << LowerValue(Branch->FalseArg) << EndOfStatement;
			Printer << CloseBrace;
		}
	}
			
	void LowerSubscript(const MIR::FSubscript* Subscript)
	{
		const MIR::FPrimitiveType* ArgArithmeticType = Subscript->Arg->Type->AsVector();

		if (ArgArithmeticType && ArgArithmeticType->ScalarKind == MIR::EScalarKind::ScalarKind_LWC)
		{
			const TCHAR* LwcComponentsStr[] = { TEXT("WSGetX("), TEXT("WSGetY("), TEXT("WSGetZ("), TEXT("WSGetW(") };
			check(Subscript->Index <= ArgArithmeticType->NumComponents());

			Printer << LwcComponentsStr[Subscript->Index] << LowerValue(Subscript->Arg) << TEXT(")");
		}
		else
		{
			LowerValue(Subscript->Arg);

			if (ArgArithmeticType)
			{
				const TCHAR* ComponentsStr[] = { TEXT(".x"), TEXT(".y"), TEXT(".z"), TEXT(".w") };
				check(Subscript->Index <= ArgArithmeticType->NumComponents());

				Printer << ComponentsStr[Subscript->Index];
			}
		}
	}

	void LowerScalar(const MIR::FScalar* Scalar)
	{
		const MIR::EScalarKind ScalarKind = Scalar->Type->AsPrimitive()->ScalarKind;
		const MIR::EScalarKind ArgScalarKind = Scalar->Arg->Type->AsPrimitive()->ScalarKind;

		if (ArgScalarKind == MIR::ScalarKind_LWC)
		{
			// Cast from LWC
			if (ScalarKind == MIR::ScalarKind_Bool)
			{
				// Cast to bool requires a comparison with zero, outside the WSDemote
				Printer << "(WSDemote(" << LowerValue(Scalar->Arg) << ") != 0)";
			}
			else if (ScalarKind != MIR::ScalarKind_Float)
			{
				// Cast to non-float (integer) requires a cast to the type, outside the WSDemote
				Printer << LowerType(Scalar->Type) << "(WSDemote(" << LowerValue(Scalar->Arg) << "))";
			}
			else
			{
				// Cast to float
				Printer << "WSDemote(" << LowerValue(Scalar->Arg) << ")";
			}
		}
		else if (ScalarKind == MIR::ScalarKind_LWC)
		{
			// Cast to LWC
			if (ArgScalarKind == MIR::ScalarKind_Bool)
			{
				// Cast from bool requires a select between 1.0f and 0.0f, inside the WSPromote
				Printer << "WSPromote(" << LowerValue(Scalar->Arg) << " ? 1.0f : 0.0f)";
			}
			else if (ArgScalarKind != MIR::ScalarKind_Float)
			{
				// Cast from non-float (integer) requires a cast to float, inside the WSPromote
				Printer << "WSPromote(float(" << LowerValue(Scalar->Arg) << "))";
			}
			else
			{
				// Cast from float
				Printer << "WSPromote(" << LowerValue(Scalar->Arg) << ")";
			}
		}
		else
		{
			// Cast between intrinsic types
			if (ScalarKind == MIR::ScalarKind_Bool)
			{
				// Cast to bool requires a comparison with zero
				Printer << "(" << LowerValue(Scalar->Arg) << " != 0)";
			}
			else if (ArgScalarKind == MIR::ScalarKind_Bool)
			{
				// Cast from bool requires a select between 1 and 0
				Printer << LowerType(Scalar->Type) << "(" << LowerValue(Scalar->Arg) << " ? 1 : 0)";
			}
			else
			{
				// Cast between arithmetic types
				Printer << LowerType(Scalar->Type) << "(" << LowerValue(Scalar->Arg) << ")";
			}
		}
	}

	void LowerStandardTextureRead(const MIR::FTextureRead* TextureRead)
	{
		switch (TextureRead->TextureObject->Type->AsObject()->ObjectKind)
		{
			case MIR::ObjectKind_Texture2D: Printer << TEXT("Texture2D"); break;
			default: UE_MIR_UNREACHABLE();
		}

		switch (TextureRead->Mode)
		{
			case MIR::ETextureReadMode::GatherRed: Printer << TEXT("GatherRed"); break;
			case MIR::ETextureReadMode::GatherGreen: Printer << TEXT("GatherGreen"); break;
			case MIR::ETextureReadMode::GatherBlue: Printer << TEXT("GatherBlue"); break;
			case MIR::ETextureReadMode::GatherAlpha: Printer << TEXT("GatherAlpha"); break;
			case MIR::ETextureReadMode::MipAuto: Printer << TEXT("Sample"); break;
			case MIR::ETextureReadMode::MipLevel: Printer << TEXT("SampleLevel"); break;
			case MIR::ETextureReadMode::MipBias: Printer << TEXT("SampleBias"); break;
			case MIR::ETextureReadMode::Derivatives: Printer << TEXT("SampleGrad"); break;
			default: UE_MIR_UNREACHABLE();
		}

		Printer << BeginArgs
				<< ListSeparator << LowerValue(TextureRead->TextureObject)
				<< ListSeparator << LowerTextureSamplerReference(TextureRead->TextureObject, TextureRead->SamplerSourceMode)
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

	void LowerVirtualTextureRead(const MIR::FTextureRead* TextureRead)
	{
		checkf(
			TextureRead->TextureObject->Type->AsObject()->ObjectKind == MIR::ObjectKind_Texture2D,
			TEXT("Texture object type must be a 2D texture for virtual texture sampling in new material translator")
		);

		checkf(TextureRead->VTPageTable, TEXT("Missing page table for virtual texture read instruction"));
		const MIR::FVTPageTableRead* VTPageTableResult = TextureRead->VTPageTable->As<MIR::FVTPageTableRead>();

		const MIR::FTextureObject* TextureObject = TextureRead->TextureObject->As<MIR::FTextureObject>();

		const int32 VirtualTextureIndex = TextureObject->Analysis_UniformParameterIndex;
		//const int32 VTStackIndex = VTPageTableResult->VTStackIndex;
		const int32 VTLayerIndex = VTPageTableResult->VTLayerIndex;

		// Sampling function
		Printer << TEXT("TextureVirtualSample");

		// Sampling function argument list
		FString SamplerExpression;
		if (TextureRead->SamplerSourceMode != SSM_FromTextureAsset)
		{
			// VT doesn't care if the shared sampler is wrap or clamp. It only cares if it is aniso or not.
			// The wrap/clamp/mirror operation is handled in the shader explicitly.
			const TCHAR* SharedSamplerName = TextureRead->bUseAnisoSampler ? TEXT("View.SharedBilinearAnisoClampedSampler") : TEXT("View.SharedBilinearClampedSampler");
			SamplerExpression = FString::Printf(TEXT("GetMaterialSharedSampler(Material.VirtualTexturePhysical_%dSampler, %s)"), VirtualTextureIndex, SharedSamplerName);
		}
		else
		{
			SamplerExpression = FString::Printf(TEXT("Material.VirtualTexturePhysical_%dSampler"), VirtualTextureIndex);
		}

		// VT page information
		FString VTPageTableResultExpression;
		FString VTPackedUniformName;

		VTPackedUniformName = FString::Printf(TEXT("Material.VTPackedUniform[%d]"), VirtualTextureIndex);

		// 'Texture name/sampler', 'PageTableResult', 'LayerIndex', 'PackedUniform'
		Printer
			<< BeginArgs
			<< ListSeparator << LowerValue(TextureRead->TextureObject)
			<< ListSeparator << SamplerExpression
			<< ListSeparator << LowerValue(TextureRead->VTPageTable)
			<< ListSeparator << VTLayerIndex
			<< ListSeparator << TEXT("VTUniform_Unpack(") << VTPackedUniformName << TEXT(")")
			<< EndArgs
			;
	}

	void LowerTextureRead(const MIR::FTextureRead* TextureRead)
	{
		bool bSamplerNeedsBrackets = false;
		LowerSamplerType(TextureRead->SamplerType, bSamplerNeedsBrackets);
		if (bSamplerNeedsBrackets)
		{
			Printer << TEXT("(");
		}

		if (IsVirtualSamplerType(TextureRead->SamplerType))
		{
			LowerVirtualTextureRead(TextureRead);
		}
		else
		{
			LowerStandardTextureRead(TextureRead);
		}

		if (bSamplerNeedsBrackets)
		{
			Printer << TEXT(")");
		}
	}

	void LowerVTPageTableRead(const MIR::FVTPageTableRead* VTPageTableRead)
	{
		using namespace UE::MaterialTranslatorUtils;

		const TCHAR* VTPageTableReadFunctionName = TEXT("TextureLoadVirtualPageTable");

		const bool bHasDerivativeTexCoords = VTPageTableRead->TexCoordDdx != nullptr && VTPageTableRead->TexCoordDdy != nullptr;

		if (bHasDerivativeTexCoords)
		{
			Printer
				<< VTPageTableReadFunctionName << TEXT("Grad")
				<< BeginArgs
				<< ListSeparator << FString::Printf(TEXT("VIRTUALTEXTURE_PAGETABLE_%d"), VTPageTableRead->VTStackIndex)
				<< ListSeparator << FString::Printf(TEXT("VTPageTableUniform_Unpack(VIRTUALTEXTURE_PAGETABLE_UNIFORM_%d)"), VTPageTableRead->VTStackIndex)
				<< ListSeparator << LowerValue(VTPageTableRead->TexCoord)
				<< ListSeparator << GetVTAddressMode(VTPageTableRead->AddressU)
				<< ListSeparator << GetVTAddressMode(VTPageTableRead->AddressV)
				<< ListSeparator << LowerValue(VTPageTableRead->TexCoordDdx)
				<< ListSeparator << LowerValue(VTPageTableRead->TexCoordDdy)
				;
		}
		else
		{
			constexpr float MipBias = 0.0f;
			Printer
				<< VTPageTableReadFunctionName
				<< BeginArgs
				<< ListSeparator << FString::Printf(TEXT("VIRTUALTEXTURE_PAGETABLE_%d"), VTPageTableRead->VTStackIndex)
				<< ListSeparator << FString::Printf(TEXT("VTPageTableUniform_Unpack(VIRTUALTEXTURE_PAGETABLE_UNIFORM_%d)"), VTPageTableRead->VTStackIndex)
				<< ListSeparator << LowerValue(VTPageTableRead->TexCoord)
				<< ListSeparator << GetVTAddressMode(VTPageTableRead->AddressU)
				<< ListSeparator << GetVTAddressMode(VTPageTableRead->AddressV)
				<< ListSeparator << MipBias
				;
		}

		Printer << ListSeparator << TEXT("Parameters.SvPosition.xy");

		// VT feedback
		const bool bGenerateFeedback = VTPageTableRead->VTFeedbackRequestIndex != INDEX_NONE;

		if (bGenerateFeedback)
		{
			Printer
				<< ListSeparator << VTPageTableRead->VTFeedbackRequestIndex << TEXT("u + LIGHTMAP_VT_ENABLED")
				<< ListSeparator << TEXT("Parameters.VirtualTextureFeedback")
				;
		}

		Printer << EndArgs;
	}

	void LowerSamplerType(EMaterialSamplerType SamplerType, bool& bOutSamplerNeedsBrackets)
	{
		switch (SamplerType)
		{
			case SAMPLERTYPE_External:
				Printer << TEXT("ProcessMaterialExternalTextureLookup");
				break;

			case SAMPLERTYPE_Color:
				Printer << TEXT("ProcessMaterialColorTextureLookup");
				break;
			case SAMPLERTYPE_VirtualColor:
				// has a mobile specific workaround
				Printer << TEXT("ProcessMaterialVirtualColorTextureLookup");
				break;

			case SAMPLERTYPE_LinearColor:
			case SAMPLERTYPE_VirtualLinearColor:
				Printer << TEXT("ProcessMaterialLinearColorTextureLookup");
				break;

			case SAMPLERTYPE_Alpha:
			case SAMPLERTYPE_VirtualAlpha:
			case SAMPLERTYPE_DistanceFieldFont:
				Printer << TEXT("ProcessMaterialAlphaTextureLookup");
				break;

			case SAMPLERTYPE_Grayscale:
			case SAMPLERTYPE_VirtualGrayscale:
				Printer << TEXT("ProcessMaterialGreyscaleTextureLookup");
				break;

			case SAMPLERTYPE_LinearGrayscale:
			case SAMPLERTYPE_VirtualLinearGrayscale:
				Printer <<TEXT("ProcessMaterialLinearGreyscaleTextureLookup");
				break;

			case SAMPLERTYPE_Normal:
			case SAMPLERTYPE_VirtualNormal:
				// Normal maps need to be unpacked in the pixel shader.
				Printer << TEXT("UnpackNormalMap");
				break;

			case SAMPLERTYPE_Masks:
			case SAMPLERTYPE_VirtualMasks:
			case SAMPLERTYPE_Data:
				bOutSamplerNeedsBrackets = false;
				break;

			default:
				UE_MIR_UNREACHABLE();
		}

		bOutSamplerNeedsBrackets = true;
	}

	ENoOp LowerTextureSamplerReference(MIR::FValue* TextureValue, ESamplerSourceMode SamplerSource)
	{
		if (SamplerSource != SSM_FromTextureAsset)
		{
			Printer << "GetMaterialSharedSampler(";
		}
		
		Printer << LowerValue(TextureValue) << TEXT("Sampler");
		
		if (SamplerSource == SSM_Wrap_WorldGroupSettings)
		{
			Printer << ", View.MaterialTextureBilinearWrapedSampler)";
		}
		else if (SamplerSource == SSM_Clamp_WorldGroupSettings)
		{
			Printer << ", View.MaterialTextureBilinearClampedSampler)";
		}
		else
		{
			// SSM_TerrainWeightmapGroupSettings unsupported yet
			check(SamplerSource == SSM_FromTextureAsset);
		}

		return NoOp;
	}

	ENoOp LowerTextureReference(EMaterialValueType TextureType, int32 TextureParameterIndex)
	{
		Printer << TEXT("Material.");

		switch (TextureType)
		{
			case MCT_Texture2D: Printer << TEXT("Texture2D_"); break;
			case MCT_TextureVirtual: Printer << TEXT("VirtualTexturePhysical_"); break;
			default: UE_MIR_UNREACHABLE();
		}

		Printer << TextureParameterIndex;

		return NoOp;
	}
	
	void LowerStageSwitch(const MIR::FStageSwitch* StageSwitch)
	{
		LowerValue(StageSwitch->Args[CurrentStage]);
	}

	void LowerHardwarePartialDerivative(const MIR::FHardwarePartialDerivative* StageSwitch)
	{
		if (StageSwitch->Arg->Type->IsLWC())
		{
			// Expression emitter assumes these to be LWC for analytic derivative evaluation, so we promote them on load
			Printer << (StageSwitch->Axis == MIR::EDerivativeAxis::X ? "WSPromote(WSDdxDemote(" : "WSPromote(WSDdyDemote(") << LowerValue(StageSwitch->Arg) << "))";
		}
		else
		{
			Printer << (StageSwitch->Axis == MIR::EDerivativeAxis::X ? "ddx(" : "ddy(") << LowerValue(StageSwitch->Arg) << ")";
		}
	}

	/* Finalization */

	void GenerateTemplateStringParameters(TMap<FString, FString>& Params)
	{
		const FMaterialIRModule::FStatistics ModuleStatistics = Module->GetStatistics();

		auto SetParamInt = [&] (const TCHAR* InParamName, int32 InValue)
		{
			Params.Add(InParamName, FString::Printf(TEXT("%d"), InValue));
		};
		
		auto SetParamReturnFloat = [&] (const TCHAR* InParamName, float InValue)
		{
			Params.Add(InParamName, FString::Printf(TEXT(TAB "return %.5f"), InValue));
		};

		Params.Add(TEXT("pixel_material_inputs"), MoveTemp(PixelAttributesHLSL));

		// "Normal" is treated in a special way because the rest of the attributes may lead back to reading it.
		// Therefore, in the way MaterialTemplate.ush is structured, it needs to be evaluated before other attributes.
		Params.Add(TEXT("calc_pixel_material_inputs_analytic_derivatives_normal"), EvaluateNormalMaterialAttributeHLSL[MIR::Stage_Compute]);
		Params.Add(TEXT("calc_pixel_material_inputs_normal"), EvaluateNormalMaterialAttributeHLSL[MIR::Stage_Pixel]);

		// Then the other other attributes.
		Params.Add(TEXT("calc_pixel_material_inputs_analytic_derivatives_other_inputs"), EvaluateOtherMaterialAttributesHLSL[MIR::Stage_Compute]);
		Params.Add(TEXT("calc_pixel_material_inputs_other_inputs"), EvaluateOtherMaterialAttributesHLSL[MIR::Stage_Pixel]);
		
		// MaterialAttributes
		TArray<FGuid> OrderedVisibleAttributes = FMaterialAttributeDefinitionMap::GetOrderedVisibleAttributeList();
		
		FString MaterialDeclarations;
		MaterialDeclarations.Appendf(TEXT("struct FMaterialAttributes\n{\n"));
		for (const FGuid& AttributeID : OrderedVisibleAttributes)
		{
			const FString& PropertyName = FMaterialAttributeDefinitionMap::GetAttributeName(AttributeID);
			const EMaterialValueType PropertyType = FMaterialAttributeDefinitionMap::GetValueType(AttributeID);
			MaterialDeclarations.Appendf(TEXT(TAB "%s %s;\n"), GetHLSLTypeString(PropertyType), *PropertyName);
		}
		MaterialDeclarations.Appendf(TEXT("};"));
		Params.Add(TEXT("material_declarations"), MoveTemp(MaterialDeclarations));
		
		SetParamInt(TEXT("num_material_texcoords_vertex"), ModuleStatistics.NumVertexTexCoords);
		SetParamInt(TEXT("num_material_texcoords"), ModuleStatistics.NumPixelTexCoords);
		SetParamInt(TEXT("num_custom_vertex_interpolators"), 0);
		SetParamInt(TEXT("num_tex_coord_interpolators"), ModuleStatistics.NumPixelTexCoords);

		FString GetMaterialCustomizedUVS;
		for (int32 CustomUVIndex = 0; CustomUVIndex < ModuleStatistics.NumPixelTexCoords; CustomUVIndex++)
		{
			const FString AttributeName = FMaterialAttributeDefinitionMap::GetAttributeName((EMaterialProperty)(MP_CustomizedUVs0 + CustomUVIndex));
			GetMaterialCustomizedUVS.Appendf(TEXT(TAB "OutTexCoords[%u] = Parameters.MaterialAttributes.%s;\n"), CustomUVIndex, *AttributeName);
		}
		Params.Add(TEXT("get_material_customized_u_vs"), MoveTemp(GetMaterialCustomizedUVS));

		SetParamReturnFloat(TEXT("get_material_emissive_for_cs"), 0.f);
		SetParamReturnFloat(TEXT("get_material_translucency_directional_lighting_intensity"), Material->GetTranslucencyDirectionalLightingIntensity());
		SetParamReturnFloat(TEXT("get_material_translucent_shadow_density_scale"), Material->GetTranslucentShadowDensityScale());
		SetParamReturnFloat(TEXT("get_material_translucent_self_shadow_density_scale"), Material->GetTranslucentSelfShadowDensityScale());
		SetParamReturnFloat(TEXT("get_material_translucent_self_shadow_second_density_scale"), Material->GetTranslucentSelfShadowSecondDensityScale());
		SetParamReturnFloat(TEXT("get_material_translucent_self_shadow_second_opacity"), Material->GetTranslucentSelfShadowSecondOpacity());
		SetParamReturnFloat(TEXT("get_material_translucent_backscattering_exponent"), Material->GetTranslucentBackscatteringExponent());

		FLinearColor Extinction = Material->GetTranslucentMultipleScatteringExtinction();
		Params.Add(TEXT("get_material_translucent_multiple_scattering_extinction"), FString::Printf(TEXT(TAB "return MaterialFloat3(%.5f, %.5f, %.5f)"), Extinction.R, Extinction.G, Extinction.B));

		SetParamReturnFloat(TEXT("get_material_opacity_mask_clip_value"), Material->GetOpacityMaskClipValue());

		Params.Add(TEXT("get_material_world_position_offset_raw"), WorldPositionOffsetHLSL);
		Params.Add(TEXT("get_material_previous_world_position_offset_raw"), WorldPositionOffsetHLSL);
	
		FString EvaluateMaterialDeclaration;
		EvaluateMaterialDeclaration.Append(TEXT("void EvaluateVertexMaterialAttributes(in out FMaterialVertexParameters Parameters)\n{\n"));
		for (int32 CustomUVIndex = 0; CustomUVIndex < ModuleStatistics.NumPixelTexCoords; CustomUVIndex++)
		{
			EvaluateMaterialDeclaration.Appendf(TEXT(TAB "Parameters.MaterialAttributes.CustomizedUV%d = Parameters.TexCoords[%d].xy;\n"), CustomUVIndex, CustomUVIndex);
		}
		EvaluateMaterialDeclaration.Append(TEXT("\n}\n"));
		Params.Add(TEXT("evaluate_material_attributes"), MoveTemp(EvaluateMaterialDeclaration));

		FString UniformMaterialExpressions;
		if (Substrate::IsSubstrateEnabled())
		{
			// Adde default Substrate functions
			UniformMaterialExpressions.Append(
				TEXT("// Substrate: HiddenMaterialAssetConversion\n")
				TEXT("#if TEMPLATE_USES_SUBSTRATE\n")
				TEXT("void FSubstratePixelHeader::PreUpdateAllBSDFWithBottomUpOperatorVisit(float3 V) {}\n")
				TEXT("void FSubstratePixelHeader::UpdateAllBSDFsOperatorCoverageTransmittance(FSubstrateIntegrationSettings Settings, float3 V)\n")
				TEXT("{\n")
				TEXT("#if SUBSTRATE_COMPILER_SUPPORTS_STRUCT_FORWARD_DECLARATION\n")
				TEXT("\tSubstrateTree.UpdateSingleBSDFOperatorCoverageTransmittance(this, 0, Settings, V);\n")
				TEXT("#else\n")
				TEXT("\tUpdateSingleBSDFOperatorCoverageTransmittance(SubstrateTree, this, 0, Settings, V);\n")
				TEXT("#endif\n")
				TEXT("}\n")
				TEXT("void FSubstratePixelHeader::UpdateAllOperatorsCoverageTransmittance() {}\n")
				TEXT("void FSubstratePixelHeader::UpdateAllBSDFWithBottomUpOperatorVisit() {}\n")
				TEXT("#endif // TEMPLATE_USES_SUBSTRATE\n")
				TEXT("\n")
			);
		}
		Params.Add(TEXT("uniform_material_expressions"), MoveTemp(UniformMaterialExpressions));
	}
	
	ENoOp LowerType(const MIR::FType* Type)
	{
		if (const MIR::FPrimitiveType* ArithmeticType = Type->AsPrimitive())
		{
			if (ArithmeticType->ScalarKind == MIR::ScalarKind_LWC)
			{
				if (ArithmeticType->NumRows == 1)
				{
					Printer << TEXT("FWSScalar");
				}
				else if (ArithmeticType->NumColumns == 1)
				{
					Printer << TEXT("FWSVector") << ArithmeticType->NumRows;
				}
				else if (ArithmeticType->bIsLWCInverseMatrix)
				{
					Printer << TEXT("FWSInverseMatrix");
				}
				else
				{
					Printer << TEXT("FWSMatrix");
				}
			}
			else
			{
				switch (ArithmeticType->ScalarKind)
				{
					case MIR::ScalarKind_Bool:	Printer << TEXT("bool"); break;
					case MIR::ScalarKind_Int: 	Printer << TEXT("int"); break;
					case MIR::ScalarKind_Float:	Printer << TEXT("MaterialFloat"); break;
				}

				if (ArithmeticType->NumRows > 1)
				{
					Printer << ArithmeticType->NumRows;
				}
			
				if (ArithmeticType->NumColumns > 1)
				{
					Printer << TEXT("x") << ArithmeticType->NumColumns;
				}
			}
		}
		else if (const MIR::FObjectType* ObjectType = Type->AsObject())
		{
			switch (ObjectType->ObjectKind)
			{
				case MIR::ObjectKind_SubstrateData: Printer << TEXT("FSubstrateData"); break;
				case MIR::ObjectKind_VTPageTableResult: Printer << TEXT("VTPageTableResult"); break;
				default: UE_MIR_UNREACHABLE(); break;
			}
		}
		else
		{
			UE_MIR_UNREACHABLE();
		}

		return NoOp;
	}
	
	void GetShaderCompilerEnvironment(FShaderCompilerEnvironment& OutEnvironment)
	{
		const FMaterialCompilationOutput& CompilationOutput = Module->GetCompilationOutput();
		EShaderPlatform ShaderPlatform = Module->GetShaderPlatform();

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
		OutEnvironment.SetDefineAndCompileArgument(TEXT("USES_WORLD_POSITION_OFFSET"), (bool)CompilationOutput.bUsesWorldPositionOffset);
		OutEnvironment.SetDefineAndCompileArgument(TEXT("USES_DISPLACEMENT"), false);
		OutEnvironment.SetDefine(TEXT("USES_EMISSIVE_COLOR"), false);
		OutEnvironment.SetDefine(TEXT("USES_DISTORTION"), Material->IsDistorted());
		OutEnvironment.SetDefine(TEXT("MATERIAL_ENABLE_TRANSLUCENCY_FOGGING"), Material->ShouldApplyFogging());
		OutEnvironment.SetDefine(TEXT("MATERIAL_ENABLE_TRANSLUCENCY_CLOUD_FOGGING"), Material->ShouldApplyCloudFogging());
		OutEnvironment.SetDefine(TEXT("MATERIAL_IS_SKY"), Material->IsSky());
		OutEnvironment.SetDefine(TEXT("MATERIAL_COMPUTE_FOG_PER_PIXEL"), Material->ComputeFogPerPixel());
		OutEnvironment.SetDefine(TEXT("MATERIAL_FULLY_ROUGH"), false);
		OutEnvironment.SetDefine(TEXT("MATERIAL_USES_ANISOTROPY"), false);
		OutEnvironment.SetDefine(TEXT("MATERIAL_NEURAL_POST_PROCESS"), (CompilationOutput.bUsedWithNeuralNetworks || Material->IsUsedWithNeuralNetworks()) && Material->IsPostProcessMaterial());
		OutEnvironment.SetDefine(TEXT("NUM_VIRTUALTEXTURE_SAMPLES"), CompilationOutput.UniformExpressionSet.GetVTStacks().Num());
		OutEnvironment.SetDefine(TEXT("NUM_VIRTUALTEXTURE_FEEDBACK_REQUESTS"), CompilationOutput.NumVirtualTextureFeedbackRequests);
		OutEnvironment.SetDefine(TEXT("MATERIAL_VIRTUALTEXTURE_FEEDBACK"), CompilationOutput.NumVirtualTextureFeedbackRequests > 0);
		OutEnvironment.SetDefine(TEXT("IS_MATERIAL_SHADER"), true);
		OutEnvironment.SetDefine(TEXT("VIRTUAL_TEXTURE_OUTPUT"), CompilationOutput.bHasRuntimeVirtualTextureOutputNode != 0);

		// Set all defines that are defined by the module.
		// Any conditional exemption via material properties, such as 'Material->IsUsedWithInstancedStaticMeshes()', are handled during the material IR analysis.
		for (const FName& EnvironmentDefine : Module->GetEnvironmentDefines())
		{
			OutEnvironment.SetDefine(EnvironmentDefine, true);
		}

		FMaterialShadingModelField ShadingModels = Material->GetShadingModels();
		ensure(ShadingModels.IsValid());

		int32 NumActiveShadingModels = 0;
		if (ShadingModels.IsLit())
		{
			// This is to have platforms use the simple single layer water shading similar to mobile: no dynamic lights, only sun and sky, no distortion, no colored transmittance on background, no custom depth read.
			const bool bSingleLayerWaterUsesSimpleShading = FDataDrivenShaderPlatformInfo::GetWaterUsesSimpleForwardShading(ShaderPlatform) && IsForwardShadingEnabled(ShaderPlatform);

			for (int32 i = 0; i < MSM_NUM; ++i)
			{
				EMaterialShadingModel Model = (EMaterialShadingModel)i;
				if (Model == MSM_Strata || !ShadingModels.HasShadingModel(Model))
				{
					continue;
				}

				if (Model == MSM_SingleLayerWater && !FDataDrivenShaderPlatformInfo::GetRequiresDisableForwardLocalLights(ShaderPlatform))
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
			UE_LOG(LogMaterial, Warning, TEXT("Unknown material shading model(s). Setting to MSM_DefaultLit"));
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
					UE_LOG(LogMaterial, Fatal, TEXT("Only a single UMaterialExpressionVolumetricAdvancedMaterialOutput node is supported."));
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

		const bool bIsSubstrate = Substrate::IsSubstrateEnabled();

		OutEnvironment.SetDefine(TEXT("MATERIAL_IS_SUBSTRATE"), bIsSubstrate);
		OutEnvironment.SetDefine(TEXT("DUAL_SOURCE_COLOR_BLENDING_ENABLED"), false);
		OutEnvironment.SetDefine(TEXT("TEXTURE_SAMPLE_DEBUG"), false);

		if (bIsSubstrate)
		{
			OutEnvironment.SetDefine(TEXT("SUBSTRATE_USE_FULLYSIMPLIFIED_MATERIAL"), false);
			OutEnvironment.SetDefine(TEXT("SUBSTRATE_CLAMPED_CLOSURE_COUNT"), 1);
		}

		for (int32 VTStackIndex = 0; VTStackIndex < CompilationOutput.UniformExpressionSet.GetVTStacks().Num(); ++VTStackIndex)
		{
			const FMaterialVirtualTextureStack& VTStack = CompilationOutput.UniformExpressionSet.GetVTStack(VTStackIndex);

			// Setup page table defines to map each VT stack to either 1 or 2 page table textures, depending on how many layers it uses
			FString PageTableValue = FString::Printf(TEXT("Material.VirtualTexturePageTable0_%d"), VTStackIndex);
			OutEnvironment.SetDefine(*FString::Printf(TEXT("VIRTUALTEXTURE_PAGETABLE_%d"), VTStackIndex), *PageTableValue);

			// Setup page table uniform defines.
			FString PageTableUniformValue = FString::Printf(TEXT("Material.VTPackedPageTableUniform[%d*2], Material.VTPackedPageTableUniform[%d*2+1]"), VTStackIndex, VTStackIndex);
			OutEnvironment.SetDefine(*FString::Printf(TEXT("VIRTUALTEXTURE_PAGETABLE_UNIFORM_%d"), VTStackIndex), *PageTableUniformValue);
		}
	}
};

void FMaterialIRToHLSLTranslation::Run(TMap<FString, FString>& OutParameters, FShaderCompilerEnvironment& OutEnvironment)
{
	OutParameters.Empty();

	FTranslator Translator{ *this };
	Translator.GeneratePixelAttributesHLSL();
	Translator.GenerateVertexStageHLSL();
	Translator.GenerateOtherStageHLSL(MIR::Stage_Pixel);
	Translator.GenerateOtherStageHLSL(MIR::Stage_Compute);
	Translator.GenerateTemplateStringParameters(OutParameters);
	Translator.GetShaderCompilerEnvironment(OutEnvironment);
}

#undef TAB
#endif // #if WITH_EDITOR
