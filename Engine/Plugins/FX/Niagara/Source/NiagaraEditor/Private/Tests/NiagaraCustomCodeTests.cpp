// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/AllOf.h"
#include "AssetOperations/NiagaraCodeModuleAssetOperations.h"
#include "CustomCode/NiagaraCustomCodeCompiler.h"
#include "NiagaraActions.h"
#include "NiagaraNodeCustomHlsl.h"
#include "NiagaraNodeCustomUsl.h"
#include "EdGraphSchema_Niagara.h"
#include "Editor.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/LogSuppressionInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraDataInterfaceArrayFloat.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraNodeParameterMapSet.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraEditorCommon.h"
#include "NiagaraEditorSettings.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraGraph.h"
#include "NiagaraHlslTranslator.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraShared.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace UE::Niagara::CustomCode::Tests
{

static FNiagaraFunctionSignature MakeSignature()
{
	FNiagaraFunctionSignature Signature;
	Signature.Name = TEXT("CustomCodeTest");
	Signature.Inputs.Emplace(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Scale"));
	Signature.Inputs.Emplace(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Pos"));
	Signature.Inputs.Emplace(FNiagaraTypeDefinition::GetIntDef(), TEXT("Count"));
	Signature.Inputs.Emplace(FNiagaraTypeDefinition::GetBoolDef(), TEXT("bFlag"));
	Signature.Inputs.Emplace(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), TEXT("Curve"));
	Signature.Inputs.Emplace(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayFloat::StaticClass()), TEXT("Values"));
	Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetVec3Def(), TEXT("OutPos"));
	Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetFloatDef(), TEXT("OutValue"));
	return Signature;
}

struct FCompileCase
{
	const TCHAR* Description;
	const TCHAR* Code;
	// A substring the generated hlsl must contain when the code compiles, or the error must contain when it does not.
	const TCHAR* Expected;
};

// Every accepted case assigns both outputs, so that the unassigned output check does not mask what is being tested.
static const FCompileCase AcceptedCases[] =
{
	{ TEXT("complement keeps the pin a token of its own"), TEXT("OutPos = Pos; OutValue = ~Count;"), TEXT("(~ Count)") },
	{ TEXT("arithmetic with scalar broadcast"), TEXT("OutPos = Pos * Scale + 1.0; OutValue = Scale;"), TEXT("((Pos * ((float3)(Scale))) + ((float3)(1.0)))") },
	{ TEXT("int promotes to float"), TEXT("OutValue = Count * 0.5; OutPos = Pos;"), TEXT("((float)(Count)) * 0.5") },
	{ TEXT("locals are renamed"), TEXT("float3 p = Pos; p.z += 1.0; OutPos = p; OutValue = p.x;"), TEXT("float3 CCL_p = Pos;") },
	{ TEXT("swizzle write"), TEXT("float3 p = Pos; p.xz = float2(1.0, 2.0); OutPos = p; OutValue = 0.0;"), TEXT("CCL_p.xz = float2(1.0, 2.0);") },
	{ TEXT("swizzles compose"), TEXT("float3 p = Pos; p.zy.x = 3.0; OutPos = p; OutValue = 0.0;"), TEXT("CCL_p.z = 3.0;") },
	{ TEXT("rgba swizzle on an input"), TEXT("OutPos = Pos.bgr; OutValue = Pos.r;"), TEXT("(Pos).zyx") },
	{ TEXT("scalar swizzle broadcasts"), TEXT("OutPos = Scale.xxx; OutValue = Scale;"), TEXT("((float3)(Scale))") },
	{ TEXT("constructor from parts"), TEXT("OutPos = float3(Pos.xy, 1); OutValue = 0.0;"), TEXT("float3((Pos).xy, ((float)(1)))") },
	{ TEXT("if / else if / else"), TEXT("OutPos = Pos; if (Scale > 1.0) { OutValue = 1.0; } else if (bFlag) OutValue = 2.0; else { OutValue = 3.0; }"), TEXT("OutValue = (CCT_0 ? 1.0 : OutValue);") },
	{ TEXT("else if tests its condition under the else"), TEXT("OutPos = Pos; if (Scale > 1.0) { OutValue = 1.0; } else if (bFlag) OutValue = 2.0; else { OutValue = 3.0; }"), TEXT("bool CCT_3 = (CCT_1 && CCT_2);") },
	{ TEXT("nested if"), TEXT("OutPos = Pos; OutValue = 0.0; if (bFlag) { if (Count == 2) { OutValue = 1.0; } }"), TEXT("OutValue = (CCT_2 ? 1.0 : OutValue);") },
	{ TEXT("branch locals are written directly"), TEXT("OutPos = Pos; OutValue = 0.0; if (bFlag) { float t = 2.0; t += 1.0; OutValue = t; }"), TEXT("CCL_t = (CCL_t + 1.0);") },
	{ TEXT("else tests the condition from before the body"), TEXT("OutPos = Pos; bool b = bFlag; if (b) { b = false; OutValue = 1.0; } else { OutValue = 2.0; }"), TEXT("bool CCT_1 = (!CCT_0);") },
	{ TEXT("partial vector writes in a branch are selects"), TEXT("float3 p = Pos; if (bFlag) { p.z = 1.0; } OutPos = p; OutValue = 0.0;"), TEXT("CCL_p.z = (CCT_0 ? 1.0 : CCL_p.z);") },
	{ TEXT("scalar ternary"), TEXT("OutValue = bFlag ? 1.0 : 0.0; OutPos = Pos;"), TEXT("(bFlag ? 1.0 : 0.0)") },
	{ TEXT("vector ternary uses select"), TEXT("OutPos = Pos > 0.0 ? Pos : -Pos; OutValue = 0.0;"), TEXT("select(") },
	{ TEXT("builtins"), TEXT("OutPos = normalize(cross(Pos, float3(0, 0, 1))); OutValue = saturate(length(Pos)) + dot(Pos, Pos) + lerp(0.0, 1.0, Scale) + clamp(Count, 0, 4);"), TEXT("normalize(cross(Pos,") },
	{ TEXT("sign returns float"), TEXT("OutPos = sign(Pos); OutValue = abs(Scale);"), TEXT("((float3)sign(Pos))") },
	{ TEXT("vector bool reduce"), TEXT("OutPos = Pos; OutValue = any(Pos > 1.0) && all(isfinite(Pos)) ? 1.0 : 0.0;"), TEXT(".x || CCT_") },
	{ TEXT("compound assignment on an output"), TEXT("OutPos = Pos; OutPos *= 2.0; OutValue = 0.0;"), TEXT("OutPos = (OutPos * ((float3)(2.0)));") },
	{ TEXT("smallest int literal"), TEXT("OutPos = Pos; OutValue = -2147483648;"), TEXT("(-2147483647 - 1)") },
	{ TEXT("int bit math"), TEXT("int Bits = (Count << 2) | 1; Bits ^= 3; OutValue = Bits % 5; OutPos = Pos;"), TEXT("((Count << (2 & 31)) | 1)") },
	{ TEXT("auto"), TEXT("auto Twice = Pos * 2.0; OutPos = Twice; OutValue = 0.0;"), TEXT("float3 CCL_Twice") },
	{ TEXT("comments and empty statements"), TEXT("// line\n/* block */ OutPos = Pos;; OutValue = 1.0e-3;"), TEXT("1.0e-3") },
	{ TEXT("float literal forms"), TEXT("OutValue = .5 + 2. + 3f + 1.5f; OutPos = Pos;"), TEXT("0.5 + 2.0") },
	{ TEXT("pure data interface call in an expression"), TEXT("OutValue = Curve.SampleCurve(Scale) * 2.0; OutPos = Pos;"), TEXT("Curve.SampleCurve(Scale, CCT_0);") },
	{ TEXT("data interface call with no inputs"), TEXT("OutValue = Values.Length(); OutPos = Pos;"), TEXT("Values.Length(CCT_0);") },
	{ TEXT("pure data interface call inside an if"), TEXT("OutPos = Pos; OutValue = 0.0; if (bFlag) { OutValue = Values.Get(Count); }"), TEXT("Values.Get(Count, CCT_1);") },
	{ TEXT("impure data interface call"), TEXT("Values.SetArrayElem(false, 0, Scale); OutPos = Pos; OutValue = 0.0;"), TEXT("Values.SetArrayElem(false, 0, Scale);") },
	{ TEXT("output written through an argument"), TEXT("Values.Get(0, OutValue); OutPos = Pos;"), TEXT("OutValue = CCT_0;") },
	{ TEXT("output argument into a local swizzle"), TEXT("float3 p = Pos; Values.Get(Count, p.y); OutPos = p; OutValue = 0.0;"), TEXT("CCL_p.y = CCT_0;") },
	{ TEXT("multiple outputs through arguments"), TEXT("bool bValid; Values.RemoveLastElem(false, OutValue, bValid); OutPos = bValid ? Pos : Pos * 0.0;"), TEXT("Values.RemoveLastElem(false, CCT_0, CCT_1);") },
	{ TEXT("output argument inside an if is predicated"), TEXT("OutPos = Pos; OutValue = 0.0; if (bFlag) { Values.Get(Count, OutValue); }"), TEXT("OutValue = (CCT_0 ? CCT_1 : OutValue);") },
};

static const FCompileCase RejectedCases[] =
{
	{ TEXT("length of a scalar"), TEXT("OutPos = Pos; OutValue = length(Scale);"), TEXT("needs vector arguments") },
	{ TEXT("normalize of a scalar"), TEXT("OutPos = Pos; OutValue = normalize(Scale);"), TEXT("needs vector arguments") },
	{ TEXT("loops"), TEXT("for (int i = 0; i < 4; i += 1) { }"), TEXT("Loops are not supported") },
	{ TEXT("while"), TEXT("while (true) { }"), TEXT("Loops are not supported") },
	{ TEXT("return"), TEXT("return;"), TEXT("'return' is not supported") },
	{ TEXT("preprocessor"), TEXT("#include \"/Engine/Private/Common.ush\""), TEXT("Preprocessor directives") },
	{ TEXT("strings"), TEXT("OutValue = \"x\";"), TEXT("String and character literals") },
	{ TEXT("unknown function"), TEXT("OutValue = tex2D(0, 0);"), TEXT("Unknown function 'tex2D'") },
	{ TEXT("unknown identifier"), TEXT("OutValue = View.GameTime;"), TEXT("Unknown identifier 'View'") },
	{ TEXT("writing an input"), TEXT("Scale = 1.0;"), TEXT("read only") },
	{ TEXT("bool to float"), TEXT("OutValue = bFlag;"), TEXT("Cannot convert bool to float") },
	{ TEXT("vector truncation"), TEXT("OutValue = Pos;"), TEXT("Cannot convert float3 to float") },
	{ TEXT("mismatched vector sizes"), TEXT("OutPos = Pos + float2(1.0, 1.0);"), TEXT("mismatched vector sizes") },
	{ TEXT("vector if condition"), TEXT("if (Pos > 0.0) { OutValue = 1.0; }"), TEXT("must be a single bool") },
	{ TEXT("impure call inside an if"), TEXT("if (bFlag) { Values.SetArrayElem(false, 0, Scale); }"), TEXT("cannot be called inside an if, a ternary or on the right of && or ||. Call it unconditionally and choose what it writes in its arguments, e.g. Values.SetArrayElem(..., bCondition ? NewValue : OldValue).") },
	{ TEXT("impure call inside a ternary"), TEXT("bool bValid; OutValue = bFlag ? 1.0 : Values.RemoveLastElem(false, OutValue, bValid);"), TEXT("cannot be called inside an if") },
	{ TEXT("unknown data interface function"), TEXT("OutValue = Curve.Missing(1.0);"), TEXT("has no function 'Missing'. It has: SampleCurve(float X, out float Value).") },
	{ TEXT("wrong data interface argument count"), TEXT("OutValue = Curve.SampleCurve();"), TEXT("takes 1 input (float) followed by a variable for each of its 1 output (float), but was given 0 arguments") },
	{ TEXT("multiple outputs returned"), TEXT("OutValue = Values.RemoveLastElem(false);"), TEXT("followed by a variable for each of its 2 outputs") },
	{ TEXT("too many data interface arguments"), TEXT("float v; Values.Get(0, v, v);"), TEXT("but was given 3 arguments") },
	{ TEXT("output argument that is not a variable"), TEXT("Values.Get(0, Scale * 2.0);"), TEXT("argument 2 receives output 1 (float), so it must be a local or an output") },
	{ TEXT("output argument that is an input"), TEXT("Values.Get(0, Scale);"), TEXT("so it must be a local or an output") },
	{ TEXT("out at a call"), TEXT("float v; Values.Get(0, out v);"), TEXT("HLSL has no 'out' at a call") },
	{ TEXT("data interface used as a value"), TEXT("OutValue = Curve;"), TEXT("can only be used to call its functions") },
	{ TEXT("unassigned output"), TEXT("OutPos = Pos;"), TEXT("Output 'OutValue' is never assigned") },
	{ TEXT("unused expression"), TEXT("Pos + 1.0;"), TEXT("is not used") },
	{ TEXT("octal literal"), TEXT("OutValue = 010;"), TEXT("cannot start with 0") },
	{ TEXT("hex literal"), TEXT("OutValue = 0x10;"), TEXT("is not a valid number") },
	{ TEXT("int overflow"), TEXT("OutValue = 3000000000;"), TEXT("out of range for an int") },
	{ TEXT("int one past the largest"), TEXT("OutValue = 2147483648;"), TEXT("out of range for an int") },
	{ TEXT("assignment through unary plus"), TEXT("+OutValue = 1.0;"), TEXT("cannot be assigned to") },
	{ TEXT("float overflow"), TEXT("OutValue = 1e99;"), TEXT("out of range for a float") },
	{ TEXT("indexing"), TEXT("OutValue = Pos[0];"), TEXT("Indexing with [] is not supported") },
	{ TEXT("repeated swizzle write"), TEXT("float3 p = Pos; p.xx = float2(1.0, 2.0);"), TEXT("repeats a component") },
	{ TEXT("shadowing a pin"), TEXT("float Scale = 1.0;"), TEXT("already declared") },
	{ TEXT("increment"), TEXT("int i = 0; i++;"), TEXT("is not supported; use += 1") },
	{ TEXT("percent on floats"), TEXT("OutValue = Scale % 2.0;"), TEXT("use fmod() for floats") },
	{ TEXT("unterminated comment"), TEXT("/* never closed"), TEXT("Unterminated /* comment") },
	{ TEXT("missing semicolon"), TEXT("OutValue = 1.0 OutPos = Pos;"), TEXT("Expected ';'") },
	{ TEXT("unicode identifier"), TEXT("OutValue = \x00e9;"), TEXT("Unexpected character") },
	{ TEXT("comparisons bind tighter than bitwise operators"), TEXT("int b = Count & 1 == 1;"), TEXT("Operator '&' does not accept a mix") },
	{ TEXT("out arguments under a ternary"), TEXT("float v; OutValue = bFlag ? 0.0 : Values.Get(0, v);"), TEXT("cannot write its outputs into arguments inside a ternary") },
	{ TEXT("out arguments under &&"), TEXT("float v; bool b = bFlag && Values.Get(0, v) > 0.0;"), TEXT("cannot write its outputs into arguments inside a ternary") },
	{ TEXT("nested blocks"), TEXT("{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{ }}}}}}}}}}}}}}}}}}}}}}}}}}}}}}}}}}}}}}}}"), TEXT("Blocks are nested more than") },
};

static UNiagaraNodeOutput* FindOutputNode(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage)
{
	FVersionedNiagaraEmitterData* EmitterData = Emitter.GetLatestEmitterData();
	UNiagaraScriptSource* Source = EmitterData != nullptr ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
	return Source != nullptr ? Source->NodeGraph->FindOutputNode(Usage, FGuid()) : nullptr;
}

// The edit API's code module definition and graph, built unvalidated so modules whose code fails can be tested too.
using FModuleParameter = UE::Niagara::AssetOperations::FCodeModuleParameter;
using FModuleDefinition = UE::Niagara::AssetOperations::FCodeModuleDefinition;

static UNiagaraNodeCustomUsl* FindModuleCodeNode(const UNiagaraGraph& Graph)
{
	TArray<UNiagaraNodeCustomUsl*> CodeNodes;
	Graph.GetNodesOfClass(CodeNodes);
	return CodeNodes.Num() == 1 ? CodeNodes[0] : nullptr;
}

static UNiagaraScript* CreateCodeModule(const FModuleDefinition& Definition)
{
	UNiagaraScript* Script = NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
	Script->Usage = ENiagaraScriptUsage::Module;
	UNiagaraScriptSource* ScriptSource = NewObject<UNiagaraScriptSource>(Script, NAME_None, RF_Transactional);
	ScriptSource->NodeGraph = NewObject<UNiagaraGraph>(ScriptSource, NAME_None, RF_Transactional);
	Script->SetLatestSource(ScriptSource);
	UE::Niagara::AssetOperations::BuildCodeModuleGraph(*ScriptSource->NodeGraph, Definition);
	return Script;
}

static FModuleDefinition MakeEndToEndDefinition()
{
	FModuleDefinition Definition;
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Module.Scale")), TEXT("Scale") });
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Particles.Position")), TEXT("Pos") });
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.NormalizedAge")), TEXT("Age") });
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), TEXT("Module.Curve")), TEXT("Curve") });
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayFloat::StaticClass()), TEXT("Module.Values")), TEXT("Values") });
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayColor::StaticClass()), TEXT("Module.Colors")), TEXT("ColorArray") });
	Definition.Outputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Particles.Position")), TEXT("OutPos") });
	Definition.Outputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), TEXT("Particles.Color")), TEXT("OutColor") });
	Definition.Code = TEXT(
		"float c = Curve.SampleCurve(Age);\n"
		"float first = Values.Length() > 0 ? Values.Get(0) : 0.0;\n"
		"float3 p = Pos;\n"
		"if (c > 0.5)\n"
		"{\n"
		"	p.z += Scale * c;\n"
		"}\n"
		"else if (Age < 0.1)\n"
		"{\n"
		"	p.xy = p.yx;\n"
		"}\n"
		"else\n"
		"{\n"
		"	p = normalize(p + 1.0) * length(p);\n"
		"}\n"
		"OutPos = p;\n"
		"float4 tint;\n"
		"ColorArray.Get(1, tint);\n"
		"ColorArray.Get(0, OutColor);\n"
		"OutColor = OutColor * tint + float4(saturate(c), first, (p > 0.0 ? 1.0 : 0.0).x, 1.0);\n");
	return Definition;
}

// Calls every builtin, every operator class and both data interface call forms, so a backend that rejects any of them fails.
static FModuleDefinition MakeCoverageDefinition()
{
	FModuleDefinition Definition;
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.NormalizedAge")), TEXT("Age") });
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Particles.Velocity")), TEXT("Vel") });
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetIntDef(), TEXT("Particles.UniqueID")), TEXT("Id") });
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayFloat::StaticClass()), TEXT("Module.Values")), TEXT("Values") });
	Definition.Outputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Particles.Velocity")), TEXT("OutVel") });
	Definition.Outputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Mass")), TEXT("OutMass") });
	Definition.Outputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Particles.CodeFlag")), TEXT("OutFlag") });
	Definition.Code = TEXT(
		"float s = Age + 0.1;\n"
		"float3 v = Vel;\n"
		"float a = sin(s) + cos(s) + tan(s) + asin(s * 0.5) + acos(s * 0.5) + atan(s);\n"
		"a += sinh(s) + cosh(s) + tanh(s) + exp(s) + exp2(s) + log(s) + log2(s) + log10(s);\n"
		"a += sqrt(s) + rsqrt(s) + rcp(s) + ceil(s) + floor(s) + frac(s) + round(s) + trunc(s) + saturate(s);\n"
		"a += degrees(s) + radians(s) + abs(-s) + sign(s) + pow(s, 2.0) + fmod(s, 0.3) + atan2(s, 1.0) + step(0.5, s);\n"
		"a += min(s, 1.0) + max(s, 0.0) + clamp(s, 0.0, 1.0) + lerp(0.0, 1.0, s) + smoothstep(0.0, 1.0, s);\n"
		"a += length(v) + dot(v, v) + distance(v, float3(1.0, 2.0, 3.0));\n"
		"float3 n = normalize(v + 1.0) + cross(v, float3(0.0, 0.0, 1.0)) + abs(v) + min(v, 1.0) + lerp(v, -v, s);\n"
		"int i = Id;\n"
		"i = ((i << 2) | 1) ^ (i & 7);\n"
		"i += (i >> 1) % 3 - ~i;\n"
		"bool b = isnan(s) || isinf(s) || !isfinite(s);\n"
		"b = b || any(v > 100.0) || all(isfinite(v)) && i == 3;\n"
		"float3 picked = v > 0.0 ? v : -v;\n"
		"if (b)\n"
		"{\n"
		"	n.xz *= 0.5;\n"
		"}\n"
		"else if (i != 2)\n"
		"{\n"
		"	n.y = Values.Length() > 0 ? Values.Get(0) : a;\n"
		"	Values.Get(1, n.x);\n"
		"}\n"
		"else\n"
		"{\n"
		"	n = picked.zyx;\n"
		"}\n"
		"OutVel = n * (s > 0.5 ? 1.0 : 0.5);\n"
		"OutMass = a + i + ExecIndex();\n"
		"OutFlag = b;\n");
	return Definition;
}

static FModuleDefinition MakeMassDefinition()
{
	FModuleDefinition Definition;
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Module.Scale")), TEXT("Scale") });
	Definition.Outputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Mass")), TEXT("Mass") });
	Definition.Code = TEXT("Mass = Scale * 2.0;");
	return Definition;
}

static UNiagaraGraph* GetScriptGraph(const UNiagaraScript& Script)
{
	return CastChecked<UNiagaraScriptSource>(Script.GetLatestSource())->NodeGraph;
}

// Swaps a code module's body for an hlsl node with the same pins, wired the same way.
static UNiagaraNodeCustomHlsl* ReplaceWithRawCustomHlsl(UNiagaraGraph& Graph, const FString& Hlsl)
{
	UNiagaraNodeCustomUsl* CodeNode = FindModuleCodeNode(Graph);
	if (CodeNode == nullptr)
	{
		return nullptr;
	}
	FGraphNodeCreator<UNiagaraNodeCustomHlsl> NodeCreator(Graph);
	UNiagaraNodeCustomHlsl* RawNode = NodeCreator.CreateNode();
	RawNode->Signature = CodeNode->Signature;
	RawNode->ScriptUsage = CodeNode->ScriptUsage;
	NodeCreator.Finalize();
	RawNode->SetCustomHlsl(Hlsl);

	for (UEdGraphPin* CodePin : CodeNode->Pins)
	{
		UEdGraphPin* RawPin = RawNode->FindPin(CodePin->PinName, CodePin->Direction);
		if (RawPin != nullptr)
		{
			for (UEdGraphPin* LinkedPin : TArray<UEdGraphPin*>(CodePin->LinkedTo))
			{
				RawPin->MakeLinkTo(LinkedPin);
			}
		}
	}
	CodeNode->BreakAllNodeLinks();
	Graph.RemoveNode(CodeNode);
	Graph.NotifyGraphChanged();
	return RawNode;
}

struct FCompiledSystem
{
	TStrongObjectPtr<UNiagaraEmitter> Emitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	TArray<UNiagaraScript*> Scripts;
};

static FCompiledSystem CompileSystemWithModule(UNiagaraScript& Module, ENiagaraSimTarget SimTarget)
{
	FCompiledSystem Result;
	Result.Emitter.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
	FVersionedNiagaraEmitterData* EmitterData = Result.Emitter->GetLatestEmitterData();
	EmitterData->SimTarget = SimTarget;
	EmitterData->CalculateBoundsMode = ENiagaraEmitterCalculateBoundMode::Fixed;
	if (UNiagaraNodeOutput* UpdateOutput = FindOutputNode(*Result.Emitter, ENiagaraScriptUsage::ParticleUpdateScript))
	{
		FNiagaraStackGraphUtilities::AddScriptModuleToStack(&Module, *UpdateOutput);
	}
	Result.System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Result.Emitter.Get()));
	Result.System->RequestCompile(true);
	Result.System->WaitForCompilationComplete(true, false);
	for (const FNiagaraEmitterHandle& Handle : Result.System->GetEmitterHandles())
	{
		if (FVersionedNiagaraEmitterData* HandleData = Handle.GetEmitterData())
		{
			HandleData->GetScripts(Result.Scripts, false);
		}
	}
	return Result;
}

static UNiagaraScript* FindScript(const FCompiledSystem& Compiled, ENiagaraScriptUsage Usage)
{
	UNiagaraScript* const* Found = Compiled.Scripts.FindByPredicate([Usage](const UNiagaraScript* Script) { return Script->Usage == Usage; });
	return Found != nullptr ? *Found : nullptr;
}

static FString GetCompileMessages(const UNiagaraScript& Script)
{
	FString Messages = Script.GetVMExecutableData().ErrorMsg;
	for (const FNiagaraCompileEvent& Event : Script.GetVMExecutableData().LastCompileEvents)
	{
		Messages += TEXT("\n") + Event.Message;
	}
	return Messages;
}

// Restricts custom code for the lifetime of the scope by hiding node classes and making them unreferenceable, as UEFN's
// class rules do. By default only the Custom Hlsl class is refused.
struct FScopedCustomHlslRestriction
{
	explicit FScopedCustomHlslRestriction(TFunction<bool(const UClass*)> IsAllowedClass = [](const UClass* InClass) { return InClass != UNiagaraNodeCustomHlsl::StaticClass(); })
	{
		UNiagaraEditorSettings* Settings = GetMutableDefault<UNiagaraEditorSettings>();
		PreviousOnIsClassVisible = Settings->GetOnIsClassVisible();
		PreviousOnIsClassReferenceable = Settings->GetOnIsClassReferenceable();
		Settings->SetOnIsClassVisible(UNiagaraEditorSettings::FOnIsClassAllowed::CreateLambda(IsAllowedClass));
		Settings->SetOnIsClassReferenceable(UNiagaraEditorSettings::FOnIsClassAllowed::CreateLambda(IsAllowedClass));
	}

	~FScopedCustomHlslRestriction()
	{
		UNiagaraEditorSettings* Settings = GetMutableDefault<UNiagaraEditorSettings>();
		Settings->SetOnIsClassVisible(PreviousOnIsClassVisible);
		Settings->SetOnIsClassReferenceable(PreviousOnIsClassReferenceable);
	}

	UNiagaraEditorSettings::FOnIsClassAllowed PreviousOnIsClassVisible;
	UNiagaraEditorSettings::FOnIsClassAllowed PreviousOnIsClassReferenceable;
};

// The classes of the Custom Code nodes the graph menu offers.
static TArray<const UClass*> FindOfferedCustomCodeClasses(const UNiagaraGraph& Graph)
{
	TArray<const UClass*> Classes;
	UNiagaraGraph* Temporaries = NewObject<UNiagaraGraph>(GetTransientPackage());
	for (const TSharedPtr<FNiagaraAction_NewNode>& Action : GetDefault<UEdGraphSchema_Niagara>()->GetGraphActions(&Graph, nullptr, Temporaries))
	{
		const UEdGraphNode* Template = Action.IsValid() ? Action->WeakNodeTemplate.Get() : nullptr;
		if (Template != nullptr && (Template->GetClass() == UNiagaraNodeCustomHlsl::StaticClass() || Template->GetClass() == UNiagaraNodeCustomUsl::StaticClass()))
		{
			Classes.Add(Template->GetClass());
		}
	}
	return Classes;
}

}

BEGIN_DEFINE_SPEC(FNiagaraCustomCodeSpec, "Niagara.Editor.CustomCode", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	void CompileEndToEnd(ENiagaraSimTarget SimTarget, const UE::Niagara::CustomCode::Tests::FModuleDefinition& Definition);
END_DEFINE_SPEC(FNiagaraCustomCodeSpec)

void FNiagaraCustomCodeSpec::Define()
{
	using namespace UE::Niagara::CustomCode;
	using namespace UE::Niagara::CustomCode::Tests;

	Describe("USL compiler", [this]()
	{
		for (const FCompileCase& Case : AcceptedCases)
		{
			It(FString::Printf(TEXT("accepts %s"), Case.Description), [this, Case]()
			{
				FCompileResult Result;
				const bool bCompiled = CompileUsl(MakeSignature(), Case.Code, Result);
				if (!TestTrue(TEXT("compiles"), bCompiled))
				{
					for (const FText& Error : Result.Errors)
					{
						AddError(Error.ToString());
					}
					return;
				}
				if (!TestTrue(FString::Printf(TEXT("generated hlsl contains '%s'"), Case.Expected), Result.Hlsl.Contains(Case.Expected, ESearchCase::CaseSensitive)))
				{
					AddInfo(Result.Hlsl);
				}
			});
		}

		for (const FCompileCase& Case : RejectedCases)
		{
			It(FString::Printf(TEXT("rejects %s"), Case.Description), [this, Case]()
			{
				FCompileResult Result;
				const bool bCompiled = CompileUsl(MakeSignature(), Case.Code, Result);
				if (!TestFalse(TEXT("is rejected"), bCompiled))
				{
					AddInfo(Result.Hlsl);
					return;
				}
				TestTrue(TEXT("hlsl is empty"), Result.Hlsl.IsEmpty());
				const FString Error = Result.Errors.Num() > 0 ? Result.Errors[0].ToString() : FString();
				TestTrue(FString::Printf(TEXT("error '%s' contains '%s'"), *Error, Case.Expected), Error.Contains(Case.Expected, ESearchCase::CaseSensitive));
			});
		}

		It("reads the execution index", [this]()
		{
			FCompileResult Result;
			TestTrue(TEXT("ExecIndex compiles"), CompileUsl(MakeSignature(), TEXT("OutPos = Pos; OutValue = ExecIndex();"), Result) && Result.Hlsl.Contains(TEXT("ExecIndex()")));

			auto Rejects = [this](const TCHAR* What, const TCHAR* Code, const TCHAR* Expected)
			{
				FCompileResult Rejected;
				const bool bCompiled = CompileUsl(MakeSignature(), Code, Rejected);
				const FString Error = Rejected.Errors.Num() > 0 ? Rejected.Errors[0].ToString() : FString();
				TestTrue(FString::Printf(TEXT("%s is rejected: %s"), What, *Error), !bCompiled && Error.Contains(Expected));
			};
			Rejects(TEXT("ExecIndex with an argument"), TEXT("OutPos = Pos; OutValue = ExecIndex(1);"), TEXT("takes no arguments"));
			Rejects(TEXT("a local named ExecIndex"), TEXT("int ExecIndex = 1; OutPos = Pos; OutValue = Scale;"), TEXT("ExecIndex"));

			Result = FCompileResult();
			TestTrue(TEXT("any and all read every component"), CompileUsl(MakeSignature(), TEXT("OutPos = Pos; OutValue = any(Pos > 1.0) && all(Pos < 2.0) ? 1.0 : 0.0;"), Result) && Result.Hlsl.Contains(TEXT(".z")) && Result.Hlsl.Contains(TEXT(" && ")));
		});

		It("lists every global function with a signature and a description", [this]()
		{
			const TArray<FFunctionInfo> Functions = GetGlobalFunctions();
			TestTrue(TEXT("lists functions"), Functions.Num() > 30);
			TestTrue(TEXT("each has a signature naming it and a description"), Algo::AllOf(Functions, [](const FFunctionInfo& Function) { return Function.Signature.Contains(TEXT("(")) && !Function.Description.IsEmpty(); }));
			TestTrue(TEXT("none changes data"), Algo::AllOf(Functions, [](const FFunctionInfo& Function) { return !Function.bChangesData; }));
		});

		It("initializes outputs before the body runs", [this]()
		{
			FCompileResult Result;
			CompileUsl(MakeSignature(), TEXT("if (bFlag) { OutPos = Pos; OutValue = 1.0; }"), Result);
			TestTrue(TEXT("outputs are zeroed first"), Result.Hlsl.StartsWith(TEXT("OutPos = ((float3)0);\nOutValue = ((float)0);\n")));
		});

		It("reports the line and column it fails at", [this]()
		{
			FCompileResult Result;
			CompileUsl(MakeSignature(), TEXT("OutPos = Pos;\nOutValue = Missing;"), Result);
			TestTrue(TEXT("names line and column"), Result.Errors.Num() == 1 && Result.Errors[0].ToString().StartsWith(TEXT("Line 2, column 12:")));
		});

		It("rejects pins with reserved names", [this]()
		{
			FNiagaraFunctionSignature Signature;
			Signature.Inputs.Emplace(FNiagaraTypeDefinition::GetFloatDef(), TEXT("In_Value"));
			FCompileResult Result;
			TestFalse(TEXT("reserved prefix"), CompileUsl(Signature, TEXT(""), Result));

			Signature.Inputs[0].SetName(TEXT("float3"));
			Result = FCompileResult();
			TestFalse(TEXT("type name"), CompileUsl(Signature, TEXT(""), Result));

			Signature.Inputs[0].SetName(TEXT("select"));
			Result = FCompileResult();
			TestFalse(TEXT("a name the compiler emits"), CompileUsl(Signature, TEXT(""), Result));

			Signature.Inputs[0].SetName(TEXT("InputDataFloat"));
			Result = FCompileResult();
			TestFalse(TEXT("a name read as direct particle access"), CompileUsl(Signature, TEXT(""), Result));

			FNiagaraFunctionSignature MapSignature;
			MapSignature.Inputs.Emplace(FNiagaraTypeDefinition::GetParameterMapDef(), TEXT("max"));
			Result = FCompileResult();
			TestFalse(TEXT("parameter map pins are validated too"), CompileUsl(MapSignature, TEXT(""), Result));
		});

		It("bounds nesting", [this]()
		{
			FString Deep = TEXT("OutPos = Pos; OutValue = ");
			for (int32 Index = 0; Index < 200; ++Index)
			{
				Deep += TEXT("(");
			}
			Deep += TEXT("1.0");
			for (int32 Index = 0; Index < 200; ++Index)
			{
				Deep += TEXT(")");
			}
			FCompileResult Result;
			TestFalse(TEXT("deep expression is rejected"), CompileUsl(MakeSignature(), Deep, Result));
			TestTrue(TEXT("with a nesting error"), Result.Errors.Num() == 1 && Result.Errors[0].ToString().Contains(TEXT("nested too deeply")));

			// A flat chain never deepens the parser, but each operator still wraps everything before it.
			FString Long = TEXT("OutPos = Pos; OutValue = Scale");
			for (int32 Index = 0; Index < 1000; ++Index)
			{
				Long += TEXT(" + Scale");
			}
			Result = FCompileResult();
			TestFalse(TEXT("long chain is rejected"), CompileUsl(MakeSignature(), Long, Result));
			TestTrue(TEXT("as too complex"), Result.Errors.Num() == 1 && Result.Errors[0].ToString().Contains(TEXT("too complex")));
		});
	});

	Describe("Custom code node", [this]()
	{
		It("regenerates its body on load, so an edited body never survives", [this]()
		{
			FModuleDefinition Definition;
			Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Module.Scale")), TEXT("Scale") });
			Definition.Outputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Mass")), TEXT("Mass") });
			Definition.Code = TEXT("Mass = Scale * 2.0;");
			TStrongObjectPtr<UNiagaraScript> Script(CreateCodeModule(Definition));
			UNiagaraNodeCustomUsl* Node = FindModuleCodeNode(*CastChecked<UNiagaraScriptSource>(Script->GetLatestSource())->NodeGraph);
			if (!TestNotNull(TEXT("module has a code node"), Node))
			{
				return;
			}
			const FString Generated = Node->GetCustomHlsl();
			TestTrue(TEXT("generated body"), Generated.Contains(TEXT("Mass = (Scale * 2.0);")));

			// Written through reflection, which is how a hand edited asset, pasted text or a script reaches the property.
			FStrProperty* BodyProperty = FindFProperty<FStrProperty>(UNiagaraNodeCustomUsl::StaticClass(), TEXT("CustomHlsl"));
			if (!TestNotNull(TEXT("body property"), BodyProperty))
			{
				return;
			}
			TestNull(TEXT("no include properties to tamper with"), FindFProperty<FArrayProperty>(UNiagaraNodeCustomUsl::StaticClass(), TEXT("VirtualIncludeFilePaths")));
			auto Tamper = [BodyProperty, Node]()
			{
				BodyProperty->SetPropertyValue_InContainer(Node, TEXT("Mass = View.GameTime;"));
			};
			// The tampering is deliberate, so the warning that the body was regenerated is expected.
			LOG_SCOPE_VERBOSITY_OVERRIDE(LogNiagaraEditor, ELogVerbosity::Error);

			Tamper();
			Node->PostLoad();
			TestEqual(TEXT("load restores the generated body"), Node->GetCustomHlsl(), Generated);

			Tamper();
			Node->PostEditImport();
			TestEqual(TEXT("import restores the generated body"), Node->GetCustomHlsl(), Generated);

			Tamper();
			FPropertyChangedEvent Event(nullptr);
			Node->PostEditChangeProperty(Event);
			TestEqual(TEXT("a property edit restores the generated body"), Node->GetCustomHlsl(), Generated);

			Node->SetCustomHlsl(TEXT("Mass = View.GameTime;"));
			TestEqual(TEXT("setting the body directly does not stick"), Node->GetCustomHlsl(), Generated);
		});

		It("sits in the parameter map chain", [this]()
		{
			TStrongObjectPtr<UNiagaraScript> Module(CreateCodeModule(MakeMassDefinition()));
			UNiagaraGraph* Graph = GetScriptGraph(*Module);
			UNiagaraNodeCustomUsl* Node = FindModuleCodeNode(*Graph);
			TArray<UNiagaraNodeParameterMapSet*> SetNodes;
			Graph->GetNodesOfClass(SetNodes);
			if (!TestNotNull(TEXT("module has a code node"), Node) || !TestEqual(TEXT("one map set"), SetNodes.Num(), 1))
			{
				return;
			}
			const FNiagaraTypeDefinition MapType = FNiagaraTypeDefinition::GetParameterMapDef();
			TestTrue(TEXT("map inputs can be added"), Node->AllowNiagaraTypeForAddPin(MapType, EGPD_Input));
			TestTrue(TEXT("map outputs can be added"), Node->AllowNiagaraTypeForAddPin(MapType, EGPD_Output));

			// The module is built as input -> code node -> map set.
			const UEdGraphPin* NodeMapIn = Node->FindPin(TEXT("MapIn"), EGPD_Input);
			const UEdGraphPin* SetMapIn = SetNodes[0]->GetInputPin(0);
			TestTrue(TEXT("the code node takes the module's map"), NodeMapIn != nullptr && NodeMapIn->LinkedTo.Num() == 1 && NodeMapIn->LinkedTo[0]->GetOwningNode()->IsA<UNiagaraNodeInput>());
			TestTrue(TEXT("and passes it to the map set"), SetMapIn->LinkedTo.Num() == 1 && SetMapIn->LinkedTo[0]->GetOwningNode() == Node);
			TestEqual(TEXT("the code compiles"), Node->GetCompileErrors().Num(), 0);

			for (const ENiagaraSimTarget SimTarget : { ENiagaraSimTarget::CPUSim, ENiagaraSimTarget::GPUComputeSim })
			{
				const FCompiledSystem Compiled = CompileSystemWithModule(*Module, SimTarget);
				const bool bGpu = SimTarget == ENiagaraSimTarget::GPUComputeSim;
				UNiagaraScript* Script = FindScript(Compiled, bGpu ? ENiagaraScriptUsage::ParticleGPUComputeScript : ENiagaraScriptUsage::ParticleUpdateScript);
				if (!TestNotNull(TEXT("script"), Script))
				{
					continue;
				}
				TestNotEqual(FString::Printf(TEXT("%s compiles (%s)"), bGpu ? TEXT("gpu") : TEXT("cpu"), *GetCompileMessages(*Script)), Script->GetLastCompileStatus(), ENiagaraScriptCompileStatus::NCS_Error);
				const FString& Translated = bGpu ? Script->GetVMExecutableData().LastHlslTranslationGPU : Script->GetVMExecutableData().LastHlslTranslation;
				TestTrue(TEXT("with the code in it"), Translated.Contains(TEXT("* 2.0)")));
			}
		});

		It("surfaces compile errors on the node", [this]()
		{
			FModuleDefinition Definition;
			Definition.Outputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Particles.Mass")), TEXT("Mass") });
			Definition.Code = TEXT("Mass = Missing;");
			TStrongObjectPtr<UNiagaraScript> Script(CreateCodeModule(Definition));
			UNiagaraNodeCustomUsl* Node = FindModuleCodeNode(*CastChecked<UNiagaraScriptSource>(Script->GetLatestSource())->NodeGraph);
			if (!TestNotNull(TEXT("module has a code node"), Node))
			{
				return;
			}
			TestEqual(TEXT("one error"), Node->GetCompileErrors().Num(), 1);
			TestTrue(TEXT("node shows it"), Node->bHasCompilerMessage && Node->ErrorMsg.Contains(TEXT("Unknown identifier 'Missing'")));
			TestTrue(TEXT("body stops the shader compile"), Node->GetCustomHlsl().StartsWith(TEXT("#error")));

			Node->SetCode(TEXT("Mass = 1.0;"));
			TestEqual(TEXT("fixed"), Node->GetCompileErrors().Num(), 0);
			TestFalse(TEXT("message cleared"), Node->bHasCompilerMessage);
		});
	});

	Describe("Generated hlsl integrity", [this]()
	{
		It("compiles the code rather than the stored body", [this]()
		{
			TStrongObjectPtr<UNiagaraScript> Module(CreateCodeModule(MakeMassDefinition()));
			UNiagaraNodeCustomUsl* Node = FindModuleCodeNode(*GetScriptGraph(*Module));
			FStrProperty* BodyProperty = FindFProperty<FStrProperty>(UNiagaraNodeCustomUsl::StaticClass(), TEXT("CustomHlsl"));
			if (!TestNotNull(TEXT("module has a code node"), Node) || !TestNotNull(TEXT("body property"), BodyProperty))
			{
				return;
			}

			// Written through reflection with no notification, as a script can, so none of the hooks that restore it run.
			BodyProperty->SetPropertyValue_InContainer(Node, TEXT("Mass = 12345.678;"));

			const FCompiledSystem Compiled = CompileSystemWithModule(*Module, ENiagaraSimTarget::GPUComputeSim);
			UNiagaraScript* GpuScript = FindScript(Compiled, ENiagaraScriptUsage::ParticleGPUComputeScript);
			if (!TestNotNull(TEXT("gpu script"), GpuScript))
			{
				return;
			}
			const FString& Translated = GpuScript->GetVMExecutableData().LastHlslTranslationGPU;
			TestTrue(TEXT("the gpu hlsl was translated"), !Translated.IsEmpty());
			TestFalse(TEXT("the stored body is not in the translated hlsl"), Translated.Contains(TEXT("12345.678")));
			TestTrue(TEXT("the code is in the translated hlsl"), Translated.Contains(TEXT("* 2.0)")));
		});

		It("restores a tampered body on load and save and makes the graph recompile", [this]()
		{
			TStrongObjectPtr<UNiagaraScript> Module(CreateCodeModule(MakeMassDefinition()));
			UNiagaraGraph* Graph = GetScriptGraph(*Module);
			UNiagaraNodeCustomUsl* Node = FindModuleCodeNode(*Graph);
			FStrProperty* BodyProperty = FindFProperty<FStrProperty>(UNiagaraNodeCustomUsl::StaticClass(), TEXT("CustomHlsl"));
			if (!TestNotNull(TEXT("module has a code node"), Node) || !TestNotNull(TEXT("body property"), BodyProperty))
			{
				return;
			}
			const FString Generated = Node->GetCustomHlsl();
			// The tampering is deliberate, so the warning that the body was regenerated is expected.
			LOG_SCOPE_VERBOSITY_OVERRIDE(LogNiagaraEditor, ELogVerbosity::Error);

			FGuid ChangeId = Graph->GetChangeID();
			Node->PostLoad();
			TestEqual(TEXT("loading an untouched node leaves the graph alone"), Graph->GetChangeID(), ChangeId);

			BodyProperty->SetPropertyValue_InContainer(Node, TEXT("Mass = 12345.678;"));
			Node->PostLoad();
			TestEqual(TEXT("load restores the body"), Node->GetCustomHlsl(), Generated);
			TestNotEqual(TEXT("load makes the graph recompile"), Graph->GetChangeID(), ChangeId);

			ChangeId = Graph->GetChangeID();
			BodyProperty->SetPropertyValue_InContainer(Node, TEXT("Mass = 12345.678;"));
			FObjectSaveContextData SaveContextData;
			Node->PreSave(FObjectPreSaveContext(SaveContextData));
			TestEqual(TEXT("save restores the body"), Node->GetCustomHlsl(), Generated);
			TestNotEqual(TEXT("save makes the graph recompile"), Graph->GetChangeID(), ChangeId);
		});
	});

	Describe("Custom code languages", [this]()
	{
		It("has a node class for each language", [this]()
		{
			const TArray<UClass*> NodeClasses = UNiagaraNodeCustomCode::GetNodeClasses();
			TestTrue(TEXT("hlsl class"), NodeClasses.Contains(UNiagaraNodeCustomHlsl::StaticClass()));
			TestTrue(TEXT("USL class"), NodeClasses.Contains(UNiagaraNodeCustomUsl::StaticClass()));
			TestFalse(TEXT("the abstract base is not a language"), NodeClasses.Contains(UNiagaraNodeCustomCode::StaticClass()));
			TestFalse(TEXT("hlsl is compiled as written"), GetDefault<UNiagaraNodeCustomHlsl>()->IsGeneratedCode());
			TestTrue(TEXT("USL is compiled by the editor"), GetDefault<UNiagaraNodeCustomUsl>()->IsGeneratedCode());
		});

		It("fails the system when its code does not compile", [this]()
		{
			TStrongObjectPtr<UNiagaraScript> Module(CreateCodeModule(MakeMassDefinition()));
			UNiagaraNodeCustomUsl* Node = FindModuleCodeNode(*GetScriptGraph(*Module));
			if (!TestNotNull(TEXT("module has a code node"), Node))
			{
				return;
			}
			const FCompiledSystem Compiled = CompileSystemWithModule(*Module, ENiagaraSimTarget::CPUSim);
			UNiagaraScript* UpdateScript = FindScript(Compiled, ENiagaraScriptUsage::ParticleUpdateScript);
			if (!TestNotNull(TEXT("update script"), UpdateScript))
			{
				return;
			}
			TestNotEqual(FString::Printf(TEXT("compiles (%s)"), *GetCompileMessages(*UpdateScript)), UpdateScript->GetLastCompileStatus(), ENiagaraScriptCompileStatus::NCS_Error);

			Node->SetCode(TEXT("Mass = 0.0;\nfor (int i = 0; i < 4; ++i) { Mass += Scale; }"));
			TestTrue(TEXT("the node reports the error"), Node->GetCompileErrors().Num() > 0);
			TestFalse(TEXT("the system is out of date"), UpdateScript->AreScriptAndSourceSynchronized());

			// The script logs the expected compile failure to LogNiagara, which this module can only reach by name.
			FLogCategoryBase* NiagaraLog = const_cast<FLogCategoryBase*>(FLogSuppressionInterface::Get().FindCategory(FName("LogNiagara")));
			if (!TestNotNull(TEXT("LogNiagara is registered"), NiagaraLog))
			{
				return;
			}
			FLogScopedVerbosityOverride QuietNiagaraLog(NiagaraLog, ELogVerbosity::Error);

			Compiled.System->RequestCompile(false);
			Compiled.System->WaitForCompilationComplete(true, false);
			TestEqual(FString::Printf(TEXT("and fails to compile (%s)"), *GetCompileMessages(*UpdateScript)), UpdateScript->GetLastCompileStatus(), ENiagaraScriptCompileStatus::NCS_Error);
		});

		It("is supported by its class", [this]()
		{
			TStrongObjectPtr<UNiagaraScript> Module(CreateCodeModule(MakeMassDefinition()));
			UNiagaraGraph* Graph = GetScriptGraph(*Module);
			FScopedCustomHlslRestriction Restriction;
			const UNiagaraEditorSettings* Settings = GetDefault<UNiagaraEditorSettings>();
			TestTrue(TEXT("a graph holding a USL node is supported"), Settings->IsAllowedAssetObjectByClassUsage(*Graph));

			TestNotNull(TEXT("raw node"), ReplaceWithRawCustomHlsl(*Graph, TEXT("Mass = Scale * 3.0;")));
			TestFalse(TEXT("one holding an hlsl node is not"), Settings->IsAllowedAssetObjectByClassUsage(*Graph));
		});

		It("offers a node for each allowed language", [this]()
		{
			TStrongObjectPtr<UNiagaraScript> Module(CreateCodeModule(MakeMassDefinition()));
			const UNiagaraGraph& Graph = *GetScriptGraph(*Module);
			{
				const TArray<const UClass*> Offered = FindOfferedCustomCodeClasses(Graph);
				TestTrue(TEXT("unrestricted editors offer both"), Offered.Num() == 2 && Offered.Contains(UNiagaraNodeCustomUsl::StaticClass()) && Offered.Contains(UNiagaraNodeCustomHlsl::StaticClass()));
			}
			{
				FScopedCustomHlslRestriction Restriction;
				const TArray<const UClass*> Offered = FindOfferedCustomCodeClasses(Graph);
				TestTrue(TEXT("only USL where hlsl is refused"), Offered.Num() == 1 && Offered[0] == UNiagaraNodeCustomUsl::StaticClass());
			}
			{
				FScopedCustomHlslRestriction Restriction([](const UClass* InClass) { return !InClass->IsChildOf<UNiagaraNodeCustomCode>(); });
				TestEqual(TEXT("none when every language is refused"), FindOfferedCustomCodeClasses(Graph).Num(), 0);
			}
		});
	});

	Describe("Custom code node in an emitter", [this]()
	{
		It("compiles in a cpu emitter", [this]()
		{
			CompileEndToEnd(ENiagaraSimTarget::CPUSim, MakeEndToEndDefinition());
		});

		It("compiles in a gpu emitter", [this]()
		{
			CompileEndToEnd(ENiagaraSimTarget::GPUComputeSim, MakeEndToEndDefinition());
		});

		It("compiles every builtin and operator in a cpu emitter", [this]()
		{
			CompileEndToEnd(ENiagaraSimTarget::CPUSim, MakeCoverageDefinition());
		});

		It("compiles every builtin and operator in a gpu emitter", [this]()
		{
			CompileEndToEnd(ENiagaraSimTarget::GPUComputeSim, MakeCoverageDefinition());
		});
	});
}

void FNiagaraCustomCodeSpec::CompileEndToEnd(ENiagaraSimTarget SimTarget, const UE::Niagara::CustomCode::Tests::FModuleDefinition& Definition)
{
	using namespace UE::Niagara::CustomCode;
	using namespace UE::Niagara::CustomCode::Tests;

	TStrongObjectPtr<UNiagaraEmitter> Emitter(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
	FVersionedNiagaraEmitterData* EmitterData = Emitter->GetLatestEmitterData();
	EmitterData->SimTarget = SimTarget;
	EmitterData->CalculateBoundsMode = ENiagaraEmitterCalculateBoundMode::Fixed;
	// Interpolated spawning compiles the update modules into the spawn script too, which is where the VM compiler's
	// branch flattening has rejected code that the update script alone accepts.
	EmitterData->InterpolatedSpawnMode = ENiagaraInterpolatedSpawnMode::Interpolation;

	TStrongObjectPtr<UNiagaraScript> Module(CreateCodeModule(Definition));
	UNiagaraNodeOutput* UpdateOutput = FindOutputNode(*Emitter, ENiagaraScriptUsage::ParticleUpdateScript);
	if (!TestNotNull(TEXT("emitter has a particle update stack"), UpdateOutput))
	{
		return;
	}
	TestNotNull(TEXT("module added"), FNiagaraStackGraphUtilities::AddScriptModuleToStack(Module.Get(), *UpdateOutput));

	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter.Get()));
	System->RequestCompile(true);
	System->WaitForCompilationComplete(true, false);

	TArray<UNiagaraScript*> Scripts;
	for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		if (FVersionedNiagaraEmitterData* HandleData = Handle.GetEmitterData())
		{
			HandleData->GetScripts(Scripts, false);
		}
	}
	TestTrue(TEXT("emitter has scripts"), Scripts.Num() > 0);

	for (UNiagaraScript* Script : Scripts)
	{
		const bool bIsGpuScript = Script->Usage == ENiagaraScriptUsage::ParticleGPUComputeScript;
		if (SimTarget == ENiagaraSimTarget::GPUComputeSim ? !bIsGpuScript : !(Script->Usage == ENiagaraScriptUsage::ParticleUpdateScript || Script->Usage == ENiagaraScriptUsage::ParticleSpawnScript || Script->Usage == ENiagaraScriptUsage::ParticleSpawnScriptInterpolated))
		{
			continue;
		}

		if (bIsGpuScript)
		{
			const FNiagaraShaderScript* ShaderScript = Script->GetRenderThreadScript();
			TestTrue(TEXT("gpu shader finished compiling"), ShaderScript != nullptr && ShaderScript->IsCompilationFinished());
			TestTrue(TEXT("gpu shader map is complete"), ShaderScript != nullptr && ShaderScript->IsShaderMapComplete());
		}

		const ENiagaraScriptCompileStatus Status = Script->GetLastCompileStatus();
		const bool bCompiled = Status == ENiagaraScriptCompileStatus::NCS_UpToDate || Status == ENiagaraScriptCompileStatus::NCS_UpToDateWithWarnings || Status == ENiagaraScriptCompileStatus::NCS_ComputeUpToDateWithWarnings;
		if (!TestTrue(FString::Printf(TEXT("%s compiles"), *Script->GetName()), bCompiled))
		{
			AddError(Script->GetVMExecutableData().ErrorMsg);
			for (const FNiagaraCompileEvent& Event : Script->GetVMExecutableData().LastCompileEvents)
			{
				AddError(Event.Message);
			}
			if (const FNiagaraShaderScript* ShaderScript = bIsGpuScript ? Script->GetRenderThreadScript() : nullptr)
			{
				for (const FString& Error : ShaderScript->GetCompileErrors())
				{
					AddError(Error);
				}
			}
		}
	}

	System->KillAllActiveCompilations();
}

// Runs a code module in the editor world on each sim target and checks every particle against values computed here, so
// the VM and gpu backends are held to the same results rather than only to compiling.
BEGIN_DEFINE_SPEC(FNiagaraCustomCodeRuntimeSpec, "Niagara.Editor.CustomCodeRuntime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	void RunAndCheck(ENiagaraSimTarget SimTarget);
END_DEFINE_SPEC(FNiagaraCustomCodeRuntimeSpec)

void FNiagaraCustomCodeRuntimeSpec::Define()
{
	It("matches the expected values on the cpu", [this]()
	{
		RunAndCheck(ENiagaraSimTarget::CPUSim);
	});

	It("matches the expected values on the gpu", [this]()
	{
		RunAndCheck(ENiagaraSimTarget::GPUComputeSim);
	});
}

void FNiagaraCustomCodeRuntimeSpec::RunAndCheck(ENiagaraSimTarget SimTarget)
{
	using namespace UE::Niagara::CustomCode;
	using namespace UE::Niagara::CustomCode::Tests;

	constexpr float CurveTime = 0.25f;
	FModuleDefinition Definition;
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetIntDef(), TEXT("Particles.UniqueID")), TEXT("Id") });
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), TEXT("Module.Curve")), TEXT("Curve") });
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayFloat::StaticClass()), TEXT("Module.Values")), TEXT("Values") });
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayColor::StaticClass()), TEXT("Module.Colors")), TEXT("ColorArray") });
	Definition.Outputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Particles.Position")), TEXT("OutPos") });
	Definition.Outputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), TEXT("Particles.Color")), TEXT("OutColor") });
	Definition.Code = TEXT(
		"float a = Id * 0.7;\n"
		"float3 p = float3(cos(a), sin(a), 0.0) * 100.0 * (1 + Id % 3);\n"
		"if (Id % 2 == 0)\n"
		"{\n"
		"	p.z = 50.0;\n"
		"}\n"
		"else if (Id == 3)\n"
		"{\n"
		"	p.z = -25.0;\n"
		"}\n"
		"else\n"
		"{\n"
		"	p.z = -50.0;\n"
		"}\n"
		"OutPos = p;\n"
		"ColorArray.Get(Id % 2, OutColor);\n"
		"OutColor.r = Id % 2 == 0 ? 1.0 : 0.0;\n"
		"OutColor.g = Curve.SampleCurve(0.25);\n"
		"OutColor.b += Values.Length();\n"
		"OutColor.a = saturate(Id / 16.0);\n");
	const TArray<FLinearColor> ArrayColors = { FLinearColor(0.1f, 0.2f, 0.3f, 0.4f), FLinearColor(0.5f, 0.6f, 0.7f, 0.8f) };

	auto GetExpected = [CurveTime, &ArrayColors](int32 Id, FVector& OutPosition, FLinearColor& OutColor)
	{
		const double Angle = Id * 0.7;
		const double Scale = 100.0 * (1 + Id % 3);
		OutPosition = FVector(FMath::Cos(Angle) * Scale, FMath::Sin(Angle) * Scale, Id % 2 == 0 ? 50.0 : (Id == 3 ? -25.0 : -50.0));
		// The curve and float array are left at their defaults, which are what a newly constructed one holds.
		OutColor = FLinearColor(Id % 2 == 0 ? 1.0f : 0.0f, GetDefault<UNiagaraDataInterfaceCurve>()->Curve.Eval(CurveTime), ArrayColors[Id % 2].B, FMath::Clamp(Id / 16.0f, 0.0f, 1.0f));
	};

	UNiagaraEmitter* Template = LoadObject<UNiagaraEmitter>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Emitters/Fountain.Fountain"));
	UWorld* World = GEditor != nullptr ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!TestNotNull(TEXT("fountain template"), Template) || !TestNotNull(TEXT("editor world"), World))
	{
		return;
	}

	TStrongObjectPtr<UNiagaraEmitter> Emitter(CastChecked<UNiagaraEmitter>(StaticDuplicateObject(Template, GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional)));
	FVersionedNiagaraEmitterData* EmitterData = Emitter->GetLatestEmitterData();
	EmitterData->SimTarget = SimTarget;
	EmitterData->CalculateBoundsMode = ENiagaraEmitterCalculateBoundMode::Fixed;

	// Last in the stack, so nothing after it moves the particles it places.
	TStrongObjectPtr<UNiagaraScript> Module(CreateCodeModule(Definition));
	UNiagaraNodeOutput* UpdateOutput = FindOutputNode(*Emitter, ENiagaraScriptUsage::ParticleUpdateScript);
	UNiagaraNodeFunctionCall* ModuleNode = UpdateOutput != nullptr ? FNiagaraStackGraphUtilities::AddScriptModuleToStack(Module.Get(), *UpdateOutput) : nullptr;
	if (!TestNotNull(TEXT("particle update stack"), UpdateOutput) || !TestNotNull(TEXT("module added"), ModuleNode))
	{
		return;
	}

	const FNiagaraParameterHandle ColorsHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(TEXT("Module.Colors")), ModuleNode);
	UEdGraphPin& ColorsPin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*ModuleNode, ColorsHandle, FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayColor::StaticClass()), FGuid(), FGuid());
	UNiagaraDataInterface* ColorsDataInterface = nullptr;
	FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(ColorsPin, UNiagaraDataInterfaceArrayColor::StaticClass(), ColorsHandle.GetParameterHandleString().ToString(), ColorsDataInterface);
	UNiagaraDataInterfaceArrayColor* ColorsArray = Cast<UNiagaraDataInterfaceArrayColor>(ColorsDataInterface);
	if (!TestNotNull(TEXT("color array override"), ColorsArray))
	{
		return;
	}
	ColorsArray->ColorData = ArrayColors;

	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter.Get()));
	System->RequestCompile(true);
	System->WaitForCompilationComplete(true, false);
	const FName EmitterName = System->GetEmitterHandle(0).GetName();

	UNiagaraComponent* Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, System.Get(), FVector::ZeroVector, FRotator::ZeroRotator, FVector::OneVector, false, true, ENCPoolMethod::None, true);
	if (!TestNotNull(TEXT("component spawned"), Component))
	{
		return;
	}

	TArray<int32> Ids;
	TArray<FVector> Positions;
	TArray<FLinearColor> Colors;
	for (int32 Frame = 0; Frame < 60; ++Frame)
	{
		UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
		UNiagaraSimCache* CapturedCache = nullptr;
		if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
		{
			CapturedCache->ReadIntAttribute(Ids, TEXT("UniqueID"), EmitterName);
			CapturedCache->ReadPositionAttribute(Positions, TEXT("Position"), EmitterName);
			CapturedCache->ReadColorAttribute(Colors, TEXT("Color"), EmitterName);
		}
	}
	Component->DestroyComponent();

	if (!TestTrue(FString::Printf(TEXT("particles were captured (%d)"), Ids.Num()), Ids.Num() >= 3 && Ids.Num() == Positions.Num() && Ids.Num() == Colors.Num()))
	{
		return;
	}

	int32 Mismatches = 0;
	for (int32 Index = 0; Index < Ids.Num(); ++Index)
	{
		FVector ExpectedPosition;
		FLinearColor ExpectedColor;
		GetExpected(Ids[Index], ExpectedPosition, ExpectedColor);
		const bool bPositionMatches = Positions[Index].Equals(ExpectedPosition, 0.05);
		const bool bColorMatches = Colors[Index].Equals(ExpectedColor, 0.001f);
		if ((!bPositionMatches || !bColorMatches) && Mismatches++ < 4)
		{
			AddError(FString::Printf(TEXT("Particle %d: position %s color %s, expected %s and %s"), Ids[Index], *Positions[Index].ToString(), *Colors[Index].ToString(), *ExpectedPosition.ToString(), *ExpectedColor.ToString()));
		}
	}
	TestEqual(TEXT("every particle matches"), Mismatches, 0);
	AddInfo(FString::Printf(TEXT("Checked %d particles"), Ids.Num()));

	System->KillAllActiveCompilations();
}

#endif // WITH_DEV_AUTOMATION_TESTS
