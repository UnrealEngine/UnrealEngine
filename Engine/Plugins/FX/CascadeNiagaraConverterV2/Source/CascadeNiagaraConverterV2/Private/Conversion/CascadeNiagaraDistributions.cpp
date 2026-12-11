// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Conversion/CascadeNiagaraDistributions.h"

#include "CascadeNiagaraConverterV2Module.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Curves/RichCurve.h"

#include "NiagaraClipboard.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraDataInterfaceVector2DCurve.h"
#include "NiagaraDataInterfaceVectorCurve.h"

#include "Distributions/Distribution.h"
#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionFloatConstantCurve.h"
#include "Distributions/DistributionFloatUniform.h"
#include "Distributions/DistributionFloatUniformCurve.h"
#include "Distributions/DistributionFloatParameterBase.h"
#include "Distributions/DistributionVector.h"
#include "Distributions/DistributionVectorConstant.h"
#include "Distributions/DistributionVectorConstantCurve.h"
#include "Distributions/DistributionVectorUniform.h"
#include "Distributions/DistributionVectorUniformCurve.h"
#include "Distributions/DistributionVectorParameterBase.h"

#include "Particles/ParticleEmitter.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModule.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/TypeData/ParticleModuleTypeDataBase.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "UObject/UObjectHash.h"

namespace CascadeConv
{
	FDistributionConversionOptions::FDistributionConversionOptions()
	{
		CurveIndex.Set<FName>(CascadeConvPaths::Attr_ParticlesNormalizedAge);
	}

	namespace CascadeNiagaraDistributionsPrivate
	{
		using EComp = FDistributionConversionOptions::EVectorComponent;

		// A converted constant value, either a scalar or a vector.
		struct FVal
		{
			bool bVector = false;
			float F = 0.0f;
			FVector V = FVector::ZeroVector;

			static FVal Scalar(float InF) { FVal R; R.bVector = false; R.F = InF; return R; }
			static FVal Vec(const FVector& InV) { FVal R; R.bVector = true; R.V = InV; return R; }
		};

		// Cascade replaces Min per axis by Max (Same) or -Max (Mirror) before sampling.
		FVector GetMirroredMin(const UDistributionVectorUniform& Uniform)
		{
			FVector Min = Uniform.Min;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (Uniform.MirrorFlags[Axis] == EDVMF_Same)
				{
					Min[Axis] = Uniform.Max[Axis];
				}
				else if (Uniform.MirrorFlags[Axis] == EDVMF_Mirror)
				{
					Min[Axis] = -Uniform.Max[Axis];
				}
			}
			return Min;
		}

		// The uniform curve's v2 follows v1 per axis the same way (UDistributionVectorUniformCurve::LockAndMirror).
		FInterpCurveTwoVectors GetMirroredCurve(const UDistributionVectorUniformCurve& UniformCurve)
		{
			FInterpCurveTwoVectors Curve = UniformCurve.ConstantCurve;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const EDistributionVectorMirrorFlags Flag = UniformCurve.MirrorFlags[Axis];
				if (Flag == EDVMF_Different)
				{
					continue;
				}
				const double Sign = Flag == EDVMF_Mirror ? -1.0 : 1.0;
				for (FInterpCurvePoint<FTwoVectors>& Point : Curve.Points)
				{
					Point.OutVal.v2[Axis] = Sign * Point.OutVal.v1[Axis];
					Point.ArriveTangent.v2[Axis] = Sign * Point.ArriveTangent.v1[Axis];
					Point.LeaveTangent.v2[Axis] = Sign * Point.LeaveTangent.v1[Axis];
				}
			}
			return Curve;
		}

		// Cascade's locked axes copy one axis' value into the others (UDistributionVectorUniform::GetMinValue).
		FVector ApplyLockedAxes(FVector Value, EDistributionVectorLockFlags LockedAxes)
		{
			switch (LockedAxes)
			{
			case EDVLF_XY: Value.Y = Value.X; break;
			case EDVLF_XZ: Value.Z = Value.X; break;
			case EDVLF_YZ: Value.Z = Value.Y; break;
			case EDVLF_XYZ: Value.Y = Value.X; Value.Z = Value.X; break;
			default: break;
			}
			return Value;
		}

		// The values Cascade samples between: mirrored, then locked. Equal raw endpoints bake as a constant that reads the
		// mirrored Min (GetOperation returns RDO_None and GetValue3None reads the first entry).
		void GetUniformRange(const UDistributionVectorUniform& Uniform, FVector& OutMin, FVector& OutMax)
		{
			OutMin = ApplyLockedAxes(GetMirroredMin(Uniform), Uniform.LockedAxes);
			OutMax = Uniform.Min == Uniform.Max ? OutMin : ApplyLockedAxes(Uniform.Max, Uniform.LockedAxes);
		}

		// get_value_swizzle + __create_script_input_constant.
		UCascadeConvScriptInput* MakeConstInput(const FVal& Val, const FDistributionConversionOptions& O)
		{
			const EComp C = O.TargetVectorComponent;

			if (!O.TargetTypeWidth.IsSet())
			{
				if (!Val.bVector)
				{
					return CreateScriptInputFloat(Val.F); // None or X
				}
				switch (C)
				{
				case EComp::None: return CreateScriptInputVector(Val.V);
				case EComp::X: return CreateScriptInputFloat(Val.V.X);
				case EComp::Y: return CreateScriptInputFloat(Val.V.Y);
				case EComp::Z: return CreateScriptInputFloat(Val.V.Z);
				}
			}

			switch (*O.TargetTypeWidth)
			{
			case ECascadeConvScriptInputType::Float:
				if (!Val.bVector) { return CreateScriptInputFloat(Val.F); }
				switch (C)
				{
				case EComp::None: return CreateScriptInputFloat(Val.V.X);
				case EComp::X: return CreateScriptInputFloat(Val.V.X);
				case EComp::Y: return CreateScriptInputFloat(Val.V.Y);
				case EComp::Z: return CreateScriptInputFloat(Val.V.Z);
				}
				break;

			case ECascadeConvScriptInputType::Vec2:
				if (!Val.bVector)
				{
					return CreateScriptInputVec2(C == EComp::None ? FVector2D(Val.F, 0.0) : FVector2D(Val.F, Val.F));
				}
				switch (C)
				{
				case EComp::None: return CreateScriptInputVec2(FVector2D(Val.V.X, Val.V.Y));
				case EComp::X: return CreateScriptInputVec2(FVector2D(Val.V.X, Val.V.X));
				case EComp::Y: return CreateScriptInputVec2(FVector2D(Val.V.Y, Val.V.Y));
				case EComp::Z: return CreateScriptInputVec2(FVector2D(Val.V.Z, Val.V.Z));
				}
				break;

			case ECascadeConvScriptInputType::Vec3:
				if (!Val.bVector)
				{
					return CreateScriptInputVector(C == EComp::None ? FVector(Val.F, 0.0, 0.0) : FVector(Val.F, Val.F, Val.F));
				}
				switch (C)
				{
				case EComp::None: return CreateScriptInputVector(Val.V);
				case EComp::X: return CreateScriptInputVector(FVector(Val.V.X, Val.V.X, Val.V.X));
				case EComp::Y: return CreateScriptInputVector(FVector(Val.V.Y, Val.V.Y, Val.V.Y));
				case EComp::Z: return CreateScriptInputVector(FVector(Val.V.Z, Val.V.Z, Val.V.Z));
				}
				break;

			default:
				break;
			}

			UE_LOGF(LogFXConverterV2, Error, "MakeConstInput: unhandled swizzle case.");
			return CreateScriptInputFloat(Val.bVector ? Val.V.X : Val.F);
		}

		// expand_value_width.
		UCascadeConvScriptInput* ExpandValueWidth(UCascadeConvScriptInput* Input, const TOptional<ECascadeConvScriptInputType>& TargetWidth)
		{
			if (!TargetWidth.IsSet() || Input == nullptr)
			{
				return Input;
			}

			const ECascadeConvScriptInputType Width = *TargetWidth;
			if (Input->InputType == ECascadeConvScriptInputType::Float)
			{
				if (Width == ECascadeConvScriptInputType::Float)
				{
					return Input;
				}
				if (Width == ECascadeConvScriptInputType::Vec2)
				{
					UCascadeConvScriptContext* Script = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_Vec2FromFloat), FCascadeConvScriptVersion(1, 0)));
					Script->SetParameter(TEXT("Value"), Input);
					return CreateScriptInputDynamic(Script, ECascadeConvScriptInputType::Vec2);
				}
				if (Width == ECascadeConvScriptInputType::Vec3)
				{
					UCascadeConvScriptContext* Script = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VectorFromFloat), FCascadeConvScriptVersion(1, 0)));
					Script->SetParameter(TEXT("Value"), Input);
					return CreateScriptInputDynamic(Script, ECascadeConvScriptInputType::Vec3);
				}
			}
			else if (Input->InputType == ECascadeConvScriptInputType::Vec2 && Width == ECascadeConvScriptInputType::Vec2)
			{
				return Input;
			}
			else if (Input->InputType == ECascadeConvScriptInputType::Vec3 && Width == ECascadeConvScriptInputType::Vec3)
			{
				return Input;
			}

			UE_LOGF(LogFXConverterV2, Warning, "ExpandValueWidth: unsupported width conversion; returning input unchanged.");
			return Input;
		}

		// __create_script_input_random_range core (script choice driven by input type).
		// NOTE: the RandomRange dynamic inputs no longer expose an "Evaluation Type" input; spawn-vs-frame evaluation
		// follows from which script the dynamic input is placed in, so we don't set it. bSetEval/bEvaluateSpawnOnly are
		// retained for call-site parity but currently unused.
		UCascadeConvScriptInput* BuildRandomRangeScript(ECascadeConvScriptInputType ScriptType, UCascadeConvScriptInput* MinIn, UCascadeConvScriptInput* MaxIn, bool /*bSetEval*/, bool /*bEvaluateSpawnOnly*/)
		{
			const TCHAR* DIPath = nullptr;
			switch (ScriptType)
			{
			case ECascadeConvScriptInputType::Float: DIPath = CascadeConvPaths::DI_RandomRangeFloat; break;
			case ECascadeConvScriptInputType::Vec2: DIPath = CascadeConvPaths::DI_RandomRangeVec2; break;
			case ECascadeConvScriptInputType::Vec3: DIPath = CascadeConvPaths::DI_RandomRangeVector; break;
			default:
				UE_LOGF(LogFXConverterV2, Error, "BuildRandomRangeScript: input type was not float, vec2 or vec3.");
				return MinIn;
			}

			UCascadeConvScriptContext* Script = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(DIPath), FCascadeConvScriptVersion(1, 0)));
			Script->SetParameter(TEXT("Minimum"), MinIn);
			Script->SetParameter(TEXT("Maximum"), MaxIn);
			return CreateScriptInputDynamic(Script, ScriptType);
		}

		// Cascade's Use Extremes picks Min or Max with one random for every axis (FRawDistribution::GetValue3Extreme).
		UCascadeConvScriptInput* BuildExtremesScript(ECascadeConvScriptInputType ScriptType, UCascadeConvScriptInput* MinIn, UCascadeConvScriptInput* MaxIn)
		{
			const TCHAR* LerpPath = nullptr;
			switch (ScriptType)
			{
			case ECascadeConvScriptInputType::Float: LerpPath = CascadeConvPaths::DI_LerpFloat; break;
			case ECascadeConvScriptInputType::Vec2: LerpPath = CascadeConvPaths::DI_LerpVec2; break;
			case ECascadeConvScriptInputType::Vec3: LerpPath = CascadeConvPaths::DI_LerpVector; break;
			default:
				UE_LOGF(LogFXConverterV2, Error, "BuildExtremesScript: input type was not float, vec2 or vec3.");
				return MinIn;
			}

			UCascadeConvScriptContext* Random = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_RandomRangeFloat), FCascadeConvScriptVersion(1, 0)));
			Random->SetParameter(TEXT("Minimum"), CreateScriptInputFloat(0.0f));
			Random->SetParameter(TEXT("Maximum"), CreateScriptInputFloat(1.0f));

			UCascadeConvScriptContext* PickMax = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SetBoolByFloatComparison)));
			PickMax->SetParameter(TEXT("A"), CreateScriptInputDynamic(Random, ECascadeConvScriptInputType::Float));
			PickMax->SetParameter(TEXT("ComparisonType"), CreateScriptInputEnum(CascadeConvPaths::Enum_BooleanLogicOps, TEXT("Greater Than")));
			PickMax->SetParameter(TEXT("B"), CreateScriptInputFloat(0.5f));

			UCascadeConvScriptContext* Alpha = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeCustomFloatFromBool)));
			Alpha->SetParameter(TEXT("Bool"), CreateScriptInputDynamic(PickMax, ECascadeConvScriptInputType::Bool));
			Alpha->SetParameter(TEXT("True Float"), CreateScriptInputFloat(1.0f));
			Alpha->SetParameter(TEXT("False Float"), CreateScriptInputFloat(0.0f));

			UCascadeConvScriptContext* Lerp = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(LerpPath)));
			Lerp->SetParameter(TEXT("A"), MinIn);
			Lerp->SetParameter(TEXT("B"), MaxIn);
			Lerp->SetParameter(TEXT("Alpha"), CreateScriptInputDynamic(Alpha, ECascadeConvScriptInputType::Float));
			return CreateScriptInputDynamic(Lerp, ScriptType);
		}

		UCascadeConvScriptInput* BuildRangeScript(ECascadeConvScriptInputType ScriptType, UCascadeConvScriptInput* MinIn, UCascadeConvScriptInput* MaxIn, bool bUseExtremes, bool bEvaluateSpawnOnly)
		{
			return bUseExtremes ? BuildExtremesScript(ScriptType, MinIn, MaxIn) : BuildRandomRangeScript(ScriptType, MinIn, MaxIn, /*bSetEval*/ false, bEvaluateSpawnOnly);
		}

		// create_script_input_random_range over raw values.
		UCascadeConvScriptInput* MakeRandomRangeFromValues(const FVal& Min, const FVal& Max, const FDistributionConversionOptions& O, bool bUseExtremes = false)
		{
			const bool bEqual = (!Min.bVector && Min.F == Max.F) || (Min.bVector && Min.V == Max.V);
			if (bEqual)
			{
				return MakeConstInput(Max, O);
			}

			FDistributionConversionOptions ConstOpts;
			if (O.TargetVectorComponent != EComp::None)
			{
				ConstOpts.TargetVectorComponent = O.TargetVectorComponent; // width left unset
			}
			else
			{
				ConstOpts.TargetTypeWidth = O.TargetTypeWidth;
			}

			UCascadeConvScriptInput* MinIn = MakeConstInput(Min, ConstOpts);
			UCascadeConvScriptInput* MaxIn = MakeConstInput(Max, ConstOpts);
			if (MinIn == nullptr || MaxIn == nullptr)
			{
				// Clipboard input creation failed; degrade to whichever endpoint exists rather than dereferencing null.
				return MinIn != nullptr ? MinIn : MaxIn;
			}
			UCascadeConvScriptInput* RR = BuildRangeScript(MinIn->InputType, MinIn, MaxIn, bUseExtremes, O.bEvaluateSpawnOnly);
			return ExpandValueWidth(RR, O.TargetTypeWidth);
		}

		// Cascade evaluates the tangents stored on its keys. An auto key would have them recomputed by the rich curve, whose
		// auto tangents differ from Cascade's (clamped or not), so keep the stored ones.
		FRichCurveKey KeepStoredTangents(FRichCurveKey Key)
		{
			if (Key.InterpMode == RCIM_Cubic && Key.TangentMode == RCTM_Auto)
			{
				Key.TangentMode = RCTM_User;
			}
			return Key;
		}

		// A run of keys at one time is a step in Cascade: the segment before ends on the first key and the curve continues from the
		// last, while the rich curve evaluates the first. Keep the first and move the last just after it; a run that starts the
		// curve keeps only the last.
		template<typename KeyType>
		TArray<KeyType> DropCoincidentKeys(TArray<KeyType> Keys)
		{
			for (int32 First = 0; First < Keys.Num(); ++First)
			{
				int32 Last = First;
				while (Last + 1 < Keys.Num() && Keys[Last + 1].Time == Keys[First].Time)
				{
					++Last;
				}
				if (Last == First)
				{
					continue;
				}
				if (First == 0)
				{
					Keys.RemoveAt(0, Last);
					continue;
				}
				const float NextTime = Last + 1 < Keys.Num() ? Keys[Last + 1].Time : Keys[First].Time + 1.0f;
				Keys[Last].Time = Keys[First].Time + FMath::Min(UE_KINDA_SMALL_NUMBER, 0.5f * (NextTime - Keys[First].Time));
				if (Last - First > 1)
				{
					Keys.RemoveAt(First + 1, Last - First - 1);
				}
				++First;
			}
			return Keys;
		}

		// --- curve key extraction (keys_from_interp_curve_*) ---
		TArray<FCascadeConvRichCurveKey> KeysFromFloat(const FInterpCurveFloat& Curve)
		{
			TArray<FCascadeConvRichCurveKey> Keys;
			for (const FInterpCurvePoint<float>& Point : Curve.Points) { Keys.Emplace(KeepStoredTangents(FRichCurveKey(Point))); }
			return DropCoincidentKeys(MoveTemp(Keys));
		}
		TArray<FCascadeConvRichCurveKey> KeysFromVector(const FInterpCurveVector& Curve, int32 ComponentIdx)
		{
			TArray<FCascadeConvRichCurveKey> Keys;
			for (const FInterpCurvePoint<FVector>& Point : Curve.Points) { Keys.Emplace(KeepStoredTangents(FRichCurveKey(Point, ComponentIdx))); }
			return DropCoincidentKeys(MoveTemp(Keys));
		}
		TArray<FCascadeConvRichCurveKey> KeysFromVector2D(const FInterpCurveVector2D& Curve, int32 ComponentIdx)
		{
			TArray<FCascadeConvRichCurveKey> Keys;
			for (const FInterpCurvePoint<FVector2D>& Point : Curve.Points) { Keys.Emplace(KeepStoredTangents(FRichCurveKey(Point, ComponentIdx))); }
			return DropCoincidentKeys(MoveTemp(Keys));
		}
		TArray<FCascadeConvRichCurveKey> KeysFromTwoVectors(const FInterpCurveTwoVectors& Curve, int32 ComponentIdx)
		{
			TArray<FCascadeConvRichCurveKey> Keys;
			for (const FInterpCurvePoint<FTwoVectors>& Point : Curve.Points) { Keys.Emplace(KeepStoredTangents(FRichCurveKey(Point, ComponentIdx))); }
			return DropCoincidentKeys(MoveTemp(Keys));
		}

		// create_curve_input.
		UCascadeConvScriptInput* CreateCurveInput(UNiagaraDataInterface* CurveDI, UCascadeConvScriptInput* CustomIndexer)
		{
			UCascadeConvScriptInput* CurveDIInput = CreateScriptInputDI(CurveDI);

			auto SetIndexer = [CustomIndexer](UCascadeConvScriptContext* Script)
			{
				if (CustomIndexer != nullptr)
				{
					// SetParameter renames and takes ownership of the input's clipboard data, so a single indexer instance
					// can't feed more than one curve script (uniform-curve X/Y, locked-axis splits). Duplicate per use.
					UNiagaraClipboardFunctionInput* IndexerCopy = DuplicateObject<UNiagaraClipboardFunctionInput>(CustomIndexer->ClipboardFunctionInput, GetTransientPackage());
					Script->SetParameter(TEXT("CurveIndex"), CreateScriptInputFromExisting(IndexerCopy, CustomIndexer->InputType));
				}
			};

			if (CurveDI->IsA<UNiagaraDataInterfaceCurve>())
			{
				UCascadeConvScriptContext* Script = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_FloatFromCurve), FCascadeConvScriptVersion(1, 0)));
				Script->SetParameter(TEXT("FloatCurve"), CurveDIInput);
				SetIndexer(Script);
				return CreateScriptInputDynamic(Script, ECascadeConvScriptInputType::Float);
			}
			if (CurveDI->IsA<UNiagaraDataInterfaceVector2DCurve>())
			{
				UCascadeConvScriptContext* Script = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_Vec2FromCurve), FCascadeConvScriptVersion(1, 0)));
				Script->SetParameter(TEXT("Vector2Curve"), CurveDIInput);
				SetIndexer(Script);
				return CreateScriptInputDynamic(Script, ECascadeConvScriptInputType::Vec2);
			}
			if (CurveDI->IsA<UNiagaraDataInterfaceVectorCurve>())
			{
				UCascadeConvScriptContext* Script = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VectorFromCurve), FCascadeConvScriptVersion(1, 0)));
				Script->SetParameter(TEXT("VectorCurve"), CurveDIInput);
				SetIndexer(Script);
				return CreateScriptInputDynamic(Script, ECascadeConvScriptInputType::Vec3);
			}

			UE_LOGF(LogFXConverterV2, Error, "CreateCurveInput: unhandled curve data interface type.");
			return CurveDIInput;
		}

		// make_curve_di for an N-wide set of component key arrays.
		UNiagaraDataInterface* MakeCurveDI(const TArray<TArray<FCascadeConvRichCurveKey>>& ComponentKeys)
		{
			switch (ComponentKeys.Num())
			{
			case 1: return CreateFloatCurveDI(ComponentKeys[0]);
			case 2: return CreateVec2CurveDI(ComponentKeys[0], ComponentKeys[1]);
			case 3: return CreateVec3CurveDI(ComponentKeys[0], ComponentKeys[1], ComponentKeys[2]);
			default:
				UE_LOGF(LogFXConverterV2, Error, "MakeCurveDI: unhandled number of key components.");
				return CreateFloatCurveDI(ComponentKeys.Num() > 0 ? ComponentKeys[0] : TArray<FCascadeConvRichCurveKey>());
			}
		}

		int32 ComponentIndexForComp(EComp C, int32 X, int32 Y, int32 Z)
		{
			switch (C)
			{
			case EComp::X: return X;
			case EComp::Y: return Y;
			case EComp::Z: return Z;
			default: return X;
			}
		}

		UCascadeConvScriptInput* ConvertCurve(UDistribution* Distribution, ECascadeConvDistributionType Type, ECascadeConvDistributionValueType ValueType, const FDistributionConversionOptions& O);

		// __convert_distribution_locked_axes.
		UCascadeConvScriptInput* ConvertLockedAxes(UDistribution* Distribution, const FDistributionConversionOptions& O, EDistributionVectorLockFlags LockedAxes);

		// Cascade parameter distribution -> a User.* parameter (registered on the system) with the input->output remap applied.
		UCascadeConvScriptInput* ConvertParameterDistribution(UDistribution* Distribution, ECascadeConvDistributionValueType ValueType, const FDistributionConversionOptions& O);
	}

	void GetDistributionType(UDistribution* Distribution, ECascadeConvDistributionType& OutType, ECascadeConvDistributionValueType& OutValueType)
	{
		OutType = ECascadeConvDistributionType::NONE;
		OutValueType = ECascadeConvDistributionValueType::NONE;
		if (Distribution == nullptr) { return; }

		// Parameter distributions derive from the Constant types, so they MUST be tested before Const or they'd match it.
		if (Distribution->IsA<UDistributionFloatParameterBase>())		{ OutType = ECascadeConvDistributionType::Parameter; OutValueType = ECascadeConvDistributionValueType::Float; }
		else if (Distribution->IsA<UDistributionVectorParameterBase>())	{ OutType = ECascadeConvDistributionType::Parameter; OutValueType = ECascadeConvDistributionValueType::Vector; }
		else if (Distribution->IsA<UDistributionFloatConstant>())		{ OutType = ECascadeConvDistributionType::Const; OutValueType = ECascadeConvDistributionValueType::Float; }
		else if (Distribution->IsA<UDistributionVectorConstant>())		{ OutType = ECascadeConvDistributionType::Const; OutValueType = ECascadeConvDistributionValueType::Vector; }
		else if (Distribution->IsA<UDistributionFloatConstantCurve>())	{ OutType = ECascadeConvDistributionType::ConstCurve; OutValueType = ECascadeConvDistributionValueType::Float; }
		else if (Distribution->IsA<UDistributionVectorConstantCurve>())	{ OutType = ECascadeConvDistributionType::ConstCurve; OutValueType = ECascadeConvDistributionValueType::Vector; }
		else if (Distribution->IsA<UDistributionFloatUniform>())			{ OutType = ECascadeConvDistributionType::Uniform; OutValueType = ECascadeConvDistributionValueType::Float; }
		else if (Distribution->IsA<UDistributionVectorUniform>())		{ OutType = ECascadeConvDistributionType::Uniform; OutValueType = ECascadeConvDistributionValueType::Vector; }
		else if (Distribution->IsA<UDistributionFloatUniformCurve>())	{ OutType = ECascadeConvDistributionType::UniformCurve; OutValueType = ECascadeConvDistributionValueType::Float; }
		else if (Distribution->IsA<UDistributionVectorUniformCurve>())	{ OutType = ECascadeConvDistributionType::UniformCurve; OutValueType = ECascadeConvDistributionValueType::Vector; }
	}

	void GetDistributionMinMaxValues(UDistribution* Distribution, bool& bOutSuccess, FVector& OutMinValue, FVector& OutMaxValue)
	{
		bOutSuccess = false;
		OutMinValue = FVector::ZeroVector;
		OutMaxValue = FVector::ZeroVector;
		if (Distribution == nullptr) { return; }

		if (UDistributionFloatConstant* FC = Cast<UDistributionFloatConstant>(Distribution))
		{
			OutMinValue = OutMaxValue = FVector(FC->GetValue(), 0.0, 0.0);
			bOutSuccess = true;
		}
		else if (UDistributionVectorConstant* VC = Cast<UDistributionVectorConstant>(Distribution))
		{
			OutMinValue = OutMaxValue = VC->GetValue();
			bOutSuccess = true;
		}
		else if (UDistributionFloatUniform* FU = Cast<UDistributionFloatUniform>(Distribution))
		{
			OutMinValue = FVector(FU->Min, 0.0, 0.0);
			OutMaxValue = FVector(FU->Max, 0.0, 0.0);
			bOutSuccess = true;
		}
		else if (UDistributionVectorUniform* VU = Cast<UDistributionVectorUniform>(Distribution))
		{
			CascadeNiagaraDistributionsPrivate::GetUniformRange(*VU, OutMinValue, OutMaxValue);
			bOutSuccess = true;
		}
		else if (UDistributionFloatConstantCurve* FCC = Cast<UDistributionFloatConstantCurve>(Distribution))
		{
			const TArray<FInterpCurvePoint<float>>& Points = FCC->ConstantCurve.Points;
			if (Points.Num() == 0) { return; }
			float MinV = Points[0].OutVal, MaxV = Points[0].OutVal;
			for (int32 i = 1; i < Points.Num(); ++i) { MinV = FMath::Min(MinV, Points[i].OutVal); MaxV = FMath::Max(MaxV, Points[i].OutVal); }
			OutMinValue = FVector(MinV, 0.0, 0.0);
			OutMaxValue = FVector(MaxV, 0.0, 0.0);
			bOutSuccess = true;
		}
		else if (UDistributionVectorConstantCurve* VCC = Cast<UDistributionVectorConstantCurve>(Distribution))
		{
			const TArray<FInterpCurvePoint<FVector>>& Points = VCC->ConstantCurve.Points;
			if (Points.Num() == 0) { return; }
			OutMinValue = OutMaxValue = Points[0].OutVal;
			for (int32 i = 1; i < Points.Num(); ++i) { OutMinValue = Points[i].OutVal.ComponentMin(OutMinValue); OutMaxValue = Points[i].OutVal.ComponentMax(OutMaxValue); }
			bOutSuccess = true;
		}
		else if (UDistributionFloatUniformCurve* FUC = Cast<UDistributionFloatUniformCurve>(Distribution))
		{
			const TArray<FInterpCurvePoint<FVector2D>>& Points = FUC->ConstantCurve.Points;
			if (Points.Num() == 0) { return; }
			double MinV = Points[0].OutVal.X, MaxV = Points[0].OutVal.Y;
			for (int32 i = 1; i < Points.Num(); ++i) { MinV = FMath::Min(MinV, Points[i].OutVal.X); MaxV = FMath::Max(MaxV, Points[i].OutVal.Y); }
			OutMinValue = FVector(MinV, 0.0, 0.0);
			OutMaxValue = FVector(MaxV, 0.0, 0.0);
			bOutSuccess = true;
		}
		else if (UDistributionVectorUniformCurve* VUC = Cast<UDistributionVectorUniformCurve>(Distribution))
		{
			const FInterpCurveTwoVectors MirroredCurve = CascadeNiagaraDistributionsPrivate::GetMirroredCurve(*VUC);
			const TArray<FInterpCurvePoint<FTwoVectors>>& Points = MirroredCurve.Points;
			if (Points.Num() == 0) { return; }
			// Mirroring can put v2 below v1, so take the range over both.
			OutMinValue = Points[0].OutVal.v1.ComponentMin(Points[0].OutVal.v2);
			OutMaxValue = Points[0].OutVal.v1.ComponentMax(Points[0].OutVal.v2);
			for (int32 i = 1; i < Points.Num(); ++i)
			{
				OutMinValue = OutMinValue.ComponentMin(Points[i].OutVal.v1.ComponentMin(Points[i].OutVal.v2));
				OutMaxValue = OutMaxValue.ComponentMax(Points[i].OutVal.v1.ComponentMax(Points[i].OutVal.v2));
			}
			bOutSuccess = true;
		}
		// Parameter distributions report no static range (bOutSuccess stays false).
	}

	bool GetClampedGpuSpriteStartSize(UParticleModuleTypeDataBase* TypeData, FRawDistributionVector& StartSize, FVector& OutMin, FVector& OutMax)
	{
		// Only GPU sprite type data clamps initial size (CPU sprites, mesh, ribbon, etc. do not).
		if (TypeData == nullptr || !TypeData->IsA<UParticleModuleTypeDataGpu>())
		{
			return false;
		}

		// Only constant/uniform sizes can carry a reversed (Min > Max) component; leave curves/parameters untouched.
		ECascadeConvDistributionType Type;
		ECascadeConvDistributionValueType ValueType;
		GetDistributionType(StartSize.Distribution, Type, ValueType);
		if (Type != ECascadeConvDistributionType::Const && Type != ECascadeConvDistributionType::Uniform)
		{
			return false;
		}

		bool bSuccess = false;
		FVector Min, Max;
		GetDistributionMinMaxValues(StartSize.Distribution, bSuccess, Min, Max);
		if (!bSuccess)
		{
			return false;
		}

		// MaxSize matches the engine's GPU build: the largest component of the Max vector (honours locked axes / mirror flags).
		float MinSize = 0.0f;
		float MaxSize = 0.0f;
		StartSize.GetOutRange(MinSize, MaxSize);

		auto ClampComponent = [MaxSize](double Value) { return FMath::Clamp(Value, -static_cast<double>(MaxSize), static_cast<double>(MaxSize)); };
		const FVector ClampedMin(ClampComponent(Min.X), ClampComponent(Min.Y), ClampComponent(Min.Z));
		const FVector ClampedMax(ClampComponent(Max.X), ClampComponent(Max.Y), ClampComponent(Max.Z));
		if (ClampedMin.Equals(Min) && ClampedMax.Equals(Max))
		{
			return false;
		}

		OutMin = ClampedMin;
		OutMax = ClampedMax;
		return true;
	}

	int32 ExtractCurveChannels(UDistribution* Distribution, TArray<FRichCurve>& OutChannelCurves)
	{
		OutChannelCurves.Reset();
		if (Distribution == nullptr)
		{
			return 0;
		}

		// Constant curves keep their authored keys (times/tangents) via the engine's FInterpCurvePoint -> FRichCurveKey conversion.
		if (const UDistributionFloatConstantCurve* FloatCurve = Cast<UDistributionFloatConstantCurve>(Distribution))
		{
			TArray<FRichCurveKey> Keys;
			for (const FInterpCurvePoint<float>& Point : FloatCurve->ConstantCurve.Points)
			{
				Keys.Emplace(CascadeNiagaraDistributionsPrivate::KeepStoredTangents(FRichCurveKey(Point)));
			}
			OutChannelCurves.AddDefaulted_GetRef().SetKeys(CascadeNiagaraDistributionsPrivate::DropCoincidentKeys(MoveTemp(Keys)));
			return 1;
		}
		if (const UDistributionVectorConstantCurve* VectorCurve = Cast<UDistributionVectorConstantCurve>(Distribution))
		{
			for (int32 Channel = 0; Channel < 3; ++Channel)
			{
				TArray<FRichCurveKey> Keys;
				for (const FInterpCurvePoint<FVector>& Point : VectorCurve->ConstantCurve.Points)
				{
					Keys.Emplace(CascadeNiagaraDistributionsPrivate::KeepStoredTangents(FRichCurveKey(Point, Channel)));
				}
				OutChannelCurves.AddDefaulted_GetRef().SetKeys(CascadeNiagaraDistributionsPrivate::DropCoincidentKeys(MoveTemp(Keys)));
			}
			return 3;
		}
		// Uniform curves are a per-particle random between a min and max curve; the stateless pipeline has no equivalent,
		// so collapse them to the mean of the two edges.
		if (const UDistributionFloatUniformCurve* FloatUniformCurve = Cast<UDistributionFloatUniformCurve>(Distribution))
		{
			FRichCurve& Curve = OutChannelCurves.AddDefaulted_GetRef();
			for (const FInterpCurvePoint<FVector2D>& Point : FloatUniformCurve->ConstantCurve.Points)
			{
				Curve.AddKey(Point.InVal, static_cast<float>(0.5 * (Point.OutVal.X + Point.OutVal.Y)));
			}
			return 1;
		}
		if (const UDistributionVectorUniformCurve* VectorUniformCurve = Cast<UDistributionVectorUniformCurve>(Distribution))
		{
			OutChannelCurves.AddDefaulted(3);
			for (const FInterpCurvePoint<FTwoVectors>& Point : VectorUniformCurve->ConstantCurve.Points)
			{
				const FTwoVectors& TwoVectors = Point.OutVal;
				OutChannelCurves[0].AddKey(Point.InVal, static_cast<float>(0.5 * (TwoVectors.v1.X + TwoVectors.v2.X)));
				OutChannelCurves[1].AddKey(Point.InVal, static_cast<float>(0.5 * (TwoVectors.v1.Y + TwoVectors.v2.Y)));
				OutChannelCurves[2].AddKey(Point.InVal, static_cast<float>(0.5 * (TwoVectors.v1.Z + TwoVectors.v2.Z)));
			}
			return 3;
		}
		return 0;
	}

	static TArray<EDistributionVectorLockFlags> GetDistributionLockedAxes(UDistribution* Distribution)
	{
		TArray<EDistributionVectorLockFlags> Out;
		// A parameter's GetValue remaps each component on its own and never applies the inherited lock.
		if (Distribution->IsA<UDistributionVectorParameterBase>()) { Out.Add(EDVLF_None); }
		else if (UDistributionVectorConstant* DC = Cast<UDistributionVectorConstant>(Distribution)) { Out.Add(DC->LockedAxes); }
		else if (UDistributionVectorUniform* DU = Cast<UDistributionVectorUniform>(Distribution)) { Out.Add(DU->LockedAxes); }
		else if (UDistributionVectorConstantCurve* DCC = Cast<UDistributionVectorConstantCurve>(Distribution)) { Out.Add(DCC->LockedAxes); }
		else if (UDistributionVectorUniformCurve* DUC = Cast<UDistributionVectorUniformCurve>(Distribution)) { for (TEnumAsByte<EDistributionVectorLockFlags>& F : DUC->LockedAxes) { Out.Add(F); } }
		else { Out.Add(EDVLF_None); }
		return Out;
	}

	bool DistributionAlwaysEqualsFloat(UDistribution* Distribution, float Value)
	{
		ECascadeConvDistributionType Type;
		ECascadeConvDistributionValueType ValueType;
		GetDistributionType(Distribution, Type, ValueType);

		if (ValueType == ECascadeConvDistributionValueType::Float)
		{
			if (Type == ECascadeConvDistributionType::Const)
			{
				const UDistributionFloatConstant* Const = Cast<UDistributionFloatConstant>(Distribution);
				return Const && Const->GetValue() == Value;
			}
			if (Type == ECascadeConvDistributionType::Uniform)
			{
				const UDistributionFloatUniform* Uniform = Cast<UDistributionFloatUniform>(Distribution);
				return Uniform && Uniform->Min == Value && Uniform->Max == Value;
			}
		}
		else if (ValueType == ECascadeConvDistributionValueType::Vector)
		{
			const FVector Target(Value, Value, Value);
			if (Type == ECascadeConvDistributionType::Const)
			{
				const UDistributionVectorConstant* Const = Cast<UDistributionVectorConstant>(Distribution);
				return Const && Const->GetValue() == Target;
			}
			if (Type == ECascadeConvDistributionType::Uniform)
			{
				const UDistributionVectorUniform* Uniform = Cast<UDistributionVectorUniform>(Distribution);
				if (Uniform == nullptr)
				{
					return false;
				}
				FVector Min;
				FVector Max;
				CascadeNiagaraDistributionsPrivate::GetUniformRange(*Uniform, Min, Max);
				return Min == Target && Max == Target;
			}
		}
		return false;
	}

	bool DistributionComponentAlwaysEquals(UDistribution* Distribution, float Value, FDistributionConversionOptions::EVectorComponent Component)
	{
		using namespace CascadeNiagaraDistributionsPrivate;

		ECascadeConvDistributionType Type;
		ECascadeConvDistributionValueType ValueType;
		GetDistributionType(Distribution, Type, ValueType);
		if (ValueType != ECascadeConvDistributionValueType::Vector) { return false; }

		auto Pick = [Component](const FVector& V) -> float
		{
			switch (Component)
			{
			case EComp::Y: return V.Y;
			case EComp::Z: return V.Z;
			default: return V.X;
			}
		};

		if (Type == ECascadeConvDistributionType::Const)
		{
			const UDistributionVectorConstant* Const = Cast<UDistributionVectorConstant>(Distribution);
			return Const && Pick(Const->GetValue()) == Value;
		}
		if (Type == ECascadeConvDistributionType::Uniform)
		{
			const UDistributionVectorUniform* Uniform = Cast<UDistributionVectorUniform>(Distribution);
			if (Uniform == nullptr)
			{
				return false;
			}
			FVector Min;
			FVector Max;
			GetUniformRange(*Uniform, Min, Max);
			return Pick(Min) == Value && Pick(Max) == Value;
		}
		return false;
	}

	UCascadeConvScriptInput* CreateScriptInputRandomRangeFloat(float Min, float Max, const FDistributionConversionOptions& Options)
	{
		using namespace CascadeNiagaraDistributionsPrivate;
		return MakeRandomRangeFromValues(FVal::Scalar(Min), FVal::Scalar(Max), Options);
	}

	UCascadeConvScriptInput* CreateScriptInputRandomRangeVector(const FVector& Min, const FVector& Max, const FDistributionConversionOptions& Options)
	{
		using namespace CascadeNiagaraDistributionsPrivate;
		return MakeRandomRangeFromValues(FVal::Vec(Min), FVal::Vec(Max), Options);
	}

	UCascadeConvScriptInput* CreateScriptInputForDistribution(UDistribution* Distribution, FName CurveIndex)
	{
		using namespace CascadeNiagaraDistributionsPrivate;
		FDistributionConversionOptions Options;
		Options.CurveIndex.Set<FName>(CurveIndex);
		return CreateScriptInputForDistribution(Distribution, Options);
	}

	UCascadeConvScriptInput* CreateScriptInputForDistribution(UDistribution* Distribution, const FDistributionConversionOptions& InOptions)
	{
		using namespace CascadeNiagaraDistributionsPrivate;
		FDistributionConversionOptions Options = InOptions;

		ECascadeConvDistributionType Type;
		ECascadeConvDistributionValueType ValueType;
		GetDistributionType(Distribution, Type, ValueType);

		// One Use Extremes pick covers every axis, and a baked constant has no randoms to share, so the locked values are
		// resolved here rather than split per axis below.
		const UDistributionVectorUniform* VectorUniform = Cast<UDistributionVectorUniform>(Distribution);
		if (VectorUniform != nullptr && (VectorUniform->bUseExtremes || VectorUniform->Min == VectorUniform->Max) && Options.TargetVectorComponent == EComp::None && Options.bEvaluateLockedAxes)
		{
			FVector Min;
			FVector Max;
			GetUniformRange(*VectorUniform, Min, Max);
			return MakeRandomRangeFromValues(FVal::Vec(Min), FVal::Vec(Max), Options, VectorUniform->bUseExtremes);
		}

		// Locked-axes handling for vector distributions with no explicit target component.
		if (ValueType == ECascadeConvDistributionValueType::Vector && Options.TargetVectorComponent == EComp::None && Options.bEvaluateLockedAxes)
		{
			const TArray<EDistributionVectorLockFlags> LockedAxesList = GetDistributionLockedAxes(Distribution);
			// The split builds a Vec3; a Vec2 drops Z, so of the pair locks only XY ties its components.
			const bool bVec2Target = Options.TargetTypeWidth.IsSet() && *Options.TargetTypeWidth == ECascadeConvScriptInputType::Vec2;
			if (LockedAxesList.Num() == 1)
			{
				const EDistributionVectorLockFlags A = LockedAxesList[0];
				if (bVec2Target && A == EDVLF_XY)
				{
					Options.TargetVectorComponent = EComp::X;
				}
				else if (!bVec2Target && (A == EDVLF_XY || A == EDVLF_YZ || A == EDVLF_XZ))
				{
					return ConvertLockedAxes(Distribution, Options, A);
				}
				if (A == EDVLF_XYZ)
				{
					if (!Options.TargetTypeWidth.IsSet()) { Options.TargetTypeWidth = ECascadeConvScriptInputType::Vec3; }
					Options.TargetVectorComponent = EComp::X;
				}
			}
			else if (LockedAxesList.Num() == 2)
			{
				const EDistributionVectorLockFlags A = LockedAxesList[0];
				const EDistributionVectorLockFlags B = LockedAxesList[1];
				if (A == B)
				{
					if (bVec2Target && A == EDVLF_XY)
					{
						Options.TargetVectorComponent = EComp::X;
					}
					else if (!bVec2Target && (A == EDVLF_XY || A == EDVLF_YZ || A == EDVLF_XZ))
					{
						return ConvertLockedAxes(Distribution, Options, A);
					}
				}
				else
				{
					auto Indices = [](EDistributionVectorLockFlags F) -> FVector
					{
						switch (F)
						{
						case EDVLF_XY: return FVector(0, 0, 2);
						case EDVLF_YZ: return FVector(0, 1, 1);
						case EDVLF_XZ: return FVector(0, 1, 0);
						case EDVLF_XYZ: return FVector(0, 0, 0);
						default: return FVector(0, 1, 2);
						}
					};
					Options.SpecificCurveKeyIndices = { Indices(A), Indices(B) };
				}
			}
		}

		switch (Type)
		{
		case ECascadeConvDistributionType::Const:
			if (ValueType == ECascadeConvDistributionValueType::Float)
			{
				return MakeConstInput(FVal::Scalar(Cast<UDistributionFloatConstant>(Distribution)->GetValue()), Options);
			}
			return MakeConstInput(FVal::Vec(Cast<UDistributionVectorConstant>(Distribution)->GetValue()), Options);

		case ECascadeConvDistributionType::Uniform:
			if (ValueType == ECascadeConvDistributionValueType::Float)
			{
				const UDistributionFloatUniform* U = Cast<UDistributionFloatUniform>(Distribution);
				return MakeRandomRangeFromValues(FVal::Scalar(U->Min), FVal::Scalar(U->Max), Options);
			}
			else
			{
				const UDistributionVectorUniform* U = Cast<UDistributionVectorUniform>(Distribution);
				FVector Min;
				FVector Max;
				GetUniformRange(*U, Min, Max);
				return MakeRandomRangeFromValues(FVal::Vec(Min), FVal::Vec(Max), Options, U->bUseExtremes);
			}

		case ECascadeConvDistributionType::ConstCurve:
		case ECascadeConvDistributionType::UniformCurve:
			return ConvertCurve(Distribution, Type, ValueType, Options);

		case ECascadeConvDistributionType::Parameter:
			return ConvertParameterDistribution(Distribution, ValueType, Options);

		default:
			UE_LOGF(LogFXConverterV2, Error, "Unknown distribution type encountered in CreateScriptInputForDistribution.");
			return CreateScriptInputFloat(0.0f);
		}
	}

	namespace CascadeNiagaraDistributionsPrivate
	{
		// Only enabled LOD 0 modules are converted (a disabled emitter's too), so other modules' parameters cannot clash with converted ones.
		bool IsInConvertedModule(const UObject& Object)
		{
			const UParticleModule* Module = Object.GetTypedOuter<UParticleModule>();
			const UParticleSystem* ParticleSystem = Object.GetTypedOuter<UParticleSystem>();
			if (Module == nullptr || !Module->bEnabled || ParticleSystem == nullptr)
			{
				return false;
			}
			for (const UParticleEmitter* CascadeEmitter : ParticleSystem->Emitters)
			{
				const UParticleLODLevel* Lod = CascadeEmitter != nullptr && CascadeEmitter->LODLevels.Num() > 0 ? CascadeEmitter->LODLevels[0].Get() : nullptr;
				if (Lod != nullptr && (Lod->Modules.Contains(Module) || Lod->SpawnModule.Get() == Module || Lod->RequiredModule.Get() == Module || Lod->TypeDataModule.Get() == Module))
				{
					return true;
				}
			}
			return false;
		}

		// Cascade keeps float and vector instance parameters apart, so a vector sharing a float's name gets its own User parameter.
		FString GetVectorParameterUserName(const UDistributionVectorParameterBase& Distribution)
		{
			const FString UserName = TEXT("User.") + Distribution.ParameterName.ToString();
			const UParticleSystem* ParticleSystem = Distribution.GetTypedOuter<UParticleSystem>();
			if (ParticleSystem == nullptr)
			{
				return UserName;
			}

			TArray<UObject*> Objects;
			GetObjectsWithOuter(ParticleSystem, Objects, EGetObjectsFlags::IncludeNestedObjects);
			bool bAlsoFloat = false;
			TSet<FName> ParameterNames;
			for (const UObject* Object : Objects)
			{
				if (!IsInConvertedModule(*Object))
				{
					continue;
				}
				if (const UDistributionFloatParameterBase* FloatParameter = Cast<UDistributionFloatParameterBase>(Object))
				{
					bAlsoFloat |= FloatParameter->ParameterName == Distribution.ParameterName;
					ParameterNames.Add(FloatParameter->ParameterName);
				}
				else if (const UDistributionVectorParameterBase* VectorParameter = Cast<UDistributionVectorParameterBase>(Object))
				{
					ParameterNames.Add(VectorParameter->ParameterName);
				}
			}
			if (!bAlsoFloat)
			{
				return UserName;
			}

			FString VectorName = Distribution.ParameterName.ToString() + TEXT("_Vector");
			for (int32 Suffix = 2; ParameterNames.Contains(FName(*VectorName)); ++Suffix)
			{
				VectorName = FString::Printf(TEXT("%s_Vector%d"), *Distribution.ParameterName.ToString(), Suffix);
			}
			const FString VectorUserName = TEXT("User.") + VectorName;
			UE_LOGF(LogFXConverterV2, Warning, "\"%ls\" in %ls is both a float and a vector parameter; the vector converts to \"%ls\".", *Distribution.ParameterName.ToString(), *ParticleSystem->GetName(), *VectorUserName);
			return VectorUserName;
		}

		// abs(x) via length((x,0,0)) — Niagara has no scalar-abs dynamic input.
		UCascadeConvScriptInput* MakeAbsFloat(UCascadeConvScriptInput* Input)
		{
			UCascadeConvScriptContext* MakeVec = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeVector)));
			MakeVec->SetParameter(TEXT("X"), Input);
			MakeVec->SetParameter(TEXT("Y"), CreateScriptInputFloat(0.0f));
			MakeVec->SetParameter(TEXT("Z"), CreateScriptInputFloat(0.0f));
			UCascadeConvScriptContext* Length = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VectorLengthSafe)));
			Length->SetParameter(TEXT("Vector"), CreateScriptInputDynamic(MakeVec, ECascadeConvScriptInputType::Vec3));
			return CreateScriptInputDynamic(Length, ECascadeConvScriptInputType::Float);
		}

		// Reproduce UDistribution*ParameterBase::GetValue's per-scalar remap: Direct -> raw; else (optional abs) then
		// clamp to [MinIn,MaxIn] and map linearly to [MinOut,MaxOut] (constant MinOut when MaxIn<=MinIn, gradient 0).
		UCascadeConvScriptInput* BuildRemappedFloat(UCascadeConvScriptInput* Link, float MinIn, float MaxIn, float MinOut, float MaxOut, DistributionParamMode Mode)
		{
			if (Mode == DPM_Direct)
			{
				return Link;
			}
			if (MaxIn <= MinIn)
			{
				return CreateScriptInputFloat(MinOut);
			}

			auto AddConst = [](UCascadeConvScriptInput* In, float C) -> UCascadeConvScriptInput*
			{
				UCascadeConvScriptContext* S = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddFloats)));
				S->SetParameter(TEXT("A"), In);
				S->SetParameter(TEXT("B"), CreateScriptInputFloat(C));
				return CreateScriptInputDynamic(S, ECascadeConvScriptInputType::Float);
			};
			auto MulConst = [](UCascadeConvScriptInput* In, float C) -> UCascadeConvScriptInput*
			{
				UCascadeConvScriptContext* S = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
				S->SetParameter(TEXT("A"), In);
				S->SetParameter(TEXT("B"), CreateScriptInputFloat(C));
				return CreateScriptInputDynamic(S, ECascadeConvScriptInputType::Float);
			};

			UCascadeConvScriptInput* Cur = (Mode == DPM_Abs) ? MakeAbsFloat(Link) : Link;

			// alpha = clamp((value - MinIn) / (MaxIn - MinIn), 0, 1)
			if (MinIn != 0.0f) { Cur = AddConst(Cur, -MinIn); }
			const float InRange = MaxIn - MinIn;
			if (InRange != 1.0f) { Cur = MulConst(Cur, 1.0f / InRange); }
			UCascadeConvScriptContext* Clamp = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_ClampFloat)));
			Clamp->SetParameter(TEXT("Float"), Cur);
			Clamp->SetParameter(TEXT("Min"), CreateScriptInputFloat(0.0f));
			Clamp->SetParameter(TEXT("Max"), CreateScriptInputFloat(1.0f));
			Cur = CreateScriptInputDynamic(Clamp, ECascadeConvScriptInputType::Float);

			// output = MinOut + alpha * (MaxOut - MinOut)
			const float OutRange = MaxOut - MinOut;
			if (OutRange != 1.0f) { Cur = MulConst(Cur, OutRange); }
			if (MinOut != 0.0f) { Cur = AddConst(Cur, MinOut); }
			return Cur;
		}

		ECascadeConvRandomParameterMode GetRandomParameterMode()
		{
			const UCascadeConvSystemContext* Ctx = GetActiveConversion();
			return Ctx != nullptr ? Ctx->GetRandomParameterMode() : ECascadeConvRandomParameterMode::IgnoreAndWarn;
		}

		// Cascade Scalar/VectorRand picks between <Name>_Low and <Name>; the CascadeRandom dynamic inputs return <Name> when the range is off.
		// Cascade falls back to each distribution's own Constant while the parameter is unset. When distributions sharing a
		// User parameter disagree, it defaults to the unset marker and each read swaps the marker for its own fallback.
		UCascadeConvScriptInput* ReadUserParameter(const FString& UserName, ECascadeConvScriptInputType Type, const FVector* UnsetFallback)
		{
			if (UnsetFallback == nullptr)
			{
				return CreateScriptInputLinkedParameter(UserName, Type);
			}

			const bool bVector = Type == ECascadeConvScriptInputType::Vec3;
			UCascadeConvScriptInput* MarkerTest = CreateScriptInputLinkedParameter(UserName, Type);
			if (bVector)
			{
				UCascadeConvScriptContext* Extract = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_FloatFromVector)));
				Extract->SetParameter(TEXT("Vector"), MarkerTest);
				Extract->SetParameter(TEXT("Channel"), CreateScriptInputEnum(CascadeConvPaths::Enum_Vec3Channel, TEXT("X")));
				MarkerTest = CreateScriptInputDynamic(Extract, ECascadeConvScriptInputType::Float);
			}
			UCascadeConvScriptContext* IsUnset = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SetBoolByFloatComparison)));
			// Not an exact match: interpolated spawn blends User parameters between frames, which can round the marker.
			IsUnset->SetParameter(TEXT("A"), MarkerTest);
			IsUnset->SetParameter(TEXT("ComparisonType"), CreateScriptInputEnum(CascadeConvPaths::Enum_BooleanLogicOps, TEXT("Greater Than")));
			IsUnset->SetParameter(TEXT("B"), CreateScriptInputFloat(0.5f * RandomParameterUnsetLowValue));

			UCascadeConvScriptContext* Select = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(bVector ? CascadeConvPaths::DI_MakeCustomVectorFromBool : CascadeConvPaths::DI_MakeCustomFloatFromBool)));
			Select->SetParameter(TEXT("Bool"), CreateScriptInputDynamic(IsUnset, ECascadeConvScriptInputType::Bool));
			Select->SetParameter(bVector ? TEXT("True Vector") : TEXT("True Float"), bVector ? CreateScriptInputVector(*UnsetFallback) : CreateScriptInputFloat(float(UnsetFallback->X)));
			Select->SetParameter(bVector ? TEXT("False Vector") : TEXT("False Float"), CreateScriptInputLinkedParameter(UserName, Type));
			return CreateScriptInputDynamic(Select, Type);
		}

		// Whether another parameter distribution in the Cascade system reads the same name and kind with a different Constant.
		template<typename TParameterDistribution>
		bool HasDivergentFallback(const TParameterDistribution& Distribution)
		{
			const UParticleSystem* ParticleSystem = Distribution.template GetTypedOuter<UParticleSystem>();
			if (ParticleSystem == nullptr)
			{
				return false;
			}

			TArray<UObject*> Objects;
			GetObjectsWithOuter(ParticleSystem, Objects, EGetObjectsFlags::IncludeNestedObjects);
			return Objects.ContainsByPredicate([&Distribution](const UObject* Object)
			{
				const TParameterDistribution* Other = Cast<TParameterDistribution>(Object);
				return Other != nullptr && IsInConvertedModule(*Other) && Other->ParameterName == Distribution.ParameterName && Other->Constant != Distribution.Constant;
			});
		}

		UCascadeConvScriptInput* MakeParameterValue(const FString& UserName, ECascadeConvScriptInputType Type, ECascadeConvRandomParameterMode Mode, const FVector* UnsetFallback = nullptr)
		{
			if (Mode == ECascadeConvRandomParameterMode::IgnoreAndWarn)
			{
				return ReadUserParameter(UserName, Type, UnsetFallback);
			}

			const bool bGateOnBool = Mode == ECascadeConvRandomParameterMode::LowWithBoolGate;
			UCascadeConvScriptContext* Random = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(Type == ECascadeConvScriptInputType::Vec3 ? CascadeConvPaths::DI_CascadeRandomVector : CascadeConvPaths::DI_CascadeRandomFloat)));
			Random->SetParameter(TEXT("Value"), ReadUserParameter(UserName, Type, UnsetFallback));
			Random->SetParameter(TEXT("Low"), CreateScriptInputLinkedParameter(UserName + TEXT("_Low"), Type));
			Random->SetParameter(TEXT("GateOnBool"), CreateScriptInputBool(bGateOnBool));
			if (bGateOnBool)
			{
				Random->SetParameter(TEXT("UseLow"), CreateScriptInputLinkedParameter(UserName + TEXT("_UseRange"), ECascadeConvScriptInputType::Bool));
			}
			else
			{
				Random->SetParameter(TEXT("LowUnsetMarker"), CreateScriptInputFloat(RandomParameterUnsetLowValue));
			}
			return CreateScriptInputDynamic(Random, Type);
		}

		// Expose <Name>_Low (and the _UseRange gate) for the selected random parameter mode.
		void RegisterRandomParameterInputs(const FString& UserName, const FNiagaraTypeDefinition& Type, TConstArrayView<uint8> NameDefault, TConstArrayView<uint8> MarkerDefault)
		{
			UCascadeConvSystemContext* Ctx = GetActiveConversion();
			if (Ctx == nullptr)
			{
				return;
			}

			Ctx->AddRandomParameterUserName(UserName);
			switch (Ctx->GetRandomParameterMode())
			{
			case ECascadeConvRandomParameterMode::LowWithMarkerValue:
				Ctx->RegisterUserParameter(UserName + TEXT("_Low"), Type, MarkerDefault);
				break;
			case ECascadeConvRandomParameterMode::LowWithBoolGate:
			{
				const FNiagaraBool UseRange(false);
				Ctx->RegisterUserParameter(UserName + TEXT("_Low"), Type, NameDefault);
				Ctx->RegisterUserParameter(UserName + TEXT("_UseRange"), FNiagaraTypeDefinition::GetBoolDef(), MakeArrayView(reinterpret_cast<const uint8*>(&UseRange), sizeof(FNiagaraBool)));
				break;
			}
			default:
				break;
			}
		}

		// Vector remap: per component (ParamModes can differ per axis), extract -> BuildRemappedFloat -> MakeVector.
		UCascadeConvScriptInput* BuildRemappedVector(const FString& UserName, ECascadeConvRandomParameterMode RandomMode, const FVector& MinIn, const FVector& MaxIn, const FVector& MinOut, const FVector& MaxOut, const TEnumAsByte<DistributionParamMode> Modes[3], const FVector* UnsetFallback)
		{
			if (Modes[0] == DPM_Direct && Modes[1] == DPM_Direct && Modes[2] == DPM_Direct)
			{
				return MakeParameterValue(UserName, ECascadeConvScriptInputType::Vec3, RandomMode, UnsetFallback);
			}

			const TCHAR* Channels[3] = { TEXT("X"), TEXT("Y"), TEXT("Z") };
			auto Component = [&](int32 Idx) -> UCascadeConvScriptInput*
			{
				// A fresh input chain per component (SetParameter takes ownership of the input's clipboard data).
				UCascadeConvScriptContext* Extract = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_FloatFromVector)));
				Extract->SetParameter(TEXT("Vector"), MakeParameterValue(UserName, ECascadeConvScriptInputType::Vec3, RandomMode, UnsetFallback));
				Extract->SetParameter(TEXT("Channel"), CreateScriptInputEnum(CascadeConvPaths::Enum_Vec3Channel, Channels[Idx]));
				UCascadeConvScriptInput* Comp = CreateScriptInputDynamic(Extract, ECascadeConvScriptInputType::Float);
				return BuildRemappedFloat(Comp, (float)MinIn[Idx], (float)MaxIn[Idx], (float)MinOut[Idx], (float)MaxOut[Idx], Modes[Idx]);
			};

			UCascadeConvScriptContext* Make = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeVector)));
			Make->SetParameter(TEXT("X"), Component(0));
			Make->SetParameter(TEXT("Y"), Component(1));
			Make->SetParameter(TEXT("Z"), Component(2));
			return CreateScriptInputDynamic(Make, ECascadeConvScriptInputType::Vec3);
		}

		UCascadeConvScriptInput* ConvertParameterDistribution(UDistribution* Distribution, ECascadeConvDistributionValueType ValueType, const FDistributionConversionOptions& O)
		{
			auto Register = [](const FString& UserName, const FNiagaraTypeDefinition& Type, TConstArrayView<uint8> DefaultData)
			{
				if (UCascadeConvSystemContext* Ctx = GetActiveConversion())
				{
					Ctx->RegisterUserParameter(UserName, Type, DefaultData);
				}
			};

			if (ValueType == ECascadeConvDistributionValueType::Float)
			{
				UDistributionFloatParameterBase* P = Cast<UDistributionFloatParameterBase>(Distribution);
				if (P == nullptr) { return CreateScriptInputFloat(0.0f); }
				// No parameter name to link to: fall back to the constant default rather than a broken "User." link.
				if (P->ParameterName.IsNone()) { return ExpandValueWidth(CreateScriptInputFloat(P->Constant), O.TargetTypeWidth); }

				const FString UserName = TEXT("User.") + P->ParameterName.ToString();
				const float Default = P->Constant;
				const float Marker = RandomParameterUnsetLowValue;
				const FVector UnsetFallback(P->Constant);
				const bool bDivergent = HasDivergentFallback(*P);
				Register(UserName, FNiagaraTypeDefinition::GetFloatDef(), MakeArrayView(reinterpret_cast<const uint8*>(bDivergent ? &Marker : &Default), sizeof(float)));
				RegisterRandomParameterInputs(UserName, FNiagaraTypeDefinition::GetFloatDef(), MakeArrayView(reinterpret_cast<const uint8*>(&Default), sizeof(float)), MakeArrayView(reinterpret_cast<const uint8*>(&Marker), sizeof(float)));

				UCascadeConvScriptInput* Value = MakeParameterValue(UserName, ECascadeConvScriptInputType::Float, GetRandomParameterMode(), bDivergent ? &UnsetFallback : nullptr);
				UCascadeConvScriptInput* Result = BuildRemappedFloat(Value, P->MinInput, P->MaxInput, P->MinOutput, P->MaxOutput, P->ParamMode);
				return ExpandValueWidth(Result, O.TargetTypeWidth);
			}

			UDistributionVectorParameterBase* V = Cast<UDistributionVectorParameterBase>(Distribution);
			if (V == nullptr) { return CreateScriptInputVector(FVector::ZeroVector); }
			if (V->ParameterName.IsNone()) { return MakeConstInput(FVal::Vec(V->Constant), O); }

			const FString UserName = GetVectorParameterUserName(*V);
			const FVector3f Default(V->Constant);
			const FVector3f Marker(RandomParameterUnsetLowValue);
			const bool bDivergent = HasDivergentFallback(*V);
			Register(UserName, FNiagaraTypeDefinition::GetVec3Def(), MakeArrayView(reinterpret_cast<const uint8*>(bDivergent ? &Marker : &Default), sizeof(FVector3f)));
			RegisterRandomParameterInputs(UserName, FNiagaraTypeDefinition::GetVec3Def(), MakeArrayView(reinterpret_cast<const uint8*>(&Default), sizeof(FVector3f)), MakeArrayView(reinterpret_cast<const uint8*>(&Marker), sizeof(FVector3f)));

			UCascadeConvScriptInput* Result = BuildRemappedVector(UserName, GetRandomParameterMode(), V->MinInput, V->MaxInput, V->MinOutput, V->MaxOutput, V->ParamModes, bDivergent ? &V->Constant : nullptr);

			// Honor a requested single-component extraction, consistent with the other distribution cases.
			if (O.TargetVectorComponent != EComp::None)
			{
				const TCHAR* Ch = (O.TargetVectorComponent == EComp::Y) ? TEXT("Y") : (O.TargetVectorComponent == EComp::Z) ? TEXT("Z") : TEXT("X");
				UCascadeConvScriptContext* Extract = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_FloatFromVector)));
				Extract->SetParameter(TEXT("Vector"), Result);
				Extract->SetParameter(TEXT("Channel"), CreateScriptInputEnum(CascadeConvPaths::Enum_Vec3Channel, Ch));
				return ExpandValueWidth(CreateScriptInputDynamic(Extract, ECascadeConvScriptInputType::Float), O.TargetTypeWidth);
			}
			return ExpandValueWidth(Result, O.TargetTypeWidth);
		}

		UCascadeConvScriptInput* ConvertLockedAxes(UDistribution* Distribution, const FDistributionConversionOptions& O, EDistributionVectorLockFlags LockedAxes)
		{
			FDistributionConversionOptions Opt2; // double component
			Opt2.TargetTypeWidth = ECascadeConvScriptInputType::Float;
			Opt2.bEvaluateLockedAxes = false;
			Opt2.CurveIndex = O.CurveIndex;

			FDistributionConversionOptions Opt1; // single component
			Opt1.TargetTypeWidth = ECascadeConvScriptInputType::Float;
			Opt1.bEvaluateLockedAxes = false;
			Opt1.CurveIndex = O.CurveIndex;

			const TCHAR* ChannelsName = TEXT("XY");
			switch (LockedAxes)
			{
			case EDVLF_XY: Opt2.TargetVectorComponent = EComp::X; Opt1.TargetVectorComponent = EComp::Z; ChannelsName = TEXT("XY"); break;
			case EDVLF_YZ: Opt2.TargetVectorComponent = EComp::Y; Opt1.TargetVectorComponent = EComp::X; ChannelsName = TEXT("YZ"); break;
			case EDVLF_XZ: Opt2.TargetVectorComponent = EComp::X; Opt1.TargetVectorComponent = EComp::Y; ChannelsName = TEXT("XZ"); break;
			default:
				UE_LOGF(LogFXConverterV2, Error, "ConvertLockedAxes: locked axes were not XY, YZ or XZ.");
				break;
			}

			UCascadeConvScriptContext* SplitScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SplitVector), FCascadeConvScriptVersion(1, 0)));
			SplitScript->SetParameter(TEXT("Double Component Vector Channels"), CreateScriptInputEnum(CascadeConvPaths::Enum_CascadeNiagaraTwoVecChannels, ChannelsName));
			SplitScript->SetParameter(TEXT("Double Component"), CreateScriptInputForDistribution(Distribution, Opt2));
			SplitScript->SetParameter(TEXT("Single Component"), CreateScriptInputForDistribution(Distribution, Opt1));
			return CreateScriptInputDynamic(SplitScript, ECascadeConvScriptInputType::Vec3);
		}

		UCascadeConvScriptInput* GetCurveIndexerAsScriptInput(const FDistributionConversionOptions& O)
		{
			UCascadeConvSystemContext* Conversion = GetActiveConversion();
			if (Conversion != nullptr && O.CurveIndex.IsType<FName>() && O.CurveIndex.Get<FName>() == CascadeConvPaths::Attr_EmitterLoopedAge)
			{
				Conversion->NoteEmitterTimeCurve();
				UCascadeConvScriptContext* ToFloat = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_FloatFromInt)));
				ToFloat->SetParameter(TEXT("Int"), CreateScriptInputLinkedParameter(CascadeConvPaths::Attr_CascadeEmitterTime.ToString(), ECascadeConvScriptInputType::Int));
				UCascadeConvScriptContext* ToSeconds = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
				ToSeconds->SetParameter(TEXT("A"), CreateScriptInputDynamic(ToFloat, ECascadeConvScriptInputType::Float));
				ToSeconds->SetParameter(TEXT("B"), CreateScriptInputFloat(CascadeConv::EmitterTimeSecondsPerStep));
				return CreateScriptInputDynamic(ToSeconds, ECascadeConvScriptInputType::Float);
			}
			if (O.CurveIndex.IsType<FName>())
			{
				return CreateScriptInputLinkedParameter(O.CurveIndex.Get<FName>().ToString(), ECascadeConvScriptInputType::Float);
			}
			return O.CurveIndex.Get<UCascadeConvScriptInput*>();
		}

		UCascadeConvScriptInput* ConvertCurve(UDistribution* Distribution, ECascadeConvDistributionType Type, ECascadeConvDistributionValueType ValueType, const FDistributionConversionOptions& O)
		{
			const EComp Comp = O.TargetVectorComponent;
			const TOptional<ECascadeConvScriptInputType> Width = O.TargetTypeWidth;
			UCascadeConvScriptInput* Indexer = GetCurveIndexerAsScriptInput(O);

			// Default per-vector key swizzle indices.
			int32 AX = 0, AY = 1, AZ = 2, BX = 3, BY = 4, BZ = 5;
			if (O.SpecificCurveKeyIndices.Num() > 0)
			{
				AX = (int32)O.SpecificCurveKeyIndices[0].X; AY = (int32)O.SpecificCurveKeyIndices[0].Y; AZ = (int32)O.SpecificCurveKeyIndices[0].Z;
			}
			if (O.SpecificCurveKeyIndices.Num() > 1)
			{
				BX = (int32)O.SpecificCurveKeyIndices[1].X + 3; BY = (int32)O.SpecificCurveKeyIndices[1].Y + 3; BZ = (int32)O.SpecificCurveKeyIndices[1].Z + 3;
			}
			const int32 CompIdxA = ComponentIndexForComp(Comp, AX, AY, AZ);
			const int32 CompIdxB = ComponentIndexForComp(Comp, BX, BY, BZ);

			// Key indices for a given width.
			auto IndicesForWidth = [](const TOptional<ECascadeConvScriptInputType>& W, int32 X, int32 Y, int32 Z) -> TArray<int32>
			{
				if (!W.IsSet()) { return { X, Y, Z }; }
				switch (*W)
				{
				case ECascadeConvScriptInputType::Float: return { X };
				case ECascadeConvScriptInputType::Vec2: return { X, Y };
				default: return { X, Y, Z };
				}
			};

			if (Type == ECascadeConvDistributionType::ConstCurve && ValueType == ECascadeConvDistributionValueType::Float)
			{
				const FInterpCurveFloat& Curve = Cast<UDistributionFloatConstantCurve>(Distribution)->ConstantCurve;
				const int32 NumPoints = Curve.Points.Num();
				if (NumPoints == 0) { return MakeConstInput(FVal::Scalar(0.0f), O); }
				if (NumPoints == 1 && O.bOptimizeCurveEvaluation) { return MakeConstInput(FVal::Scalar(Curve.Points[0].OutVal), O); }

				UNiagaraDataInterface* DI = CreateFloatCurveDI(KeysFromFloat(Curve));
				return ExpandValueWidth(CreateCurveInput(DI, Indexer), Width);
			}

			if (Type == ECascadeConvDistributionType::ConstCurve && ValueType == ECascadeConvDistributionValueType::Vector)
			{
				const FInterpCurveVector& Curve = Cast<UDistributionVectorConstantCurve>(Distribution)->ConstantCurve;
				const int32 NumPoints = Curve.Points.Num();
				if (NumPoints == 0) { return MakeConstInput(FVal::Vec(FVector::ZeroVector), O); }
				if (NumPoints == 1 && O.bOptimizeCurveEvaluation) { return MakeConstInput(FVal::Vec(Curve.Points[0].OutVal), O); }

				if (Comp == EComp::None)
				{
					TArray<int32> Indices = IndicesForWidth(Width, AX, AY, AZ);
					TArray<TArray<FCascadeConvRichCurveKey>> ComponentKeys;
					for (int32 Idx : Indices) { ComponentKeys.Add(KeysFromVector(Curve, Idx)); }
					UNiagaraDataInterface* DI = MakeCurveDI(ComponentKeys);
					return ExpandValueWidth(CreateCurveInput(DI, Indexer), Width);
				}
				UNiagaraDataInterface* DI = CreateFloatCurveDI(KeysFromVector(Curve, CompIdxA));
				return ExpandValueWidth(CreateCurveInput(DI, Indexer), Width);
			}

			if (Type == ECascadeConvDistributionType::UniformCurve && ValueType == ECascadeConvDistributionValueType::Float)
			{
				// FInterpCurveVector2D: x == min curve, y == max curve.
				const FInterpCurveVector2D& Curve = Cast<UDistributionFloatUniformCurve>(Distribution)->ConstantCurve;
				const int32 NumPoints = Curve.Points.Num();
				if (NumPoints == 0) { return MakeConstInput(FVal::Scalar(0.0f), O); }

				UNiagaraDataInterface* DIx = CreateFloatCurveDI(KeysFromVector2D(Curve, 0));
				UNiagaraDataInterface* DIy = CreateFloatCurveDI(KeysFromVector2D(Curve, 1));
				UCascadeConvScriptInput* InX = CreateCurveInput(DIx, Indexer);
				UCascadeConvScriptInput* InY = CreateCurveInput(DIy, Indexer);
				UCascadeConvScriptInput* RR = BuildRandomRangeScript(ECascadeConvScriptInputType::Float, InX, InY, /*bSetEval*/ false, O.bEvaluateSpawnOnly);
				return ExpandValueWidth(RR, Width);
			}

			if (Type == ECascadeConvDistributionType::UniformCurve && ValueType == ECascadeConvDistributionValueType::Vector)
			{
				// FInterpCurveTwoVectors: v1 == min, v2 == max.
				const UDistributionVectorUniformCurve* UniformCurve = Cast<UDistributionVectorUniformCurve>(Distribution);
				const FInterpCurveTwoVectors Curve = GetMirroredCurve(*UniformCurve);
				const int32 NumPoints = Curve.Points.Num();
				if (NumPoints == 0) { return MakeConstInput(FVal::Vec(FVector::ZeroVector), O); }

				// Cascade bakes one key with equal endpoints as a constant, read from v1 before mirroring changes v2.
				const FTwoVectors& FirstValue = UniformCurve->ConstantCurve.Points[0].OutVal;
				if (NumPoints == 1 && FirstValue.v1 == FirstValue.v2)
				{
					return MakeConstInput(FVal::Vec(ApplyLockedAxes(FirstValue.v1, UniformCurve->LockedAxes[0])), O);
				}

				if (Comp == EComp::None)
				{
					TArray<int32> IndicesA = IndicesForWidth(Width, AX, AY, AZ);
					TArray<int32> IndicesB = IndicesForWidth(Width, BX, BY, BZ);
					TArray<TArray<FCascadeConvRichCurveKey>> KeysA, KeysB;
					for (int32 Idx : IndicesA) { KeysA.Add(KeysFromTwoVectors(Curve, Idx)); }
					for (int32 Idx : IndicesB) { KeysB.Add(KeysFromTwoVectors(Curve, Idx)); }
					UCascadeConvScriptInput* InA = CreateCurveInput(MakeCurveDI(KeysA), Indexer);
					UCascadeConvScriptInput* InB = CreateCurveInput(MakeCurveDI(KeysB), Indexer);
					UCascadeConvScriptInput* RR = BuildRangeScript(InA->InputType, InA, InB, UniformCurve->bUseExtremes, O.bEvaluateSpawnOnly);
					return ExpandValueWidth(RR, Width);
				}

				UCascadeConvScriptInput* InA = CreateCurveInput(CreateFloatCurveDI(KeysFromTwoVectors(Curve, CompIdxA)), Indexer);
				UCascadeConvScriptInput* InB = CreateCurveInput(CreateFloatCurveDI(KeysFromTwoVectors(Curve, CompIdxB)), Indexer);
				UCascadeConvScriptInput* RR = BuildRangeScript(ECascadeConvScriptInputType::Float, InA, InB, UniformCurve->bUseExtremes, O.bEvaluateSpawnOnly);
				return ExpandValueWidth(RR, Width);
			}

			UE_LOGF(LogFXConverterV2, Error, "ConvertCurve: unhandled curve distribution.");
			return CreateScriptInputFloat(0.0f);
		}
	}
}
