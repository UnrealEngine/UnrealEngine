// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MaterialShared.cpp: Shared material implementation.
=============================================================================*/

#include "MaterialShared.h"
#include "MaterialSharedPrivate.h"
#include "MaterialTracing.h"
#include "ShaderCompilerCore.h"
#include "Cooker/CookDependency.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/PackageAccessTracking.h"
#include "Stats/StatsMisc.h"
#include "Stats/StatsTrace.h"
#include "UObject/CoreObjectVersion.h"
#include "UObject/FrameworkObjectVersion.h"
#include "UObject/Package.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "Materials/Material.h"
#if WITH_EDITOR
#include "Materials/MaterialBuildData.h"
#endif
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialOnDemandShaders.h"
#include "Materials/MaterialRenderProxy.h"
#include "Materials/MaterialShaderMapLayout.h"
#include "ComponentReregisterContext.h"
#include "MaterialDomain.h"
#include "Materials/MaterialExpressionBreakMaterialAttributes.h"
#include "Materials/MaterialExpressionRerouteBase.h"
#include "ShaderCompiler.h"
#include "ShaderSerialization.h"
#include "MeshMaterialShader.h"
#include "MeshMaterialShaderType.h"
#include "RendererInterface.h"
#include "RenderingThread.h"
#include "Materials/HLSLMaterialTranslator.h"
#include "ComponentRecreateRenderStateContext.h"
#include "Algo/AnyOf.h"
#include "Misc/ScopeRWLock.h"
#include "Components/PrimitiveComponent.h"
#include "UObject/UObjectIterator.h"
#include "EngineModule.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget.h"
#include "Engine/Font.h"
#include "SceneView.h"
#include "Serialization/ShaderKeyGenerator.h"
#include "PSOPrecacheMaterial.h"
#include "ShaderPlatformQualitySettings.h"
#include "MaterialShaderQualitySettings.h"
#include "Engine/Engine.h"
#include "Engine/RendererSettings.h"
#include "Engine/World.h"
#include "RenderUtils.h"
#include "RHIStrings.h"
#include "SceneInterface.h"
#include "ShaderCodeLibrary.h"
#include "HAL/FileManager.h"
#include "ProfilingDebugging/LoadTimeTracker.h"
#include "UObject/StrongObjectPtr.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/ConfigCacheIni.h"
#include "MaterialCachedData.h"
#include "VT/RuntimeVirtualTexture.h"
#include "Serialization/MemoryImageWriter.h"
#include "Serialization/PropertyMetadata.h"
#if WITH_EDITOR
#include "MaterialKeyGeneratorContext.h"
#include "Misc/AsciiSet.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RHIShaderFormatDefinitions.inl"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Shader/Preshader2.h"
#include "Shader/PreshaderEvaluate.h"
#include "Templates/Atomic.h"
#include "UObject/ICookInfo.h"
#endif
#if WITH_ODSC
#include "ODSC/ODSCManager.h"
#endif
#include "ProfilingDebugging/CountersTrace.h"
#include "RenderCore.h"
#include "SubstrateDefinitions.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "ProfilingDebugging/CookStats.h"
#include "Engine/NeuralProfile.h"

#include "Materials/Translation/MaterialTranslator.h"
#include "Materials/Translation/MaterialTranslatorDDC.h"
#include "MaterialAsyncCacheTracker.h"
#include "MaterialCacheAttemptValidation.h"
#if WITH_EDITOR
#include "MIR/MIRModule.h"
#include "Materials/MaterialInsights.h"
#endif
#include "Materials/MaterialTexturesSamplingCacheRefresh.h"
#include "Materials/MaterialExpressionCustom.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialShared)

#define LOCTEXT_NAMESPACE "MaterialShared"

DEFINE_LOG_CATEGORY(LogMaterial);

ENGINE_API extern bool bEnableRestrictiveMaterialMode;




static TAutoConsoleVariable<int32> CVarMaterialTranslatorDefaultProfile(
	TEXT("r.Material.Translator.DefaultProfile"),
	2,
	TEXT("Project-wide default material translator profile. Per-asset overrides take precedence.\n")
	TEXT(" 0: Standard - the material translator with its standard semantics\n")
	TEXT(" 1: Compatibility - like Standard, but reproduces the legacy translator's behavior where the two differ\n")
	TEXT(" 2: Legacy - translates with the legacy translator instead (default)"),
	ECVF_RenderThreadSafe | ECVF_ReadOnly | ECVF_GeneralShaderChange);

EMaterialTranslatorProfile GetDefaultMaterialTranslatorProfile()
{
	switch (CVarMaterialTranslatorDefaultProfile.GetValueOnAnyThread())
	{
		case 0:
			return EMaterialTranslatorProfile::Standard;
		case 1:
			return EMaterialTranslatorProfile::Compatibility;
		default:
			return EMaterialTranslatorProfile::Legacy;
	}
}

EMaterialTranslatorProfile UE::MaterialInterface::Private::ResolveTranslatorProfile(bool bOverridden, EMaterialTranslatorProfile Profile)
{
	return bOverridden ? Profile : GetDefaultMaterialTranslatorProfile();
}

bool IsHDRTexture(const UObject* TextureObject)
{
	const UTexture* Texture = Cast<UTexture>(TextureObject);
	return Texture && Texture->IsHDRFormat();
}

static TAutoConsoleVariable<int32> CVarMaterialUseShaderCompilationParameters(
	TEXT("r.Material.UseShaderCompilationParameters"),
	1,
	TEXT("Controls whether the parameters used for determining which shaders to compile are based on translation output or conservative material data."),
	ECVF_ReadOnly | ECVF_RenderThreadSafe);


IMPLEMENT_TYPE_LAYOUT(FHashedMaterialParameterInfo);
IMPLEMENT_TYPE_LAYOUT(FUniformExpressionSet);

void FUniformExpressionSet::CountTextureCollections(uint32& BindlessCollections, uint32& VirtualCollections) const
{
	VirtualCollections = 0;
	
	for (const FMaterialTextureCollectionParameterInfo& UniformTextureCollectionParameter : UniformTextureCollectionParameters)
	{
		VirtualCollections += UniformTextureCollectionParameter.bIsVirtualCollection;
	}

	BindlessCollections = UniformTextureCollectionParameters.Num() - VirtualCollections;
}

IMPLEMENT_TYPE_LAYOUT(FMaterialCompilationOutput);
IMPLEMENT_TYPE_LAYOUT(FMeshMaterialShaderMap);
IMPLEMENT_TYPE_LAYOUT(FMaterialProcessedSource);
IMPLEMENT_TYPE_LAYOUT(FMaterialShaderMapContent);
IMPLEMENT_TYPE_LAYOUT(FMaterialUniformParameterEvaluation);
IMPLEMENT_TYPE_LAYOUT(FMaterialUniformPreshaderHeader);
IMPLEMENT_TYPE_LAYOUT(FMaterialNumericParameterInfo);
IMPLEMENT_TYPE_LAYOUT(FMaterialTextureParameterInfo);
IMPLEMENT_TYPE_LAYOUT(FMaterialTextureCollectionParameterInfo);
IMPLEMENT_TYPE_LAYOUT(FMaterialExternalTextureParameterInfo);
IMPLEMENT_TYPE_LAYOUT(FMaterialVirtualTextureStack);
IMPLEMENT_TYPE_LAYOUT(FMaterialCacheTagStack);
IMPLEMENT_TYPE_LAYOUT(FMaterialCacheFieldStack);
IMPLEMENT_TYPE_LAYOUT(FCompactionMetaDataSegment);
IMPLEMENT_TYPE_LAYOUT(FCompactUniformExpressionSet);

static FAutoConsoleCommand GFlushMaterialUniforms(
	TEXT("r.FlushMaterialUniforms"),
	TEXT(""),
	FConsoleCommandDelegate::CreateStatic(
		[]()
{
	for (TObjectIterator<UMaterialInterface> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
	{
		UMaterialInterface* Material = *It;
		FMaterialRenderProxy* MaterialProxy = Material->GetRenderProxy();
		if (MaterialProxy)
		{
			MaterialProxy->CacheUniformExpressions_GameThread(false);
		}
	}
})
);

#if WITH_EDITOR
class FMaterialDumpDebugInfoExecHelper : public FSelfRegisteringExec
{
	virtual bool Exec_Editor(class UWorld* InWorld, const TCHAR* Cmd, FOutputDevice& Ar) override
	{
		if (FParse::Command(&Cmd, TEXT("material dumpdebuginfo")))
		{
			FString RequestedMaterialName(FParse::Token(Cmd, 0));

			if (RequestedMaterialName.Len() > 0)
			{
				for (TObjectIterator<UMaterialInterface> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
				{
					UMaterialInterface* Material = *It;
					if (Material && Material->GetName() == RequestedMaterialName)
					{
						Material->DumpDebugInfo(Ar);
						break;
					}
				}
				return true;
			}
		}
		return false;
	}
};
static FMaterialDumpDebugInfoExecHelper GMaterialDumpDebugInfoExecHelper;
#endif

// defined in the same module (Material.cpp)
bool PoolSpecialMaterialsCompileJobs();

// UE_DEPRECATED(5.7, "Please use AllowDitheredLODTransition with a EShaderPlatform argument")
bool AllowDitheredLODTransition(ERHIFeatureLevel::Type FeatureLevel)
{
	EShaderPlatform ShaderPlatform = GetFeatureLevelShaderPlatform(FeatureLevel);
	return AllowDitheredLODTransition(ShaderPlatform);
}

bool AllowDitheredLODTransition(EShaderPlatform ShaderPlatform)
{
	// On mobile support for 'Dithered LOD Transition' has to be explicitly enabled in projects settings
	if (IsMobilePlatform(ShaderPlatform) && !FReadOnlyCVARCache::MobileAllowDitheredLODTransition(ShaderPlatform))
	{
		return false;
	}
	return true;
}

FName MaterialQualityLevelNames[] = 
{
	FName("Low"),
	FName("High"),
	FName("Medium"),
	FName("Epic"),
	FName("Num")
};

static_assert(UE_ARRAY_COUNT(MaterialQualityLevelNames) == EMaterialQualityLevel::Num + 1, "Missing entry from material quality level names.");

void GetMaterialQualityLevelName(EMaterialQualityLevel::Type InQualityLevel, FString& OutName)
{
	check(InQualityLevel < UE_ARRAY_COUNT(MaterialQualityLevelNames));
	MaterialQualityLevelNames[(int32)InQualityLevel].ToString(OutName);
}

FName GetMaterialQualityLevelFName(EMaterialQualityLevel::Type InQualityLevel)
{
	check(InQualityLevel < UE_ARRAY_COUNT(MaterialQualityLevelNames));
	return MaterialQualityLevelNames[(int32)InQualityLevel];
}

#if WITH_EDITOR

/**
* What shader format should we explicitly cook for?
* @returns shader format name or NAME_None if the switch was not specified.
*
* @note: -CacheShaderFormat=
*/
FName GetCmdLineShaderFormatToCache()
{
	FString ShaderFormat;
	FParse::Value(FCommandLine::Get(), TEXT("-CacheShaderFormat="), ShaderFormat);
	return ShaderFormat.Len() ? FName(ShaderFormat) : NAME_None;
}

void GetCmdLineFilterShaderFormats(TArray<FName>& InOutShderFormats)
{
	// if we specified -CacheShaderFormat= on the cmd line we should only cook that format.
	static const FName CommandLineShaderFormat = GetCmdLineShaderFormatToCache();
	if (CommandLineShaderFormat != NAME_None)
	{
		// the format is only valid if it is a desired format for this platform.
		if (InOutShderFormats.Contains(CommandLineShaderFormat))
		{
			// only cache the format specified on the command line.
			InOutShderFormats.Reset(1);
			InOutShderFormats.Add(CommandLineShaderFormat);
		}
	}
}

int32 GetCmdLineMaterialQualityToCache()
{
	int32 MaterialQuality = INDEX_NONE;
	FParse::Value(FCommandLine::Get(), TEXT("-CacheMaterialQuality="), MaterialQuality);
	return MaterialQuality;
}
#endif


#if WITH_EDITOR
static FDelayedAutoRegisterHelper GBlockedMaterialDebugDelegateRegister(EDelayedRegisterRunPhase::StartOfEnginePreInit, []
	{
		UE::Cook::FDelegates::PackageBlocked.AddLambda([](const UObject* Obj, FStringBuilderBase& OutDebugInfo)
			{
				const UMaterialInterface* MaterialInterface = Cast<UMaterialInterface>(Obj);
				if (MaterialInterface)
				{
					MaterialInterface->AppendCompileStateDebugInfo(OutDebugInfo);
				}
			});
	});
#endif

int32 FMaterialCompiler::Errorf(const TCHAR* Format,...)
{
	TCHAR	ErrorText[2048];
	GET_TYPED_VARARGS( TCHAR, ErrorText, UE_ARRAY_COUNT(ErrorText), UE_ARRAY_COUNT(ErrorText)-1, Format, Format );
	return Error(ErrorText);
}

int32 FMaterialCompiler::ScalarParameter(FName ParameterName, float DefaultValue)
{
	return NumericParameter(EMaterialParameterType::Scalar, ParameterName, DefaultValue);
}

int32 FMaterialCompiler::VectorParameter(FName ParameterName, const FLinearColor& DefaultValue)
{
	return NumericParameter(EMaterialParameterType::Vector, ParameterName, DefaultValue);
}

UE_IMPLEMENT_STRUCT("/Script/Engine", ExpressionInput);
UE_IMPLEMENT_STRUCT("/Script/Engine", ColorMaterialInput);
UE_IMPLEMENT_STRUCT("/Script/Engine", ScalarMaterialInput);
UE_IMPLEMENT_STRUCT("/Script/Engine", VectorMaterialInput);
UE_IMPLEMENT_STRUCT("/Script/Engine", Vector2MaterialInput);
UE_IMPLEMENT_STRUCT("/Script/Engine", MaterialAttributesInput);

#if WITH_EDITOR

struct FConnectionMask
{
	bool Mask;
	bool MaskR;
	bool MaskG;
	bool MaskB;
	bool MaskA;
};

/** Helper function that returns the most restrictive components mask between specified input and its connected output. */
static FConnectionMask GetConnectionMask(const FExpressionInput* Input)
{
	FConnectionMask CM = {
		(bool)Input->Mask,
		(bool)Input->MaskR,
		(bool)Input->MaskG,
		(bool)Input->MaskB,
		(bool)Input->MaskA,
	};


	if (!Input->Mask && Input->Expression->GetOutputs().IsValidIndex(Input->OutputIndex))
	{
		FExpressionOutput& Output = Input->Expression->GetOutputs()[Input->OutputIndex];
		CM.Mask = (bool)Output.Mask;
		CM.MaskR = (bool)Output.MaskR;
		CM.MaskG = (bool)Output.MaskG;
		CM.MaskB = (bool)Output.MaskB;
		CM.MaskA = (bool)Output.MaskA;
	}

	return CM;
}

int32 FExpressionInput::Compile(class FMaterialCompiler* Compiler)
{
	if (!Expression)
	{
		return INDEX_NONE;
	}

	Expression->ValidateState();
	int32 ExpressionResult = Compiler->CallExpression(FMaterialExpressionKey(Expression, OutputIndex, Compiler->GetMaterialAttribute(), Compiler->IsCurrentlyCompilingForPreviousFrame()),Compiler);
	
	// Early out if compiling expression failed
	if (ExpressionResult == INDEX_NONE)
	{
		return INDEX_NONE;
	}

	// Use the most restrictive components mask between this input and connected output.
	// We do this to make sure that an out-of-date expression input (that most likely caches the mask from its
	// connected output) gets the correct mask if the output mask has changed (for instance because now it
	// specifies a mask where it didn't before when the material was saved)
	FConnectionMask CM = GetConnectionMask(this);
	if (CM.Mask)
	{
		ExpressionResult = Compiler->ComponentMask(ExpressionResult, CM.MaskR, CM.MaskG, CM.MaskB, CM.MaskA);
	}

	return ExpressionResult;
}

void FExpressionInput::Connect( int32 InOutputIndex, class UMaterialExpression* InExpression )
{
	InExpression->ConnectExpression(this, InOutputIndex);
}

FExpressionInput FExpressionInput::GetTracedInput() const
{
	if (Expression != nullptr && Expression->IsA(UMaterialExpressionRerouteBase::StaticClass()))
	{
		UMaterialExpressionRerouteBase* Reroute = CastChecked<UMaterialExpressionRerouteBase>(Expression);
		return Reroute->TraceInputsToRealInput();
	}
	return *this;
}

int32 FExpressionInput::GetConnectedOutputIndex() const
{
	if (!IsConnected())
	{
		return INDEX_NONE;
	}

	TArray<FExpressionOutput> const& Outputs = Expression->GetOutputs();
	if (Outputs.Num() == 0)
	{
		return INDEX_NONE;
	}

	if (Outputs.IsValidIndex(OutputIndex) && (OutputIndex != 0 || Mask == 0))
	{
		return OutputIndex;
	}

	// Legacy form of output mask.
	for (int32 Index = 0; Index < Outputs.Num(); ++Index)
	{
		FExpressionOutput const& Output = Outputs[Index];
		if (Output.Mask == Mask && Output.MaskR == MaskR && Output.MaskG == MaskG && Output.MaskB == MaskB && Output.MaskA == MaskA)
		{
			return Index;
		}
	}

	// A stale mask (e.g. kept after rewiring through a reroute) matches no output; fall back to the serialized index like legacy compilation does.
	return Outputs.IsValidIndex(OutputIndex) ? OutputIndex : INDEX_NONE;
}

FExpressionOutput* FExpressionInput::GetConnectedOutput() const
{
	const int32 Index = GetConnectedOutputIndex();
	return Index != INDEX_NONE ? Expression->GetOutput(Index) : nullptr;
}

#endif // WITH_EDITOR

/** Native serialize for FMaterialExpression struct */
static bool SerializeExpressionInput(FArchive& Ar, FExpressionInput& Input)
{
	Ar.UsingCustomVersion(FCoreObjectVersion::GUID);
	Ar.UsingCustomVersion(FFrameworkObjectVersion::GUID);

	if (Ar.CustomVer(FCoreObjectVersion::GUID) < FCoreObjectVersion::MaterialInputNativeSerialize)
	{
		return false;
	}

	Ar << Input.Expression;

	Ar << Input.OutputIndex;
	if (Ar.CustomVer(FFrameworkObjectVersion::GUID) >= FFrameworkObjectVersion::PinsStoreFName)
	{
		Ar << Input.InputName;
	}
	else
	{
		FString InputNameStr;
		Ar << InputNameStr;
		Input.InputName = *InputNameStr;
	}

	Ar << Input.Mask;
	Ar << Input.MaskR;
	Ar << Input.MaskG;
	Ar << Input.MaskB;
	Ar << Input.MaskA;

	return true;
}

template <typename InputType>
static bool SerializeMaterialInput(FArchive& Ar, FMaterialInput<InputType>& Input)
{
	if (SerializeExpressionInput(Ar, Input))
	{
		bool bUseConstantValue = Input.UseConstant;
		Ar << bUseConstantValue;
		Input.UseConstant = bUseConstantValue;
		Ar << Input.Constant;
		return true;
	}
	else
	{
		return false;
	}
}

bool FExpressionInput::Serialize(FArchive& Ar)
{
	return SerializeExpressionInput(Ar, *this);
}

bool FColorMaterialInput::Serialize(FArchive& Ar)
{
	if (Ar.IsLoading() && Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::MaterialInputUsesLinearColor)
	{
		FMaterialInput<FColor> OldValue;
		if (SerializeMaterialInput<FColor>(Ar, OldValue))
		{
			this->Expression = OldValue.Expression;
			this->OutputIndex = OldValue.OutputIndex;
			this->InputName = OldValue.InputName;
			this->Mask = OldValue.Mask;
			this->MaskR = OldValue.MaskR;
			this->MaskG = OldValue.MaskG;
			this->MaskB = OldValue.MaskB;
			this->MaskA = OldValue.MaskA;
			this->UseConstant = OldValue.UseConstant;
			this->Constant = OldValue.Constant.ReinterpretAsLinear();
			return true;
		}
		else
		{
			return false;
		}
	}
	else
	{
		return SerializeMaterialInput<FLinearColor>(Ar, *this);	
	}
}

bool FScalarMaterialInput::Serialize(FArchive& Ar)
{
	return SerializeMaterialInput<float>(Ar, *this);
}

bool FShadingModelMaterialInput::Serialize(FArchive& Ar)
{
	return SerializeMaterialInput<uint32>(Ar, *this);
}

bool FSubstrateMaterialInput::Serialize(FArchive& Ar)
{
	return SerializeMaterialInput<uint32>(Ar, *this);
}


bool FVectorMaterialInput::Serialize(FArchive& Ar)
{
	return SerializeMaterialInput<FVector3f>(Ar, *this);
}

bool FVector2MaterialInput::Serialize(FArchive& Ar)
{
	return SerializeMaterialInput<FVector2f>(Ar, *this);
}

bool FMaterialAttributesInput::Serialize(FArchive& Ar)
{
	return SerializeExpressionInput(Ar, *this);
}

void FColorMaterialInput::DefaultValueChanged(const FString& DefaultValue)
{
#if WITH_EDITOR
	Constant.InitFromString(DefaultValue);
	UseConstant = true;
#endif
}

FString FColorMaterialInput::GetDefaultValue() const
{
	FString DefaultValue;
#if WITH_EDITOR
	DefaultValue = Constant.ToString();
#endif
	return DefaultValue;
}

void FScalarMaterialInput::DefaultValueChanged(const FString& DefaultValue)
{
#if WITH_EDITOR
	Constant = FCString::Atof(*DefaultValue);
	UseConstant = true;
#endif
}

FString FScalarMaterialInput::GetDefaultValue() const
{
	FString DefaultValue;
#if WITH_EDITOR
	DefaultValue = FString::SanitizeFloat(Constant);
#endif
	return DefaultValue;
}

void FVector2MaterialInput::DefaultValueChanged(const FString& DefaultValue)
{
#if WITH_EDITOR
	FVector2f Value;
	Value.InitFromString(DefaultValue);
	Constant = Value;
	UseConstant = true;
#endif
}

FString FVector2MaterialInput::GetDefaultValue() const
{
	FString DefaultValue;
#if WITH_EDITOR
	DefaultValue = FString("(X=") + FString::SanitizeFloat(Constant.X) + FString(",Y=") + FString::SanitizeFloat(Constant.Y) + FString(")");
#endif
	return DefaultValue;
}

void FVectorMaterialInput::DefaultValueChanged(const FString& DefaultValue)
{
#if WITH_EDITOR
	//Parse string to split its contents separated by ','
	TArray<FString> Elements;
	DefaultValue.ParseIntoArray(Elements, TEXT(","), true);
	check(Elements.Num() == 3);
	Constant.X = FCString::Atof(*Elements[0]);
	Constant.Y = FCString::Atof(*Elements[1]);
	Constant.Z = FCString::Atof(*Elements[2]);
	UseConstant = true;
#endif
}

FString FVectorMaterialInput::GetDefaultValue() const
{
	FString DefaultValue;
#if WITH_EDITOR
	DefaultValue = FString::SanitizeFloat(Constant.X) + FString(",") + FString::SanitizeFloat(Constant.Y) + FString(",") + FString::SanitizeFloat(Constant.Z);
#endif
	return DefaultValue;
}

#if WITH_EDITOR

int32 FColorMaterialInput::CompileWithDefault(class FMaterialCompiler* Compiler, EMaterialProperty Property)
{
	const bool bValidPropertyForInlineConstant = UE::MaterialTranslatorUtils::IsValidPropertyForInlineConst(Property);

	if (UseConstant && bValidPropertyForInlineConstant)
	{
		// TWOSIDEDFOLIAGE_SUBSURFACECOLOR_HACK
		// For TwoSidedFoliage we default SubsurfaceColor to (0,0,0).
		// When the inline constant is the generic SubsurfaceColor default (1,1,1) then apply the modified default value.
		if (Property == MP_SubsurfaceColor && 
			Compiler->GetCompiledShadingModels().HasShadingModel(MSM_TwoSidedFoliage) &&
			FLinearColor(Constant.R, Constant.G, Constant.B, 0.f) == FLinearColor(FMaterialAttributeDefinitionMap::GetDefaultValue(MP_SubsurfaceColor)))
		{
			return Compiler->Constant3(0.f, 0.f, 0.f);
		}

		return Compiler->Constant3(Constant.R, Constant.G, Constant.B);
	}
	else if (Expression)
	{
		int32 ResultIndex = FExpressionInput::Compile(Compiler);
		if (ResultIndex != INDEX_NONE)
		{
			return ResultIndex;
		}
	}

	return Compiler->ForceCast(FMaterialAttributeDefinitionMap::CompileDefaultExpression(Compiler, Property), MCT_Float3);
}



int32 FScalarMaterialInput::CompileWithDefault(class FMaterialCompiler* Compiler, EMaterialProperty Property)
{
	const bool bValidPropertyForInlineConstant = UE::MaterialTranslatorUtils::IsValidPropertyForInlineConst(Property);

	if (UseConstant && bValidPropertyForInlineConstant)
	{
		return Compiler->Constant(Constant);
	}
	else if (Expression)
	{
		int32 ResultIndex = FExpressionInput::Compile(Compiler);
		if (ResultIndex != INDEX_NONE)
		{
			return ResultIndex;
		}
	}
	
	return Compiler->ForceCast(FMaterialAttributeDefinitionMap::CompileDefaultExpression(Compiler, Property), MCT_Float1);
}

int32 FShadingModelMaterialInput::CompileWithDefault(class FMaterialCompiler* Compiler, EMaterialProperty Property)
{
	if (Expression)
	{
		int32 ResultIndex = FExpressionInput::Compile(Compiler);
		if (ResultIndex != INDEX_NONE)
		{
			return ResultIndex;
		}
	}

	return Compiler->ForceCast(FMaterialAttributeDefinitionMap::CompileDefaultExpression(Compiler, Property), MCT_ShadingModel, MFCF_ExactMatch);
}

int32 FSubstrateMaterialInput::CompileWithDefault(class FMaterialCompiler* Compiler, EMaterialProperty Property)
{
	if (Expression)
	{
		int32 ResultIndex = FExpressionInput::Compile(Compiler);
		if (ResultIndex != INDEX_NONE)
		{
			return ResultIndex;
		}
	}

	return Compiler->ForceCast(FMaterialAttributeDefinitionMap::CompileDefaultExpression(Compiler, Property), MCT_Substrate);
}


int32 FVectorMaterialInput::CompileWithDefault(class FMaterialCompiler* Compiler, EMaterialProperty Property)
{
	const bool bValidPropertyForInlineConstant = UE::MaterialTranslatorUtils::IsValidPropertyForInlineConst(Property);

	if (UseConstant && bValidPropertyForInlineConstant)
	{
		return Compiler->Constant3(Constant.X, Constant.Y, Constant.Z);
	}
	else if(Expression)
	{
		int32 ResultIndex = FExpressionInput::Compile(Compiler);
		if (ResultIndex != INDEX_NONE)
		{
			return ResultIndex;
		}
	}
	return Compiler->ForceCast(FMaterialAttributeDefinitionMap::CompileDefaultExpression(Compiler, Property), MCT_Float3);
}

int32 FVector2MaterialInput::CompileWithDefault(class FMaterialCompiler* Compiler, EMaterialProperty Property)
{
	const bool bValidPropertyForInlineConstant = UE::MaterialTranslatorUtils::IsValidPropertyForInlineConst(Property);

	if (UseConstant && bValidPropertyForInlineConstant)
	{
		return Compiler->Constant2(Constant.X, Constant.Y);
	}
	else if (Expression)
	{
		int32 ResultIndex = FExpressionInput::Compile(Compiler);
		if (ResultIndex != INDEX_NONE)
		{
			return ResultIndex;
		}
	}

	return Compiler->ForceCast(FMaterialAttributeDefinitionMap::CompileDefaultExpression(Compiler, Property), MCT_Float2);
}

int32 FMaterialAttributesInput::CompileWithDefault(class FMaterialCompiler* Compiler, const FGuid& AttributeID)
{
	int32 Ret = INDEX_NONE;
	if(Expression)
	{
		FScopedMaterialCompilerAttribute ScopedMaterialCompilerAttribute(Compiler, AttributeID);
		Ret = FExpressionInput::Compile(Compiler);

		if (Ret != INDEX_NONE && !Expression->IsResultMaterialAttributes(OutputIndex, {}))
		{
			Compiler->Error(TEXT("Cannot connect a non MaterialAttributes node to a MaterialAttributes pin."));
		}
	}

	EMaterialProperty Property = FMaterialAttributeDefinitionMap::GetProperty(AttributeID);
	SetConnectedProperty(Property, Ret != INDEX_NONE);

	if( Ret == INDEX_NONE )
	{
		Ret = FMaterialAttributeDefinitionMap::CompileDefaultExpression(Compiler, AttributeID);
	}

	return Ret;
}
#endif  // WITH_EDITOR

void FMaterial::BuildShaderMapIdOverride(const FBuildShaderMapIdArgs& Args) const
{ 
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::BuildShaderMapIdOverride);
	FMaterialShaderMapId& OutId = *Args.OutId;
	if (bLoadedCookedShaderMapId)
	{
		if (GameThreadShaderMap && (IsInGameThread() || IsInAsyncLoadingThread()))
		{
			OutId = GameThreadShaderMap->GetShaderMapId();
		}
		else if (RenderingThreadShaderMap && IsInParallelRenderingThread())
		{
			OutId = RenderingThreadShaderMap->GetShaderMapId();
		}
		else
		{
			UE_LOGF(LogMaterial, Fatal, "Tried to access cooked shader map ID from unknown thread");
		}
	}
	else
	{
#if WITH_EDITOR
		OutId.LayoutParams.InitializeForPlatform(Args.TargetPlatform);

		TArray<FShaderType*> ShaderTypes;
		TArray<FVertexFactoryType*> VFTypes;
		TArray<const FShaderPipelineType*> ShaderPipelineTypes;

		if (EnumHasAnyFlags(Args.IncludeFlags, EMaterialKeyInclude::Globals))
		{
			GetDependentShaderAndVFTypes(OutId.LayoutParams, ShaderTypes, ShaderPipelineTypes, VFTypes);
		}

		OutId.BaseMaterialPathHash = FXxHash64::HashBuffer(*Args.BaseMaterialPath, Args.BaseMaterialPath.NumBytesWithoutNull()).Hash;
		OutId.Usage = GetShaderMapUsage();
		OutId.bUsingNewHLSLGenerator = IsUsingNewHLSLGenerator();
		OutId.PreferredShaderCodeFormat = FDataDrivenShaderPlatformInfo::GetPreferredShaderCodeFormat(Args.Platform);
		OutId.bSimplifiedRayTracingMaterial = IsRayTracingSimplifiedMaterialPlatform(Args.Platform);
		OutId.BaseMaterialId = GetMaterialId();
		OutId.QualityLevel = GetQualityLevel();
		OutId.FeatureLevel = GetFeatureLevel();
		OutId.SetShaderDependencies(ShaderTypes, ShaderPipelineTypes, VFTypes, Args.Platform);
		OutId.TextureReferencesHash = GetReferencedTexturesHash();
		OutId.ExpressionIncludesHash = GetExpressionIncludesHash();
		OutId.ExternalCodeReferencesHash = GetExternalCodeReferencesHash();

		OutId.SubstrateCompilationConfig = GetSubstrateCompilationConfig();

#else
		OutId.QualityLevel = GetQualityLevel();
		OutId.FeatureLevel = GetFeatureLevel();

		if (Args.TargetPlatform != nullptr)
		{
			UE_LOGF(LogMaterial, Error, "FMaterial::GetShaderMapId: TargetPlatform is not null, but a cooked executable cannot target platforms other than its own.");
		}
		OutId.LayoutParams.InitializeForCurrent();

		UE_LOGF(LogMaterial, Error, "Tried to access an uncooked shader map ID in a cooked application");
#endif
	}
}

#if WITH_EDITORONLY_DATA
// Deprecated 5.7
void FMaterial::GetStaticParameterSet(EShaderPlatform Platform, FStaticParameterSet& OutSet) const
{
	GetStaticParameterSet(OutSet);
}

void FMaterial::GetStaticParameterSet(FStaticParameterSet& OutSet) const
{
	// Clear the set in default implementation
	OutSet = FStaticParameterSet();
}
#endif // WITH_EDITORONLY_DATA

ERefractionMode FMaterial::GetRefractionMode() const 
{ 
	return RM_None;
}

const FMaterialCachedExpressionData& FMaterial::GetCachedExpressionData() const
{
	const UMaterialInterface* MaterialInterface = GetMaterialInterface();
	return MaterialInterface ? MaterialInterface->GetCachedExpressionData() : FMaterialCachedExpressionData::EmptyData;
}

bool FMaterial::IsRequiredComplete() const
{ 
	return IsDefaultMaterial() || IsSpecialEngineMaterial();
}


bool FMaterial::HasValidGameThreadShaderMap() const
{
	if(!GameThreadShaderMap || !GameThreadShaderMap->IsCompilationFinalized())
	{
		return false;
	}
	return true;
}

const FMaterialShaderMap* FMaterial::GetShaderMapForCurrentThread() const
{
	const FMaterialShaderMap* ShaderMapToUse = NULL;

	if (!IsInAnyRenderingThread())
	{
		// If we are accessing uniform texture expressions on the game thread, use results from a shader map whose compile is in flight that matches this material
		// This allows querying what textures a material uses even when it is being asynchronously compiled
		ShaderMapToUse = GameThreadShaderMap;

#if WITH_EDITOR
		if (!ShaderMapToUse && GameThreadCompilingShaderMapId != 0u)
		{
			ShaderMapToUse = FMaterialShaderMap::FindCompilingShaderMap(GameThreadCompilingShaderMapId);
		}
#endif // WITH_EDITOR

		checkf(!ShaderMapToUse || ShaderMapToUse->GetNumRefs() > 0, TEXT("NumRefs %i, GameThreadShaderMap 0x%08" PTRINT_x_FMT), ShaderMapToUse->GetNumRefs(), GetGameThreadShaderMap());
	}
	else 
	{
		ShaderMapToUse = GetRenderingThreadShaderMap();
	}

	return ShaderMapToUse;
}

const FUniformExpressionSet& FMaterial::GetUniformExpressions() const
{ 
	static const FUniformExpressionSet EmptyExpressions;

#if WITH_EDITOR
	const FMaterialAsyncCacheTracker& AsyncCaches = FMaterialAsyncCacheTracker::Get();

	// A pending resource has no shader map yet, finish it rather than return empty expressions.
	if (AsyncCaches.IsPending(*this))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::GetUniformExpressions_FinishPending);
		FinishCacheShaders();
	}
	// The parallel game thread cannot finish it, and the game thread can install its shader map meanwhile (e.g. by finishing it from
	// GetUsedTextures), so do not read it.
	else if (IsInParallelGameThread() && !IsInGameThread())
	{
		const UMaterialInterface* Owner = GetMaterialInterface();
		if (Owner && AsyncCaches.HasPendingDependency(*Owner))
		{
			return EmptyExpressions;
		}
	}
#endif

	const FMaterialShaderMap* ShaderMapToUse = GetShaderMapForCurrentThread();
	if (ShaderMapToUse)
	{
		return ShaderMapToUse->GetUniformExpressionSet();
	}

	return EmptyExpressions;
}

FMaterialUniformView FMaterial::GetUniforms() const
{
	const FMaterialShaderMap* ShaderMapToUse = GetShaderMapForCurrentThread();
	if (ShaderMapToUse)
	{
		return ShaderMapToUse->GetUniforms();
	}

	static const FMaterialCompilationOutput EmptyCompilationOutput;
	return FMaterialUniformView(EmptyCompilationOutput);
}

TArrayView<const FMaterialTextureParameterInfo> FMaterial::GetUniformTextureExpressions(EMaterialTextureParameterType Type) const
{
	return GetUniforms().GetTextureParameters(Type);
}

TConstArrayView<FMaterialTextureCollectionParameterInfo> FMaterial::GetUniformTextureCollectionExpressions() const
{
	return GetUniforms().GetTextureCollectionParameters();
}

TArrayView<const FMaterialNumericParameterInfo> FMaterial::GetUniformNumericParameterExpressions() const
{
	return GetUniforms().GetNumericParameters();
}

bool FMaterial::RequiresSceneColorCopy_GameThread() const
{
	return GameThreadShaderMap.GetReference() ? GameThreadShaderMap->RequiresSceneColorCopy() : false; 
}

bool FMaterial::RequiresSceneColorCopy_RenderThread() const
{
	check(IsInParallelRenderingThread());
	if (RenderingThreadShaderMap)
	{
		return RenderingThreadShaderMap->RequiresSceneColorCopy();
	}
	return false;
}

bool FMaterial::NeedsSceneTextures() const 
{
	check(IsInParallelRenderingThread());

	if (RenderingThreadShaderMap)
	{
		return RenderingThreadShaderMap->NeedsSceneTextures();
	}
	
	return false;
}

bool FMaterial::NeedsGBuffer() const
{
	check(IsInParallelRenderingThread());

	if ((IsOpenGLPlatform(GMaxRHIShaderPlatform) || FDataDrivenShaderPlatformInfo::GetOverrideFMaterial_NeedsGBufferEnabled(GMaxRHIShaderPlatform)) // @todo: TTP #341211 
		&& !IsMobilePlatform(GMaxRHIShaderPlatform)) 
	{
		return true;
	}

	if (RenderingThreadShaderMap)
	{
		return RenderingThreadShaderMap->NeedsGBuffer();
	}

	return false;
}


bool FMaterial::UsesEyeAdaptation() const 
{
	check(IsInParallelRenderingThread());

	if (RenderingThreadShaderMap)
	{
		return RenderingThreadShaderMap->UsesEyeAdaptation();
	}

	return false;
}

bool FMaterial::UsesGlobalDistanceField_GameThread() const 
{ 
	return GameThreadShaderMap.GetReference() ? GameThreadShaderMap->UsesGlobalDistanceField() : false; 
}

bool FMaterial::MaterialUsesWorldPositionOffset_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->UsesWorldPositionOffset() : false;
}

bool FMaterial::MaterialUsesWorldPositionOffset_GameThread() const
{ 
	return GameThreadShaderMap.GetReference() ? GameThreadShaderMap->UsesWorldPositionOffset() : false; 
}

bool FMaterial::MaterialUsesDisplacement_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->UsesDisplacement() : false;
}

bool FMaterial::MaterialUsesDisplacement_GameThread() const
{
	return GameThreadShaderMap.GetReference() ? GameThreadShaderMap->UsesDisplacement() : false;
}

bool FMaterial::MaterialModifiesMeshPosition_RenderThread() const
{ 
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->ModifiesMeshPosition() : false;
}

bool FMaterial::MaterialModifiesMeshPosition_GameThread() const
{
	FMaterialShaderMap* ShaderMap = GameThreadShaderMap.GetReference();
	return ShaderMap ? ShaderMap->ModifiesMeshPosition() : false;
}

bool FMaterial::MaterialMayModifyMeshPosition() const
{
	// Conservative estimate based on expressions present in graph.
	// This function is only intended to be used for DDC Key/Iterative Cooking
	return HasVertexPositionOffsetConnected() || HasPixelDepthOffsetConnected() || HasDisplacementConnected() || HasFirstPersonOutput();
}

bool FMaterial::MaterialUsesPixelDepthOffset_GameThread() const
{
	return GameThreadShaderMap.GetReference() ? GameThreadShaderMap->UsesPixelDepthOffset() : false;
}

bool FMaterial::MaterialUsesPixelDepthOffset_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->UsesPixelDepthOffset() : false;
}

bool FMaterial::MaterialUsesTemporalResponsiveness_GameThread() const
{
	return GameThreadShaderMap.GetReference() ? GameThreadShaderMap->UsesTemporalResponsiveness() : false;
}

bool FMaterial::MaterialUsesTemporalResponsiveness_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->UsesTemporalResponsiveness() : false;
}

bool FMaterial::MaterialUsesMotionVectorWorldOffset_GameThread() const
{
	return GameThreadShaderMap.GetReference() ? GameThreadShaderMap->UsesMotionVectorWorldOffset() : false;
}

bool FMaterial::MaterialUsesMotionVectorWorldOffset_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->UsesMotionVectorWorldOffset() : false;
}

bool FMaterial::MaterialUsesDistanceCullFade_GameThread() const
{
	return GameThreadShaderMap ? GameThreadShaderMap->UsesDistanceCullFade() : false;
}

bool FMaterial::MaterialUsesSceneDepthLookup_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->UsesSceneDepthLookup() : false;
}

bool FMaterial::MaterialUsesSceneDepthLookup_GameThread() const
{
	return GameThreadShaderMap.GetReference() ? GameThreadShaderMap->UsesSceneDepthLookup() : false;
}

uint8 FMaterial::GetCustomDepthStencilUsageMask_GameThread() const
{
	uint8 CustomDepthStencilUsageMask = 0;
	if (GameThreadShaderMap.GetReference())
	{
		CustomDepthStencilUsageMask |= GameThreadShaderMap->UsesSceneTexture(PPI_CustomDepth) ? 1 : 0;
		CustomDepthStencilUsageMask |= GameThreadShaderMap->UsesSceneTexture(PPI_CustomStencil) ? 1 << 1 : 0;
	}
	return CustomDepthStencilUsageMask;
}

uint8 FMaterial::GetRuntimeVirtualTextureOutputAttibuteMask_GameThread() const
{
	return GameThreadShaderMap.GetReference() ? GameThreadShaderMap->GetRuntimeVirtualTextureOutputAttributeMask() : 0;
}

uint8 FMaterial::GetRuntimeVirtualTextureOutputAttibuteMask_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->GetRuntimeVirtualTextureOutputAttributeMask() : 0;
}

bool FMaterial::MaterialUsesAnisotropy_GameThread() const
{
	return GameThreadShaderMap ? (GameThreadShaderMap->UsesAnisotropy() || EnumHasAnyFlags(GameThreadShaderMap->GetSubstrateMaterialBsdfFeatures(), ESubstrateBsdfFeature::Anisotropy)) : false;
}

bool FMaterial::MaterialUsesAnisotropy_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? (RenderingThreadShaderMap->UsesAnisotropy() || EnumHasAnyFlags(RenderingThreadShaderMap->GetSubstrateMaterialBsdfFeatures(), ESubstrateBsdfFeature::Anisotropy)) : false;
}

bool FMaterial::MaterialWritesAnisotropyUAVFromBasePass(EShaderPlatform InPlatform, bool bIsSubstrateMaterial, bool bMaterialUsesAnisotropy, const FMaterialShadingModelField& InShadingModels)
{
	// This logic should agree with SUBSTRATE_OUTPUT_ANISOTROPY_UAV in MaterialTemplate.ush.
	// Only for Substrate materials (FrontMaterial connected => bIsSubstrateMaterial=true).
	// Legacy materials plugged into the root node keep using the anisotropy pass for backward compatibility.
	return bIsSubstrateMaterial
		&& bMaterialUsesAnisotropy
		&& Substrate::IsBlendableGBufferAnisotropyUAVEnabled(InPlatform);
}

bool FMaterial::MaterialWritesAnisotropyUAVFromBasePass_GameThread() const
{
	const bool bIsOpaqueOrMaskedBlendMode = IsOpaqueOrMaskedBlendMode(GetBlendMode());
	return MaterialWritesAnisotropyUAVFromBasePass(GetShaderPlatform(), IsSubstrateMaterial(), MaterialUsesAnisotropy_GameThread(), GetShadingModels()) && bIsOpaqueOrMaskedBlendMode;
}

bool FMaterial::MaterialWritesAnisotropyUAVFromBasePass_RenderThread() const
{
	const bool bIsOpaqueOrMaskedBlendMode = IsOpaqueOrMaskedBlendMode(GetBlendMode());
	return MaterialWritesAnisotropyUAVFromBasePass(GetShaderPlatform(), IsSubstrateMaterial(), MaterialUsesAnisotropy_RenderThread(), GetShadingModels()) && bIsOpaqueOrMaskedBlendMode;
}

bool FMaterial::MaterialUsesVertexInterpolator_GameThread() const
{
	return GameThreadShaderMap ? GameThreadShaderMap->UsesVertexInterpolator() : false;
}

bool FMaterial::MaterialUsesVertexInterpolator_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->UsesVertexInterpolator() : false;
}


bool FMaterial::MaterialIsLightFunctionAtlasCompatible_GameThread() const
{
	return GameThreadShaderMap ? GameThreadShaderMap->IsLightFunctionAtlasCompatible() : false;
}

bool FMaterial::MaterialIsLightFunctionAtlasCompatible_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->IsLightFunctionAtlasCompatible() : false;
}

uint8 FMaterial::MaterialGetSubstrateMaterialType_GameThread() const
{
	return GameThreadShaderMap ? GameThreadShaderMap->GetSubstrateMaterialType() : false;
}

uint8 FMaterial::MaterialGetSubstrateMaterialType_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->GetSubstrateMaterialType() : false;
}

uint8 FMaterial::MaterialGetSubstrateClosureCount_GameThread() const
{
	return GameThreadShaderMap ? GameThreadShaderMap->GetSubstrateClosureCount() : false;
}

uint8 FMaterial::MaterialGetSubstrateClosureCount_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->GetSubstrateClosureCount() : false;
}

uint8 FMaterial::MaterialGetSubstrateUintPerPixel_GameThread() const
{
	return GameThreadShaderMap ? GameThreadShaderMap->GetSubstrateUintPerPixel() : false;
}

uint8 FMaterial::MaterialGetSubstrateUintPerPixel_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->GetSubstrateUintPerPixel() : false;
}

ESubstrateTileType FMaterial::MaterialGetSubstrateTileType_GameThread() const
{
	return GameThreadShaderMap ? GameThreadShaderMap->GetSubstrateTileType() : ESubstrateTileType::ECount;
}

ESubstrateTileType FMaterial::MaterialGetSubstrateTileType_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->GetSubstrateTileType() : ESubstrateTileType::ECount;
}

ESubstrateBsdfFeature FMaterial::MaterialGetSubstrateMaterialBsdfFeatures_GameThread() const
{
	return GameThreadShaderMap ? GameThreadShaderMap->GetSubstrateMaterialBsdfFeatures() : ESubstrateBsdfFeature::None;
}

ESubstrateBsdfFeature FMaterial::MaterialGetSubstrateMaterialBsdfFeatures_RenderThread() const
{
	check(IsInParallelRenderingThread());
	return RenderingThreadShaderMap ? RenderingThreadShaderMap->GetSubstrateMaterialBsdfFeatures() : ESubstrateBsdfFeature::None;
}

void FMaterial::SetGameThreadShaderMap(FMaterialShaderMap* InMaterialShaderMap)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::SetGameThreadShaderMap);
	checkSlow(IsInGameThread() || IsInAsyncLoadingThread() || IsInParallelLoadingThread());

	bool bAssumeShaderMapIsComplete = false;
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
	bAssumeShaderMapIsComplete = FPlatformProperties::RequiresCookedData();
#endif
	const bool bIsComplete = bAssumeShaderMapIsComplete || (InMaterialShaderMap ? InMaterialShaderMap->IsComplete(this, true) : false);
	GameThreadShaderMap = InMaterialShaderMap;
	if (LIKELY(GameThreadShaderMap))
	{
		GameThreadShaderMap->GetResource()->SetOwnerName(GetOwnerFName());
	}
	bGameThreadShaderMapIsComplete.store(bIsComplete, std::memory_order_relaxed);

	if (bIsComplete)
	{
		// A texture sampling cache built before this shader map was available may be stale (see MaterialTexturesSamplingCacheRefresh.h).
		UE::MaterialInterface::Private::BumpTexturesSamplingCacheInputsGeneration();
	}

	TRefCountPtr<FMaterial> Material = this;
	TRefCountPtr<FMaterialShaderMap> ShaderMap = InMaterialShaderMap;
	ENQUEUE_RENDER_COMMAND(SetGameThreadShaderMap)([Material = MoveTemp(Material), ShaderMap = MoveTemp(ShaderMap), bIsComplete](FRHICommandListImmediate& RHICmdList) mutable
	{
		Material->RenderingThreadShaderMap = MoveTemp(ShaderMap);
		Material->bRenderingThreadShaderMapIsComplete = bIsComplete;
		Material->bRenderingThreadShaderMapAssigned = true;
	});
}


void FMaterial::UpdateInlineShaderMapIsComplete()
{
	checkSlow(IsInGameThread() || IsInAsyncLoadingThread() || IsInParallelLoadingThread());
	check(bContainsInlineShaders);
	// We expect inline shader maps to be complete, so we want to log missing shaders here
	bool bSilent = false;
#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
	// The secondary platform legitimately loads partial maps (see the mitigation in CacheShaders), so its missing shaders are not worth a warning.
	bSilent = AllowRuntimeFeatureLevelSwitch() && GetShaderPlatform() != GMaxRHIShaderPlatform;
#endif

	bool bAssumeShaderMapIsComplete = false;
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
	bAssumeShaderMapIsComplete = FPlatformProperties::RequiresCookedData();
#endif
	const bool bIsComplete = bAssumeShaderMapIsComplete || GameThreadShaderMap->IsComplete(this, bSilent);

	bGameThreadShaderMapIsComplete.store(bIsComplete, std::memory_order_relaxed);
	TRefCountPtr<FMaterial> Material = this;
	ENQUEUE_RENDER_COMMAND(UpdateGameThreadShaderMapIsComplete)([Material = MoveTemp(Material), bIsComplete](FRHICommandListImmediate& RHICmdList) mutable
	{
		Material->bRenderingThreadShaderMapIsComplete.store(bIsComplete, std::memory_order_relaxed);
	});
}

#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
bool FMaterial::TryUpdateInlineShaderMapIsComplete()
{
	if (!bContainsInlineShaders || !GameThreadShaderMap)
	{
		return false;
	}
	UpdateInlineShaderMapIsComplete();
	return IsGameThreadShaderMapComplete();
}
#endif

void FMaterial::SetInlineShaderMap(FMaterialShaderMap* InMaterialShaderMap)
{
	checkSlow(IsInGameThread() || IsInAsyncLoadingThread() || IsInParallelLoadingThread());
	check(InMaterialShaderMap);

	GameThreadShaderMap = InMaterialShaderMap;
	GameThreadShaderMap->GetResource()->SetOwnerName(GetOwnerFName());
	bContainsInlineShaders = true;
	bLoadedCookedShaderMapId = true;

	// SetInlineShaderMap is called during PostLoad(), before given UMaterial(Instance) is fully initialized
	// Can't check for completeness yet
	bGameThreadShaderMapIsComplete.store(false, std::memory_order_relaxed);
	GameThreadShaderMapSubmittedPriority = EShaderCompileJobPriority::None;

	TRefCountPtr<FMaterial> Material = this;
	TRefCountPtr<FMaterialShaderMap> ShaderMap = InMaterialShaderMap;
	ENQUEUE_RENDER_COMMAND(SetInlineShaderMap)([Material = MoveTemp(Material), ShaderMap = MoveTemp(ShaderMap)](FRHICommandListImmediate& RHICmdList) mutable
	{
		Material->RenderingThreadShaderMap = MoveTemp(ShaderMap);
		Material->bRenderingThreadShaderMapIsComplete = false;
		Material->bRenderingThreadShaderMapAssigned = true;
		Material->RenderingThreadShaderMapSubmittedPriority = -1;
	});
}


void FMaterial::ReleaseRenderThreadCompilingShaderMap()
{
	checkSlow(IsInGameThread());

	TRefCountPtr<FMaterial> Material = this;
	ENQUEUE_RENDER_COMMAND(DeferredDestroyMaterial)([Material = MoveTemp(Material)](FRHICommandListImmediate& RHICmdList) mutable
	{
		Material->PrepareDestroy_RenderThread();
	});
}

FMaterialShaderMap* FMaterial::GetRenderingThreadShaderMap() const
{
	check(IsInParallelRenderingThread());
#if WITH_EDITOR
	checkf(!IsUsedForMaterialStats(), TEXT("FMaterial::GetRenderingThreadShaderMap() called on an FMaterialResourceStats.  Shader stats are never intended to be rendered with."));
#endif
	return RenderingThreadShaderMap;
}

void FMaterial::SetRenderingThreadShaderMap(TRefCountPtr<FMaterialShaderMap>& InMaterialShaderMap)
{
	check(IsInRenderingThread());
	RenderingThreadShaderMap = MoveTemp(InMaterialShaderMap);
	bRenderingThreadShaderMapIsComplete = RenderingThreadShaderMap ? RenderingThreadShaderMap->IsComplete(this, true) : false;
	bRenderingThreadShaderMapAssigned = true;
	// if SM isn't complete, it is perhaps a partial update incorporating results from the already submitted compile jobs.
	// Only reset the priority if the SM is complete, as otherwise we risk resubmitting the same jobs over and over again 
	// as FMaterialRenderProxy::GetMaterialWithFallback will queue job submissions any time it sees an incomplete SM.
	if (bRenderingThreadShaderMapIsComplete)
	{
		RenderingThreadShaderMapSubmittedPriority = -1;
	}
}

void FMaterial::AddReferencedObjects(FReferenceCollector& Collector)
{
#if WITH_EDITOR
	Collector.AddStableReferenceArray(&ErrorExpressions);
#endif
}

struct FLegacyTextureLookup
{
	void Serialize(FArchive& Ar)
	{
		Ar << TexCoordIndex;
		Ar << TextureIndex;
		Ar << UScale;
		Ar << VScale;
	}

	int32 TexCoordIndex;
	int32 TextureIndex;	

	float UScale;
	float VScale;
};

FArchive& operator<<(FArchive& Ar, FLegacyTextureLookup& Ref)
{
	Ref.Serialize( Ar );
	return Ar;
}

void FMaterial::LegacySerialize(FArchive& Ar)
{
	if (Ar.UEVer() < VER_UE4_PURGED_FMATERIAL_COMPILE_OUTPUTS)
	{
		TArray<FString> LegacyStrings;
		Ar << LegacyStrings;

		TMap<UMaterialExpression*,int32> LegacyMap;
		Ar << LegacyMap;
		int32 LegacyInt;
		Ar << LegacyInt;

		FeatureLevel = ERHIFeatureLevel::SM4_REMOVED;
		QualityLevel = EMaterialQualityLevel::High;

#if !WITH_EDITOR
		FGuid Id_DEPRECATED;
		UE_LOGF(LogMaterial, Error, "Attempted to serialize legacy material data at runtime, this content should be re-saved and re-cooked");
#endif	
		Ar << Id_DEPRECATED;

		TArray<UTexture*> LegacyTextures;
		Ar << LegacyTextures;

		bool bTemp2;
		Ar << bTemp2;

		bool bTemp;
		Ar << bTemp;

		TArray<FLegacyTextureLookup> LegacyLookups;
		Ar << LegacyLookups;

		uint32 DummyDroppedFallbackComponents = 0;
		Ar << DummyDroppedFallbackComponents;
	}

	SerializeInlineShaderMap(Ar);
}

void FMaterial::SerializeInlineShaderMap(FArchive& Ar, const FName& SerializingAsset)
{
	bool bCooked = Ar.IsCooking();
	Ar << bCooked;

	if (FPlatformProperties::RequiresCookedData() && !bCooked && Ar.IsLoading())
	{
		UE_LOGF(LogShaders, Fatal, "This platform requires cooked packages, and shaders were not cooked into this material %ls.", *GetFriendlyName());
	}

	if (bCooked)
	{
		if (Ar.IsCooking())
		{
#if WITH_EDITOR
			FinishCompilation();

			// A cook that skips material shader compilation leaves an empty shader map behind.
			const bool bCookEmptyShaderMap = GShaderCompilingManager->IsShaderCompilationSkipped() && !IsRequiredComplete();
			bool bValid = GameThreadShaderMap != nullptr && GameThreadShaderMap->CompiledSuccessfully() && (GameThreadShaderMap->GetShaderNum() > 0 || bCookEmptyShaderMap);
			
			Ar << bValid;

			if (bValid)
			{
				FShaderSerializeContext Ctx{ Ar };
				// Read by FShaderMapBase::Serialize to attribute this package to the (possibly shared) shadermap it emits.
				Ctx.SerializingAsset = GetAssetPath();
				GameThreadShaderMap->Serialize(Ctx);
			}
			else
			{
				bool bShouldWarn = true;
				FString InvalidShadermapReason;
				
				if (!GameThreadShaderMap)
				{
					InvalidShadermapReason += TEXT("Shadermap pointer is null.");
				}
				else
				{
					if (!GameThreadShaderMap->CompiledSuccessfully())
					{
						InvalidShadermapReason += TEXT("Shadermap exists but wasn't compiled successfully (yet?)");
					}
					else
					{
						if (HasAnyUsage())
						{
							InvalidShadermapReason += TEXT("Shadermap exists, has usage flags but has no shaders");
						}
						else
						{
							UE_LOGF(LogMaterial, Log, "Material resource (in %ls hierarchy) has no usage flags and will have an empty ShaderMap.",
								*GetFriendlyName());
							bShouldWarn = false;
						}
					}

				}

				if (bShouldWarn)
				{
					UE_LOGF(LogMaterial, Warning, "Cooking a material resource (in %ls hierarchy) that doesn't have a valid ShaderMap! %ls",
						*GetFriendlyName(), *InvalidShadermapReason);
				}
			}
#else
			UE_LOGF(LogMaterial, Fatal, "Internal error: cooking outside the editor is not possible.");
			// unreachable
#endif
		}
		else
		{
			bool bValid = false;
			Ar << bValid;

			if (bValid)
			{
				TRefCountPtr<FMaterialShaderMap> LoadedShaderMap = new FMaterialShaderMap();
				FShaderSerializeContext Ctx(Ar);
				Ctx.bLoadingCooked = bCooked && Ar.IsLoading();
				Ctx.SerializingAsset = SerializingAsset;
				if (LoadedShaderMap->Serialize(Ctx))
				{
					GameThreadShaderMap = MoveTemp(LoadedShaderMap);
#if WITH_EDITOR
					GameThreadShaderMap->AssociateWithAsset(GetAssetPath());
#endif
				}
			}
			else
			{
				UE_LOGF(LogMaterial, Error, "Loading a material resource %ls with an invalid ShaderMap!", *GetFriendlyName());
			}
		}
	}
}

void FMaterial::RegisterInlineShaderMap(bool bLoadingCooked)
{
	if (GameThreadShaderMap)
	{
		// Toss the loaded shader data if this is a server only instance
		//@todo - don't cook it in the first place
		if (FApp::CanEverRender())
		{
			RenderingThreadShaderMap = GameThreadShaderMap;
			bRenderingThreadShaderMapIsComplete = GameThreadShaderMap->IsValidForRendering();
			bRenderingThreadShaderMapAssigned = true;
		}
	}
}

FName FMaterial::GetOwnerFName() const
{
	UMaterialInterface* Owner = GetMaterialInterface();
	return Owner ? Owner->GetOutermost()->GetFName() : NAME_None;
}

void FMaterialResource::LegacySerialize(FArchive& Ar)
{
	FMaterial::LegacySerialize(Ar);

	if (Ar.UEVer() < VER_UE4_PURGED_FMATERIAL_COMPILE_OUTPUTS)
	{
		int32 BlendModeOverrideValueTemp = 0;
		Ar << BlendModeOverrideValueTemp;
		bool bDummyBool = false;
		Ar << bDummyBool;
		Ar << bDummyBool;
	}
}

TObjectPtr<UObject> FMaterialResource::GetMatDefaultTextureAtIdx(const int32 InIdx) const
{
	if (MaterialInstance)
	{
		TObjectPtr<UObject> Texture =  MaterialInstance->GetDefaultTextureAtIdx(InIdx);
		if (Texture)
		{
			return Texture;
		}
	}

	if (Material)
	{
		return Material->GetDefaultTextureAtIdx(InIdx);
	}

	return UMaterial::GetDefaultMaterial(MD_Surface)->GetDefaultTextureAtIdx(InIdx);
}

#if WITH_EDITOR
int32 FMaterialResource::GetMatDefaultTextureIdx(TObjectPtr<UObject> InTexture) const
{
	if (MaterialInstance)
	{
		const int32 Idx = MaterialInstance->GetDefaultTextureIdx(InTexture);
		if (Idx != INDEX_NONE)
		{
			return Idx;
		}
	}

	if (Material)
	{
		return Material->GetDefaultTextureIdx(InTexture);
	}

	return UMaterial::GetDefaultMaterial(MD_Surface)->GetDefaultTextureIdx(InTexture);
}

const TArray<TObjectPtr<UObject>>& FMaterialResource::GetMatDefaultTextures() const
{
	if (MaterialInstance)
	{
		const TArray<TObjectPtr<UObject>>& Textures = MaterialInstance->GetDefaultTextures();
		if (Textures.Num() > 0)
		{
			return Textures;
		}
	}

	if (Material)
	{
		return Material->GetDefaultTextures();
	}

	return UMaterial::GetDefaultMaterial(MD_Surface)->GetDefaultTextures();
}
#endif // WITH_EDITOR

TArrayView<const TObjectPtr<UObject>> FMaterialResource::GetReferencedTextures() const
{
	if (MaterialInstance)
	{
		const TArrayView<const TObjectPtr<UObject>> Textures = MaterialInstance->GetReferencedTextures();
		if (Textures.Num())
		{
			return Textures;
		}
	}
	
	if (Material)
	{
		return Material->GetReferencedTextures();
	}

	return UMaterial::GetDefaultMaterial(MD_Surface)->GetReferencedTextures();
}

TConstArrayView<TObjectPtr<UTextureCollection>> FMaterialResource::GetReferencedTextureCollections() const
{
	if (MaterialInstance)
	{
		TConstArrayView<TObjectPtr<UTextureCollection>> TextureCollections = MaterialInstance->GetReferencedTextureCollections();
		if (TextureCollections.Num())
		{
			return TextureCollections;
		}
	}

	if (Material)
	{
		return Material->GetReferencedTextureCollections();
	}

	return UMaterial::GetDefaultMaterial(MD_Surface)->GetReferencedTextureCollections();
}

void FMaterialResource::FeedbackMaterialLayersInstancedGraphFromCompilation(const FMaterialLayersFunctions* InLayers)
{
	if (InLayers)
	{
		MaterialLayersFunctions = *(InLayers);
	}
}

const FMaterialLayersFunctions* FMaterialResource::GetMaterialLayers() const
{
	return &MaterialLayersFunctions;
}

void FMaterialResource::AddReferencedObjects(FReferenceCollector& Collector)
{
	FMaterial::AddReferencedObjects(Collector);

	UMaterial* OldMaterial = Material;
	UMaterialInstance* OldMaterialInstance = MaterialInstance;

	Collector.AddStableReference(&Material);
	Collector.AddStableReference(&MaterialInstance);

#if WITH_EDITOR
	// ObjectTools::ForceReplaceReferences runs an FArchiveReplaceObjectRef variant that mutates the pointers above
	// in place before the per-object PostEditChangeProperty pass. If we are still listed in CompilingMaterialDependencies,
	// the next shader-compile pump (e.g. triggered by a co-deleted UStaticMesh's PostEditChange) would dereference
	// a dead pointer. Detach here, instead of waiting for UMaterial::PrepareDestroy_GameThread which runs too late.
	const bool bReplaced =
		(OldMaterial != nullptr && OldMaterial != Material) ||
		(OldMaterialInstance != nullptr && OldMaterialInstance != MaterialInstance);
	if (bReplaced)
	{
		check(IsInGameThread());
		ReleaseGameThreadCompilingShaderMap();
		ReleaseRenderThreadCompilingShaderMap();

		// Same reason: a pending cache would later be finished against the replaced pointers.
		if (IsCachingShaders())
		{
			CancelCompilation();
		}
	}
#endif // WITH_EDITOR
}

bool FMaterialResource::GetAllowDevelopmentShaderCompile()const
{
	return Material->bAllowDevelopmentShaderCompile;
}

void FMaterial::ReleaseShaderMap()
{
	UE_CLOGF(IsOwnerBeginDestroyed(), LogMaterial, Error, "ReleaseShaderMap called on FMaterial %ls, owner is BeginDestroyed", *GetDebugName());

	if (GameThreadShaderMap)
	{
		GameThreadShaderMap = nullptr;
		
		TRefCountPtr<FMaterial> Material = this;
		ENQUEUE_RENDER_COMMAND(ReleaseShaderMap)(
		[Material = MoveTemp(Material)](FRHICommandList& RHICmdList)
		{
			Material->RenderingThreadShaderMap = nullptr;
			Material->bRenderingThreadShaderMapIsComplete = false;
			Material->bRenderingThreadShaderMapAssigned = true;
		});
	}
}

void FMaterial::DiscardShaderMap()
{
	check(RenderingThreadShaderMap == nullptr);
	if (GameThreadShaderMap)
	{
		GameThreadShaderMap = nullptr;
	}
}

EMaterialDomain FMaterialResource::GetMaterialDomain() const { return Material->MaterialDomain; }
bool FMaterialResource::IsTangentSpaceNormal() const { return Material->bTangentSpaceNormal; }
bool FMaterialResource::ShouldGenerateSphericalParticleNormals() const { return Material->bGenerateSphericalParticleNormals; }
bool FMaterialResource::ShouldDisableDepthTest() const { return Material->bDisableDepthTest; }
bool FMaterialResource::ShouldWriteOnlyAlpha() const { return Material->bWriteOnlyAlpha; }
bool FMaterialResource::ShouldEnableResponsiveAA() const { return Material->bEnableResponsiveAA; }
EMaterialOITWeights FMaterialResource::GetOITWeights() const { return Material->OITWeights; }
bool FMaterialResource::ShouldDoSSR() const { return Material->bScreenSpaceReflections; }
bool FMaterialResource::ShouldDoContactShadows() const { return Material->bContactShadows; }
bool FMaterialResource::HasPixelAnimation() const { return (MaterialInstance ? MaterialInstance->HasPixelAnimation() : Material->HasPixelAnimation()) && GetMaterialDomain() == MD_Surface && IsOpaqueOrMaskedBlendMode(GetBlendMode()); }
bool FMaterialResource::UsesTemporalResponsiveness() const { return GetCachedExpressionData().bUsesTemporalResponsiveness;}
bool FMaterialResource::UsesMotionVectorWorldOffset() const { return GetCachedExpressionData().bUsesMotionVectorWorldOffset;}
bool FMaterialResource::IsWireframe() const { return Material->Wireframe; }
bool FMaterialResource::IsUIMaterial() const { return Material->MaterialDomain == MD_UI; }
bool FMaterialResource::IsPostProcessMaterial() const { return Material->MaterialDomain == MD_PostProcess; }
bool FMaterialResource::IsLightFunction() const { return Material->MaterialDomain == MD_LightFunction; }
bool FMaterialResource::IsDeferredDecal() const { return Material->MaterialDomain == MD_DeferredDecal; }
bool FMaterialResource::IsVolumetricPrimitive() const { return Material->MaterialDomain == MD_Volume; }
bool FMaterialResource::IsSpecialEngineMaterial() const { return Material->bUsedAsSpecialEngineMaterial; }
bool FMaterialResource::HasVertexPositionOffsetConnected() const { return GetCachedExpressionData().IsPropertyConnected(MP_WorldPositionOffset); }
bool FMaterialResource::HasPixelDepthOffsetConnected() const { return GetCachedExpressionData().IsPropertyConnected(MP_PixelDepthOffset); }
EMaterialShadingRate FMaterialResource::GetShadingRate() const { return Material->ShadingRate; }
bool FMaterialResource::IsVariableRateShadingAllowed() const { return Material->bAllowVariableRateShading; }
FString FMaterialResource::GetBaseMaterialPathName() const { return Material->GetPathName(); }
FString FMaterialResource::GetDebugName() const
{
	if (MaterialInstance)
	{
		return FString::Printf(TEXT("%s (MI:%s)"), *GetBaseMaterialPathName(), *MaterialInstance->GetPathName());
	}

	return GetBaseMaterialPathName();
}

bool FMaterialResource::IsUsedWithEditorCompositing() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_EditorCompositing) : Material->GetUsageByFlag(MATUSAGE_EditorCompositing);
}

bool FMaterialResource::IsUsedWithSkeletalMesh() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_SkeletalMesh) : Material->GetUsageByFlag(MATUSAGE_SkeletalMesh);
}

bool FMaterialResource::IsUsedWithGeometryCache() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_GeometryCache) : Material->GetUsageByFlag(MATUSAGE_GeometryCache);
}

bool FMaterialResource::IsUsedWithWater() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_Water) : Material->GetUsageByFlag(MATUSAGE_Water);
}

bool FMaterialResource::IsUsedWithHairStrands() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_HairStrands) : Material->GetUsageByFlag(MATUSAGE_HairStrands);
}

bool FMaterialResource::IsUsedWithLidarPointCloud() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_LidarPointCloud) : Material->GetUsageByFlag(MATUSAGE_LidarPointCloud);
}

bool FMaterialResource::IsUsedWithVirtualHeightfieldMesh() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_VirtualHeightfieldMesh) : Material->GetUsageByFlag(MATUSAGE_VirtualHeightfieldMesh);
}

bool FMaterialResource::IsUsedWithNeuralNetworks() const
{
	if (!Material->IsPostProcessMaterial())
	{
		return false;
	}
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_NeuralNetworks) : Material->GetUsageByFlag(MATUSAGE_NeuralNetworks);
}

bool FMaterialResource::IsUsedWithMeshDeformer() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_MeshDeformer) : Material->GetUsageByFlag(MATUSAGE_MeshDeformer);
}

bool FMaterialResource::IsUsedWithInstancedSkinnedMesh() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_InstancedSkinnedMesh) : Material->GetUsageByFlag(MATUSAGE_InstancedSkinnedMesh);
}

bool FMaterialResource::IsUsedWithLandscape() const
{
	return false;
}

bool FMaterialResource::IsUsedWithParticleSystem() const
{
	return MaterialInstance 
		? MaterialInstance->GetUsageByFlag(MATUSAGE_ParticleSprites) || MaterialInstance->GetUsageByFlag(MATUSAGE_BeamTrails)
		: Material->GetUsageByFlag(MATUSAGE_ParticleSprites) || Material->GetUsageByFlag(MATUSAGE_BeamTrails);
}

bool FMaterialResource::IsUsedWithParticleSprites() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_ParticleSprites) : Material->GetUsageByFlag(MATUSAGE_ParticleSprites);
}

bool FMaterialResource::IsUsedWithBeamTrails() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_BeamTrails) : Material->GetUsageByFlag(MATUSAGE_BeamTrails);
}

bool FMaterialResource::IsUsedWithMeshParticles() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_MeshParticles) : Material->GetUsageByFlag(MATUSAGE_MeshParticles);
}

bool FMaterialResource::IsUsedWithNiagaraSprites() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_NiagaraSprites) : Material->GetUsageByFlag(MATUSAGE_NiagaraSprites);
}

bool FMaterialResource::IsUsedWithNiagaraRibbons() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_NiagaraRibbons) : Material->GetUsageByFlag(MATUSAGE_NiagaraRibbons);
}

bool FMaterialResource::IsUsedWithNiagaraMeshParticles() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_NiagaraMeshParticles) : Material->GetUsageByFlag(MATUSAGE_NiagaraMeshParticles);
}

bool FMaterialResource::IsUsedWithStaticLighting() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_StaticLighting) : Material->GetUsageByFlag(MATUSAGE_StaticLighting);
}

bool FMaterialResource::IsUsedWithMorphTargets() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_MorphTargets) : Material->GetUsageByFlag(MATUSAGE_MorphTargets);
}

bool FMaterialResource::IsUsedWithSplineMeshes() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_SplineMesh) : Material->GetUsageByFlag(MATUSAGE_SplineMesh);
}

bool FMaterialResource::IsUsedWithInstancedStaticMeshes() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes) : Material->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes);
}

bool FMaterialResource::IsUsedWithGeometryCollections() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_GeometryCollections) : Material->GetUsageByFlag(MATUSAGE_GeometryCollections);
}

bool FMaterialResource::IsUsedWithAPEXCloth() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_Clothing) : Material->GetUsageByFlag(MATUSAGE_Clothing);
}

bool FMaterialResource::IsUsedWithNanite() const
{
	const bool bUsedWithNanite = MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_Nanite) : Material->GetUsageByFlag(MATUSAGE_Nanite);
	if (bUsedWithNanite)
	{
		return true;
	}

	static const auto NaniteForceEnableMeshesCvar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.Nanite.ForceEnableMeshes"));
	static const bool bNaniteForceEnableMeshes = NaniteForceEnableMeshesCvar && NaniteForceEnableMeshesCvar->GetValueOnAnyThread() != 0;

	if (bNaniteForceEnableMeshes)
	{
		const bool bIsInGameThread = (IsInGameThread() || IsInParallelGameThread());
		const FMaterialShaderMap* ShaderMap = bIsInGameThread ? GetGameThreadShaderMap() : GetRenderingThreadShaderMap();

		bool bIsCookedMaterial = (ShaderMap && ShaderMap->GetShaderMapId().IsCookedId());
		if (bIsCookedMaterial)
		{
			return Material->GetUsageByFlag(MATUSAGE_Nanite);
		}

		return true;
	}

	return false;
}

bool FMaterialResource::IsUsedWithVoxels() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_Voxels) : Material->GetUsageByFlag(MATUSAGE_Voxels);
}

bool FMaterialResource::IsUsedWithCurves() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_Curves) : Material->GetUsageByFlag(MATUSAGE_Curves);
}

bool FMaterialResource::IsUsedWithNaniteAssemblies() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_NaniteAssemblies) : Material->GetUsageByFlag(MATUSAGE_NaniteAssemblies);
}

bool FMaterialResource::IsUsedWithGridSampleGrass() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_GridSampleGrass) : Material->GetUsageByFlag(MATUSAGE_GridSampleGrass);
}

bool FMaterialResource::IsUsedWithVolumetricCloud() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_VolumetricCloud) : Material->GetUsageByFlag(MATUSAGE_VolumetricCloud);
}

bool FMaterialResource::IsUsedWithHeterogeneousVolumes() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_HeterogeneousVolumes) : Material->GetUsageByFlag(MATUSAGE_HeterogeneousVolumes);
}

bool FMaterialResource::IsUsedWithStaticMesh() const
{
	return MaterialInstance ? MaterialInstance->GetUsageByFlag(MATUSAGE_StaticMesh) : Material->GetUsageByFlag(MATUSAGE_StaticMesh);
}

bool FMaterialResource::HasAnyUsage() const
{
	return MaterialInstance ? (MaterialInstance->GetUsageFlags() != 0) : (Material->GetUsageFlags() != 0);
}

bool FMaterialResource::SamplesMaterialCache() const
{
	return Material->GetCachedExpressionData().bSamplesMaterialCache;
}

bool FMaterialResource::HasMaterialCacheOutput() const
{
	return Material->GetCachedExpressionData().bHasMaterialCacheOutput;
}

bool FMaterialResource::IsTranslucencyAfterDOFEnabled() const 
{ 
	return Material->TranslucencyPass == MTP_AfterDOF
		&& !IsUIMaterial()
		&& !IsDeferredDecal();
}

bool FMaterialResource::IsTranslucencyAfterMotionBlurEnabled() const 
{ 
	return Material->TranslucencyPass == MTP_AfterMotionBlur
		&& !IsUIMaterial()
		&& !IsDeferredDecal();
}

bool FMaterialResource::IsDualBlendingEnabled() const
{
	bool bMaterialRequestsDualSourceBlending = Material->ShadingModel == MSM_ThinTranslucent;
	if (IsSubstrateMaterial())
	{
		bMaterialRequestsDualSourceBlending = GetBlendMode() == EBlendMode::BLEND_TranslucentColoredTransmittance;
	}
	const bool bIsPlatformSupported = RHISupportsDualSourceBlending(GetShaderPlatform()) || IsMobilePlatform(GetShaderPlatform()); // Mobile renderer has runtime fallbacks
	return bMaterialRequestsDualSourceBlending && bIsPlatformSupported;
}

bool FMaterialResource::IsMobileSeparateTranslucencyEnabled() const
{
	return Material->IsMobileSeparateTranslucencyEnabled();
}

bool FMaterialResource::IsFullyRough() const
{
	return Material->bFullyRough;
}

bool FMaterialResource::GetForceCompatibleWithLightFunctionAtlas() const
{
	return Material->bForceCompatibleWithLightFunctionAtlas;
}

bool FMaterialResource::UseNormalCurvatureToRoughness() const
{
	return Material->bNormalCurvatureToRoughness;
}

EMaterialFloatPrecisionMode FMaterialResource::GetMaterialFloatPrecisionMode() const
{
	return Material->FloatPrecisionMode;
}

bool FMaterialResource::IsUsingAlphaToCoverage() const
{
	return Material->bUseAlphaToCoverage && Material->MaterialDomain == EMaterialDomain::MD_Surface && IsMaskedBlendMode(*Material) && !WritesEveryPixel();
}

bool FMaterialResource::IsUsingPreintegratedGFForSimpleIBL() const
{
	return Material->bForwardRenderUsePreintegratedGFForSimpleIBL;
}

bool FMaterialResource::IsUsingHQForwardReflections() const
{
	return Material->bUseHQForwardReflections;
}

bool FMaterialResource::GetForwardBlendsSkyLightCubemaps() const
{
	return Material->bForwardBlendsSkyLightCubemaps;
}

bool FMaterialResource::IsUsingPlanarForwardReflections() const
{
	return Material->bUsePlanarForwardReflections;
}

bool FMaterialResource::IsNonmetal() const
{
	return (!Material->IsPropertyConnected(MP_Metallic) && !Material->IsPropertyConnected(MP_Specular));
}

bool FMaterialResource::UseLmDirectionality() const
{
	return Material->bUseLightmapDirectionality;
}

/**
 * Should shaders compiled for this material be saved to disk?
 */
bool FMaterialResource::IsPersistent() const { return true; }

FGuid FMaterialResource::GetMaterialId() const
{
	// It's possible for Material to become null due to AddReferencedObjects
	return Material ? Material->StateId : FGuid();
}

ETranslucencyLightingMode FMaterialResource::GetTranslucencyLightingMode() const
{
	return MaterialInstance ? MaterialInstance->GetTranslucencyLightingMode() : (ETranslucencyLightingMode)Material->TranslucencyLightingMode;
}

float FMaterialResource::GetOpacityMaskClipValue() const 
{
	return MaterialInstance ? MaterialInstance->GetOpacityMaskClipValue() : Material->GetOpacityMaskClipValue();
}

bool FMaterialResource::GetCastDynamicShadowAsMasked() const
{
	return MaterialInstance ? MaterialInstance->GetCastDynamicShadowAsMasked() : Material->GetCastDynamicShadowAsMasked();
}

EBlendMode FMaterialResource::GetBlendMode() const 
{
	return MaterialInstance ? MaterialInstance->GetBlendMode() : Material->GetBlendMode();
}

ERefractionMode FMaterialResource::GetRefractionMode() const
{
	return Material->RefractionMethod;
}

FMaterialShadingModelField FMaterialResource::GetShadingModels() const 
{
	return MaterialInstance ? MaterialInstance->GetShadingModels() : Material->GetShadingModels();
}

bool FMaterialResource::IsShadingModelFromMaterialExpression() const 
{
	return MaterialInstance ? MaterialInstance->IsShadingModelFromMaterialExpression() : Material->IsShadingModelFromMaterialExpression(); 
}

bool FMaterialResource::IsTwoSided() const 
{
	return MaterialInstance ? MaterialInstance->IsTwoSided() : Material->IsTwoSided();
}

bool FMaterialResource::IsThinSurface() const
{
	return MaterialInstance ? MaterialInstance->IsThinSurface() : Material->IsThinSurface();
}

bool FMaterialResource::IsDitheredLODTransition() const 
{
	if (!AllowDitheredLODTransition(GetShaderPlatform()))
	{
		return false;
	}

	return MaterialInstance ? MaterialInstance->IsDitheredLODTransition() : Material->IsDitheredLODTransition();
}

bool FMaterialResource::IsTranslucencyWritingCustomDepth() const
{
	// We cannot call UMaterial::IsTranslucencyWritingCustomDepth because we need to check the instance potentially overriden blend mode.
	return Material->AllowTranslucentCustomDepthWrites != 0 && IsTranslucentBlendMode(GetBlendMode());
}

bool FMaterialResource::IsTranslucencyWritingVelocity() const
{
	return MaterialInstance ? MaterialInstance->IsTranslucencyWritingVelocity() : Material->IsTranslucencyWritingVelocity();
}

bool FMaterialResource::IsTranslucencyVelocityFromDepth() const
{
	return MaterialInstance ? MaterialInstance->IsTranslucencyVelocityFromDepth() : Material->IsTranslucencyVelocityFromDepth();
}

bool FMaterialResource::IsTranslucencyWritingFrontLayerTransparency() const
{
	// We cannot call UMaterial::IsTranslucencyWritingFrontLayerTransparency because we need to check the instance potentially overriden blend mode and translucency lighting mode.
	const ETranslucencyLightingMode LightingMode = GetTranslucencyLightingMode();
	return IsTranslucentBlendMode(GetBlendMode())
		&& (LightingMode == TLM_Surface || LightingMode == TLM_SurfacePerPixelLighting)
		&& Material->bAllowFrontLayerTranslucency;
}

bool FMaterialResource::IsMasked() const 
{
	return MaterialInstance ? MaterialInstance->IsMasked() : Material->IsMasked();
}

bool FMaterialResource::IsDitherMasked() const 
{
	return Material->DitherOpacityMask && IsMasked();
}

bool FMaterialResource::AllowNegativeEmissiveColor() const 
{
	return Material->bAllowNegativeEmissiveColor;
}

bool FMaterialResource::IsDistorted() const { return Material->bUsesDistortion && IsTranslucentBlendMode(GetBlendMode()); }
ERefractionCoverageMode FMaterialResource::GetRefractionCoverageMode() const { return Material->RefractionCoverageMode; }
EPixelDepthOffsetMode FMaterialResource::GetPixelDepthOffsetMode() const { return Material->PixelDepthOffsetMode; }
float FMaterialResource::GetTranslucencyDirectionalLightingIntensity() const { return Material->TranslucencyDirectionalLightingIntensity; }
float FMaterialResource::GetTranslucentShadowDensityScale() const { return Material->TranslucentShadowDensityScale; }
float FMaterialResource::GetTranslucentSelfShadowDensityScale() const { return Material->TranslucentSelfShadowDensityScale; }
float FMaterialResource::GetTranslucentSelfShadowSecondDensityScale() const { return Material->TranslucentSelfShadowSecondDensityScale; }
float FMaterialResource::GetTranslucentSelfShadowSecondOpacity() const { return Material->TranslucentSelfShadowSecondOpacity; }
float FMaterialResource::GetTranslucentBackscatteringExponent() const { return Material->TranslucentBackscatteringExponent; }
FLinearColor FMaterialResource::GetTranslucentMultipleScatteringExtinction() const { return Material->TranslucentMultipleScatteringExtinction; }
float FMaterialResource::GetTranslucentShadowStartOffset() const { return Material->TranslucentShadowStartOffset; }
float FMaterialResource::GetRefractionDepthBiasValue() const { return Material->RefractionDepthBias; }
bool FMaterialResource::ShouldApplyFogging() const { return Material->bUseTranslucencyVertexFog; }
bool FMaterialResource::ShouldApplyCloudFogging() const { return Material->bApplyCloudFogging; }
bool FMaterialResource::ShouldAlwaysEvaluateWorldPositionOffset() const { return Material->bAlwaysEvaluateWorldPositionOffset; }
bool FMaterialResource::IsSky() const { return Material->bIsSky; }
bool FMaterialResource::AllowTranslucentLocalLightShadow() const { return Material->bAllowTranslucentLocalLightShadow; }
float FMaterialResource::GetTranslucentLocalLightShadowQuality() const { return Material->TranslucentLocalLightShadowQuality; }
float FMaterialResource::GetTranslucentDirectionalLightShadowQuality() const { return Material->TranslucentDirectionalLightShadowQuality; }
bool FMaterialResource::ComputeFogPerPixel() const {return Material->bComputeFogPerPixel;}
FString FMaterialResource::GetFriendlyName() const { return GetNameSafe(Material); } //avoid using the material instance name here, we want materials that share a shadermap to also share a friendly name.
FString FMaterialResource::GetAssetName() const { return MaterialInstance ? GetNameSafe(MaterialInstance) : GetNameSafe(Material); }

FDisplacementScaling FMaterialResource::GetDisplacementScaling() const
{
	return GetMaterialInterface()->GetDisplacementScaling();
}

bool FMaterialResource::IsDisplacementFadeEnabled() const
{
	return GetMaterialInterface()->IsDisplacementFadeEnabled();
}

FDisplacementFadeRange FMaterialResource::GetDisplacementFadeRange() const
{
	return GetMaterialInterface()->GetDisplacementFadeRange();
}

uint32 FMaterialResource::GetMaterialDecalResponse() const
{
	return Material->GetMaterialDecalResponse();
}

bool FMaterialResource::HasBaseColorConnected() const
{
	return GetCachedExpressionData().IsPropertyConnected(MP_BaseColor);
}

bool FMaterialResource::HasNormalConnected() const
{
	return GetCachedExpressionData().IsPropertyConnected(MP_Normal);
}

bool FMaterialResource::HasRoughnessConnected() const
{
	return GetCachedExpressionData().IsPropertyConnected(MP_Roughness);
}

bool FMaterialResource::HasSpecularConnected() const
{
	return GetCachedExpressionData().IsPropertyConnected(MP_Specular);
}

bool FMaterialResource::HasMetallicConnected() const
{
	return GetCachedExpressionData().IsPropertyConnected(MP_Metallic);
}

bool FMaterialResource::HasEmissiveColorConnected() const
{
	return GetCachedExpressionData().IsPropertyConnected(MP_EmissiveColor);
}

bool FMaterialResource::HasAnisotropyConnected() const
{
	return GetCachedExpressionData().IsPropertyConnected(MP_Anisotropy);
}

bool FMaterialResource::HasAmbientOcclusionConnected() const
{
	return GetCachedExpressionData().IsPropertyConnected(MP_AmbientOcclusion);
}

bool FMaterialResource::HasDisplacementConnected() const
{
	return GetCachedExpressionData().IsPropertyConnected(MP_Displacement);
}

bool FMaterialResource::IsSubstrateMaterial() const
{
	const bool bSubstrateEnabled						= Substrate::IsSubstrateEnabled();
	const bool bSubstrateHiddenMaterialAssetConversion	= Substrate::IsHiddenMaterialAssetConversionEnabled();
	const bool bIsSubstrateBlendableGBufferEnabled		= Substrate::IsSubstrateBlendableGBufferEnabled(GetShaderPlatform());

	// Material not using Substrate code must be reported as non-substrate because the translucent blend mode needs to be different. Must match bSubstrateMaterialUsesLegacyMaterialCompilation from HLSLMaterialTranslator.
	const bool bIsSubstrateMaterialCompiledAsLegacy		= bSubstrateEnabled && bSubstrateHiddenMaterialAssetConversion && bIsSubstrateBlendableGBufferEnabled && !HasMaterialPropertyConnected(MP_FrontMaterial);

	return bSubstrateEnabled && !bIsSubstrateMaterialCompiledAsLegacy;
}

bool FMaterialResource::HasMaterialPropertyConnected(EMaterialProperty In) const
{
	// SUBSTRATE_TODO: temporary validation until we have converted all domains
	const bool bIsSubstrateSupportedDomain = 
		Material->MaterialDomain == MD_PostProcess || 
		Material->MaterialDomain == MD_LightFunction ||
		Material->MaterialDomain == MD_DeferredDecal || 
		Material->MaterialDomain == MD_Surface ||
		Material->MaterialDomain == MD_Volume ||
		Material->MaterialDomain == MD_UI;

	if (Substrate::IsSubstrateEnabled() && bIsSubstrateSupportedDomain)
	{
		if (In == MP_AmbientOcclusion)
		{
			// AO is specified on the root node so use the regular accessor.
			return Material->HasAmbientOcclusionConnected();
		}
		// Substrate material traversal is cached as this is an expensive operation
		return Material->IsPropertyConnected(In);
	}
	else
	{
		switch (In)
		{
		case MP_EmissiveColor: 		return Material->HasEmissiveColorConnected();
		case MP_Opacity: 			return Material->HasEmissiveColorConnected();
		case MP_BaseColor: 			return Material->HasBaseColorConnected();
		case MP_Normal: 			return Material->HasNormalConnected();
		case MP_Roughness: 			return Material->HasRoughnessConnected();
		case MP_Specular: 			return Material->HasSpecularConnected();
		case MP_Metallic: 			return Material->HasMetallicConnected();
		case MP_Anisotropy: 		return Material->HasAnisotropyConnected();
		case MP_AmbientOcclusion: 	return Material->HasAmbientOcclusionConnected();
		}
	}
	return false;
}

bool FMaterialResource::RequiresSynchronousCompilation() const
{
	return Material->IsDefaultMaterial();
}

bool FMaterialResource::IsDefaultMaterial() const
{
	return Material->IsDefaultMaterial();
}

int32 FMaterialResource::GetNumCustomizedUVs() const
{
	return Material->NumCustomizedUVs;
}

int32 FMaterialResource::GetNumMaterialCacheTags() const
{
	return GetUniforms().GetMaterialCacheTagStacks().Num();
}

int32 FMaterialResource::GetBlendableLocation() const
{
	return Material->BlendableLocation;
}

int32 FMaterialResource::GetBlendablePriority() const
{
	return Material->BlendablePriority;
}

bool FMaterialResource::GetBlendableOutputAlpha() const
{
	return Material->IsPostProcessMaterialOutputingAlpha();
}

bool FMaterialResource::GetDisablePreExposureScale() const
{
	return GetMaterialDomain() == MD_PostProcess && Material->bDisablePreExposureScale;
}

bool FMaterialResource::IsStencilTestEnabled() const
{
	return GetMaterialDomain() == MD_PostProcess && Material->bEnableStencilTest;
}

uint32 FMaterialResource::GetStencilRefValue() const
{
	return GetMaterialDomain() == MD_PostProcess ? Material->StencilRefValue : 0;
}

int32 FMaterialResource::GetNeuralProfileId() const
{ 
	return GetMaterialDomain() == MD_PostProcess ? Material->NeuralProfileId : INDEX_NONE;
}

bool FMaterialResource::HasSubstrateRoughnessTracking() const
{ 
	return Material->HasSubstrateRoughnessTracking();
}

uint32 FMaterialResource::GetStencilCompare() const
{
	return GetMaterialDomain() == MD_PostProcess ? uint32(Material->StencilCompare.GetValue()) : 0;
}

bool FMaterialResource::HasPerInstanceCustomData() const
{
	return GetCachedExpressionData().bHasPerInstanceCustomData;
}

bool FMaterialResource::HasPerInstanceRandom() const
{
	return GetCachedExpressionData().bHasPerInstanceRandom;
}

bool FMaterialResource::HasVertexInterpolator() const
{
	return GetCachedExpressionData().bHasVertexInterpolator;
}

bool FMaterialResource::HasRuntimeVirtualTextureOutput() const
{
	return GetCachedExpressionData().bHasRuntimeVirtualTextureOutput;
}

bool FMaterialResource::HasFirstPersonOutput() const
{
	return GetCachedExpressionData().bHasFirstPersonOutput;
}

bool FMaterialResource::CastsRayTracedShadows() const
{
	return Material->bCastRayTracedShadows;
}

bool FMaterialResource::IsTessellationEnabled() const
{
	return GetMaterialInterface()->IsTessellationEnabled();
}

bool FMaterialResource::HasRenderTracePhysicalMaterialOutputs() const
{
	return Material->GetRenderTracePhysicalMaterialOutputs().Num() > 0;
}

uint16 FMaterialResource::GetPreshaderGap() const
{
	return Material->PreshaderGap;
}

UMaterialInterface* FMaterialResource::GetMaterialInterface() const 
{ 
	return MaterialInstance ? (UMaterialInterface*)MaterialInstance : (UMaterialInterface*)Material;
}

#if WITH_EDITOR
void FMaterialResource::GetShaderTags(TArray<FName>& OutShaderTags) const
{
	const FMaterialCachedExpressionData& CachedExpressionData = GetMaterialInterface()->GetCachedExpressionData();
	OutShaderTags.Append(CachedExpressionData.EditorOnlyData->ShaderTags);
}

EMaterialTranslateValidationFlags FMaterialResource::GetMaterialTranslateValidationFlags() const
{
	return Material->GetPartial<FMaterialBuildData>().GetMaterialTranslateValidationFlags();
}

void FMaterialResource::NotifyCompilationFinished()
{
	UMaterial::NotifyCompilationFinished(MaterialInstance ? (UMaterialInterface*)MaterialInstance : (UMaterialInterface*)Material);
}

FName FMaterialResource::GetAssetPath() const
{
	FName OutermostName;
	if (MaterialInstance)
	{
		OutermostName = MaterialInstance->GetOutermost()->GetFName();
	}
	else if (Material)
	{
		OutermostName = Material->GetOutermost()->GetFName();
	}
	else
	{
		// neither is known
		return NAME_None;
	}

	return OutermostName;
}

bool FMaterialResource::IsUsingNewHLSLGenerator() const
{
	if (Material)
	{
		return Material->IsUsingNewHLSLGenerator();
	}
	return false;
}

bool FMaterialResource::CheckInValidStateForCompilation(FMaterialCompiler* Compiler) const
{
	return Material && Material->GetPartial<FMaterialBuildData>().CheckInValidStateForCompilation(Compiler);
}

void FMaterial::AppendCompileStateDebugInfo(FStringBuilderBase& OutDebugInfo) const
{
	check(IsInGameThread());

	if (PendingCacheAttempt && PendingCacheAttempt->Pending && !PendingCacheAttempt->Pending->IsReady())
	{
		OutDebugInfo << "Pending async DDC load\n";
	}
	else if (GetGameThreadCompilingShaderMapId() != 0u)
	{
		FMaterialShaderMap* CompilingShaderMap = FMaterialShaderMap::FindCompilingShaderMap(GetGameThreadCompilingShaderMapId());
		if (CompilingShaderMap)
		{
			CompilingShaderMap->AppendCompileStateDebugInfo(OutDebugInfo);
		}
	}
	else
	{
		FMaterialShaderMap* ShaderMap = GetGameThreadShaderMap();
		OutDebugInfo << "Compilation not executing; shadermap is " << (!ShaderMap ? "null" : (ShaderMap->IsComplete(this, true) ? "complete" : "incomplete")) << "\n";
	}
}

#endif

FString FMaterialResource::GetFullPath() const
{
	if (MaterialInstance)
	{
		return MaterialInstance->GetPathName();
	}
	if (Material)
	{
		return Material->GetPathName();
	}

	return FString();
}

void FMaterialResource::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	TSet<const FMaterialShaderMap*> UniqueShaderMaps;
	UniqueShaderMaps.Add(GetGameThreadShaderMap());

	for (TSet<const FMaterialShaderMap*>::TConstIterator It(UniqueShaderMaps); It; ++It)
	{
		const FMaterialShaderMap* MaterialShaderMap = *It;
		if (MaterialShaderMap)
		{
			CumulativeResourceSize.AddDedicatedSystemMemoryBytes(MaterialShaderMap->GetFrozenContentSize());

			const FShaderMapResource* Resource = MaterialShaderMap->GetResource();
			if (Resource)
			{
				CumulativeResourceSize.AddDedicatedSystemMemoryBytes(Resource->GetSizeBytes());
			}
		}
	}
}

#if UE_CHECK_FMATERIAL_LIFETIME
uint32 FMaterial::AddRef() const
{
	const int32 Refs = NumDebugRefs.Increment();
	UE_CLOGF(Refs <= 0, LogMaterial, Fatal, "FMaterial::AddRef, Invalid NumDebugRefs %d", Refs);
	UE_CLOGF(Refs > 5000, LogMaterial, Warning, "FMaterial::AddRef, Suspicious NumDebugRefs %d", Refs);
	return uint32(Refs);
}

uint32 FMaterial::Release() const
{
	const int32 Refs = NumDebugRefs.Decrement();
	UE_CLOGF(Refs < 0, LogMaterial, Fatal, "FMaterial::Release, Invalid NumDebugRefs %d", Refs);
	UE_CLOGF(Refs > 5000, LogMaterial, Warning, "FMaterial::Release, Suspicious NumDebugRefs %d", Refs);
	return uint32(Refs);
}
#endif // UE_CHECK_FMATERIAL_LIFETIME

bool FMaterial::PrepareDestroy_GameThread()
{
	check(IsInGameThread());
	
	// Make local copy to make sure lock is held at short as possible
	TArray<FMaterialPSOPrecacheRequestID> TmpPrecachedPSORequestIDs;	
	{
		FScopeLock ScopeLock(&PrecachedPSORequestIDsCS);
		TmpPrecachedPSORequestIDs = MoveTemp(PrecachedPSORequestIDs);
		PrecachedPSORequestIDs.Empty();
	}
	ReleasePSOPrecacheData(TmpPrecachedPSORequestIDs);

#if WITH_EDITOR
	FMaterialAsyncCacheTracker::Get().Remove(*this);
	PendingCacheAttempt.Reset();
	if (RunningCacheAttempt)
	{
		RunningCacheAttempt->bRejected = true;
	}

	const bool bReleasedCompilingId = ReleaseGameThreadCompilingShaderMap();

	if (GIsEditor)
	{
		const FSetElementId FoundId = EditorLoadedMaterialResources.FindId(this);
		if (FoundId.IsValidId())
		{
			// Remove the material from EditorLoadedMaterialResources if found
			EditorLoadedMaterialResources.Remove(FoundId);
		}
	}

	return bReleasedCompilingId;
#else
	return false;
#endif
}

void FMaterial::PrepareDestroy_RenderThread()
{
	check(IsInRenderingThread());

#if WITH_EDITOR
	RenderingThreadCompilingShaderMapId = 0u;
	RenderingThreadPendingCompilerEnvironment.SafeRelease();
#endif
}

void FMaterial::DeferredDelete(FMaterial* InMaterial)
{
	if (InMaterial)
	{
		if (InMaterial->PrepareDestroy_GameThread())
		{
			TRefCountPtr<FMaterial> Material(InMaterial);
			ENQUEUE_RENDER_COMMAND(DeferredDestroyMaterial)([Material = MoveTemp(Material)](FRHICommandListImmediate& RHICmdList) mutable
			{
				FMaterial* MaterialToDelete = Material.GetReference();
				MaterialToDelete->PrepareDestroy_RenderThread();
				Material.SafeRelease();
				delete MaterialToDelete;
			});
		}
		else
		{
			delete InMaterial;
		}
	}
}

void FMaterial::DeleteMaterialsOnRenderThread(TArray<TRefCountPtr<FMaterial>>& MaterialsRenderThread)
{
	if (MaterialsRenderThread.Num() > 0)
	{
		ENQUEUE_RENDER_COMMAND(DeferredDestroyMaterialArray)([MaterialsRenderThread = MoveTemp(MaterialsRenderThread)](FRHICommandListImmediate& RHICmdList) mutable
		{
			for (TRefCountPtr<FMaterial>& Material : MaterialsRenderThread)
			{
				FMaterial* MaterialToDestroy = Material.GetReference();
				MaterialToDestroy->PrepareDestroy_RenderThread();
				Material.SafeRelease();
				delete MaterialToDestroy;
			}
		});
	}
}

/**
 * Destructor
 */
FMaterial::~FMaterial()
{
#if WITH_ODSC
	FODSCManager::UnregisterMaterialName(this);
#endif

#if WITH_EDITOR
	check(GameThreadCompilingShaderMapId == 0u);
	check(RenderingThreadCompilingShaderMapId == 0u);
	check(!RenderingThreadPendingCompilerEnvironment.IsValid());
#endif // WITH_EDITOR

#if UE_CHECK_FMATERIAL_LIFETIME
	const uint32 NumRemainingRefs = GetRefCount();
	UE_CLOGF(NumRemainingRefs > 0u, LogMaterial, Fatal, "%ls Leaked %d refs", *GetDebugName(), NumRemainingRefs);
#endif // UE_CHECK_FMATERIAL_LIFETIME

#if WITH_EDITOR
	checkf(!EditorLoadedMaterialResources.Contains(this), TEXT("FMaterial is still in EditorLoadedMaterialResources when destroyed, should use FMaterial::DeferredDestroy to remove"));
#endif // WITH_EDITOR
}


/**
 * Caches the material shaders for this material with no static parameters on the given platform.
 * This is used by material resources of UMaterials.
 */
bool FMaterial::CacheShaders(EShaderPlatform Platform, EMaterialShaderPrecompileMode PrecompileMode, const ITargetPlatform* TargetPlatform)
{
	return CacheShaders(PrecompileMode, TargetPlatform);
}

bool FMaterial::CacheShaders(EMaterialShaderPrecompileMode PrecompileMode, const ITargetPlatform* TargetPlatform)
{
#if WITH_EDITOR
	// Before building the id: that reads the uniform expressions, which would finish the superseded cache.
	CancelSupersededPendingCache();
#endif

	FAllowCachingStaticParameterValues AllowCachingStaticParameterValues(*this);
	FMaterialShaderMapId NoStaticParametersId;
	BuildShaderMapId(NoStaticParametersId, TargetPlatform);
	return CacheShaders(NoStaticParametersId, PrecompileMode, TargetPlatform);
}

/**
 * Caches the material shaders for the given static parameter set and platform.
 * This is used by material resources of UMaterialInstances.
 */
#if WITH_EDITOR
void FMaterial::BeginCacheShaders(const FMaterialShaderMapId& ShaderMapId, EShaderPlatform Platform, EMaterialShaderPrecompileMode PrecompileMode, const ITargetPlatform* TargetPlatform, TUniqueFunction<void(bool bSuccess)>&& CompletionCallback)
{
	BeginCacheShaders(ShaderMapId, PrecompileMode, TargetPlatform, MoveTemp(CompletionCallback));
}
#else
bool FMaterial::CacheShaders(const FMaterialShaderMapId & ShaderMapId, EShaderPlatform Platform, EMaterialShaderPrecompileMode PrecompileMode, const ITargetPlatform * TargetPlatform)
{
	return CacheShaders(ShaderMapId, PrecompileMode, TargetPlatform);
}
#endif

#if WITH_EDITOR
static TAutoConsoleVariable<bool> CVarMaterialAsyncTranslationOnLoad(
	TEXT("r.Material.AsyncTranslationOnLoad"),
	false,
	TEXT("Editor only. When enabled, materials translated while loading look up their MIR translation in the DDC without waiting for it.\n")
	TEXT("They finish caching their shaders once the lookup completed instead of during PostLoad."),
	ECVF_Default);

static bool IsAsyncTranslationOnLoadEnabled()
{
	return GIsEditor && !IsRunningCommandlet() && FApp::CanEverRender() && CVarMaterialAsyncTranslationOnLoad.GetValueOnAnyThread();
}

static TAutoConsoleVariable<bool> CVarMaterialAsyncCacheValidation(
	TEXT("r.Material.AsyncCacheValidation"),
	true,
	TEXT("Editor only, with r.Material.AsyncTranslationOnLoad. When enabled, each shader cache attempt snapshots its material source and\n")
	TEXT("fails a check when the source changed without the attempt being cancelled, instead of caching a stale shader map.\n")
	TEXT("Costs a material graph walk per attempt and per validation point, also with a warm DDC."),
	ECVF_Default);

// Leaves the shader cache of Material pending on an asynchronous MIR translation lookup, so FinishCacheShaders does not block on it.
// Only for caches begun under a FMaterialAsyncCacheTracker::FAllowPendingScope that do not compile anything right away.
static bool BeginPendingTranslationLookup(FMaterial& Material, const FMaterialShaderMapId& ShaderMapId, EMaterialShaderPrecompileMode PrecompileMode)
{
	FMaterialAsyncCacheTracker& Tracker = FMaterialAsyncCacheTracker::Get();
	if (!Tracker.IsPendingAllowed()
		|| !IsAsyncTranslationOnLoadEnabled()
		|| PrecompileMode != EMaterialShaderPrecompileMode::None
		|| Material.IsRequiredComplete()
		// Slate reads the used textures of UI materials once, possibly on the rendering thread where pending caches cannot finish.
		|| Material.IsUIMaterial()
		|| GShaderCompilingManager->IsShaderCompilationSkipped())
	{
		return false;
	}

	return Tracker.BeginTranslationLookup(Material, ShaderMapId);
}

void FMaterial::BeginCacheShaders(const FMaterialShaderMapId& ShaderMapId,  EMaterialShaderPrecompileMode PrecompileMode, const ITargetPlatform* TargetPlatform, TUniqueFunction<void (bool bSuccess)>&& CompletionCallback)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::BeginCacheShaders);
#else
bool FMaterial::CacheShaders(const FMaterialShaderMapId& ShaderMapId, EMaterialShaderPrecompileMode PrecompileMode, const ITargetPlatform* TargetPlatform)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::CacheShaders);
#endif
	UE_CLOGF(!ShaderMapId.IsValid(), LogMaterial, Warning, "Invalid shader map ID caching shaders for '%ls', will use default material.", *GetFriendlyName());
#if WITH_EDITOR
	DebugGroupName = GetUniqueAssetName(ShaderMapId) / LexToString(GetQualityLevel());

	FString DDCKeyHash;

	CancelSupersededPendingCache();

	// Just make sure that we don't already have a pending cache going on.
	FinishCacheShaders();

	// A cache begun from a completion supersedes that completion, but its cleanup must leave this new attempt alone.
	if (RunningCacheAttempt)
	{
		RunningCacheAttempt->bRejected = true;
	}
	// Installed as PendingCacheAttempt once fully set up, at the end of this function.
	TSharedPtr<FMaterialCacheAttempt> Attempt = MakeShared<FMaterialCacheAttempt>();
	bool bBeginFoundCompiling = false;
#endif // WITH_EDITOR

	// If we loaded this material with inline shaders, use what was loaded (GameThreadShaderMap) instead of looking in the DDC
	if (bContainsInlineShaders)
	{
		TRefCountPtr<FMaterialShaderMap> ExistingShaderMap = nullptr;
		
		if (GameThreadShaderMap)
		{
			// Note: in the case of an inlined shader map, the shadermap Id will not be valid because we stripped some editor-only data needed to create it
			// Get the shadermap Id from the shadermap that was inlined into the package, if it exists
			ExistingShaderMap = FMaterialShaderMap::FindId(GameThreadShaderMap->GetShaderMapId(), GetShaderPlatform());
			if (ExistingShaderMap && ExistingShaderMap->HasOrphanedResource())
			{
				UE_LOGF(LogMaterial, Log, "Material '%ls' is not reusing the cached shader map because its shader library resource was orphaned by a library close, the inlined shader map is registered instead", *GetFriendlyName());
				ExistingShaderMap = nullptr;
			}
		}

		// Re-use an identical shader map in memory if possible, removing the reference to the inlined shader map
		if (ExistingShaderMap)
		{
			SetGameThreadShaderMap(ExistingShaderMap);
		}
		else if (GameThreadShaderMap)
		{
			// We are going to use the inlined shader map, register it so it can be re-used by other materials
			UpdateInlineShaderMapIsComplete();
			GameThreadShaderMap->Register(GetShaderPlatform());
		}
	}
	else
	{
#if WITH_EDITOR
		const bool bSkipCachedShaderMap = GShaderCompilingManager->IsShaderCompilationSkipped() && !IsRequiredComplete();
		if (AllowShaderCompiling() && !bSkipCachedShaderMap)
		{
			TRefCountPtr<FMaterialShaderMap> ShaderMap = FMaterialShaderMap::FindId(ShaderMapId, GetShaderPlatform());
			if (ShaderMap)
			{
				// another material has registered this shader map and its compilation is in-progress
				// we only need to ensure it contains all shaders required for this material
				if (ShaderMap->GetCompilingId() != 0u)
				{
					SetCompilingShaderMap(ShaderMap);
					ShaderMap = ShaderMap->GetFinalizedClone();
					bBeginFoundCompiling = true;
				}
			}

			// If we are loading individual shaders from the shader job cache don't attempt to load full maps.
			const bool bSkipCompilationOnPostLoad = IsMaterialMapDDCEnabled() == false;

			// Attempt to load from the derived data cache if we are uncooked and don't have any shadermap.
			// If we have an incomplete shadermap, continue with it to prevent creation of duplicate shadermaps for the same ShaderMapId
			if (!ShaderMap && !FPlatformProperties::RequiresCookedData())
			{
				if (bSkipCompilationOnPostLoad == false || IsRequiredComplete())
				{
					TRefCountPtr<FMaterialShaderMap> LoadedShaderMap;
					Attempt->Pending = FMaterialShaderMap::BeginLoadFromDerivedDataCache(this, ShaderMapId, GetShaderPlatform(), TargetPlatform, LoadedShaderMap, DDCKeyHash);
				}
			}

			// Nothing in memory and no full shader map load, so FinishCacheShaders will translate. Lets a bulk recompile or a load overlap the lookup.
			if (!ShaderMap && !Attempt->Pending.IsValid() && !FPlatformProperties::RequiresCookedData() && !IsUsedForMaterialStats())
			{
				if (BeginPendingTranslationLookup(*this, ShaderMapId, PrecompileMode))
				{
					// Only attempts the tracker leaves pending span source edits, which cancel them. They own a snapshot of their sources
					// to detect a change no cancellation saw. Untracked attempts (cook, shader queries) cannot be cancelled by an edit,
					// so they are not validated.
					if (CVarMaterialAsyncCacheValidation.GetValueOnAnyThread())
					{
						Attempt->Validation = MakeUnique<FMaterialCacheAttemptValidation>(*this, ShaderMapId);
					}
				}
				else
				{
					MaterialTranslation::QueueMaterialTranslationPrefetch(*this, ShaderMapId);
				}
			}

			if (IsUsedForMaterialStats())
			{
				SetGameThreadShaderMapForStats(ShaderMap);
			}
			else
			{
				check(!ShaderMap || ShaderMap->GetFrozenContentSize() > 0u);
				SetGameThreadShaderMap(ShaderMap);
			}
		}
#endif // WITH_EDITOR
	}

	// In editor, we split the function in half with the remaining to be called as part of the 
	// FinishCacheShaders once the DDC call initiated in BeginLoadFromDerivedDataCache above has finished.
	// For client builds, this is executed in place without any lambda.
#if WITH_EDITOR
	Attempt->Completion = [this, ShaderMapId, DDCKeyHash, bBeginFoundCompiling, PrecompileMode, TargetPlatform, CompletionCallback = MoveTemp(CompletionCallback)](TSharedPtr<FMaterialShaderMap::FAsyncLoadContext> Pending) {

	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::CacheShadersCompletion);
	
	bool bFoundCompiling = bBeginFoundCompiling;
	if (!GameThreadShaderMap)
	{
		TRefCountPtr<FMaterialShaderMap> ShaderMap;
		if (Pending.IsValid()) // we started a load above, check the result
		{
			ShaderMap = Pending->Get();
			Pending.Reset();
		}
		
		// Same exception as the FindId in BeginCacheShaders, a cook that skips material shader compilation must not pick up a cached map here either.
		const bool bSkipCachedShaderMap = GShaderCompilingManager->IsShaderCompilationSkipped() && !IsRequiredComplete();
		if (!ShaderMap && !bSkipCachedShaderMap) // if we still don't have a shader map it wasn't initially in the inprocess cache and also was not in the DDC
		{
			// we need to check again if another material has created, registered and began compilation on the shader map we need
			// since our previous call to FMaterialShaderMap::FindId in BeginCacheShaders
			// this can occur if multiple materials referencing the same shadermap get a BeginCacheShaders call in the same tick
			ShaderMap = FMaterialShaderMap::FindId(ShaderMapId, GetShaderPlatform());
			if (ShaderMap)
			{
				// as above, it's possible (and in this case likely) that if we found a shader map that its compilation is already
				// in progress, triggered by another material being processed in this tick. similarly we need to check that it contains
				// all shaders required for this material (and queue compilation for any that are missing).
				if (ShaderMap->GetCompilingId() != 0u)
				{
					SetCompilingShaderMap(ShaderMap);
					ShaderMap = ShaderMap->GetFinalizedClone();
					bFoundCompiling = true;
				}
			}
		}
		if (IsUsedForMaterialStats())
		{
			SetGameThreadShaderMapForStats(ShaderMap);
		}
		else
		{
			check(!ShaderMap || ShaderMap->GetFrozenContentSize() > 0u);
			SetGameThreadShaderMap(ShaderMap);
		}
	}

	// some of the above paths did not mark the shader map as associated with an asset, do so
	if (GameThreadShaderMap)
	{
		GameThreadShaderMap->AssociateWithAsset(GetAssetPath());
	}
#endif

	UMaterialInterface* MaterialInterface = GetMaterialInterface();
	const bool bMaterialInstance = MaterialInterface && MaterialInterface->IsA(UMaterialInstance::StaticClass());
	const bool bRequiredComplete = !bMaterialInstance && IsRequiredComplete();
	

	bool bShaderMapValid = (bool)GameThreadShaderMap;
#if WITH_EDITOR
	if (bShaderMapValid && bRequiredComplete && !bFoundCompiling)
#else
	if (bShaderMapValid && bRequiredComplete)
#endif
	{
		// Special engine materials (default materials) are required to be complete
		// We can bypass this check in the case where we found a "required complete" shader map whose compilation is in progress;
		// we will check if it's complete below and queue any jobs necessary if not (we only need to log warnings if we found a map without
		// compilation in progress that is incomplete).
		bool bAssumeShaderMapIsComplete = false;
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
		bAssumeShaderMapIsComplete = FPlatformProperties::RequiresCookedData();
#endif
		bShaderMapValid = bAssumeShaderMapIsComplete || GameThreadShaderMap->IsComplete(this, false);
	}

	if (!bShaderMapValid)
	{
		// if we can't compile shaders, fall into the requires cooked path
		if (bContainsInlineShaders || FPlatformProperties::RequiresCookedData() || !AllowShaderCompiling())
		{
#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
			// There are two mitigation cases here:
			// - The secondary feature level does not have cooked shaders for this material. Bail from RFLS if we are still PreInit.
			// - The quality level and feature level are out of sync, leaving the primary without a shader map to draw with. Try to "borrow" from another quality level.
			FMaterialShaderMap* FLSwitchBorrowedMap = nullptr;
			bool bFLSwitchHandledNonFatally = false;
			if (bRequiredComplete && AllowRuntimeFeatureLevelSwitch()
				&& GetShaderPlatform() == GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1]
				&& IsRuntimeFeatureLevelSwitchSecondaryPlatform(GetShaderPlatform()) && GetShaderPlatform() != GMaxRHIShaderPlatform)
			{
				// RFLS enabled and secondary platform confirmed.
				UE_LOGF(LogMaterial, Warning, "FLSwitch: required-complete material %ls has no complete shader map for secondary platform %ls; it will not render at that feature level",
					*GetFriendlyName(), *LexToString(GetShaderPlatform()));
				bFLSwitchHandledNonFatally = true;
				// If we are in PreInit, we are still able to cancel RFLS.
				if (GRuntimeFeatureLevelOverride != ERHIFeatureLevel::Num && GEngine == nullptr)
				{
					UE_LOGF(LogMaterial, Warning, "FLSwitch: clearing the pending boot feature-level override - the secondary platform is missing required-complete material shaders");
					GRuntimeFeatureLevelOverride = ERHIFeatureLevel::Num;
				}
				else if (GRuntimeFeatureLevelOverride == ERHIFeatureLevel::ES3_1)
				{
					// Otherwise, print an error and expect draw-time failure.
					UE_LOGF(LogMaterial, Error, "FLSwitch: required-complete material %ls is missing its secondary shader map while that level is pending or active", *GetFriendlyName());
				}
			}
			else if (bRequiredComplete && AllowRuntimeFeatureLevelSwitch() && GetShaderPlatform() == GMaxRHIShaderPlatform
				&& IsRuntimeFeatureLevelSwitchSecondaryPlatform(GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1])
				&& GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1] != GMaxRHIShaderPlatform)
			{
				// Look for a shader map to borrow from another quality level if we are in an inconsistent feature/quality level state during transition.
				if (UMaterialInterface* OwnerMI = GetMaterialInterface())
				{
					// Don't borrow from the Num slot, let bAllowDefaultQuality manage that.
					for (int32 QualityIndex = 0; QualityIndex < EMaterialQualityLevel::Num && FLSwitchBorrowedMap == nullptr; ++QualityIndex)
					{
						const FMaterialResource* OtherResource = OwnerMI->GetMaterialResource(GetShaderPlatform(), (EMaterialQualityLevel::Type)QualityIndex);
						if (OtherResource && (const FMaterial*)OtherResource != this)
						{
							FMaterialShaderMap* CandidateMap = OtherResource->GetGameThreadShaderMap();
							if (CandidateMap && CandidateMap->IsComplete(this, true))
							{
								FLSwitchBorrowedMap = CandidateMap;
							}
						}
					}
				}
				if (FLSwitchBorrowedMap)
				{
					UE_LOGF(LogMaterial, Warning, "FLSwitch: required-complete material %ls has no cooked %ls shader map at the active quality; borrowing a complete map from another quality so the primary platform stays renderable",
						*GetFriendlyName(), *LexToString(GetShaderPlatform()));
					bFLSwitchHandledNonFatally = true;
				}
				// else: genuine cook failure.
			}
			if (!bFLSwitchHandledNonFatally)
#endif
			{
				if (bRequiredComplete)
				{
					UMaterialInterface* Interface = GetMaterialInterface();
					FString Instance;
					if (Interface)
					{
						Instance = Interface->GetPathName();
					}

					//assert if the default material's shader map was not found, since it will cause problems later
					UE_LOGF(LogMaterial, Fatal,"Failed to find shader map for default material %ls(%ls)! Please make sure cooking was successful (%ls inline shaders, %ls GTSM)",
						*GetFriendlyName(),
						*Instance,
						bContainsInlineShaders ? TEXT("Contains") : TEXT("No"),
						GameThreadShaderMap ? TEXT("has") : TEXT("null")
					);
				}
				else
				{
					UE_LOGF(LogMaterial, Log, "Can't compile %ls with cooked content, will use default material instead", *GetFriendlyName());
				}
			}

#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
			if (FLSwitchBorrowedMap)
			{
				SetGameThreadShaderMap(FLSwitchBorrowedMap);
				bShaderMapValid = true;
			}
			else
#endif
			{
				// Reset the shader map so the default material will be used.
				SetGameThreadShaderMap(nullptr);
			}
		}
		else
		{
			const bool bSkipCompilationForODSC = !IsRequiredComplete() && (GShaderCompilingManager->IsShaderCompilationSkipped() || (IsMaterialMapDDCEnabled() == false));
			// If we aren't actually generating shadermaps, don't print the debug message that we are generating shadermaps.
			if (!bSkipCompilationForODSC)
			{
				const TCHAR* ShaderMapCondition;
				if (GameThreadShaderMap)
				{
					ShaderMapCondition = TEXT("Incomplete");
				}
				else
				{
					ShaderMapCondition = TEXT("Missing");
				}
#if WITH_EDITOR
				FString ShaderPlatformName = FGenericDataDrivenShaderPlatformInfo::GetName(GetShaderPlatform()).ToString();
				UE_LOGF(LogMaterial, Display, "%ls cached shadermap for %ls in %ls, %ls, %ls, %ls (DDC key hash: %ls), compiling. %ls",
					ShaderMapCondition,
					*GetFullPath(),
					*ShaderPlatformName,
					*LexToString(ShaderMapId.QualityLevel),
					*LexToString(ShaderMapId.FeatureLevel),
					ShaderMapId.LayoutParams.WithEditorOnly() ? TEXT("Editor") : TEXT("Game"),
					*DDCKeyHash,
					IsSpecialEngineMaterial() ? TEXT("Is special engine material.") : TEXT("")
				);
#else
				UE_LOGF(LogMaterial, Display, "%ls cached shader map for material %ls, compiling. %ls",
					ShaderMapCondition,
					*GetAssetName(),
					IsSpecialEngineMaterial() ? TEXT("Is special engine material.") : TEXT("")
				);
#endif
			}

#if WITH_EDITORONLY_DATA
			FStaticParameterSet StaticParameterSet;
			GetStaticParameterSet(StaticParameterSet);

			// If there's no cached shader map for this material, compile a new one.
			// This is just kicking off the async compile, GameThreadShaderMap will not be complete yet
			bShaderMapValid = BeginCompileShaderMap(ShaderMapId, StaticParameterSet, PrecompileMode, TargetPlatform);
#endif // WITH_EDITORONLY_DATA

			if (!bShaderMapValid)
			{
				// If it failed to compile the material, reset the shader map so the material isn't used.
				SetGameThreadShaderMap(nullptr);

#if WITH_EDITOR
				if (IsDefaultMaterial())
				{
					for (int32 ErrorIndex = 0; ErrorIndex < CompileErrors.Num(); ErrorIndex++)
					{
						// Always log material errors in an unsuppressed category
						UE_LOGF(LogMaterial, Warning, "	%ls", *CompileErrors[ErrorIndex]);
					}

					// Assert if the default material could not be compiled, since there will be nothing for other failed materials to fall back on.
					if (AreShaderErrorsFatal())
					{
						UE_LOGF(LogMaterial, Fatal, "Failed to compile default material %ls!", *GetFriendlyName());
					}
					else
					{
						UE_LOGF(LogMaterial, Error, "Failed to compile default material %ls!", *GetFriendlyName());
					}
				}
#endif // WITH_EDITOR
			}
		}
	}
	else
	{
#if WITH_EDITOR
		// We have a shader map, the shader map is incomplete, and we've been asked to compile.
		if (AllowShaderCompiling() && 
			!IsGameThreadShaderMapComplete() && 
			(PrecompileMode != EMaterialShaderPrecompileMode::None))
		{
			// Submit the remaining shaders in the map for compilation.
			SubmitCompileJobs_GameThread(EShaderCompileJobPriority::High);
		}
		else
		{
			// Clear outdated compile errors as we're not calling Translate on this path
			CompileErrors.Empty();
			ErrorExpressions.Empty();
		}
#endif // WITH_EDITOR
	}

#if WITH_EDITOR
	// Before reporting success: a nested edit or newer attempt during compilation rejects this one.
	if (!ValidateCacheAttempt())
	{
		return false;
	}
	if (CompletionCallback)
	{
		CompletionCallback(bShaderMapValid);
	}
#endif
	return bShaderMapValid;

#if WITH_EDITOR
}; // Close the lambda
	PendingCacheAttempt = MoveTemp(Attempt);
#endif
}


FCriticalSection FMaterial::PrecachedPSORequestIDsCS;

// Deprecated 5.7
FGraphEventArray FMaterial::CollectPSOs(ERHIFeatureLevel::Type InFeatureLevel, const FPSOPrecacheVertexFactoryDataList& VertexFactoryDataList, const FPSOPrecacheParams& PreCacheParams, EPSOPrecachePriority Priority, TArray<FMaterialPSOPrecacheRequestID>& OutMaterialPSORequestIDs)
{
	return CollectPSOs(VertexFactoryDataList, PreCacheParams, Priority, OutMaterialPSORequestIDs);
}

FGraphEventArray FMaterial::CollectPSOs(const FPSOPrecacheVertexFactoryDataList& VertexFactoryDataList, const FPSOPrecacheParams& PreCacheParams, EPSOPrecachePriority Priority, TArray<FMaterialPSOPrecacheRequestID>& OutMaterialPSORequestIDs)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::CollectPSOs);
	
	FGraphEventArray GraphEvents;
	if (GameThreadShaderMap == nullptr)
	{
		return GraphEvents;
	}

	for (const FPSOPrecacheVertexFactoryData& VFData : VertexFactoryDataList)
	{
		if (!VFData.VertexFactoryType->SupportsPSOPrecaching())
		{
			continue;
		}

		FMaterialPSOPrecacheParams Params;
		Params.FeatureLevel = FeatureLevel;
		Params.Material = this;
		Params.VertexFactoryData = VFData;
		Params.PrecachePSOParams = PreCacheParams;

		FMaterialPSOPrecacheRequestID RequestID = PrecacheMaterialPSOs(Params, Priority, GraphEvents);
		if (RequestID != INDEX_NONE)
		{
			OutMaterialPSORequestIDs.AddUnique(RequestID);

			// Verified in game thread above
			FScopeLock ScopeLock(&PrecachedPSORequestIDsCS);
			PrecachedPSORequestIDs.AddUnique(RequestID);
		}
	}
	return GraphEvents;
}

TArray<FMaterialPSOPrecacheRequestID> FMaterial::GetMaterialPSOPrecacheRequestIDs() const
{
	TArray<FMaterialPSOPrecacheRequestID> TmpPrecachedPSORequestIDs;
	{
		FScopeLock ScopeLock(&PrecachedPSORequestIDsCS);
		TmpPrecachedPSORequestIDs = PrecachedPSORequestIDs;
	}
	return TmpPrecachedPSORequestIDs;
}

void FMaterial::ClearPrecachedPSORequestIDs()
{
	FScopeLock ScopeLock(&PrecachedPSORequestIDsCS);
	PrecachedPSORequestIDs.Empty();
}


/**
 * Should the shader for this material with the given platform, shader type and vertex 
 * factory type combination be compiled
 *
 * @param ShaderType	Which shader is being compiled
 * @param VertexFactory	Which vertex factory is being compiled (can be NULL)
 *
 * @return true if the shader should be compiled
 */
// Deprecated 5.7
bool FMaterial::ShouldCache(EShaderPlatform Platform, const FShaderType* ShaderType, const FVertexFactoryType* VertexFactoryType) const
{
	return ShouldCache(ShaderType, VertexFactoryType);
}

bool FMaterial::ShouldCache(const FShaderType* ShaderType, const FVertexFactoryType* VertexFactoryType) const
{
	return true;
}

// Deprecated in 5.7
bool FMaterial::ShouldCachePipeline(EShaderPlatform Platform, const FShaderPipelineType* PipelineType, const FVertexFactoryType* VertexFactoryType) const
{
	return ShouldCachePipeline(PipelineType, VertexFactoryType);
}

bool FMaterial::ShouldCachePipeline(const FShaderPipelineType* PipelineType, const FVertexFactoryType* VertexFactoryType) const
{
	for (const FShaderType* ShaderType : PipelineType->GetStages())
	{
		if (!ShouldCache(ShaderType, VertexFactoryType))
		{
			return false;
		}
	}

	// Only include the pipeline if all shaders should be cached
	return true;
}

/**
 * Finds the shader matching the template type and the passed in vertex factory, asserts if not found.
 */
TShaderRef<FShader> FMaterial::GetShader(FMeshMaterialShaderType* ShaderType, FVertexFactoryType* VertexFactoryType, int32 PermutationId, bool bFatalIfMissing) const
{
#if WITH_EDITOR && DO_CHECK
	// Attempt to get some more info for a rare crash (UE-35937)
	FMaterialShaderMap* GameThreadShaderMapPtr = GameThreadShaderMap;
	checkf( RenderingThreadShaderMap, TEXT("RenderingThreadShaderMap was NULL (GameThreadShaderMap is %p). This may relate to bug UE-35937"), GameThreadShaderMapPtr );
#endif
	const FMeshMaterialShaderMap* MeshShaderMap = RenderingThreadShaderMap->GetMeshShaderMap(VertexFactoryType);
	FShader* Shader = MeshShaderMap ? MeshShaderMap->GetShader(ShaderType, PermutationId) : nullptr;
	if (!Shader)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::GetShader);

		if (bFatalIfMissing)
		{
			auto noinline_lambda = [&](...) FORCENOINLINE
			{
				// we don't care about thread safety because we are about to crash 
				const auto CachedGameThreadShaderMap = GameThreadShaderMap;
				const auto CachedGameMeshShaderMap = CachedGameThreadShaderMap ? CachedGameThreadShaderMap->GetMeshShaderMap(VertexFactoryType) : nullptr;
				bool bShaderWasFoundInGameShaderMap = CachedGameMeshShaderMap && CachedGameMeshShaderMap->GetShader(ShaderType, PermutationId) != nullptr;
				const FMaterialCompilationOutput& CompilationOutput = RenderingThreadShaderMap->GetCompilationOutput();

				// Get the ShouldCache results that determine whether the shader should be compiled
				auto ShaderPermutation = RenderingThreadShaderMap->GetPermutationFlags();
				bool bMaterialShouldCache = ShouldCache(ShaderType, VertexFactoryType);
				bool bVFShouldCache = FMeshMaterialShaderType::ShouldCompileVertexFactoryPermutation(GetShaderPlatform(), FCompilationShaderParameters(this, CompilationOutput), VertexFactoryType, ShaderType, ShaderPermutation);
				bool bShaderShouldCache = ShaderType->ShouldCompilePermutation(GetShaderPlatform(), FCompilationShaderParameters(this, CompilationOutput), VertexFactoryType, PermutationId, ShaderPermutation);
				FString MaterialUsage = GetMaterialUsageDescription();

				int BreakPoint = 0;

				// Assert with detailed information if the shader wasn't found for rendering.  
				// This is usually the result of an incorrect ShouldCache function.
				UE_LOGF(LogMaterial, Error,
					"Couldn't find Shader (%ls, %d) for Material Resource %ls!\n"
					"		RenderMeshShaderMap %d, RenderThreadShaderMap %d\n"
					"		GameMeshShaderMap %d, GameThreadShaderMap %d, bShaderWasFoundInGameShaderMap %d\n"
					"		With VF=%ls, Platform=%ls\n"
					"		ShouldCache: Mat=%u, VF=%u, Shader=%u \n"
					"		MaterialUsageDesc: %ls",
					ShaderType->GetName(), PermutationId, *GetFriendlyName(),
					MeshShaderMap != nullptr, RenderingThreadShaderMap != nullptr,
					CachedGameMeshShaderMap != nullptr, CachedGameThreadShaderMap != nullptr, bShaderWasFoundInGameShaderMap,
					VertexFactoryType->GetName(), *LegacyShaderPlatformToShaderFormat(GetShaderPlatform()).ToString(),
					bMaterialShouldCache, bVFShouldCache, bShaderShouldCache,
					*MaterialUsage
				);

				if (MeshShaderMap)
				{
					TMap<FHashedName, TShaderRef<FShader>> List;
					MeshShaderMap->GetShaderList(*RenderingThreadShaderMap, List);

					for (const auto& ShaderPair : List)
					{
						FString TypeName = ShaderPair.Value.GetType()->GetName();
						UE_LOGF(LogMaterial, Error, "ShaderType found in MaterialMap: %ls", *TypeName);
					}
				}

				UE_LOGF(LogMaterial, Fatal, "Fatal Error Material not found");
			};
			noinline_lambda();
		}

		return TShaderRef<FShader>();
	}

	return TShaderRef<FShader>(Shader, *RenderingThreadShaderMap);
}

void FMaterial::GetOutputPrecision(EShaderPlatform ShaderPlatform, EMaterialFloatPrecisionMode FloatPrecisionMode, bool& FullFloatPrecision, bool& FullPrecisionInMaterial)
{
	if (FloatPrecisionMode != EMaterialFloatPrecisionMode::MFPM_Default)
	{
		FullPrecisionInMaterial = (FloatPrecisionMode == EMaterialFloatPrecisionMode::MFPM_Full_MaterialExpressionOnly);
		FullFloatPrecision = (FloatPrecisionMode == EMaterialFloatPrecisionMode::MFPM_Full);
	}
	else
	{
		const UE::ShaderCompiler::EShaderFloatPrecisionOverride DefaultPrecision = UE::ShaderCompiler::GetDefaultShaderFloatPrecisionOverride(ShaderPlatform);
		FullPrecisionInMaterial = (DefaultPrecision == UE::ShaderCompiler::EShaderFloatPrecisionOverride::Full_MaterialExpressionsOnly);
		FullFloatPrecision = (DefaultPrecision == UE::ShaderCompiler::EShaderFloatPrecisionOverride::Full);
	}
}

TRACE_DECLARE_ATOMIC_INT_COUNTER(Shaders_OnDemandShaderRequests, TEXT("Shaders/OnDemandShaderRequests"));

#if WITH_EDITOR
// A complete shader map never compiles missing shaders on demand, so a material whose map predates a late type is
// recompiled instead.
static FRWLock GLateShaderMaterialRecompileLock;
static TArray<FWeakObjectPtr> GLateShaderMaterialRecompileQueue;
static TSet<FObjectKey> GLateShaderMaterialsQueued;

void QueueLateShaderMaterialRecompile(const FMaterial* Material)
{
	UMaterialInterface* MaterialInterface = Material->GetMaterialInterface();
	if (!MaterialInterface)
	{
		return;
	}
	const FObjectKey MaterialKey(MaterialInterface);
	{
		FReadScopeLock ReadLock(GLateShaderMaterialRecompileLock);
		if (GLateShaderMaterialsQueued.Contains(MaterialKey))
		{
			return;
		}
	}
	FWriteScopeLock WriteLock(GLateShaderMaterialRecompileLock);
	bool bAlreadyQueued = false;
	GLateShaderMaterialsQueued.Add(MaterialKey, &bAlreadyQueued);
	if (!bAlreadyQueued)
	{
		GLateShaderMaterialRecompileQueue.Add(FWeakObjectPtr(MaterialInterface));
	}
}

void ResetLateShaderMaterialRecompiles()
{
	FWriteScopeLock WriteLock(GLateShaderMaterialRecompileLock);
	GLateShaderMaterialsQueued.Reset();
}

void RecompileSpecialEngineMaterialsForLateTypes()
{
	check(IsInGameThread());
	TArray<UMaterial*> Materials;
	for (TObjectIterator<UMaterial> It; It; ++It)
	{
		if (It->bUsedAsSpecialEngineMaterial)
		{
			Materials.Add(*It);
		}
	}
	const double StartSeconds = FPlatformTime::Seconds();
	FMaterialUpdateContext UpdateContext;
	for (UMaterial* Material : Materials)
	{
		Material->ForceRecompileForRendering();
		UpdateContext.AddMaterial(Material);
	}
	for (UMaterial* Material : Materials)
	{
		for (int32 PlatformIndex = 0; PlatformIndex < SP_NumPlatforms; ++PlatformIndex)
		{
			if (FMaterialResource* Resource = Material->GetMaterialResource(EShaderPlatform(PlatformIndex)))
			{
				Resource->FinishCompilation();
			}
		}
	}
	UE_LOGF(LogMaterial, Display, "Late shader registration: recompiled %d special engine material(s), %.1f ms",
		Materials.Num(), (FPlatformTime::Seconds() - StartSeconds) * 1000.0);
}

int32 ProcessLateShaderMaterialRecompiles()
{
	check(IsInGameThread());
	TArray<FWeakObjectPtr> Queue;
	{
		FWriteScopeLock WriteLock(GLateShaderMaterialRecompileLock);
		Swap(Queue, GLateShaderMaterialRecompileQueue);
	}

	TArray<UMaterialInterface*> Materials;
	TSet<UMaterialInterface*> UniqueMaterials;
	bool bAnySpecialEngineMaterial = false;
	for (const FWeakObjectPtr& Weak : Queue)
	{
		UMaterialInterface* MaterialInterface = Cast<UMaterialInterface>(Weak.Get());
		// A batch reset between queueing and now lets a material be queued twice.
		bool bAlreadyAdded = true;
		if (MaterialInterface)
		{
			UniqueMaterials.Add(MaterialInterface, &bAlreadyAdded);
		}
		if (!bAlreadyAdded)
		{
			Materials.Add(MaterialInterface);
			const UMaterial* BaseMaterial = MaterialInterface->GetMaterial();
			bAnySpecialEngineMaterial |= BaseMaterial && BaseMaterial->bUsedAsSpecialEngineMaterial;
		}
	}
	if (Materials.IsEmpty())
	{
		return 0;
	}

	const double StartSeconds = FPlatformTime::Seconds();
	int32 NumComponents = 0;
	if (bAnySpecialEngineMaterial)
	{
		// Any cached draw command may use the default materials' shaders (depth prepass, shadows, fallbacks).
		FMaterialUpdateContext UpdateContext;
		for (UMaterialInterface* MaterialInterface : Materials)
		{
			MaterialInterface->ForceRecompileForRendering();
			UpdateContext.AddMaterialInterface(MaterialInterface);
		}
	}
	else
	{
		TSet<const UMaterialInterface*> Recompiled(Materials);
		TArray<UActorComponent*> Components;
		TArray<UMaterialInterface*> UsedMaterials;
		for (TObjectIterator<UPrimitiveComponent> It; It; ++It)
		{
			if (!It->IsRegistered() || !It->IsRenderStateCreated())
			{
				continue;
			}
			UsedMaterials.Reset();
			It->GetUsedMaterials(UsedMaterials);
			const bool bUsesRecompiled = Algo::AnyOf(UsedMaterials, [&Recompiled](const UMaterialInterface* Used)
			{
				for (const UMaterialInterface* Ancestor = Used; Ancestor; Ancestor = Ancestor->IsA<UMaterialInstance>() ? static_cast<const UMaterialInstance*>(Ancestor)->Parent.Get() : nullptr)
				{
					if (Recompiled.Contains(Ancestor))
					{
						return true;
					}
				}
				return false;
			});
			if (bUsesRecompiled)
			{
				Components.Add(*It);
			}
		}
		NumComponents = Components.Num();
		FGlobalComponentRecreateRenderStateContext RecreateContext(Components);
		FMaterialUpdateContext UpdateContext(FMaterialUpdateContext::EOptions::SyncWithRenderingThread);
		for (UMaterialInterface* MaterialInterface : Materials)
		{
			MaterialInterface->ForceRecompileForRendering();
			UpdateContext.AddMaterialInterface(MaterialInterface);
		}
	}
	UE_LOGF(LogMaterial, Display, "Late shader registration: recompiled %d material(s) whose shader maps predate late types, %.1f ms (%ls)",
		Materials.Num(), (FPlatformTime::Seconds() - StartSeconds) * 1000.0,
		bAnySpecialEngineMaterial ? TEXT("includes a special engine material: all render state recreated")
			: *FString::Printf(TEXT("render state recreated for %d component(s) using them"), NumComponents));
	return Materials.Num();
}
#endif // WITH_EDITOR

bool FMaterial::TryGetShaders(const FMaterialShaderTypes& InTypes, const FVertexFactoryType* InVertexFactoryType, FMaterialShaders& OutShaders) const
{
	// TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::TryGetShaders); // <-- disabled by default due to verbosity (hundreds of calls per frame)


	const bool bIsInGameThread = (IsInGameThread() || IsInParallelGameThread());
	const FMaterialShaderMap* ShaderMap = bIsInGameThread ? GameThreadShaderMap : RenderingThreadShaderMap;
	const bool bShaderMapComplete = bIsInGameThread ? IsGameThreadShaderMapComplete() : IsRenderingThreadShaderMapComplete();
#if WITH_EDITOR
	// Must pair with the per-thread compiling shader map id used below. The rendering thread copy is published by a render command,
	// so the game thread can see GameThreadCompilingShaderMapId set while RenderingThreadPendingCompilerEnvironment is still null.
	const TRefCountPtr<FSharedShaderCompilerEnvironment>& PendingCompilerEnvironment = bIsInGameThread ? GameThreadPendingCompilerEnvironment : RenderingThreadPendingCompilerEnvironment;
#endif // WITH_EDITOR

	if (ShaderMap == nullptr)
	{
		return false;
	}

#if WITH_ODSC || WITH_EDITOR
	// Shaders that a cooked map lacks come from the on-demand provider.
	IMaterialOnDemandShaderProvider* OnDemandProvider = ShaderMap->GetShaderMapId().IsCookedId() ? UE::MaterialOnDemandShaders::GetProvider() : nullptr;
	const bool bShouldForceRecompile = OnDemandProvider && OnDemandProvider->ShouldForceRecompile(*ShaderMap, *this);
	const bool bUseDefaultMaterialOnRecompile = OnDemandProvider && OnDemandProvider->FallBackWhileRequestPending();
#else
	constexpr IMaterialOnDemandShaderProvider* OnDemandProvider = nullptr;
	constexpr bool bShouldForceRecompile = false;
	constexpr bool bUseDefaultMaterialOnRecompile = false;
#endif

	OutShaders.ShaderMap = ShaderMap;
	const EShaderPermutationFlags PermutationFlags = ShaderMap->GetPermutationFlags();
	const FShaderMapContent* ShaderMapContent = InVertexFactoryType
		? static_cast<const FShaderMapContent*>(ShaderMap->GetMeshShaderMap(InVertexFactoryType))
		: static_cast<const FShaderMapContent*>(ShaderMap->GetContent());

	const FMaterialCompilationOutput& CompilationOutput = ShaderMap->GetCompilationOutput();

	TArray<FShaderCommonCompileJobPtr> CompileJobs;
	bool bMissingShader = false;

	auto MakeOnDemandRequest = [this, ShaderMap, InVertexFactoryType](const FShaderPipelineType* PipelineType, TConstArrayView<const FShaderType*> ShaderTypes, int32 PermutationId)
	{
		return FMaterialOnDemandShaderRequest{ *this, *ShaderMap, InVertexFactoryType, PipelineType, ShaderTypes, PermutationId };
	};

	if (InTypes.PipelineType && RHISupportsShaderPipelines(GetShaderPlatform()) && UseShaderPipelines(GetShaderPlatform()))
	{
		FShaderPipeline* Pipeline = ShaderMapContent ? ShaderMapContent->GetShaderPipeline(InTypes.PipelineType) : nullptr;
		if (Pipeline)
		{
			OutShaders.Pipeline = Pipeline;
			for (int32 FrequencyIndex = 0; FrequencyIndex < SF_NumGraphicsFrequencies; ++FrequencyIndex)
			{
				const FShaderType* ShaderType = InTypes.ShaderType[FrequencyIndex];
				FShader* Shader = Pipeline->GetShader((EShaderFrequency)FrequencyIndex);
				if (Shader)
				{
					check(Shader->GetType(ShaderMap->GetPointerTable()) == ShaderType);
					OutShaders.Shaders[FrequencyIndex] = Shader;
				}
				else
				{
					check(!ShaderType);
				}
			}
		}

		bool bRequestNewCompilation = (Pipeline == nullptr) || bShouldForceRecompile;
		if (OnDemandProvider && bRequestNewCompilation
			&& OnDemandProvider->IsRequestPending(MakeOnDemandRequest(InTypes.PipelineType, InTypes.PipelineType->GetStages(), kUniqueShaderPermutationId)))
		{
			bRequestNewCompilation = false;
			bMissingShader |= ((Pipeline == nullptr) || bUseDefaultMaterialOnRecompile);
		}

        // we don't do 'else' here because when bShouldForceRecompile is true, we still want to use the current 
        // pipeline until we have a new one ready. The ODSC server might fail to find the right shader, and this might
        // skew results when doing some A/B comparisons		
		if (bRequestNewCompilation)
		{
			if (InTypes.PipelineType->ShouldOptimizeUnusedOutputs(GetShaderPlatform()))
			{
    		    bMissingShader |= ((Pipeline == nullptr) || bUseDefaultMaterialOnRecompile);

#if WITH_EDITOR || WITH_ODSC
				for (const FShaderType* ShaderType : InTypes.PipelineType->GetStages())
				{
					const int32 PermutationId = InTypes.PermutationId[ShaderType->GetFrequency()];

					if (!ShouldCacheShaderType(ShaderType, InVertexFactoryType, PermutationId, PermutationFlags, CompilationOutput))
					{
						return false;
					}
				}
#endif // WITH_EDITOR || WITH_ODSC

				if (OnDemandProvider)
				{
					OnDemandProvider->RequestShaders(MakeOnDemandRequest(InTypes.PipelineType, InTypes.PipelineType->GetStages(), kUniqueShaderPermutationId));
				}
				else
				{
#if WITH_EDITOR
					const uint32 CompilingShaderMapId = bIsInGameThread ? GameThreadCompilingShaderMapId : RenderingThreadCompilingShaderMapId;
					if (CompilingShaderMapId == 0u)
					{
						const FMaterialShaderMapId& LoadedShaderMapId = ShaderMap->GetShaderMapId();
						if (!QueueRecompileIfMissingLateType(LoadedShaderMapId, this, InVertexFactoryType))
						{
							QueueRecompileIfMissingLateType(LoadedShaderMapId, this, InTypes.PipelineType);
						}
					}
					// Late types are never compiled into a map on demand: a map whose id has them compiles them anyway, and one compiling
					// from an older id is recompiled once it is loaded, above.
					const bool bLateRequest = GAllowLateShaderRegistration
						&& ((InVertexFactoryType && IsLateRegisteredVertexFactoryType(InVertexFactoryType)) || IsLateRegisteredShaderPipelineType(InTypes.PipelineType));
					if (CompilingShaderMapId != 0u && !bLateRequest)
					{
						if (!bShaderMapComplete)
						{
							if (InVertexFactoryType)
							{
								FMeshMaterialShaderType::BeginCompileShaderPipeline(
									EShaderCompileJobPriority::ForceLocal, 
									CompilingShaderMapId, 
									kUniqueShaderPermutationId, 
									ShaderPlatform, 
									PermutationFlags, 
									this,
									ShaderMap->GetCompilationOutput(),
									PendingCompilerEnvironment,
									InVertexFactoryType,
									InTypes.PipelineType,
									CompileJobs,
									GetDebugGroupName(),
									nullptr, 
									nullptr);
							}
							else
							{
								FMaterialShaderType::BeginCompileShaderPipeline(
									EShaderCompileJobPriority::ForceLocal, 
									CompilingShaderMapId, 
									ShaderPlatform, 
									PermutationFlags, 
									this,
									ShaderMap->GetCompilationOutput(),
									PendingCompilerEnvironment,
									InTypes.PipelineType,
									CompileJobs,
									GetDebugGroupName(),
									nullptr, 
									nullptr);
							}
						}
					}
#endif // WITH_EDITOR
				}
			}
		}
	}
	else
	{
		for (int32 FrequencyIndex = 0; FrequencyIndex < SF_NumFrequencies; ++FrequencyIndex)
		{
			const FShaderType* ShaderType = InTypes.ShaderType[FrequencyIndex];
			if (ShaderType)
			{
				const int32 PermutationId = InTypes.PermutationId[FrequencyIndex];
				FShader* Shader = ShaderMapContent ? ShaderMapContent->GetShader(ShaderType, PermutationId) : nullptr;
				if (Shader)
				{
					OutShaders.Shaders[FrequencyIndex] = Shader;
				}
		        // we don't do 'else' here because when bShouldForceRecompile is true, we still want to use the current 
		        // shader until we have a new one ready. The ODSC server might fail to find the right shader, and this might
		        // skew results when doing some A/B comparisons		

				bool bRequestNewCompilation = (Shader == nullptr) || bShouldForceRecompile;
				if (OnDemandProvider && bRequestNewCompilation
					&& OnDemandProvider->IsRequestPending(MakeOnDemandRequest(nullptr, MakeArrayView(&ShaderType, 1), PermutationId)))
				{
    				bMissingShader |= ((Shader == nullptr) || bUseDefaultMaterialOnRecompile);
					bRequestNewCompilation = false;
				}

				if (bRequestNewCompilation)
				{
    				bMissingShader |= ((Shader == nullptr) || bUseDefaultMaterialOnRecompile);
#if WITH_EDITOR || WITH_ODSC
					if (!ShouldCacheShaderType(ShaderType, InVertexFactoryType, PermutationId, PermutationFlags, CompilationOutput))
					{
						continue;
					}
#endif // WITH_EDITOR || WITH_ODSC

					if (OnDemandProvider)
					{
						OnDemandProvider->RequestShaders(MakeOnDemandRequest(nullptr, MakeArrayView(&ShaderType, 1), PermutationId));
					}
					else
					{
#if WITH_EDITOR
						const uint32 CompilingShaderMapId = bIsInGameThread ? GameThreadCompilingShaderMapId : RenderingThreadCompilingShaderMapId;
						if (CompilingShaderMapId == 0u)
						{
							const FMaterialShaderMapId& LoadedShaderMapId = ShaderMap->GetShaderMapId();
							if (!QueueRecompileIfMissingLateType(LoadedShaderMapId, this, InVertexFactoryType))
							{
								QueueRecompileIfMissingLateType(LoadedShaderMapId, this, ShaderType);
							}
						}
						// Late types are never compiled into a map on demand: a map whose id has them compiles them anyway, and one compiling
						// from an older id is recompiled once it is loaded, above.
						const bool bLateRequest = GAllowLateShaderRegistration
							&& ((InVertexFactoryType && IsLateRegisteredVertexFactoryType(InVertexFactoryType)) || IsLateRegisteredShaderType(ShaderType));
						if (CompilingShaderMapId != 0u && !bLateRequest)
						{
							if (!bShaderMapComplete)
							{
								if (InVertexFactoryType)
								{
									ShaderType->AsMeshMaterialShaderType()->BeginCompileShader(
										EShaderCompileJobPriority::ForceLocal,
										CompilingShaderMapId,
										PermutationId,
										ShaderPlatform,
										PermutationFlags,
										this,
										ShaderMap->GetCompilationOutput(),
										PendingCompilerEnvironment,
										InVertexFactoryType,
										CompileJobs,
										GetDebugGroupName(),
										nullptr,
										nullptr);
								}
								else
								{
									ShaderType->AsMaterialShaderType()->BeginCompileShader(
										EShaderCompileJobPriority::ForceLocal,
										CompilingShaderMapId,
										PermutationId,
										this,
										ShaderMap->GetCompilationOutput(),
										PendingCompilerEnvironment,
										ShaderPlatform,
										PermutationFlags,
										CompileJobs,
										GetDebugGroupName(),
										nullptr,
										nullptr);
								}
							}
						}
#endif // WITH_EDITOR
					}
				}
			}
		}
	}

	if (CompileJobs.Num() > 0)
	{
		TRACE_COUNTER_ADD(Shaders_OnDemandShaderRequests, CompileJobs.Num());

#if WITH_EDITOR
		// These jobs bypass FMaterialShaderMap::SubmitCompileJobs, which normally reports debug paths, so also report them here.
		UE::MaterialDebug::ReportShaderDebugInfoPath(*this, ShaderPlatform);
#endif

		GShaderCompilingManager->SubmitJobs(CompileJobs, GetBaseMaterialPathName(), ShaderMap->GetDebugDescription());
	}

	return !bMissingShader;
}

bool FMaterial::HasShaders(const FMaterialShaderTypes& InTypes, const FVertexFactoryType* InVertexFactoryType) const
{
	FMaterialShaders UnusedShaders;
	return TryGetShaders(InTypes, InVertexFactoryType, UnusedShaders);
}

bool FMaterial::ShouldCacheShaderType(const FShaderType* ShaderType, const FVertexFactoryType* VertexFactoryType, int32 PermutationId, EShaderPermutationFlags PermutationFlags, const FMaterialCompilationOutput& CompilationOutput) const
{
	// Check to see if the FMaterial should cache these types.
	if (!ShouldCache(ShaderType, VertexFactoryType))
	{
		return false;
	}
	// if we are just a MaterialShaderType (not associated with a mesh)
	if (const FMaterialShaderType* MaterialShader = ShaderType->GetMaterialShaderType())
	{
		return MaterialShader->ShouldCompilePermutation(GetShaderPlatform(), FCompilationShaderParameters(this, CompilationOutput), PermutationId, PermutationFlags);
	}

	// if we are a MeshMaterialShader
	if (const FMeshMaterialShaderType* MeshMaterialShader = ShaderType->GetMeshMaterialShaderType())
	{
		const bool bVFShouldCache = FMeshMaterialShaderType::ShouldCompileVertexFactoryPermutation(GetShaderPlatform(), FCompilationShaderParameters(this, CompilationOutput), VertexFactoryType, ShaderType, PermutationFlags);
		const bool bShaderShouldCache = MeshMaterialShader->ShouldCompilePermutation(GetShaderPlatform(), FCompilationShaderParameters(this, CompilationOutput), VertexFactoryType, PermutationId, PermutationFlags);
		return bVFShouldCache && bShaderShouldCache;
	}

	return false;
}

bool ShouldCompileEditorOnDemandPermutation(EShaderPlatform Platform, EShaderPermutationFlags Flags, const FMaterialShaderParameters& MaterialParameters)
{
	if (EnumHasAnyFlags(Flags, EShaderPermutationFlags::HasEditorOnlyData | EShaderPermutationFlags::IsODSCOnly))
	{
		return true;
	}
	switch (GetCookedEditorShaderPermutations(Platform))
	{
	case ECookedEditorShaderPermutations::AllMaterials:
		return true;
	case ECookedEditorShaderPermutations::FallbackMaterialsOnly:
		// Materials missing them fall back to the special engine materials (hit proxies, Nanite's fixed function raster), so those keep them.
		return MaterialParameters.bIsSpecialEngineMaterial;
	default:
		return false;
	}
}

// Deprecated 5.7
bool FMaterial::ShouldCacheShaders(const EShaderPlatform InShaderPlatform, const FMaterialShaderTypes& InTypes, const FVertexFactoryType* InVertexFactoryType) const
{
	return ShouldCacheShaders(InTypes, InVertexFactoryType);
}

bool FMaterial::ShouldCacheShaders(const FMaterialShaderTypes& InTypes, const FVertexFactoryType* InVertexFactoryType) const
{
	for (int32 FrequencyIndex = 0; FrequencyIndex < SF_NumGraphicsFrequencies; ++FrequencyIndex)
	{
		const FShaderType* ShaderType = InTypes.ShaderType[FrequencyIndex];
		if (ShaderType && !ShouldCache(ShaderType, InVertexFactoryType))
		{
			return false;
		}
	}
	return true;
}

FShaderPipelineRef FMaterial::GetShaderPipeline(class FShaderPipelineType* ShaderPipelineType, FVertexFactoryType* VertexFactoryType, bool bFatalIfNotFound) const
{
	const FMeshMaterialShaderMap* MeshShaderMap = RenderingThreadShaderMap->GetMeshShaderMap(VertexFactoryType);
	FShaderPipeline* ShaderPipeline = MeshShaderMap ? MeshShaderMap->GetShaderPipeline(ShaderPipelineType) : nullptr;
	if (!ShaderPipeline)
	{
		if (bFatalIfNotFound)
		{
			auto noinline_lambda = [&](...) FORCENOINLINE
			{
				// Get the ShouldCache results that determine whether the shader should be compiled
				auto ShaderPermutation = RenderingThreadShaderMap->GetPermutationFlags();
				FString MaterialUsage = GetMaterialUsageDescription();

				const FMaterialCompilationOutput& CompilationOutput = RenderingThreadShaderMap->GetCompilationOutput();

				UE_LOGF(LogMaterial, Error,
					"Couldn't find ShaderPipeline %ls for Material Resource %ls!", ShaderPipelineType->GetName(), *GetFriendlyName());

				for (auto* ShaderType : ShaderPipelineType->GetStages())
				{
					FShader* Shader = MeshShaderMap ? MeshShaderMap->GetShader((FShaderType*)ShaderType) : RenderingThreadShaderMap->GetShader((FShaderType*)ShaderType).GetShader();
					const FCompilationShaderParameters ShaderParams(this, CompilationOutput);

					if (!Shader)
					{
						UE_LOGF(LogMaterial, Error, "Missing %ls shader %ls!", GetShaderFrequencyString(ShaderType->GetFrequency(), false), ShaderType->GetName());
					}
					else if (ShaderType->GetMeshMaterialShaderType())
					{
						bool bMaterialShouldCache = ShouldCache(ShaderType->GetMeshMaterialShaderType(), VertexFactoryType);
						bool bVFShouldCache = FMeshMaterialShaderType::ShouldCompileVertexFactoryPermutation(GetShaderPlatform(), ShaderParams, VertexFactoryType, ShaderType, ShaderPermutation);
						bool bShaderShouldCache = ShaderType->GetMeshMaterialShaderType()->ShouldCompilePermutation(GetShaderPlatform(), ShaderParams, VertexFactoryType, kUniqueShaderPermutationId, ShaderPermutation);

						UE_LOGF(LogMaterial, Error, "%ls %ls ShouldCache: Mat=%u, VF=%u, Shader=%u",
							GetShaderFrequencyString(ShaderType->GetFrequency(), false), ShaderType->GetName(), bMaterialShouldCache, bVFShouldCache, bShaderShouldCache);
					}
					else if (ShaderType->GetMaterialShaderType())
					{
						bool bMaterialShouldCache = ShouldCache(ShaderType->GetMaterialShaderType(), VertexFactoryType);
						bool bShaderShouldCache = ShaderType->GetMaterialShaderType()->ShouldCompilePermutation(GetShaderPlatform(), ShaderParams, kUniqueShaderPermutationId, ShaderPermutation);

						UE_LOGF(LogMaterial, Error, "%ls %ls ShouldCache: Mat=%u, NO VF, Shader=%u",
							GetShaderFrequencyString(ShaderType->GetFrequency(), false), ShaderType->GetName(), bMaterialShouldCache, bShaderShouldCache);
					}
				}

				int BreakPoint = 0;

				// Assert with detailed information if the shader wasn't found for rendering.  
				// This is usually the result of an incorrect ShouldCache function.
				UE_LOGF(LogMaterial, Fatal,
					"		With VF=%ls, Platform=%ls\n"
					"		MaterialUsageDesc: %ls",
					VertexFactoryType->GetName(), *LegacyShaderPlatformToShaderFormat(GetShaderPlatform()).ToString(),
					*MaterialUsage
					);
			};
			noinline_lambda();
		}

		return FShaderPipelineRef();
	}

	return FShaderPipelineRef(ShaderPipeline, *RenderingThreadShaderMap);
}

#if WITH_EDITOR
TSet<FMaterial*> FMaterial::EditorLoadedMaterialResources;
#endif // WITH_EDITOR

/*-----------------------------------------------------------------------------
	FMaterialRenderContext
-----------------------------------------------------------------------------*/

/** 
 * Constructor
 */
FMaterialRenderContext::FMaterialRenderContext(
	const FMaterialRenderProxy* InMaterialRenderProxy,
	const FMaterial& InMaterial,
	const FSceneView* InView)
		: MaterialRenderProxy(InMaterialRenderProxy)
		, Material(InMaterial)
{
	bShowSelection = GIsEditor && InView && InView->Family->EngineShowFlags.Selection;
}

/*-----------------------------------------------------------------------------
	FMaterialVirtualTextureStack
-----------------------------------------------------------------------------*/

FMaterialVirtualTextureStack::FMaterialVirtualTextureStack()
	: NumLayers(0u)
	, PreallocatedStackTextureIndex(INDEX_NONE)
#if WITH_EDITORONLY_DATA
	, ShaderFrequencyMask(0)
#endif
{
	for (uint32 i = 0u; i < VIRTUALTEXTURE_SPACE_MAXLAYERS; ++i)
	{
		LayerUniformExpressionIndices[i] = INDEX_NONE;
	}
}

FMaterialVirtualTextureStack::FMaterialVirtualTextureStack(int32 InPreallocatedStackTextureIndex)
	: NumLayers(0u)
	, PreallocatedStackTextureIndex(InPreallocatedStackTextureIndex)
#if WITH_EDITORONLY_DATA
	, ShaderFrequencyMask(0)
#endif
{
	for (uint32 i = 0u; i < VIRTUALTEXTURE_SPACE_MAXLAYERS; ++i)
	{
		LayerUniformExpressionIndices[i] = INDEX_NONE;
	}
}

uint32 FMaterialVirtualTextureStack::AddLayer()
{
	const uint32 LayerIndex = NumLayers++;
	return LayerIndex;
}

uint32 FMaterialVirtualTextureStack::SetLayer(int32 LayerIndex, int32 UniformExpressionIndex)
{
	check(UniformExpressionIndex >= 0);
	check(LayerIndex >= 0 && LayerIndex < VIRTUALTEXTURE_SPACE_MAXLAYERS);
	LayerUniformExpressionIndices[LayerIndex] = UniformExpressionIndex;
	NumLayers = FMath::Max<uint32>(LayerIndex + 1, NumLayers);
	return LayerIndex;
}

int32 FMaterialVirtualTextureStack::FindLayer(int32 UniformExpressionIndex) const
{
	for (uint32 LayerIndex = 0u; LayerIndex < NumLayers; ++LayerIndex)
	{
		if (LayerUniformExpressionIndices[LayerIndex] == UniformExpressionIndex)
		{
			return LayerIndex;
		}
	}
	return -1;
}

void FMaterialVirtualTextureStack::GetTextureValues(const FMaterialRenderContext& Context, const FMaterialUniformView& Uniforms, UTexture const** OutValues) const
{
	FMemory::Memzero(OutValues, sizeof(UTexture*) * VIRTUALTEXTURE_SPACE_MAXLAYERS);
	
	for (uint32 LayerIndex = 0u; LayerIndex < NumLayers; ++LayerIndex)
	{
		const int32 ParameterIndex = LayerUniformExpressionIndices[LayerIndex];
		if (ParameterIndex != INDEX_NONE)
		{
			const UTexture* Texture = nullptr;
			Uniforms.GetTextureValue(EMaterialTextureParameterType::Virtual, ParameterIndex, Context, Context.Material, Texture);
			OutValues[LayerIndex] = Texture;
		}
	}
}

void FMaterialVirtualTextureStack::GetTextureValue(const FMaterialRenderContext& Context, const FMaterialUniformView& Uniforms, const URuntimeVirtualTexture*& OutValue) const
{
	OutValue = nullptr;
	for (uint32 LayerIndex = 0u; LayerIndex < NumLayers; ++LayerIndex)
	{
		const int32 ParameterIndex = LayerUniformExpressionIndices[LayerIndex];
		if (ParameterIndex != INDEX_NONE)
		{
			const URuntimeVirtualTexture* Texture = nullptr;
			Uniforms.GetTextureValue(ParameterIndex, Context, Context.Material, Texture);
			OutValue = Texture;
			break;
		}
	}
}

void FMaterialVirtualTextureStack::Serialize(FArchive& Ar)
{
	uint32 SerializedNumLayers = NumLayers;
	Ar << SerializedNumLayers;
	NumLayers = FMath::Min(SerializedNumLayers, uint32(VIRTUALTEXTURE_SPACE_MAXLAYERS));

	for (uint32 LayerIndex = 0u; LayerIndex < NumLayers; ++LayerIndex)
	{
		Ar << LayerUniformExpressionIndices[LayerIndex];
	}

	for (uint32 LayerIndex = NumLayers; LayerIndex < SerializedNumLayers; ++LayerIndex)
	{
		int32 DummyIndex = INDEX_NONE;
		Ar << DummyIndex;
	}

	Ar << PreallocatedStackTextureIndex;
}


uint32 FMaterialResource::GetNumVirtualTextureStacks() const
{
	if (const FMaterialShaderMap* ShaderMap = GetGameThreadShaderMap())
	{
		return ShaderMap->GetNumVirtualTextureStacks();
	}
	return 0;
}


FString FMaterialResource::GetMaterialUsageDescription() const
{
	check(Material);
	FString BaseDescription = FString::Printf(
		TEXT("LightingModel=%s, BlendMode=%s, "),
		*GetShadingModelFieldString(GetShadingModels()), *GetBlendModeString(GetBlendMode()));

	// this changed from ",SpecialEngine, TwoSided" to ",SpecialEngine=1, TwoSided=1, TSNormal=0, ..." to be more readable
	BaseDescription += FString::Printf(
		TEXT("SpecialEngine=%d, TwoSided=%d, TSNormal=%d, Masked=%d, Distorted=%d, WritesEveryPixel=%d, ModifiesMeshPosition=%d")
		TEXT(", Usage={"),
		(int32)IsSpecialEngineMaterial(), (int32)IsTwoSided(), (int32)IsTangentSpaceNormal(), (int32)IsMasked(), (int32)IsDistorted(), (int32)WritesEveryPixel(), (int32)MaterialMayModifyMeshPosition()
		);

	bool bFirst = true;
	for (int32 MaterialUsageIndex = 0; MaterialUsageIndex < MATUSAGE_MAX; MaterialUsageIndex++)
	{
		if (Material->GetUsageByFlag((EMaterialUsage)MaterialUsageIndex))
		{
			if (!bFirst)
			{
				BaseDescription += FString(",");
			}
			BaseDescription += UMaterialInterface::GetUsageName((EMaterialUsage)MaterialUsageIndex);
			bFirst = false;
		}
	}
	BaseDescription += FString("}");

	return BaseDescription;
}

static void AddSortedShader(TArray<FShaderType*>& Shaders, FShaderType* Shader)
{
	const int32 SortedIndex = Algo::LowerBoundBy(Shaders, Shader->GetHashedName(), [](const FShaderType* InShaderType) { return InShaderType->GetHashedName(); });
	if (SortedIndex >= Shaders.Num() || Shaders[SortedIndex] != Shader)
	{
		Shaders.Insert(Shader, SortedIndex);
	}
}

static void AddSortedShaderPipeline(TArray<const FShaderPipelineType*>& Pipelines, const FShaderPipelineType* Pipeline)
{
	const int32 SortedIndex = Algo::LowerBoundBy(Pipelines, Pipeline->GetHashedName(), [](const FShaderPipelineType* InPiplelineType) { return InPiplelineType->GetHashedName(); });
	if (SortedIndex >= Pipelines.Num() || Pipelines[SortedIndex] != Pipeline)
	{
		Pipelines.Insert(Pipeline, SortedIndex);
	}
}

// Deprecated in 5.7
void FMaterial::GetDependentShaderAndVFTypes(EShaderPlatform Platform, const FPlatformTypeLayoutParameters& LayoutParams, TArray<FShaderType*>& OutShaderTypes, TArray<const FShaderPipelineType*>& OutShaderPipelineTypes, TArray<FVertexFactoryType*>& OutVFTypes) const
{
	GetDependentShaderAndVFTypes(LayoutParams, OutShaderTypes, OutShaderPipelineTypes, OutVFTypes);
}

void FMaterial::GetDependentShaderAndVFTypes(const FPlatformTypeLayoutParameters& LayoutParams, TArray<FShaderType*>& OutShaderTypes, TArray<const FShaderPipelineType*>& OutShaderPipelineTypes, TArray<FVertexFactoryType*>& OutVFTypes) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::GetDependentShaderAndVFTypes);
	const FConservativeShaderParameters MaterialParameters(this);
	const FMaterialShaderMapLayout& Layout = AcquireMaterialShaderMapLayout(GetShaderPlatform(), GetShaderPermutationFlags(LayoutParams), MaterialParameters);

	for (const FShaderLayoutEntry& Shader : Layout.Shaders)
	{
		if (ShouldCache(Shader.ShaderType, nullptr))
		{
			AddSortedShader(OutShaderTypes, Shader.ShaderType);
		}
	}

	for (const FShaderPipelineType* Pipeline : Layout.ShaderPipelines)
	{
		if (ShouldCachePipeline(Pipeline, nullptr))
		{
			AddSortedShaderPipeline(OutShaderPipelineTypes, Pipeline);
			for (const FShaderType* Type : Pipeline->GetStages())
			{
				AddSortedShader(OutShaderTypes, (FShaderType*)Type);
			}
		}
	}

	for (const FMeshMaterialShaderMapLayout& MeshLayout : Layout.MeshShaderMaps)
	{
		bool bIncludeVertexFactory = false;
		for (const FShaderLayoutEntry& Shader : MeshLayout.Shaders)
		{
			if (ShouldCache(Shader.ShaderType, MeshLayout.VertexFactoryType))
			{
				bIncludeVertexFactory = true;
				AddSortedShader(OutShaderTypes, Shader.ShaderType);
			}
		}

		for (const FShaderPipelineType* Pipeline : MeshLayout.ShaderPipelines)
		{
			if (ShouldCachePipeline(Pipeline, MeshLayout.VertexFactoryType))
			{
				bIncludeVertexFactory = true;
				AddSortedShaderPipeline(OutShaderPipelineTypes, Pipeline);
				for (const FShaderType* Type : Pipeline->GetStages())
				{
					AddSortedShader(OutShaderTypes, (FShaderType*)Type);
				}
			}
		}

		if (bIncludeVertexFactory)
		{
			// Vertex factories are already sorted
			OutVFTypes.Add(MeshLayout.VertexFactoryType);
		}
	}
}


bool FMaterial::WritesEveryPixel(bool bShadowPass) const
{
	const bool bVFTypeSupportsNullPixelShader = !IsUsedWithInstancedStaticMeshes();
	return WritesEveryPixel(bShadowPass, bVFTypeSupportsNullPixelShader, ComputeOpacityMaskIsOpaque());
}

bool FMaterial::WritesEveryPixel(bool bShadowPass, bool bVFTypeSupportsNullPixelShader) const
{
	return WritesEveryPixel(bShadowPass, bVFTypeSupportsNullPixelShader, ComputeOpacityMaskIsOpaque());
}

bool FMaterial::ComputeOpacityMaskIsOpaque() const
{
	static const int32 bUseShaderCompilationParameters = CVarMaterialUseShaderCompilationParameters.GetValueOnAnyThread();
	if (bUseShaderCompilationParameters)
	{
		const FMaterialShaderMap* ShaderMap = (IsInGameThread() || IsInParallelGameThread())
			? GetGameThreadShaderMap()
			: GetRenderingThreadShaderMap();
		if (ShaderMap != nullptr)
		{
			const FMaterialCompilationOutput& CompOutput = ShaderMap->GetCompilationOutput();
			return ComputeOpacityMaskIsOpaque(CompOutput);
		}
	}

	return false;
}

bool FMaterial::ComputeOpacityMaskIsOpaque(const FMaterialCompilationOutput& CompOutput) const
{
	// Mirror the cook-time logic in InitializeShaderLayoutParamsFromCompOutput. The translator records the
	// "is the OpacityMask effectively opaque" decision in the FMaterialCompilationOutput, which is serialized
	// in the shader map. Reading it back here keeps runtime decisions aligned with what the cook compiled.	
	const bool bUsesOpacityMaskOrDiscard = CompOutput.bUsesOpacityMask
		|| CompOutput.bUsesCustomHLSLPixelDiscard
		|| (ShouldCastDynamicShadows() && CompOutput.bUsesOpacity);

	return !bUsesOpacityMaskOrDiscard;
}

bool FMaterial::WritesEveryPixel(bool bShadowPass, bool bVFTypeSupportsNullPixelShader, bool bOpacityMaskIsOpaque) const
{
	bool bLocalStencilDitheredLOD = IsStencilForLODDitherEnabled(GetShaderPlatform());
	return (!IsMasked() || bOpacityMaskIsOpaque)
		// Render dithered material as masked if a stencil prepass is not used (UE-50064, UE-49537)
		&& !((bShadowPass || !bLocalStencilDitheredLOD) && IsDitheredLODTransition())
		&& !IsWireframe()
		// If the VF type requires a PS, return false so a PS will be picked
		&& !(bLocalStencilDitheredLOD && IsDitheredLODTransition() && !bVFTypeSupportsNullPixelShader)
		&& !IsStencilTestEnabled();
}


void FMaterial::DumpDebugInfo(FOutputDevice& OutputDevice)
{
	if (GameThreadShaderMap)
	{
		GameThreadShaderMap->DumpDebugInfo(OutputDevice);
	}
}

void FMaterial::SaveShaderStableKeys(EShaderPlatform TargetShaderPlatform, FStableShaderKeyAndValue& SaveKeyVal)
{
	SaveShaderStableKeys(SaveKeyVal);
}

void FMaterial::SaveShaderStableKeys(FStableShaderKeyAndValue& SaveKeyVal)
{
#if WITH_EDITOR
	if (GameThreadShaderMap)
	{
		FString FeatureLevelName;
		GetFeatureLevelName(FeatureLevel, FeatureLevelName);
		SaveKeyVal.FeatureLevel = FName(*FeatureLevelName);

		FString QualityLevelString;
		GetMaterialQualityLevelName(QualityLevel, QualityLevelString);
		SaveKeyVal.QualityLevel = FName(*QualityLevelString);

		GameThreadShaderMap->SaveShaderStableKeys(GetShaderPlatform(), SaveKeyVal);
	}
#endif
}


FMaterialUpdateContext::FMaterialUpdateContext(uint32 Options, EShaderPlatform InShaderPlatform)
#if UE_RENDER_TRACING_ENABLED
	: TraceScope(Options)
#endif
{
	bool bReregisterComponents = (Options & EOptions::ReregisterComponents) != 0;
	bool bRecreateRenderStates = ((Options & EOptions::RecreateRenderStates) != 0) && FApp::CanEverRender();

	bSyncWithRenderingThread = (Options & EOptions::SyncWithRenderingThread) != 0;
	bSkipRecacheStaticPermutations = (Options & EOptions::SkipRecacheStaticPermutations) != 0;
	bSkipUpdateStaticDrawLists = (Options & EOptions::SkipUpdateStaticDrawLists) != 0;

	if (bReregisterComponents)
	{
		ComponentReregisterContext = MakeUnique<FGlobalComponentReregisterContext>();
	}
	else if (bRecreateRenderStates)
	{
		ComponentRecreateRenderStateContext = MakeUnique<FGlobalComponentRecreateRenderStateContext>();
	}

#if UE_RENDER_TRACING_ENABLED
	// Set here rather than in the destructor because the component contexts recreate the render state even if the destructor returns early.
	if (ComponentReregisterContext)
	{
		TraceScope.RefreshMode = static_cast<uint8>(RenderTracing::EMaterialUpdateRefreshMode::ReregisterComponents);
	}
	else if (ComponentRecreateRenderStateContext)
	{
		TraceScope.RefreshMode = static_cast<uint8>(RenderTracing::EMaterialUpdateRefreshMode::RecreateRenderStates);
	}
#endif

	if (bSyncWithRenderingThread)
	{
		FlushRenderingCommands();
	}
	ShaderPlatform = InShaderPlatform;
}

void FMaterialUpdateContext::AddMaterial(UMaterial* Material)
{
	UpdatedMaterials.Add(Material);
	UpdatedMaterialInterfaces.Add(Material);
}

void FMaterialUpdateContext::AddMaterialInstance(UMaterialInstance* Instance)
{
	UpdatedMaterials.Add(Instance->GetMaterial());
	UpdatedMaterialInterfaces.Add(Instance);
}

void FMaterialUpdateContext::AddMaterialInterface(UMaterialInterface* Interface)
{
	UpdatedMaterials.Add(Interface->GetMaterial());
	UpdatedMaterialInterfaces.Add(Interface);
}

FMaterialUpdateContext::~FMaterialUpdateContext()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialUpdateContext::~FMaterialUpdateContext);

	double StartTime = FPlatformTime::Seconds();
	bool bProcess = false;

	// if the shader platform that was processed is not the currently rendering shader platform, 
	// there's no reason to update all of the runtime components
	UMaterialInterface::IterateOverActiveFeatureLevels([&](ERHIFeatureLevel::Type InFeatureLevel)
	{
		if (ShaderPlatform == GShaderPlatformForFeatureLevel[InFeatureLevel])
		{
			bProcess = true;
		}
	});

	if (!bProcess)
	{
		return;
	}

	IF_RENDER_TRACING_ENABLED(TraceScope.bProcessed = true);

	UE::RenderCommandPipe::FSyncScope SyncScope;

	// Flush rendering commands even though we already did so in the constructor.
	// Anything may have happened since the constructor has run. The flush is
	// done once here to avoid calling it once per static permutation we update.
	if (bSyncWithRenderingThread)
	{
		FlushRenderingCommands();
	}

	TArray<const FMaterial*> MaterialResourcesToUpdate;
	TArray<UMaterialInstance*> InstancesToUpdate;

	const bool bUpdateStaticDrawLists = !bSkipUpdateStaticDrawLists && !ComponentReregisterContext && !ComponentRecreateRenderStateContext && FApp::CanEverRender();

	// If static draw lists must be updated, gather material resources from all updated materials.
	if (bUpdateStaticDrawLists)
	{
		for (TSet<UMaterial*>::TConstIterator It(UpdatedMaterials); It; ++It)
		{
			UMaterial* Material = *It;
			MaterialResourcesToUpdate.Append(Material->MaterialResources);
		}

		IF_RENDER_TRACING_ENABLED(TraceScope.RefreshMode = static_cast<uint8>(RenderTracing::EMaterialUpdateRefreshMode::StaticDrawLists));
	}

	// Which instances are resident depends on load history; each declares its inputs in UMaterialInstance::OnCookEvent.
	UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();

#if UE_RENDER_TRACING_ENABLED
	// The materials updated by the context. In StaticDrawLists mode they also select the primitives whose cached draw commands are rebuilt. The
	// static permutation resources added by UpdateInstance() below aren't traced because they never widen that selection: the dependencies of an
	// instance always include its base material.
	if (TraceScope.UpdateID != 0)
	{
		for (const UMaterial* Material : UpdatedMaterials)
		{
			for (const FMaterialResource* MaterialResource : Material->MaterialResources)
			{
				if (MaterialResource)
				{
					RenderTracing::MaterialUpdateMaterial(TraceScope.UpdateID, *MaterialResource);
				}
			}
		}
	}
#endif

	// Go through all loaded material instances and recompile their static permutation resources if needed
	// This is necessary since the parent UMaterial stores information about how it should be rendered, (eg bUsesDistortion)
	// but the child can have its own shader map which may not contain all the shaders that the parent's settings indicate that it should.
	for (TObjectIterator<UMaterialInstance> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
	{
		UMaterialInstance* CurrentMaterialInstance = *It;
		UMaterial* BaseMaterial = CurrentMaterialInstance->GetMaterial();

		if (UpdatedMaterials.Contains(BaseMaterial))
		{
			// Check to see if this instance is dependent on any of the material interfaces we directly updated.
			for (auto InterfaceIt = UpdatedMaterialInterfaces.CreateConstIterator(); InterfaceIt; ++InterfaceIt)
			{
				if (CurrentMaterialInstance->IsDependent(*InterfaceIt))
				{
					InstancesToUpdate.Add(CurrentMaterialInstance);
					break;
				}
			}
		}
	}

	// Material instances that use this base material must have their uniform expressions recached 
	// However, some material instances that use this base material may also depend on another MI with static parameters
	// So we must traverse upwards and ensure all parent instances that need updating are recached first.
	int32 NumInstancesWithStaticPermutations = 0;

	TFunction<void(UMaterialInstance* MI)> UpdateInstance = [&](UMaterialInstance* MI)
	{
		if (MI->Parent && InstancesToUpdate.Contains(MI->Parent))
		{
			if (UMaterialInstance* ParentInst = Cast<UMaterialInstance>(MI->Parent))
			{
				UpdateInstance(ParentInst);
			}
		}

#if WITH_EDITOR
		MI->UpdateCachedData();
#endif
		MI->RecacheUniformExpressions(true);
		if (!bSkipRecacheStaticPermutations)
		{
			MI->InitStaticPermutation(EMaterialShaderPrecompileMode::None);//bHasStaticPermutation can change.
		}
		if (MI->bHasStaticPermutationResource)
		{
			NumInstancesWithStaticPermutations++;
			// Collect FMaterial's that have been recompiled
			if (bUpdateStaticDrawLists)
			{
				MaterialResourcesToUpdate.Append(MI->StaticPermutationMaterialResources);
			}
		}

		IF_RENDER_TRACING_ENABLED(RenderTracing::MaterialUpdateInstanceRecached(TraceScope.UpdateID, *MI));

		InstancesToUpdate.Remove(MI);
	};

	while (InstancesToUpdate.Num() > 0)
	{
		UpdateInstance(InstancesToUpdate.Last());
	}
	
	for (FSceneInterface* Scene : GetRendererModule().GetAllocatedScenes())
	{
		ENQUEUE_RENDER_COMMAND(ReloadNaniteFixedFunctionBins)(
		[Scene](FRHICommandListImmediate& RHICmdList) mutable
		{
			Scene->ReloadNaniteFixedFunctionBins();
		});
	}

	if (bUpdateStaticDrawLists)
	{
		// Update static draw lists affected by any FMaterials that were recompiled
		// This is only needed if we aren't reregistering components which is not always
		// safe, e.g. while a component is being registered.
		GetRendererModule().UpdateStaticDrawListsForMaterials(MaterialResourcesToUpdate);
	}
	else if (ComponentReregisterContext)
	{
		ComponentReregisterContext.Reset();
	}
	else if (ComponentRecreateRenderStateContext)
	{
		ComponentRecreateRenderStateContext.Reset();
	}

	double EndTime = FPlatformTime::Seconds();

	if (UpdatedMaterials.Num() > 0)
	{
		UE_LOGF(LogMaterial, Verbose,
			   "%.2f seconds spent updating %d materials, %d interfaces, %d instances, %d with static permutations.",
			   (float)(EndTime - StartTime),
			   UpdatedMaterials.Num(),
			   UpdatedMaterialInterfaces.Num(),
			   InstancesToUpdate.Num(),
			   NumInstancesWithStaticPermutations
			);
	}
}

bool UMaterialInterface::IsPropertyActive(EMaterialProperty InProperty)const
{
	//TODO: Disable properties in instances based on the currently set overrides and other material settings?
	//For now just allow all properties in instances. 
	//This had to be refactored into the instance as some override properties alter the properties that are active.
	return false;
}

#if WITH_EDITOR

int32 UMaterialInterface::CompilePropertyEx(FMaterialCompiler* Compiler, const FGuid& AttributeID )
{
	return INDEX_NONE;
}

int32 UMaterialInterface::CompileProperty(FMaterialCompiler* Compiler, EMaterialProperty Property, uint32 ForceCastFlags)
{
	int32 Result = INDEX_NONE;

	if (IsPropertyActive(Property))
	{
		Result = CompilePropertyEx(Compiler, FMaterialAttributeDefinitionMap::GetID(Property));
	}
	else
	{
		Result = FMaterialAttributeDefinitionMap::CompileDefaultExpression(Compiler, Property);
	}

	if (Result == INDEX_NONE && Property == MP_FrontMaterial && Substrate::IsSubstrateEnabled())
	{
		Result = Compiler->SubstrateCreateAndRegisterNullMaterial();
	}

	if (Result != INDEX_NONE)
	{
		// Cast is always required to go between float and LWC
		const EMaterialValueType ResultType = Compiler->GetParameterType(Result);
		const EMaterialValueType PropertyType = FMaterialAttributeDefinitionMap::GetValueType(Property);
		if ((ForceCastFlags & MFCF_ForceCast) || IsLWCType(ResultType) != IsLWCType(PropertyType))
		{
			Result = Compiler->ForceCast(Result, PropertyType, ForceCastFlags);
		}
	}

	return Result;
}
#endif // WITH_EDITOR

void UMaterialInterface::AnalyzeMaterialProperty(EMaterialProperty InProperty, int32& OutNumTextureCoordinates, bool& bOutRequiresVertexData)
{
#if WITH_EDITORONLY_DATA
	FMaterialAnalysisResult Result;
	AnalyzeMaterialPropertyEx(InProperty, Result);

	OutNumTextureCoordinates = Result.TextureCoordinates.FindLast(true) + 1;
	bOutRequiresVertexData = Result.bRequiresVertexData;
#endif
}

void UMaterialInterface::AnalyzeMaterialPropertyEx(EMaterialProperty InProperty, FMaterialAnalysisResult& OutResult)
{
#if WITH_EDITORONLY_DATA
	AnalyzeMaterialCompilationInCallback([InProperty, this](FMaterialCompiler* Compiler)
	{
		Compiler->SetMaterialProperty(InProperty);
		this->CompileProperty(Compiler, InProperty);
	}, OutResult);
#endif
}

void UMaterialInterface::AnalyzeMaterialCustomOutput(UMaterialExpressionCustomOutput* InCustomOutput, int32 InOutputIndex, FMaterialAnalysisResult& OutResult)
{
#if WITH_EDITORONLY_DATA
	AnalyzeMaterialCompilationInCallback([InCustomOutput, InOutputIndex](FMaterialCompiler* Compiler)
	{
		Compiler->SetMaterialProperty(MP_MAX, InCustomOutput->GetShaderFrequency(InOutputIndex));
		InCustomOutput->Compile(Compiler, InOutputIndex);
	}, OutResult);
#endif
}

void UMaterialInterface::AnalyzeMaterialCompilationInCallback(TFunctionRef<void (FMaterialCompiler*)> InCompilationCallback, FMaterialAnalysisResult& OutResult)
{
#if WITH_EDITORONLY_DATA
	// FHLSLMaterialTranslator collects all required information during translation, but these data are protected. Needs to
	// derive own class from it to get access to these data.
	class FMaterialAnalyzer : public FHLSLMaterialTranslator
	{
	public:
		FMaterialAnalyzer(FMaterial* InMaterial, FMaterialCompilationOutput& InMaterialCompilationOutput, const FStaticParameterSet& StaticParameters, EShaderPlatform InPlatform, EMaterialQualityLevel::Type InQualityLevel, ERHIFeatureLevel::Type InFeatureLevel)
			: FHLSLMaterialTranslator(InMaterial, InMaterialCompilationOutput, StaticParameters, InPlatform, InQualityLevel, InFeatureLevel)
		{}

		using FHLSLMaterialTranslator::AllocatedUserTexCoords;
		using FHLSLMaterialTranslator::ShadingModelsFromCompilation;
		using FHLSLMaterialTranslator::bUsesVertexColor;
		using FHLSLMaterialTranslator::bUsesTransformVector;
		using FHLSLMaterialTranslator::bNeedsWorldPositionExcludingShaderOffsets;
		using FHLSLMaterialTranslator::bUsesAOMaterialMask;
		using FHLSLMaterialTranslator::bUsesLightmapUVs;
		using FHLSLMaterialTranslator::bUsesVertexPosition;
	};

	FMaterialCompilationOutput TempOutput;
	FMaterialResource* MaterialResource = GetMaterialResource(GMaxRHIShaderPlatform);
	if (MaterialResource == nullptr)
	{
		ForceRecompileForRendering(); // Make sure material has a resource to avoid crash
		MaterialResource = GetMaterialResource(GMaxRHIShaderPlatform);
	}

	FMaterialShaderMapId ShaderMapID;
	MaterialResource->BuildShaderMapId(ShaderMapID, nullptr);
	FStaticParameterSet StaticParamSet;
	MaterialResource->GetStaticParameterSet(StaticParamSet);
	FMaterialAnalyzer MaterialTranslator(MaterialResource, TempOutput, StaticParamSet, GMaxRHIShaderPlatform, MaterialResource->GetQualityLevel(), GMaxRHIFeatureLevel);

	InCompilationCallback(&MaterialTranslator);

	// Request data from translator
	OutResult.TextureCoordinates = MaterialTranslator.AllocatedUserTexCoords;
	OutResult.ShadingModels = MaterialTranslator.ShadingModelsFromCompilation;
	OutResult.bRequiresVertexData =
		MaterialTranslator.bUsesVertexColor ||
		MaterialTranslator.bUsesTransformVector ||
		MaterialTranslator.bNeedsWorldPositionExcludingShaderOffsets ||
		MaterialTranslator.bUsesAOMaterialMask ||
		MaterialTranslator.bUsesLightmapUVs ||
		MaterialTranslator.bUsesVertexPosition;
	OutResult.bRequiresWorldPosition =
		MaterialTranslator.bUsesVertexPosition ||
		MaterialTranslator.bNeedsWorldPositionExcludingShaderOffsets;
	OutResult.EstimatedNumTextureSamplesVS = TempOutput.EstimatedNumTextureSamplesVS;
	OutResult.EstimatedNumTextureSamplesPS = TempOutput.EstimatedNumTextureSamplesPS;
#endif
}

#if WITH_EDITOR
static TAutoConsoleVariable<int32> CVarMIRSamplerEstimateBias(
	TEXT("r.Material.Translator.MIRSamplerEstimateBias"),
	0,
	TEXT("Added to the estimated texture sample count before it is compared against the platform sampler limit."),
	ECVF_Default);

// Applied at comparison time only, never baked into the stored estimate.
static uint16 GetMIRSamplerEstimateBias()
{
	return (uint16)FMath::Clamp(CVarMIRSamplerEstimateBias.GetValueOnAnyThread(), 0, (int32)MAX_uint16);
}

void UMaterialInterface::AnalyzeMaterialTranslationOutput(FMaterialResource* MaterialResource, EShaderPlatform ShaderPlatform, FMaterialAnalysisResult& OutResult)
{
	UMaterialInterface::AnalyzeMaterialTranslationOutput(MaterialResource, ShaderPlatform, false, OutResult);
}

void UMaterialInterface::AnalyzeMaterialTranslationOutput(FMaterialResource* MaterialResource, EShaderPlatform ShaderPlatform, bool ValidationMode, FMaterialAnalysisResult& OutResult)
{
	// The dispatch derives the platform from the resource, so a caller requesting a different one would silently analyze something else.
	// We could remove the ShaderPlatform parameter if we don't mind deprecating the API.
	if (!ensureMsgf(MaterialResource->GetShaderPlatform() == ShaderPlatform,
		TEXT("AnalyzeMaterialTranslationOutput called with a shader platform that does not match the resource.")))
	{
		// Leave an error string so consumers reading GetCompileErrors report the misuse rather than a bare translation failure.
		MaterialResource->SetCompileErrors({ TEXT("AnalyzeMaterialTranslationOutput called with a shader platform that does not match the resource.") });
		OutResult = {};
		return;
	}

	FStaticParameterSet StaticParamSet;
	MaterialResource->GetStaticParameterSet(StaticParamSet);

	FMaterialShaderMapId ShaderMapId;
	MaterialResource->BuildShaderMapId(ShaderMapId, nullptr);

	FMaterialCompilationOutput TempOutput;
	TRefCountPtr<FSharedShaderCompilerEnvironment> MaterialEnvironment;

	FTranslateMaterialParams Params;
	Params.Material = MaterialResource;
	Params.TargetPlatform = nullptr;
	Params.FeatureLevel = ShaderMapId.FeatureLevel;
	Params.QualityLevel = MaterialResource->GetQualityLevel();
	Params.StaticParameters = &StaticParamSet;
	Params.ShaderMapId = &ShaderMapId;
	Params.OutCompileErrors = &MaterialResource->GetCompileErrorsMutable();
	Params.OutErrorExpressions = &MaterialResource->GetErrorExpressionsMutable();
	Params.bValidationMode = ValidationMode;
	Params.bForceDisableTranslationDDC = true;
	Params.bForceLegacyCompatibilityValidation = true;

	OutResult.bTranslationSuccess = MaterialTranslation::TranslateMaterialToHLSL(Params, TempOutput, MaterialEnvironment);
	OutResult.EstimatedNumTextureSamplesVS = TempOutput.EstimatedNumTextureSamplesVS;
	OutResult.EstimatedNumTextureSamplesPS = TempOutput.EstimatedNumTextureSamplesPS;

	// This condition mirrors the dispatch inside TranslateMaterialToHLSL exactly, including the
	// restrictive mode override, so it agrees with the translator that actually ran.
	if (ShaderMapId.bUsingNewHLSLGenerator)
	{
		OutResult.SamplerEstimateBias = GetMIRSamplerEstimateBias();
	}
	else
	{
		OutResult.SamplerEstimateBias = 0;
	}
}
#endif // WITH_EDITOR

#if WITH_EDITOR
bool UMaterialInterface::IsTextureReferencedByProperty(EMaterialProperty InProperty, const UTexture* InTexture)
{
	class FFindTextureVisitor : public IMaterialExpressionVisitor
	{
	public:
		explicit FFindTextureVisitor(const UTexture* InTexture) : Texture(InTexture), FoundTexture(false) {}

		virtual EMaterialExpressionVisitResult Visit(UMaterialExpression* InExpression) override
		{
			const UMaterialExpression::ReferencedTextureArray ReferencedTextures = InExpression->GetReferencedTextures();
			if (ReferencedTextures.Contains( Texture ))
			{
				FoundTexture = true;
				return MVR_STOP;
			}
			return MVR_CONTINUE;
		}

		const UTexture* Texture;
		bool FoundTexture;
	};

	FMaterialResource* MaterialResource = GetMaterialResource(GMaxRHIShaderPlatform);
	if (!MaterialResource)
	{
		return false;
	}

	FMaterialCompilationOutput TempOutput;
	FMaterialShaderMapId ShaderMapID;
	MaterialResource->BuildShaderMapId(ShaderMapID, nullptr);
	FStaticParameterSet StaticParamSet;
	MaterialResource->GetStaticParameterSet(StaticParamSet);
	FHLSLMaterialTranslator MaterialTranslator(MaterialResource, TempOutput, StaticParamSet, GMaxRHIShaderPlatform, MaterialResource->GetQualityLevel(), GMaxRHIFeatureLevel);

	FFindTextureVisitor Visitor(InTexture);
	MaterialTranslator.VisitExpressionsForProperty(InProperty, Visitor);
	return Visitor.FoundTexture;
}
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
//Reorder the output index for any FExpressionInput connected to a UMaterialExpressionBreakMaterialAttributes.
//If the order of pins in the material results or the make/break attributes nodes changes 
//then the OutputIndex stored in any FExpressionInput coming from UMaterialExpressionBreakMaterialAttributes will be wrong and needs reordering.
void DoMaterialAttributeReorder(FExpressionInput* Input, const FPackageFileVersion& UEVer, int32 RenderObjVer, int32 UE5MainVer)
{
	if( Input && Input->Expression && Input->Expression->IsA(UMaterialExpressionBreakMaterialAttributes::StaticClass()) )
	{
		if(UEVer < VER_UE4_MATERIAL_ATTRIBUTES_REORDERING )
		{
			switch(Input->OutputIndex)
			{
			case 4: Input->OutputIndex = 7; break;
			case 5: Input->OutputIndex = 4; break;
			case 6: Input->OutputIndex = 5; break;
			case 7: Input->OutputIndex = 6; break;
			}
		}
		
		if(UEVer < VER_UE4_FIX_REFRACTION_INPUT_MASKING && Input->OutputIndex == 13 )
		{
			Input->Mask = 1;
			Input->MaskR = 1;
			Input->MaskG = 1;
			Input->MaskB = 1;
			Input->MaskA = 0;
		}

		// closest version to the clear coat change
		if(UEVer < VER_UE4_ADD_ROOTCOMPONENT_TO_FOLIAGEACTOR && Input->OutputIndex >= 12 )
		{
			Input->OutputIndex += 2;
		}

		if (RenderObjVer < FRenderingObjectVersion::AnisotropicMaterial)
		{
			int32 OutputIdx = Input->OutputIndex;

			if (OutputIdx >= 4)
			{
				++Input->OutputIndex;
			}
			
			if (OutputIdx >= 8)
			{
				++Input->OutputIndex;
			}
		}

		if (UE5MainVer < FUE5MainStreamObjectVersion::RemovingTessellationParameters)
		{
			// Removing MP_WorldDisplacement (11) and MP_TessellationMultiplier (12)
			if (Input->OutputIndex == 11 || Input->OutputIndex == 12)
			{
				Input->Expression = nullptr;
			}
			else if (Input->OutputIndex >= 13)
			{
				Input->OutputIndex -= 2;
			}
		}
	}
}
#endif // WITH_EDITORONLY_DATA
//////////////////////////////////////////////////////////////////////////

FMaterialInstanceBasePropertyOverrides::FMaterialInstanceBasePropertyOverrides()
	:bOverride_OpacityMaskClipValue(false)
	,bOverride_BlendMode(false)
	,bOverride_ShadingModel(false)
	,bOverride_TranslucencyLightingMode(false)
	,bOverride_DitheredLODTransition(false)
	,bOverride_CastDynamicShadowAsMasked(false)
	,bOverride_TwoSided(false)
	,bOverride_bIsThinSurface(false)
	,bOverride_OutputTranslucentVelocity(false)
	,bOverride_bHasPixelAnimation(false)
	,bOverride_bEnableTessellation(false)
	,bOverride_DisplacementScaling(false)
	,bOverride_bEnableDisplacementFade(false)
	,bOverride_DisplacementFadeRange(false)
	,bOverride_MaxWorldPositionOffsetDisplacement(false)
	,bOverride_CompatibleWithLumenCardSharing(false)
	,bOverride_UsageFlags(0)
	,TwoSided(0)
	,bIsThinSurface(false)
	,DitheredLODTransition(0)
	,bCastDynamicShadowAsMasked(false)
	,bOutputTranslucentVelocity(false)
	,bHasPixelAnimation(false)
	,bEnableTessellation(false)
	,bEnableDisplacementFade(false)
	,bCompatibleWithLumenCardSharing(false)
	,BlendMode(BLEND_Opaque)
	,ShadingModel(MSM_DefaultLit)
	,TranslucencyLightingMode(TLM_VolumetricNonDirectional)
	,OpacityMaskClipValue(.333333f)
	,DisplacementScaling()
	,DisplacementFadeRange()
	,MaxWorldPositionOffsetDisplacement(0.0f)
	,UsageFlags(0)
{
}

bool FMaterialInstanceBasePropertyOverrides::operator==(const FMaterialInstanceBasePropertyOverrides& Other)const
{
	return	bOverride_OpacityMaskClipValue == Other.bOverride_OpacityMaskClipValue &&
		bOverride_BlendMode == Other.bOverride_BlendMode &&
		bOverride_ShadingModel == Other.bOverride_ShadingModel &&
		bOverride_TranslucencyLightingMode == Other.bOverride_TranslucencyLightingMode &&
		bOverride_DitheredLODTransition == Other.bOverride_DitheredLODTransition &&
		bOverride_CastDynamicShadowAsMasked == Other.bOverride_CastDynamicShadowAsMasked &&
		bOverride_TwoSided == Other.bOverride_TwoSided &&
		bOverride_bIsThinSurface == Other.bOverride_bIsThinSurface &&
		bOverride_OutputTranslucentVelocity == Other.bOverride_OutputTranslucentVelocity &&
		bOverride_bHasPixelAnimation == Other.bOverride_bHasPixelAnimation &&
		bOverride_bEnableTessellation == Other.bOverride_bEnableTessellation &&
		bOverride_DisplacementScaling == Other.bOverride_DisplacementScaling &&
		bOverride_bEnableDisplacementFade == Other.bOverride_bEnableDisplacementFade &&
		bOverride_DisplacementFadeRange == Other.bOverride_DisplacementFadeRange &&
		bOverride_MaxWorldPositionOffsetDisplacement == Other.bOverride_MaxWorldPositionOffsetDisplacement &&
		bOverride_CompatibleWithLumenCardSharing == Other.bOverride_CompatibleWithLumenCardSharing &&
		bOverride_UsageFlags == Other.bOverride_UsageFlags &&
		OpacityMaskClipValue == Other.OpacityMaskClipValue &&
		BlendMode == Other.BlendMode &&
		TwoSided == Other.TwoSided &&
		ShadingModel == Other.ShadingModel &&
		TranslucencyLightingMode == Other.TranslucencyLightingMode &&
		bIsThinSurface == Other.bIsThinSurface &&
		DitheredLODTransition == Other.DitheredLODTransition &&
		bCastDynamicShadowAsMasked == Other.bCastDynamicShadowAsMasked &&
		bOutputTranslucentVelocity == Other.bOutputTranslucentVelocity &&
		bHasPixelAnimation == Other.bHasPixelAnimation &&
		bEnableTessellation == Other.bEnableTessellation &&
		DisplacementScaling == Other.DisplacementScaling &&
		bEnableDisplacementFade == Other.bEnableDisplacementFade &&
		DisplacementFadeRange == Other.DisplacementFadeRange &&
		bCompatibleWithLumenCardSharing == Other.bCompatibleWithLumenCardSharing &&
		MaxWorldPositionOffsetDisplacement == Other.MaxWorldPositionOffsetDisplacement &&
		UsageFlags == Other.UsageFlags;
}

bool FMaterialInstanceBasePropertyOverrides::operator!=(const FMaterialInstanceBasePropertyOverrides& Other)const
{
	return !(*this == Other);
}

bool FMaterialInstanceBasePropertyOverrides::IsPermutingOverride(FName InOverrideName)
{
	// These only change uniform values, every other override changes shader code
	static const FName NonPermutingOverrides[] =
	{
		GET_MEMBER_NAME_CHECKED(FMaterialInstanceBasePropertyOverrides, bOverride_DisplacementScaling),
		GET_MEMBER_NAME_CHECKED(FMaterialInstanceBasePropertyOverrides, bOverride_bEnableDisplacementFade),
		GET_MEMBER_NAME_CHECKED(FMaterialInstanceBasePropertyOverrides, bOverride_DisplacementFadeRange),
		GET_MEMBER_NAME_CHECKED(FMaterialInstanceBasePropertyOverrides, bOverride_MaxWorldPositionOffsetDisplacement),
		GET_MEMBER_NAME_CHECKED(FMaterialInstanceBasePropertyOverrides, bOverride_CompatibleWithLumenCardSharing),
	};
	return !MakeArrayView(NonPermutingOverrides).Contains(InOverrideName);
}

void FMaterialInstanceBasePropertyOverrides::ClearPermutingOverrides()
{
	// Every override IsPermutingOverride accepts, the ones UMaterialInstance::HasOverridenBaseProperties compares
	bOverride_OpacityMaskClipValue = false;
	bOverride_BlendMode = false;
	bOverride_ShadingModel = false;
	bOverride_TranslucencyLightingMode = false;
	bOverride_DitheredLODTransition = false;
	bOverride_CastDynamicShadowAsMasked = false;
	bOverride_TwoSided = false;
	bOverride_bIsThinSurface = false;
	bOverride_OutputTranslucentVelocity = false;
	bOverride_bHasPixelAnimation = false;
	bOverride_bEnableTessellation = false;
	bOverride_UsageFlags = 0;
}

void FMaterialInstanceBasePropertyOverrides::CopyPermutingOverrides(FMaterialInstanceBasePropertyOverrides const& InOther)
{
	// The overrides ClearPermutingOverrides clears, with their values
	bOverride_OpacityMaskClipValue = InOther.bOverride_OpacityMaskClipValue;
	OpacityMaskClipValue = InOther.OpacityMaskClipValue;
	bOverride_BlendMode = InOther.bOverride_BlendMode;
	BlendMode = InOther.BlendMode;
	bOverride_ShadingModel = InOther.bOverride_ShadingModel;
	ShadingModel = InOther.ShadingModel;
	bOverride_TranslucencyLightingMode = InOther.bOverride_TranslucencyLightingMode;
	TranslucencyLightingMode = InOther.TranslucencyLightingMode;
	bOverride_DitheredLODTransition = InOther.bOverride_DitheredLODTransition;
	DitheredLODTransition = InOther.DitheredLODTransition;
	bOverride_CastDynamicShadowAsMasked = InOther.bOverride_CastDynamicShadowAsMasked;
	bCastDynamicShadowAsMasked = InOther.bCastDynamicShadowAsMasked;
	bOverride_TwoSided = InOther.bOverride_TwoSided;
	TwoSided = InOther.TwoSided;
	bOverride_bIsThinSurface = InOther.bOverride_bIsThinSurface;
	bIsThinSurface = InOther.bIsThinSurface;
	bOverride_OutputTranslucentVelocity = InOther.bOverride_OutputTranslucentVelocity;
	bOutputTranslucentVelocity = InOther.bOutputTranslucentVelocity;
	bOverride_bHasPixelAnimation = InOther.bOverride_bHasPixelAnimation;
	bHasPixelAnimation = InOther.bHasPixelAnimation;
	bOverride_bEnableTessellation = InOther.bOverride_bEnableTessellation;
	bEnableTessellation = InOther.bEnableTessellation;
	bOverride_UsageFlags = InOther.bOverride_UsageFlags;
	UsageFlags = InOther.UsageFlags;
}

bool FMaterialInstanceBasePropertyOverrides::HasPermutingOverrides() const
{
	FMaterialInstanceBasePropertyOverrides Cleared = *this;
	Cleared.ClearPermutingOverrides();
	return Cleared != *this;
}

//////////////////////////////////////////////////////////////////////////
#if WITH_EDITOR
bool FMaterialShaderMapId::ContainsShaderType(const FShaderType* ShaderType, int32 PermutationId) const
{
	for (int32 TypeIndex = 0; TypeIndex < ShaderTypeDependencies.Num(); TypeIndex++)
	{
		if (ShaderTypeDependencies[TypeIndex].ShaderTypeName == ShaderType->GetHashedName() &&
			ShaderTypeDependencies[TypeIndex].PermutationId == PermutationId)
		{
			return true;
		}
	}

	return false;
}

bool FMaterialShaderMapId::ContainsShaderPipelineType(const FShaderPipelineType* ShaderPipelineType) const
{
	for (int32 TypeIndex = 0; TypeIndex < ShaderPipelineTypeDependencies.Num(); TypeIndex++)
	{
		if (ShaderPipelineTypeDependencies[TypeIndex].ShaderPipelineTypeName == ShaderPipelineType->GetHashedName())
		{
			return true;
		}
	}

	return false;
}

bool FMaterialShaderMapId::ContainsVertexFactoryType(const FVertexFactoryType* VFType) const
{
	for (int32 TypeIndex = 0; TypeIndex < VertexFactoryTypeDependencies.Num(); TypeIndex++)
	{
		if (VertexFactoryTypeDependencies[TypeIndex].VertexFactoryTypeName == VFType->GetHashedName())
		{
			return true;
		}
	}

	return false;
}
#endif // WITH_EDITOR
//////////////////////////////////////////////////////////////////////////

FMaterialResourceMemoryWriter::FMaterialResourceMemoryWriter(FArchive& Ar) :
	FMemoryWriter(Bytes, Ar.IsPersistent(), false, TEXT("FShaderMapMemoryWriter")),
	ParentAr(&Ar)
{
	check(Ar.IsSaving());
	this->SetByteSwapping(Ar.IsByteSwapping());
	this->SetSavePackageData(Ar.GetSavePackageData());
}

FMaterialResourceMemoryWriter::~FMaterialResourceMemoryWriter()
{
	SerializeToParentArchive();
}

FArchive& FMaterialResourceMemoryWriter::operator<<(class FName& Name)
{
	const int32* Idx = Name2Indices.Find(Name.GetDisplayIndex());
	int32 NewIdx;
	if (Idx)
	{
		NewIdx = *Idx;
	}
	else
	{
		NewIdx = Name2Indices.Num();
		Name2Indices.Add(Name.GetDisplayIndex(), NewIdx);
	}
	int32 InstNum = Name.GetNumber();
	static_assert(sizeof(decltype(DeclVal<FName>().GetNumber())) == sizeof(int32), "FName serialization in FMaterialResourceMemoryWriter requires changing, InstNum is no longer 32-bit");
	*this << NewIdx << InstNum;
	return *this;
}

void FMaterialResourceMemoryWriter::SerializeToParentArchive()
{
	FArchive& Ar = *ParentAr;
	check(Ar.IsSaving() && this->IsByteSwapping() == Ar.IsByteSwapping());

	// Make a array of unique names used by the shader map
	TArray<FNameEntryId> DisplayIndices;
	auto NumNames = Name2Indices.Num();
	DisplayIndices.Empty(NumNames);
	DisplayIndices.AddDefaulted(NumNames);
	for (const auto& Pair : Name2Indices)
	{
		DisplayIndices[Pair.Value] = Pair.Key;
	}

	Ar << NumNames;
	for (FNameEntryId DisplayIdx : DisplayIndices)
	{
		FName::GetEntry(DisplayIdx)->Write(Ar);
	}
	
	SERIALIZE_PROPERTY(Ar, Locs);

	int32 NumBytes = Bytes.Num();
	SERIALIZE_PROPERTY(Ar, NumBytes);

	SERIALIZE_PROPERTY_BLOCK(Ar, "Bytes", Ar.Serialize(&Bytes[0], NumBytes));
}

FMaterialResourceProxyReader::FMaterialResourceProxyReader(
	FArchive& Ar,
	ERHIFeatureLevel::Type FeatureLevel,
	EMaterialQualityLevel::Type QualityLevel) :
	FArchiveProxy(Ar),
	OffsetToEnd(-1)
{
	check(InnerArchive.IsLoading());
	Initialize(FeatureLevel, QualityLevel, FeatureLevel != ERHIFeatureLevel::Num);
}

FMaterialResourceProxyReader::FMaterialResourceProxyReader(
	const TCHAR* Filename,
	uint32 NameMapOffset,
	ERHIFeatureLevel::Type FeatureLevel,
	EMaterialQualityLevel::Type QualityLevel) :
	TUniquePtr(IFileManager::Get().CreateFileReader(Filename, FILEREAD_NoFail)), // Create and store the FileArchive
	FArchiveProxy(*Get()), // Now link it to the archive proxy
	OffsetToEnd(-1)
{
	InnerArchive.Seek(NameMapOffset);
	Initialize(FeatureLevel, QualityLevel);
}

FMaterialResourceProxyReader::~FMaterialResourceProxyReader()
{
	if (OffsetToEnd != -1)
	{
		InnerArchive.Seek(OffsetToEnd);
	}
}

FArchive& FMaterialResourceProxyReader::operator<<(class FName& Name)
{
	int32 NameIdx;
	int32 InstNum;
	static_assert(sizeof(decltype(DeclVal<FName>().GetNumber())) == sizeof(int32), "FName serialization in FMaterialResourceProxyReader requires changing, InstNum is no longer 32-bit");
	InnerArchive << NameIdx << InstNum;
	if (NameIdx >= 0 && NameIdx < Names.Num())
	{
		Name = FName(Names[NameIdx], InstNum);
	}
	else
	{
		UE_LOGF(LogMaterial, Fatal, "FMaterialResourceProxyReader: deserialized an invalid FName, NameIdx=%d, Names.Num()=%d (Offset=%lld, InnerArchive.Tell()=%lld, OffsetToFirstResource=%lld)", 
			NameIdx, Names.Num(), Tell(), InnerArchive.Tell(), OffsetToFirstResource);
	}
	return *this;
}

void FMaterialResourceProxyReader::Initialize(
	ERHIFeatureLevel::Type FeatureLevel,
	EMaterialQualityLevel::Type QualityLevel,
	bool bSeekToEnd)
{
	SCOPED_LOADTIMER(FMaterialResourceProxyReader_Initialize);

	decltype(Names.Num()) NumNames;
	InnerArchive << NumNames;
	Names.Empty(NumNames);
	for (int32 Idx = 0; Idx < NumNames; ++Idx)
	{
		FNameEntrySerialized Entry(ENAME_LinkerConstructor);
		InnerArchive << Entry;
		Names.Add(Entry);
	}

	TArray<FMaterialResourceLocOnDisk> Locs;
	InnerArchive << Locs;
	check(Locs[0].Offset == 0);
	decltype(DeclVal<TArray<uint8>>().Num()) NumBytes;
	InnerArchive << NumBytes;

	OffsetToFirstResource = InnerArchive.Tell();

	if (bSeekToEnd)
	{
		OffsetToEnd = OffsetToFirstResource + NumBytes;
	}
}

typedef TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>> FMaterialsToUpdateMap;

void SetShaderMapsOnMaterialResources_RenderThread(FRHICommandListImmediate& RHICmdList, FMaterialsToUpdateMap& MaterialsToUpdate, uint64 MaterialUpdateID)
{
	SCOPE_CYCLE_COUNTER(STAT_Scene_SetShaderMapsOnMaterialResources_RT);

#if WITH_EDITOR
	bool bUpdateFeatureLevel[ERHIFeatureLevel::Num] = { false };

	// Async RDG tasks can call FMaterialShader::SetParameters which touch the material uniform expression cache.
	FRDGBuilder::WaitForAsyncExecuteTask();

	for (auto& It : MaterialsToUpdate)
	{
		FMaterial* Material = It.Key;
		Material->SetRenderingThreadShaderMap(It.Value);
		//check(!ShaderMap || ShaderMap->IsValidForRendering());
		bUpdateFeatureLevel[Material->GetFeatureLevel()] = true;
	}

	IF_RENDER_TRACING_ENABLED(RenderTracing::MaterialUpdateShaderMapsApplied(MaterialUpdateID, MaterialsToUpdate.Num(), bUpdateFeatureLevel));

	// Iterate through all loaded material render proxies and recache their uniform expressions if needed
	// This search does not scale well, but is only used when uploading async shader compile results
	for (int32 FeatureLevelIndex = 0; FeatureLevelIndex < UE_ARRAY_COUNT(bUpdateFeatureLevel); ++FeatureLevelIndex)
	{
		if (bUpdateFeatureLevel[FeatureLevelIndex])
		{
			const ERHIFeatureLevel::Type MaterialFeatureLevel = (ERHIFeatureLevel::Type) FeatureLevelIndex;

			FScopeLock Locker(&FMaterialRenderProxy::GetMaterialRenderProxyMapLock());
			for (FMaterialRenderProxy* MaterialProxy : FMaterialRenderProxy::GetMaterialRenderProxyMap())
			{
				const FMaterial* Material = MaterialProxy->GetMaterialNoFallback(MaterialFeatureLevel);

				// Using ContainsByHash so we can pass a raw-ptr to TMap method that wants a TRefCountPtr
				if (Material && Material->GetRenderingThreadShaderMap() && MaterialsToUpdate.ContainsByHash(GetTypeHash(Material), Material))
				{
					MaterialProxy->CacheUniformExpressions(RHICmdList, true, MaterialUpdateID);
				}
			}
		}
	}
#endif // WITH_EDITOR
}

#if WITH_EDITOR

static TAtomic<uint32> GPendingMaterialShaderMapUpdates{0};

bool UE::MaterialInterface::Private::AreShaderMapUpdatesComplete()
{
	return GPendingMaterialShaderMapUpdates.Load() == 0;
}

void FMaterial::SetShaderMapsOnMaterialResources(const TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>>& MaterialsToUpdate, uint64 MaterialUpdateID)
{
    // Proxies can register after this point, so a snapshot of their parents cannot protect the later render-thread scan.
	++GPendingMaterialShaderMapUpdates;
	
	for (const auto& It : MaterialsToUpdate)
	{
		FMaterial* Material = It.Key;
		const TRefCountPtr<FMaterialShaderMap>& ShaderMap = It.Value;
		IF_RENDER_TRACING_ENABLED(RenderTracing::MaterialUpdateMaterial(MaterialUpdateID, *Material));
		Material->GameThreadShaderMap = ShaderMap;
		if (LIKELY(Material->GameThreadShaderMap))
		{
			Material->GameThreadShaderMap->GetResource()->SetOwnerName(Material->GetOwnerFName());
			Material->bGameThreadShaderMapIsComplete.store(ShaderMap->IsComplete(Material, true), std::memory_order_relaxed);
		}
		else
		{
			Material->bGameThreadShaderMapIsComplete.store(false, std::memory_order_relaxed);
		}
	}

	ENQUEUE_RENDER_COMMAND(FSetShaderMapOnMaterialResources)(
	[InMaterialsToUpdate = MaterialsToUpdate, MaterialUpdateID](FRHICommandListImmediate& RHICmdList) mutable
	{
		SetShaderMapsOnMaterialResources_RenderThread(RHICmdList, InMaterialsToUpdate, MaterialUpdateID);
		// Release resource references before allowing their owners to finish destruction.
		InMaterialsToUpdate.Empty();
		--GPendingMaterialShaderMapUpdates;
	});
}

#endif // WITH_EDITOR

FMaterialParameterValue::FMaterialParameterValue(EMaterialParameterType InType, const UE::Shader::FValue& InValue)
{
	switch (InType)
	{
	case EMaterialParameterType::Scalar: *this = InValue.AsFloatScalar(); break;
	case EMaterialParameterType::Vector: *this = InValue.AsLinearColor(); break;
	case EMaterialParameterType::DoubleVector: *this = InValue.AsVector4d(); break;
	case EMaterialParameterType::StaticSwitch: *this = InValue.AsBoolScalar(); break;
	case EMaterialParameterType::StaticComponentMask:
	{
		const UE::Shader::FBoolValue BoolValue = InValue.AsBool();
		*this = FMaterialParameterValue(BoolValue[0], BoolValue[1], BoolValue[2], BoolValue[3]);
		break;
	}
	case EMaterialParameterType::ToonProfile: *this = InValue.AsFloatScalar(); break; // The toon profile index as a float.
	default: ensure(false); Type = EMaterialParameterType::None; break;
	}
}

UE::Shader::FValue FMaterialParameterValue::AsShaderValue() const
{
	switch (Type)
	{
	case EMaterialParameterType::Scalar: return Float[0];
	case EMaterialParameterType::Vector: return UE::Shader::FValue(Float[0], Float[1], Float[2], Float[3]);
	case EMaterialParameterType::DoubleVector: return UE::Shader::FValue(Double[0], Double[1], Double[2], Double[3]);
	case EMaterialParameterType::StaticSwitch: return Bool[0];
	case EMaterialParameterType::StaticComponentMask: return UE::Shader::FValue(Bool[0], Bool[1], Bool[2], Bool[3]);
	case EMaterialParameterType::ToonProfile: return Float[0]; // The toon profile index as a float parameter.
	case EMaterialParameterType::Texture:
	case EMaterialParameterType::TextureCollection:
	case EMaterialParameterType::ParameterCollection:
	case EMaterialParameterType::Font:
	case EMaterialParameterType::RuntimeVirtualTexture:
	case EMaterialParameterType::SparseVolumeTexture:
	case EMaterialParameterType::MaterialCacheField:
		// Non-numeric types, can't represent as shader values
		return UE::Shader::FValue();
	default:
		checkNoEntry();
		return UE::Shader::FValue();
	}
}

UObject* FMaterialParameterValue::AsTextureObject() const
{
	UObject* Result = nullptr;
	switch (Type)
	{
	case EMaterialParameterType::Texture: Result = Texture; break;
	case EMaterialParameterType::RuntimeVirtualTexture: Result = RuntimeVirtualTexture; break;
	case EMaterialParameterType::SparseVolumeTexture: Result = SparseVolumeTexture; break;
	case EMaterialParameterType::Font:
		if (Font.Value && Font.Value->Textures.IsValidIndex(Font.Page))
		{
			Result = Font.Value->Textures[Font.Page];
		}
		break;
	default:
		break;
	}
	return Result;
}

UE::Shader::FType GetShaderValueType(EMaterialParameterType Type)
{
	switch (Type)
	{
	case EMaterialParameterType::Scalar: return UE::Shader::EValueType::Float1;
	case EMaterialParameterType::Vector: return UE::Shader::EValueType::Float4;
	case EMaterialParameterType::DoubleVector: return UE::Shader::EValueType::Double4;
	case EMaterialParameterType::StaticSwitch: return UE::Shader::EValueType::Bool1;
	case EMaterialParameterType::StaticComponentMask: return UE::Shader::EValueType::Bool4;
	case EMaterialParameterType::ToonProfile: return UE::Shader::EValueType::Float1; // The shader type of a toon profile index is a float.
	case EMaterialParameterType::Texture:
	case EMaterialParameterType::TextureCollection:
	case EMaterialParameterType::ParameterCollection:
	case EMaterialParameterType::RuntimeVirtualTexture:
	case EMaterialParameterType::Font:
		return FMaterialTextureValue::GetTypeName();
	case EMaterialParameterType::SparseVolumeTexture:
		return UE::Shader::EValueType::Void; // TODO
	case EMaterialParameterType::MaterialCacheField:
		// A field has no numeric shader value, payload comes from the uniform parameters
		return UE::Shader::EValueType::Void;
	default:
		checkNoEntry();
		return UE::Shader::EValueType::Void;
	}
}

template<typename TParameter>
static bool RemapParameterLayerIndex(TArrayView<const int32> IndexRemap, const TParameter& ParameterInfo, TParameter& OutResult)
{
	int32 NewIndex = INDEX_NONE;
	switch (ParameterInfo.Association)
	{
	case GlobalParameter:
		// No remapping for global parameters
		OutResult = ParameterInfo;
		return true;
	case LayerParameter:
		if (IndexRemap.IsValidIndex(ParameterInfo.Index))
		{
			NewIndex = IndexRemap[ParameterInfo.Index];
			if (NewIndex != INDEX_NONE)
			{
				OutResult = ParameterInfo;
				OutResult.Index = NewIndex;
				return true;
			}
		}
		break;
	case BlendParameter:
		if (IndexRemap.IsValidIndex(ParameterInfo.Index + 1))
		{
			// Indices for blend parameters are offset by 1
			NewIndex = IndexRemap[ParameterInfo.Index + 1];
			if (NewIndex != INDEX_NONE)
			{
				check(NewIndex > 0);
				OutResult = ParameterInfo;
				OutResult.Index = NewIndex - 1;
				return true;
			}
		}
		break;
	default:
		checkNoEntry();
		break;
	}
	return false;
}

void FMaterialParameterInfo::AppendString(FUtf8StringBuilderBase& Out) const
{
	FShaderKeyGenerator KeyGen(Out);
	Append(KeyGen);
}

void FMaterialParameterInfo::Append(FShaderKeyGenerator& KeyGen) const
{
	KeyGen.Append(Name);
	KeyGen.Append(Association);
	KeyGen.Append(Index);
}

bool FMaterialParameterInfo::RemapLayerIndex(TArrayView<const int32> IndexRemap, FMaterialParameterInfo& OutResult) const
{
	return RemapParameterLayerIndex(IndexRemap, *this, OutResult);
}

bool FMemoryImageMaterialParameterInfo::RemapLayerIndex(TArrayView<const int32> IndexRemap, FMemoryImageMaterialParameterInfo& OutResult) const
{
	return RemapParameterLayerIndex(IndexRemap, *this, OutResult);
}

static_assert(TIsTrivial<FMaterialShaderParametersBase>::Value, "FMaterialShaderParametersBase - Must be trivial for serialization and hashing");

FMaterialShaderParametersBase::FMaterialShaderParametersBase(const FMaterial* InMaterial)
{
	// zero-initialize is required even when InMaterial!=null so that all bytes in sizeof(*this) are initialized
	// and we get consistent hashes.
	FMemory::Memzero(*this);
	if (!InMaterial)
	{
		return;
	}

	MaterialDomain = InMaterial->GetMaterialDomain();
	ShadingModels = InMaterial->GetShadingModels();
	BlendMode = InMaterial->GetBlendMode();
	FeatureLevel = InMaterial->GetFeatureLevel();
	QualityLevel = InMaterial->GetQualityLevel();
	FloatPrecisionMode = InMaterial->GetMaterialFloatPrecisionMode();
	PreshaderGap = InMaterial->GetPreshaderGap();
	BlendableLocation = InMaterial->GetBlendableLocation();
	NumCustomizedUVs = InMaterial->GetNumCustomizedUVs();
	NumMaterialCacheTags = InMaterial->GetNumMaterialCacheTags();
	StencilCompare = InMaterial->GetStencilCompare();
	bIsDefaultMaterial = InMaterial->IsDefaultMaterial();
	bIsSpecialEngineMaterial = InMaterial->IsSpecialEngineMaterial();
	bIsMasked = InMaterial->IsMasked();
	bIsDitherMasked = InMaterial->IsDitherMasked();
	bIsTwoSided = InMaterial->IsTwoSided();
	bIsThinSurface = InMaterial->IsThinSurface();
	bIsDistorted = InMaterial->IsDistorted();
	bShouldCastDynamicShadows = InMaterial->ShouldCastDynamicShadows();

	if (Substrate::IsSubstrateEnabled())
	{
		bIsSubstrateMaterial = InMaterial->IsSubstrateMaterial();
		bHasDiffuseAlbedoConnected  = InMaterial->HasMaterialPropertyConnected(MP_DiffuseColor);
		bHasF0Connected = InMaterial->HasMaterialPropertyConnected(MP_SpecularColor);
		bHasBaseColorConnected = InMaterial->HasMaterialPropertyConnected(MP_BaseColor);
		bHasNormalConnected = InMaterial->HasMaterialPropertyConnected(MP_Normal);
		bHasRoughnessConnected = InMaterial->HasMaterialPropertyConnected(MP_Roughness);
		bHasSpecularConnected = InMaterial->HasMaterialPropertyConnected(MP_Specular);
		bHasMetallicConnected = InMaterial->HasMaterialPropertyConnected(MP_Metallic);
		bHasEmissiveColorConnected = InMaterial->HasMaterialPropertyConnected(MP_EmissiveColor);
		bHasAmbientOcclusionConnected = InMaterial->HasMaterialPropertyConnected(MP_AmbientOcclusion);
	}
	else
	{
		bHasBaseColorConnected = InMaterial->HasBaseColorConnected();
		bHasNormalConnected = InMaterial->HasNormalConnected();
		bHasRoughnessConnected = InMaterial->HasRoughnessConnected();
		bHasSpecularConnected = InMaterial->HasSpecularConnected();
		bHasMetallicConnected = InMaterial->HasMetallicConnected();
		bHasEmissiveColorConnected = InMaterial->HasEmissiveColorConnected();
		bHasAmbientOcclusionConnected = InMaterial->HasAmbientOcclusionConnected();
	}

	bIsTessellationEnabled = InMaterial->IsTessellationEnabled();
	bIsUsedWithStaticLighting = InMaterial->IsUsedWithStaticLighting();
	bIsUsedWithParticleSprites = InMaterial->IsUsedWithParticleSprites();
	bIsUsedWithMeshParticles = InMaterial->IsUsedWithMeshParticles();
	bIsUsedWithNiagaraSprites = InMaterial->IsUsedWithNiagaraSprites();
	bIsUsedWithNiagaraMeshParticles = InMaterial->IsUsedWithNiagaraMeshParticles();
	bIsUsedWithNiagaraRibbons = InMaterial->IsUsedWithNiagaraRibbons();
	bIsUsedWithLandscape = InMaterial->IsUsedWithLandscape();
	bIsUsedWithBeamTrails = InMaterial->IsUsedWithBeamTrails();
	bIsUsedWithSplineMeshes = InMaterial->IsUsedWithSplineMeshes();
	bIsUsedWithSkeletalMesh = InMaterial->IsUsedWithSkeletalMesh();
	bIsUsedWithMorphTargets = InMaterial->IsUsedWithMorphTargets();
	bIsUsedWithAPEXCloth = InMaterial->IsUsedWithAPEXCloth();
	bIsUsedWithGeometryCache = InMaterial->IsUsedWithGeometryCache();
	bIsUsedWithGeometryCollections = InMaterial->IsUsedWithGeometryCollections();
	bIsUsedWithHairStrands = InMaterial->IsUsedWithHairStrands();
	bIsUsedWithWater = InMaterial->IsUsedWithWater();
	bIsTranslucencyWritingVelocity = InMaterial->IsTranslucencyWritingVelocity();
	bIsTranslucencyWritingCustomDepth = InMaterial->IsTranslucencyWritingCustomDepth();
	bIsDitheredLODTransition = InMaterial->IsDitheredLODTransition();
	bIsUsedWithInstancedStaticMeshes = InMaterial->IsUsedWithInstancedStaticMeshes();
	bHasPerInstanceRandom = InMaterial->HasPerInstanceRandom();
	bHasRuntimeVirtualTextureOutput = InMaterial->HasRuntimeVirtualTextureOutput();
	bIsUsedWithLidarPointCloud = InMaterial->IsUsedWithLidarPointCloud();
	bIsUsedWithVirtualHeightfieldMesh = InMaterial->IsUsedWithVirtualHeightfieldMesh();
	bIsUsedWithNeuralNetworks = InMaterial->IsUsedWithNeuralNetworks();
	bIsUsedWithNanite = InMaterial->IsUsedWithNanite();
	bIsUsedWithVoxels = InMaterial->IsUsedWithVoxels();
	bIsUsedWithCurves = InMaterial->IsUsedWithCurves();
	bIsUsedWithNaniteAssemblies = InMaterial->IsUsedWithNaniteAssemblies();
	bIsUsedWithGridSampleGrass = InMaterial->IsUsedWithGridSampleGrass();
	bIsStencilTestEnabled = InMaterial->IsStencilTestEnabled();
	bIsTranslucencySurface = InMaterial->GetTranslucencyLightingMode() == ETranslucencyLightingMode::TLM_Surface || InMaterial->GetTranslucencyLightingMode() == ETranslucencyLightingMode::TLM_SurfacePerPixelLighting;
	bShouldDisableDepthTest = InMaterial->ShouldDisableDepthTest();
	bHasRenderTracePhysicalMaterialOutput = InMaterial->HasRenderTracePhysicalMaterialOutputs();
	bIsUsedWithVolumetricCloud = InMaterial->IsUsedWithVolumetricCloud();
	bIsUsedWithHeterogeneousVolumes = InMaterial->IsUsedWithHeterogeneousVolumes();
	bIsMobileSeparateTranslucencyEnabled = InMaterial->IsMobileSeparateTranslucencyEnabled();
	bAlwaysEvaluateWorldPositionOffset = InMaterial->ShouldAlwaysEvaluateWorldPositionOffset();
	bDisablePreExposureScale = InMaterial->GetDisablePreExposureScale();
	bAllowVariableRateShading = InMaterial->IsVariableRateShadingAllowed();
	bIsUsedWithStaticMesh = InMaterial->IsUsedWithStaticMesh();
	bIsTranslucentSurfaceLighting = InMaterial->GetTranslucencyLightingMode() == ETranslucencyLightingMode::TLM_SurfacePerPixelLighting; // get lighting mode for mobile translucent receive CSM 
	bHasFirstPersonInterpolation = InMaterial->HasFirstPersonOutput();
	bSamplesMaterialCache = InMaterial->SamplesMaterialCache();
	bHasMaterialCacheOutput = InMaterial->HasMaterialCacheOutput();
	bIsUsedWithMeshDeformer = InMaterial->IsUsedWithMeshDeformer();
	bIsUsedWithInstancedSkinnedMesh = InMaterial->IsUsedWithInstancedSkinnedMesh();
	OITWeights = uint16(InMaterial->GetOITWeights());
}

FMaterialShaderParameters::FMaterialShaderParameters(const FMaterial* InMaterial)
	: FMaterialShaderParametersBase(InMaterial)
{
#if WITH_EDITOR
	if (InMaterial)
	{
		InMaterial->GetShaderTags(MaterialShaderTags);
	}
#endif

}

void FMaterialShaderParameters::InitializeShaderLayoutParamsFromMaterial(const FMaterial* InMaterial)
{
	if (Substrate::IsSubstrateEnabled())
	{
		bHasAnisotropyConnected = InMaterial->HasMaterialPropertyConnected(MP_Anisotropy);
	}
	else
	{
		bHasAnisotropyConnected = InMaterial->HasAnisotropyConnected();
	}

	bHasVertexPositionOffsetConnected = InMaterial->HasVertexPositionOffsetConnected();
	bHasPixelDepthOffsetConnected = InMaterial->HasPixelDepthOffsetConnected();
	bHasDisplacementConnected = InMaterial->HasDisplacementConnected();
	bMaterialMayModifyMeshPosition = InMaterial->MaterialMayModifyMeshPosition();
	bHasPerInstanceCustomData = InMaterial->HasPerInstanceCustomData();
	bHasVertexInterpolator = InMaterial->HasVertexInterpolator();
	bUsesTemporalResponsiveness = InMaterial->UsesTemporalResponsiveness();
	bUsesMotionVectorWorldOffset = InMaterial->UsesMotionVectorWorldOffset();

	// Use full version of WritesEveryPixel because we want to avoid using Compilation Output in ComputeOpacityMaskIsOpaque()
	const bool bVFTypeSupportsNullPixelShader = !InMaterial->IsUsedWithInstancedStaticMeshes();
	bWritesEveryPixel = InMaterial->WritesEveryPixel(/*bShadowPass*/false, bVFTypeSupportsNullPixelShader, false);
	bWritesEveryPixelShadowPass = InMaterial->WritesEveryPixel(/*bShadowPass*/true, bVFTypeSupportsNullPixelShader, false);
	bWritesEveryPixelForNullPixelShaderVF = InMaterial->WritesEveryPixel(/*bShadowPass*/false, /*bVFTypeSupportsNullPixelShader*/true, false);

	bLayoutParamsFromCompOutput = false;
}

void FMaterialShaderParameters::InitializeShaderLayoutParamsFromCompOutput(const FMaterial* InMaterial, const FMaterialCompilationOutput& InCompilationOutput)
{
	bHasAnisotropyConnected = InCompilationOutput.bUsesAnisotropy;
	bHasVertexPositionOffsetConnected = InCompilationOutput.bUsesWorldPositionOffset;
	bHasPixelDepthOffsetConnected = InCompilationOutput.bUsesPixelDepthOffset;
	bHasDisplacementConnected = InCompilationOutput.bUsesDisplacement;
	bMaterialMayModifyMeshPosition = InCompilationOutput.bModifiesMeshPosition;
	bHasPerInstanceCustomData = InCompilationOutput.bUsesPerInstanceCustomData;
	bHasVertexInterpolator = InCompilationOutput.bUsesVertexInterpolator;
	bUsesTemporalResponsiveness = InCompilationOutput.bUsesTemporalResponsiveness;
	bUsesMotionVectorWorldOffset = InCompilationOutput.bUsesMotionVectorWorldOffset;
	
	// Consider whether opacity mask is actually used when calculating WritesEveryPixel().
	// Treat the case where a custom HLSL expression is discarding pixels as equivalent to the use of opacity mask here.
	const bool bVFTypeSupportsNullPixelShader = !InMaterial->IsUsedWithInstancedStaticMeshes();
	const bool bOpacityMaskIsOpaque = InMaterial->ComputeOpacityMaskIsOpaque(InCompilationOutput);

	bWritesEveryPixel = InMaterial->WritesEveryPixel(/*bShadowPass*/false, bVFTypeSupportsNullPixelShader, bOpacityMaskIsOpaque);
	bWritesEveryPixelShadowPass = InMaterial->WritesEveryPixel(/*bShadowPass*/true, bVFTypeSupportsNullPixelShader, bOpacityMaskIsOpaque);
	bWritesEveryPixelForNullPixelShaderVF = InMaterial->WritesEveryPixel(/*bShadowPass*/false, /*bVFTypeSupportsNullPixelShader*/true, bOpacityMaskIsOpaque);

	bLayoutParamsFromCompOutput = true;
}

FCompilationShaderParameters::FCompilationShaderParameters(const FMaterial* InMaterial, const FMaterialCompilationOutput& InCompilationOutput)
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	: FMaterialShaderParameters(InMaterial)
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
	static const int32 bUseShaderCompilationParameters = CVarMaterialUseShaderCompilationParameters.GetValueOnAnyThread();
	if (bUseShaderCompilationParameters)
	{
		InitializeShaderLayoutParamsFromCompOutput(InMaterial, InCompilationOutput);
	}
	else
	{
		InitializeShaderLayoutParamsFromMaterial(InMaterial);
	}
}

FConservativeShaderParameters::FConservativeShaderParameters()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	: FMaterialShaderParameters() {}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

FConservativeShaderParameters::FConservativeShaderParameters(const FMaterial* InMaterial)
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	: FMaterialShaderParameters(InMaterial)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
	InitializeShaderLayoutParamsFromMaterial(InMaterial);
}



#undef LOCTEXT_NAMESPACE
